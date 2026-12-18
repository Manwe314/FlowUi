#include "FlowUi/Private/Core/Runtime/AppRuntime.hpp"

#if FLOWUI_CONFIG_DEV_MODE
#include "FlowUi/Private/Core/Runtime/access/DevAppAccess.hpp"
#endif

namespace FlowUi::detail {
namespace {

using app_runtime::requireSuccess;
using SteadyClock = std::chrono::steady_clock;
constexpr auto idlePollInterval = std::chrono::milliseconds(16);
constexpr auto pendingPollInterval = std::chrono::milliseconds(4);

[[nodiscard]] SteadyClock::time_point deadline(SteadyClock::time_point now,
											   SteadyClock::duration delay) noexcept {
	return now >= SteadyClock::time_point::max() - delay ? SteadyClock::time_point::max()
														 : now + delay;
}

[[nodiscard]] Status terminalStatus(FlowUiError error) noexcept {
	if (error)
		return unexpectedError(error);
	return {};
}

template <class Renderer>
[[nodiscard]] renderer::DomainInitializationState pollInitialization(Renderer& service) {
	if constexpr (Renderer::Manifest::initializationModel == RendererInitializationModel::Deferred)
		return app_runtime::requireValue(service.pollInitialization());
	throw FlowUiException(makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppInitialize));
}

template <class Renderer>
[[nodiscard]] auto cancelInitialization(Renderer& service) noexcept
	-> StepResult<Renderer::Manifest::mayDeferInitializationCancel> {
	if constexpr (Renderer::Manifest::initializationModel ==
				  RendererInitializationModel::Deferred) {
		return service.cancelInitialization();
	}
	return app_runtime::completedStep<Renderer::Manifest::mayDeferInitializationCancel>();
}

} // namespace

AppRuntime::AppRuntime(OwnedLaunch&& launch) noexcept
	: launch_(std::move(launch)), service_(*this) {}

AppRuntime::~AppRuntime() noexcept {
	if (state_ && (phase_ != Phase::Stopped || ownerThread_ != std::this_thread::get_id()))
		state_->failUnprovedRelease(
			makeError(ErrorCode::CleanupIncomplete, ErrorSite::AppDestroyWindow));
}

Status AppRuntime::bindOwnerThread() noexcept {
	if (ownerThread_ != std::thread::id{})
		return unexpectedError(makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::AppInitialize));
	if (const auto valid = platform::ActivePlatformProviderService::validateOwnerThread(); !valid)
		return valid;
	ownerThread_ = std::this_thread::get_id();
	return {};
}

Status AppRuntime::installNotifier(RuntimeNotifier notifier) noexcept {
	if (const auto owned = checkOwnerThread(); !owned)
		return owned;
	if (phase_ != Phase::Cold || !notifier.dispatch || !notifier.generation)
		return unexpectedError(makeError(ErrorCode::AppUnavailable, ErrorSite::AppInitialize));
	return [notifier]<class Source>(Source& target) -> Status {
		if constexpr (std::same_as<Source, RuntimeNotifier>) {
			if (target.dispatch)
				return unexpectedError(
					makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::AppInitialize));
			target = notifier;
			return {};
		} else {
			return unexpectedError(
				makeError(ErrorCode::UnsupportedBuildFeature, ErrorSite::AppInitialize));
		}
	}(notifier_);
}

Status AppRuntime::checkOwnerThread() const noexcept {
	if (ownerThread_ != std::this_thread::get_id())
		return unexpectedError(makeError(ErrorCode::WrongThread, ErrorSite::AppRequirePlatformThread));
	return {};
}

const AppRuntime::RuntimeState& AppRuntime::requireReadyState() const {
	requireSuccess(checkOwnerThread());
	if (!servicesReady_)
		throw FlowUiException(makeError(ErrorCode::AppUnavailable, ErrorSite::AppAccessWindow));
	return *state_;
}

