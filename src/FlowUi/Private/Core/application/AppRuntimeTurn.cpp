#include "FlowUi/Private/Core/application/AppRuntime.hpp"

#if FLOW_UI_DEV_MODE
#include "FlowUi/Private/Core/application/DevAppAccess.hpp"
#endif
#if defined(__APPLE__)
#include <pthread.h>
#endif

namespace FlowUi::detail {
namespace {

using app_runtime::requireSuccess;
using SteadyClock = std::chrono::steady_clock;
constexpr auto idlePollInterval = std::chrono::milliseconds(16);
constexpr auto pendingPollInterval = std::chrono::milliseconds(4);

[[nodiscard]] Status terminalStatus(FlowUiError error) noexcept {
	if (error)
		return unexpectedError(error);
	return {};
}

template <class Renderer>
[[nodiscard]] renderer::DomainInitializationState pollInitialization(Renderer& service) {
	if constexpr (requires { service.pollInitialization(); })
		return app_runtime::requireValue(service.pollInitialization());
	throw FlowUiException(makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppInitialize));
}

template <class Renderer>
[[nodiscard]] Status cancelInitialization(Renderer& service) noexcept {
	if constexpr (requires { service.cancelInitialization(); }) {
		if (service.runtimeSnapshot().state == renderer::RendererDomainState::Initializing)
			return service.cancelInitialization();
	}
	return {};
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
#if defined(__APPLE__) && !FLOWUI_CONFIG_CUSTOM_PLATFORM_PROVIDER
	if (pthread_main_np() == 0)
		return unexpectedError(makeError(ErrorCode::WrongThread, ErrorSite::AppRequirePlatformThread));
#endif
	ownerThread_ = std::this_thread::get_id();
	return {};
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
	if (startupStage_ == StartupStage::Platform) {
		if (startupCheckpoint_)
			startupCheckpoint_(*this, false);
		if (stopRequested_)
			return RuntimeStep::Pending;
		state_.emplace(launch_.config);
		state_->initializePlatform();
		startupStage_ = StartupStage::Renderer;
		if (startupCheckpoint_)
			startupCheckpoint_(*this, true);
		if (stopRequested_)
			return RuntimeStep::Pending;
	}
	if (startupStage_ == StartupStage::Renderer) {
		if (state_->initializeRenderer(*launch_.rendererOverride) ==
			renderer::DomainInitializationState::Pending) {
			startupStage_ = StartupStage::RendererPending;
			return RuntimeStep::Pending;
		}
		startupStage_ = StartupStage::Managers;
	}
	if (startupStage_ == StartupStage::RendererPending) {
		if (pollInitialization(state_->rendererService) == renderer::DomainInitializationState::Pending)
			return RuntimeStep::Pending;
		startupStage_ = StartupStage::Managers;
	}
	if (stopRequested_)
		return RuntimeStep::Pending;
	if (startupStage_ == StartupStage::Managers) {
		state_->initializeManagers(service_);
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
	return std::ranges::any_of(state_->windowRequests, [window](const PendingWindowRequest& request) {
		return request.id == window && !request.canceled;
	});
}

Result<WindowId> AppRuntime::enqueueWindow(WindowConfig config, WindowBuild build) {
	auto& state = requireReadyState();
	if (stopRequested_)
		return unexpectedError(makeError(ErrorCode::AppUnavailable, ErrorSite::AppCreateWindow));
	const auto valid = validateManagedWindowConfig(config);
	if (!valid)
		return unexpectedError(valid.error());
	const auto id = state.reserveWindowId();
	state.windowRequests.emplace_back(PendingWindowRequest{std::move(config), std::move(build), id});
	return id;
}

Status AppRuntime::requestWindowClose(WindowId window) {
	auto& state = requireReadyState();
	for (auto& pending : state.windowRequests) {
		if (window == pending.id && !pending.canceled) {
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
	for (; requestIndex < requestCount && !stopRequested_; ++requestIndex) {
		auto request = std::move(state.windowRequests[requestIndex]);
		if (request.canceled)
			continue;
		const auto id = request.id;
		try {
			state.createWindow(std::move(request));
			if (state.windowRequests[requestIndex].canceled)
				state.windows.at(id)->closeRequested = true;
		} catch (...) {
			auto error = currentExceptionError(ErrorSite::AppCreateWindow);
			if (error.subjectKind() != ErrorSubjectKind::Window) {
				error.auxiliary = static_cast<std::uint64_t>(error.site);
				error.site = ErrorSite::AppCreateWindow;
			}
			error.subject = id;
			if (state.sharedGraphicsFailure)
				requireSuccess(requestStop(error));
			else
				reportErrorEvent({.error = error, .kind = ErrorEventKind::Reported});
		}
	}
	state.windowRequests.erase(state.windowRequests.begin(), state.windowRequests.begin() + requestIndex);
}

void AppRuntime::retireClosedWindows() {
	auto& state = *state_;
	for (size_t windowIndex = 0; windowIndex < state.dispatch_order.size() && !stopRequested_;) {
		const auto id = state.dispatch_order[windowIndex];
		auto& window = *state.windows.at(id);
#if FLOW_UI_DEV_MODE
		if (window.dev_suspended && !window.closeRequested) {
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
			state.destroyWindow(id);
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

bool AppRuntime::canBuild(const AppWindow& window, SteadyClock::time_point now) const noexcept {
	if (window.phase != AppWindow::Phase::Idle || window.closeRequested || now < window.frameRetryAt
#if FLOW_UI_DEV_MODE
		|| window.dev_suspended
#endif
	)
		return false;
	const auto& platform = state_->platformService;
	const auto host = platform.hostTargetSnapshot(window.platformState);
	return host.available && host.identity == window.observedTarget && host.drawableExtent.drawable() &&
		   platform.isVisible(window.platformState) && !platform.isMinimized(window.platformState) &&
		   !platform.shouldClose(window.platformState) && state_->rendererService.drawable(window.graphics);
}

Result<WindowFrameOutcome> AppRuntime::executeWindowFrame(AppWindow& window) noexcept {
	auto& state = *state_;
	const auto id = window.id;
	const auto presentedBefore = window.presentedVisibleFrames;
	try {
		state.beginFrame(id);
		auto& build = id == MainWindowId ? launch_.initialBuild : window.build;
		requireSuccess(build(service_, window.ui));
		requireSuccess(window.ui.frameStatus());
		if (stopRequested_ || window.closeRequested || state.platformService.shouldClose(window.platformState)) {
			requireSuccess(state.tryCancelStorageFrame(window));
			return WindowFrameOutcome::Skipped;
		}
		state.endFrame(id);
		if (afterLayout_)
			requireSuccess(afterLayout_(service_, id));
		const auto host = state.platformService.hostTargetSnapshot(window.platformState);
		if (stopRequested_ || window.closeRequested || !host.available || host.identity != window.observedTarget) {
			requireSuccess(state.tryCancelStorageFrame(window));
			return WindowFrameOutcome::Skipped;
		}
		const auto outcome = state.drawFrame(id, *this);
		state.requireQuiescent();
		if (afterPresent_ && window.presentedVisibleFrames != presentedBefore) {
			const auto observed = afterPresent_(service_, id);
			if (!observed)
				requireSuccess(requestStop(observed.error()));
		}
		return outcome;
	} catch (...) {
		auto error = currentExceptionError(ErrorSite::AppFrameDispatch);
		if (state.activeWindowFrame == id) {
			if (const auto status = window.ui.frameStatus(); !status)
				error = status.error();
			state.cancelStorageFrame(window);
		}
		if (error.code == ErrorCode::FrameNotReady && state.activeWindowFrame == InvalidWindowId)
			return WindowFrameOutcome::Deferred;
		return unexpectedError(error);
	}
}

RuntimeWake AppRuntime::collectWakeDemand() const noexcept {
	const auto now = SteadyClock::now();
	if (stopRequested_ || phase_ == Phase::Cold)
		return {now, false};
	if (phase_ == Phase::Starting)
		return {now + pendingPollInterval, false};
	const auto& state = *state_;
	RuntimeWake wake{now + (state.pendingMaintenance ? pendingPollInterval : idlePollInterval), false};
	if (state.runnableMaintenance || !state.windowRequests.empty() || !state.pending_window_operations.empty())
		wake.maintenanceAt = now;
	for (const auto id : state.dispatch_order) {
		const auto& window = *state.windows.at(id);
		wake.wantsVisualTurn |= canBuild(window, now);
		if (window.frameRetryAt > now)
			wake.maintenanceAt = std::min(*wake.maintenanceAt, window.frameRetryAt);
		if (window.closeRequested || window.phase == AppWindow::Phase::Closing)
			wake.maintenanceAt = std::min(*wake.maintenanceAt, now + pendingPollInterval);
	}
	return wake;
}

RuntimeProgress AppRuntime::advanceRetirement() noexcept {
	phase_ = Phase::Stopping;
	servicesReady_ = false;
	if (state_) {
		const auto previousStep = state_->cleanupDisposalStep;
		auto disposed = cancelInitialization(state_->rendererService);
		if (disposed)
			disposed = state_->shutdownChecked();
		if (!disposed) {
			rememberFailure(disposed.error());
			if (state_->cleanupDisposalStep != previousStep)
				retirementFailures_ = 0;
			// A pending proof can become ready on a later turn. Repeated failed
			// disposal without progress retains the native fail-stop policy.
			if (disposed.error().code != ErrorCode::FrameNotReady && ++retirementFailures_ == 8)
				state_->failUnprovedRelease(disposed.error());
			return RuntimeWake{SteadyClock::now() + pendingPollInterval, false};
		}
	}
	phase_ = Phase::Stopped;
	return terminalStatus(terminalFailure_);
}

RuntimeProgress AppRuntime::advance(FrameOpportunity opportunity) noexcept {
	if (const auto owned = checkOwnerThread(); !owned) {
		reportLaunchError(launch_.config.errors.observer, owned.error());
		return RuntimeWake{SteadyClock::now() + pendingPollInterval, false};
	}
	if (advancing_)
		return RuntimeWake{SteadyClock::now() + pendingPollInterval, false};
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
		state.pollEventsAndAdvanceSharedManagers();
#if FLOW_UI_DEV_MODE
		if (!stopRequested_) {
			const auto advancedDev = DevAppAccess::advance_dev_capture(service_);
			if (!advancedDev)
				reportErrorEvent({.error = advancedDev.error(), .kind = ErrorEventKind::Reported});
		}
#endif
		retireClosedWindows();
		if (requestCount && !stopRequested_)
			commitWindowRequests(requestCount);
		FLOWUI_MEMORY_DEMAND_RECORD(state.capacity_demand, InitialCapacityTarget::app_dispatch,
									state.dispatch_order.size());
		if (opportunity == FrameOpportunity::Available) {
			for (const auto id : state.dispatch_order) {
				if (stopRequested_)
					break;
				auto& window = *state.windows.at(id);
				if (!canBuild(window, SteadyClock::now()))
					continue;
				const auto frame = executeWindowFrame(window);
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
					window.frameRetryAt = SteadyClock::now() + pendingPollInterval;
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