AppRuntime::RuntimeState& AppRuntime::requireReadyState() {
	return const_cast<RuntimeState&>(std::as_const(*this).requireReadyState());
}

void AppRuntime::rememberFailure(FlowUiError cause) noexcept {
	if (!cause)
		return;
	if (!terminalFailure_)
		terminalFailure_ = cause;
	if (state_)
		reportErrorEvent({.error = cause, .kind = ErrorEventKind::Reported});
	else
		reportLaunchError(launch_.config.errors.observer, cause);
}

Status AppRuntime::requestStop(FlowUiError cause) noexcept {
	const auto owned = checkOwnerThread();
	if (!owned)
		return owned;
	stopRequested_ = true;
	if (cause && !terminalFailure_)
		rememberFailure(cause);
	return {};
}

Result<RuntimeStep> AppRuntime::progressStartup() noexcept try {
	if (startupStage_ == StartupStage::Cold) {
		if (startupCheckpoint_)
			startupCheckpoint_(*this, false);
		if (stopRequested_)
			return RuntimeStep::Pending;
		state_.emplace(launch_.config);
		bindNotifier(state_->platformService);
		bindNotifier(state_->rendererService);
	}
	if (startupStage_ <= StartupStage::MainTarget) {
		if (app_runtime::pendingOperation([&] { return state_->initializePlatform(*this); }) ||
			stopRequested_)
			return RuntimeStep::Pending;
		startupStage_ = StartupStage::Resources;
		if (startupCheckpoint_)
			startupCheckpoint_(*this, true);
		if (stopRequested_)
			return RuntimeStep::Pending;
	}
	if (startupStage_ == StartupStage::Resources) {
		if (!state_->resourceServiceActive) {
			state_->resourceServiceActive = true;
			bindNotifier(state_->resourceService);
		}
		const auto prepared =
			state_->resourceService.prepare(launch_.config.resources, state_->resourceLayout);
		if (!prepared)
			return unexpectedError(prepared.error());
		if (isPending(prepared) || stopRequested_)
			return RuntimeStep::Pending;
		if constexpr (ActiveResourceService::mayDeferPreparation)
			state_->validateTarget(*state_->windows.at(MainWindowId));
		launch_.config.resources = std::move(state_->resourceLayout.framework);
		startupStage_ = StartupStage::Renderer;
	}
	if (startupStage_ == StartupStage::Renderer) {
		if (state_->initializeRenderer(*launch_.rendererOverride) ==
			renderer::DomainInitializationState::Pending) {
			if constexpr (app_runtime::Manifest::initializationModel !=
						  RendererInitializationModel::Deferred)
				return unexpectedError(
					makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppInitialize));
			startupStage_ = StartupStage::RendererPending;
			return RuntimeStep::Pending;
		}
		startupStage_ = StartupStage::Managers;
	}
	if (startupStage_ == StartupStage::RendererPending) {
		state_->validateTarget(*state_->windows.at(MainWindowId));
		if (pollInitialization(state_->rendererService) == renderer::DomainInitializationState::Pending)
			return RuntimeStep::Pending;
		startupStage_ = StartupStage::Managers;
	}
	if (stopRequested_)
		return RuntimeStep::Pending;
	if (startupStage_ < StartupStage::Setup) {
		if (app_runtime::pendingOperation([&] { return state_->initializeManagers(*this); }) ||
			stopRequested_)
			return RuntimeStep::Pending;
		startupStage_ = StartupStage::Setup;
	}
	if (!stopRequested_) {
		servicesReady_ = true;
		if (launch_.setup)
			requireSuccess(launch_.setup(service_));
	}
	return RuntimeStep::Ready;
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::AppInitialize));
}

bool AppRuntime::hasPendingWindow(WindowId window) const noexcept {
	if (!checkOwnerThread() || !state_ || window == InvalidWindowId)
		return false;
	if (state_->pendingWindow && state_->pendingWindow->id == window)
		return !state_->pendingWindow->closeRequested;
	return std::ranges::any_of(state_->windowRequests, [window](const PendingWindowRequest& request) {
		return request.id == window && !request.canceled;
	});
}

Result<WindowId> AppRuntime::enqueueWindow(WindowConfig config, WindowBuild build) {
	auto& state = requireReadyState();
	if (stopRequested_)
		return unexpectedError(makeError(ErrorCode::AppUnavailable, ErrorSite::AppCreateWindow));
	if (!app_runtime::Platform::supportsMultipleWindows)
		return unexpectedError(
			makeError(ErrorCode::WindowOperationUnsupported, ErrorSite::AppCreateWindow));
	const auto valid = validateManagedWindowConfig(config);
	if (!valid)
		return unexpectedError(valid.error());
	const auto id = state.reserveWindowId();
	state.windowRequests.emplace_back(PendingWindowRequest{std::move(config), std::move(build), id});
	return id;
}

Status AppRuntime::requestWindowClose(WindowId window) {
	auto& state = requireReadyState();
	if (state.pendingWindow && state.pendingWindow->id == window &&
		!state.pendingWindow->closeRequested) {
		state.pendingWindow->closeRequested = true;
		return {};
	}
	for (auto& pending : state.windowRequests) {
		if (window != InvalidWindowId && window == pending.id && !pending.canceled) {
			pending.canceled = true;
			return {};
		}
	}
	const auto capabilities = state.window_operation_capabilities(window);
	if (!capabilities)
		return unexpectedError(capabilities.error());
	if (!capabilities->close_window)
		return unexpectedError(makeError(ErrorCode::WindowOperationUnsupported,
										 ErrorSite::AppAccessWindow, window));
	state.windows.at(window)->closeRequested = true;
	if (window == state.mainWindowId && launch_.config.stopOnMainWindowClose)
		return requestStop();
	return {};
}

void AppRuntime::commitWindowRequests(size_t requestCount) {
	auto& state = *state_;
	FLOWUI_MEMORY_DEMAND_RECORD(state.capacity_demand, InitialCapacityTarget::app_managed, requestCount);
	size_t requestIndex = 0;
	while (!stopRequested_ && (state.pendingWindow || requestIndex < requestCount)) {
		WindowId id = state.pendingWindow ? state.pendingWindow->id : InvalidWindowId;
		FlowUiError error{};
		try {
			if (!state.pendingWindow) {
				auto request = std::move(state.windowRequests[requestIndex]);
				state.windowRequests[requestIndex++].id = InvalidWindowId;
				if (request.canceled)
					continue;
				id = request.id;
				state.startWindow(std::move(request));
			}
			if (!state.pendingWindow->closeRequested) {
				const bool pending =
					app_runtime::pendingOperation([&] { return state.createWindow(*this); });
				if (stopRequested_)
					break;
				if (!state.pendingWindow)
					continue;
				if (pending && !state.pendingWindow->closeRequested) {
					state.pendingMaintenance = true;
					break;
				}
			}
		} catch (...) {
			error = currentExceptionError(ErrorSite::AppCreateWindow);
			if (error.subjectKind() != ErrorSubjectKind::Window) {
				error.auxiliary = static_cast<std::uint64_t>(error.site);
				error.site = ErrorSite::AppCreateWindow;
			}
			error.subject = id;
			if (state.pendingWindow)
				state.pendingWindow->closeRequested = true;
		}
		if (state.pendingWindow && !state.sharedGraphicsFailure && !stopRequested_) {
			const auto rollback = state.destroyUnsubmittedWindow(*state.pendingWindow);
			if (!rollback) {
				state.sharedGraphicsFailure = rollback.error();
				if (error)
					reportErrorEvent({.error = rollback.error(), .kind = ErrorEventKind::Reported});
				else
					error = rollback.error();
			} else if (isPending(rollback)) {
				state.pendingMaintenance = true;
			} else {
				state.pendingWindow.reset();
			}
		}
		if (state.sharedGraphicsFailure)
			requireSuccess(requestStop(error ? error : state.sharedGraphicsFailure));
		else if (error)
			reportErrorEvent({.error = error, .kind = ErrorEventKind::Reported});
		if (state.pendingWindow)
			break;
	}
	state.windowRequests.erase(state.windowRequests.begin(), state.windowRequests.begin() + requestIndex);
}

void AppRuntime::retireClosedWindows() {
	auto& state = *state_;
	for (size_t windowIndex = 0; windowIndex < state.dispatch_order.size() && !stopRequested_;) {
		const auto id = state.dispatch_order[windowIndex];
		auto& window = *state.windows.at(id);
#if FLOWUI_CONFIG_DEV_MODE
		if (window.dev_suspending || (window.dev_suspended && !window.closeRequested)) {
			++windowIndex;
			continue;
		}
#endif
		if (!window.closeRequested && window.phase != AppWindow::Phase::Closing &&
			window.phase != AppWindow::Phase::Stopped &&
			!state.platformService.shouldClose(window.platformState)) {
			++windowIndex;
			continue;
		}
		if (id == state.mainWindowId && launch_.config.stopOnMainWindowClose) {
			requireSuccess(requestStop());
			return;
		}
		try {
			if (app_runtime::pendingOperation([&] { return state.destroyWindow(id); })) {
				state.pendingMaintenance = true;
				++windowIndex;
			}
		} catch (...) {
			const auto error = currentExceptionError(ErrorSite::AppDestroyWindow);
			if (state.sharedGraphicsFailure || state.activeWindowFrame != InvalidWindowId)
				requireSuccess(requestStop(error));
			else
				reportErrorEvent({.error = error, .kind = ErrorEventKind::Reported});
			++windowIndex;
		}
	}
}

std::optional<app_runtime::FrameTarget>
AppRuntime::frameForBuild(const AppWindow& window, FrameCheck check,
						  SteadyClock::time_point now) const noexcept {
	if (window.phase != AppWindow::Phase::Idle || window.closeRequested || window.targetPending ||
		window.inputRoute != AppWindow::InputRoute::Active || now < window.frameRetryAt
#if FLOWUI_CONFIG_DEV_MODE
		|| window.dev_suspended || window.dev_suspending
#endif
	)
		return std::nullopt;
	if (window.pendingPresentationCount == window.presentations.size())
		return std::nullopt;
	// A wake is a scheduling hint. Only admission needs a fresh host measurement.
	const auto admitted =
		check == FrameCheck::Admit
			? state_->sampleTarget(window)
			: app_runtime::FrameTarget{window.observedHost,
									   state_->rendererService.targetSnapshot(window.graphics),
									   state_->rendererService.runtimeSnapshot()};
	if (!state_->canPresent(window, admitted) ||
		!state_->platformService.isVisible(window.platformState) ||
		state_->platformService.isMinimized(window.platformState))
		return std::nullopt;
	return admitted;
}

Result<WindowFrameOutcome>
AppRuntime::executeWindowFrame(AppWindow& window,
							   const app_runtime::FrameTarget& admitted) noexcept {
	auto& state = *state_;
	const auto id = window.id;
	const auto presentedBefore = window.presentedVisibleFrames;
	try {
		if (app_runtime::pendingOperation([&] { return state.beginFrame(id, admitted); }))
			return WindowFrameOutcome::Deferred;
		if constexpr (app_runtime::Manifest::mayDeferFrameStart) {
			window.frameRetryAt = {};
			if (stopRequested_ || window.closeRequested) {
				requireSuccess(state.tryCancelStorageFrame(window));
				return WindowFrameOutcome::Skipped;
			}
		}
		auto& build = id == MainWindowId ? launch_.initialBuild : window.build;
		requireSuccess(build(service_, window.ui));
		requireSuccess(window.ui.frameStatus());
		if (stopRequested_ || window.closeRequested || !state.stillCurrent(window, admitted)) {
			requireSuccess(state.tryCancelStorageFrame(window));
			return WindowFrameOutcome::Skipped;
		}
		state.endFrame(id, admitted);
		if (afterLayout_)
			requireSuccess(afterLayout_(service_, id));
		// drawFrame checks the post-layout target immediately before acquiring an image.
		const auto outcome = state.drawFrame(id, *this, admitted);
		state.requireQuiescent();
		if (afterPresent_ && window.presentedVisibleFrames != presentedBefore) {
			const auto observed = afterPresent_(service_, id);
			if (!observed)
				requireSuccess(requestStop(observed.error()));
		}
		return outcome;
	} catch (const app_runtime::FrameAdmissionUnavailable&) {
		return WindowFrameOutcome::Deferred;
	} catch (...) {
		auto error = currentExceptionError(ErrorSite::AppFrameDispatch);
		if (state.activeWindowFrame == id) {
			if (const auto status = window.ui.frameStatus(); !status)
				error = status.error();
			state.cancelStorageFrame(window);
		}
		return unexpectedError(error);
	}
}

RuntimeWake AppRuntime::collectWakeDemand() const noexcept {
	const auto now = SteadyClock::now();
	if (stopRequested_ || phase_ == Phase::Cold)
		return {now, false};
	if (phase_ == Phase::Starting)
		return {deadline(now, pendingPollInterval), false};
	const auto& state = *state_;
	RuntimeWake wake{
		deadline(now, state.pendingMaintenance ? pendingPollInterval : idlePollInterval), false};
	if (state.runnableMaintenance || (!state.pendingWindow && !state.windowRequests.empty()) ||
		!state.pending_window_operations.empty())
		wake.maintenanceAt = now;
	for (const auto id : state.dispatch_order) {
		const auto& window = *state.windows.at(id);
		if (!wake.wantsVisualTurn)
			wake.wantsVisualTurn = frameForBuild(window, FrameCheck::Predict, now).has_value();
		if (window.frameRetryAt > now)
			wake.maintenanceAt = std::min(*wake.maintenanceAt, window.frameRetryAt);
		if (window.closeRequested || window.phase == AppWindow::Phase::Closing)
			wake.maintenanceAt = std::min(*wake.maintenanceAt, deadline(now, pendingPollInterval));
	}
	return wake;
}

RuntimeProgress AppRuntime::advanceRetirement() noexcept {
	phase_ = Phase::Stopping;
	servicesReady_ = false;
	if (state_) {
		if (state_->resourceServiceActive && startupStage_ == StartupStage::Resources) {
			state_->resourceService.shutdown();
			state_->resourceServiceActive = false;
		}
		const auto previousProgress = state_->cleanupProgress;
		const auto previousPhase = state_->cleanupPhase;
		const auto previousDisposal = state_->disposalStage;
		const auto retry = [this, previousProgress, previousPhase,
							previousDisposal](FlowUiError error) -> RuntimeProgress {
			if (previousProgress != state_->cleanupProgress ||
				previousPhase != state_->cleanupPhase || previousDisposal != state_->disposalStage)
				retirementFailures_ = 0;
			if (error) {
				rememberFailure(error);
				if (++retirementFailures_ == 8)
					state_->failUnprovedRelease(error);
			}
			return RuntimeWake{deadline(SteadyClock::now(), pendingPollInterval), false};
		};
		if constexpr (app_runtime::Manifest::initializationModel ==
					  RendererInitializationModel::Deferred) {
			// A pending revocation can move the provider out of Initializing before it finishes.
			if ((startupStage_ == StartupStage::Renderer ||
				 startupStage_ == StartupStage::RendererPending) &&
				state_->rendererService.runtimeSnapshot().state ==
					renderer::RendererDomainState::Initializing)
				startupStage_ = StartupStage::RendererCanceling;
		}
		if (startupStage_ == StartupStage::RendererCanceling) {
			const auto canceled = cancelInitialization(state_->rendererService);
			if (!canceled)
				return retry(canceled.error());
			if (isPending(canceled))
				return retry({});
			startupStage_ = StartupStage::Managers;
			++state_->cleanupProgress;
		}
		const auto disposed = state_->shutdownChecked();
		if (state_->sharedGraphicsFailure && !terminalFailure_)
			rememberFailure(state_->sharedGraphicsFailure);
		if (!disposed)
			return retry(disposed.error());
		if (isPending(disposed))
			return retry({});
		if (state_->resourceServiceActive) {
			state_->resourceService.shutdown();
			state_->resourceServiceActive = false;
		}
	}
	phase_ = Phase::Stopped;
	return terminalStatus(terminalFailure_);
}

RuntimeProgress AppRuntime::advance(FrameOpportunity opportunity) noexcept {
	if (const auto owned = checkOwnerThread(); !owned) {
		reportLaunchError(launch_.config.errors.observer, owned.error());
		return RuntimeWake{deadline(SteadyClock::now(), pendingPollInterval), false};
	}
	if (advancing_)
		return RuntimeWake{deadline(SteadyClock::now(), pendingPollInterval), false};
	if (phase_ == Phase::Stopped)
		return terminalStatus(terminalFailure_);
	struct TurnScope {
		bool& advancing;
		~TurnScope() { advancing = false; }
	} turn{advancing_};
	advancing_ = true;

	if (stopRequested_)
		return advanceRetirement();
	if (phase_ != Phase::Running) {
		phase_ = Phase::Starting;
		const auto started = progressStartup();
		if (!started) {
			stopRequested_ = true;
			rememberFailure(started.error());
		} else if (*started == RuntimeStep::Ready) {
			phase_ = Phase::Running;
		}
		return collectWakeDemand();
	}

	auto& state = *state_;
	try {
		state.runnableMaintenance = false;
		state.pendingMaintenance = false;
		const auto requestCount = state.windowRequests.size();
		state.pollEventsAndAdvanceSharedManagers(*this, opportunity);
#if FLOWUI_CONFIG_DEV_MODE
		if (!stopRequested_) {
			const auto advancedDev = DevAppAccess::advance_dev_capture(service_);
			if (state.sharedGraphicsFailure)
				requireSuccess(requestStop(state.sharedGraphicsFailure));
			else if (!advancedDev)
				reportErrorEvent({.error = advancedDev.error(), .kind = ErrorEventKind::Reported});
		}
#endif
		retireClosedWindows();
		if ((requestCount || state.pendingWindow) && !stopRequested_)
			commitWindowRequests(requestCount);
		FLOWUI_MEMORY_DEMAND_RECORD(state.capacity_demand, InitialCapacityTarget::app_dispatch,
									state.dispatch_order.size());
		if (opportunity == FrameOpportunity::Available) {
			for (const auto id : state.dispatch_order) {
				if (stopRequested_)
					break;
				auto& window = *state.windows.at(id);
				const auto admitted = frameForBuild(window, FrameCheck::Admit, SteadyClock::now());
				if (!admitted)
					continue;
				const auto frame = executeWindowFrame(window, *admitted);
				if (!frame) {
					const auto error = frame.error();
					if (state.sharedGraphicsFailure || state.activeWindowFrame != InvalidWindowId ||
						(id == state.mainWindowId && launch_.config.stopOnMainWindowClose)) {
						stopRequested_ = true;
						rememberFailure(error);
					} else {
						reportErrorEvent({.error = error, .kind = ErrorEventKind::Reported});
					}
				} else if (*frame == WindowFrameOutcome::Deferred) {
					window.frameRetryAt = deadline(SteadyClock::now(), pendingPollInterval);
				}
			}
		}
	} catch (...) {
		stopRequested_ = true;
		rememberFailure(currentExceptionError(ErrorSite::AppPollEvents));
	}
	return collectWakeDemand();
}

} // namespace FlowUi::detail
