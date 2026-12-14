#include "FlowUi/Private/Contracts/application/BootstrapContract.hpp"
#include "FlowUi/Private/Core/application/RuntimeTestAccess.hpp"
#include "FlowUi/Public/Core/application/Flow.hpp"
#include "FlowUi/Public/Core/resources/Resources.hpp"
#include "PublicFixture.hpp"

#include "recording/RecordingLifecycleTrace.hpp"
#include "recording/RecordingPlatformProvider.hpp"
#include "recording/RecordingRendererService.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <new>
#include <stdexcept>
#include <thread>
#if defined(__unix__) || defined(__APPLE__)
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {
// Only the launching thread participates. A zero countdown disables injection.
thread_local std::size_t rejectAllocationCountdown = 0;
}

void* operator new(std::size_t count) {
	if (rejectAllocationCountdown == 0 || --rejectAllocationCountdown != 0) {
		if (auto* memory = std::malloc(std::max(count, std::size_t{1})))
			return memory;
	}
	throw std::bad_alloc();
}

void operator delete(void* memory) noexcept {
	std::free(memory);
}
void operator delete(void* memory, std::size_t) noexcept {
	std::free(memory);
}

// Standard temporary buffers can use nonthrowing allocation and sized deletion.
void* operator new(std::size_t count, const std::nothrow_t&) noexcept {
	try {
		return ::operator new(count);
	} catch (...) {
		return nullptr;
	}
}

void operator delete(void* memory, const std::nothrow_t&) noexcept {
	::operator delete(memory);
}

namespace {
using namespace FlowUi;
using namespace FlowUi::test::runtime;
using detail::AppRuntime;
using detail::FrameOpportunity;
using detail::RuntimeProgress;
using detail::RuntimeWake;
using RuntimeAccess = detail::RuntimeTestAccess;
namespace recording = FlowUi::test::recording_resources;
namespace renderer = FlowUi::detail::renderer;
using Renderer = recording::RendererService;
using Boundary = Renderer::TerminalBoundary;

template <class Value>
[[nodiscard]] Value require(Result<Value> result) {
	if (!result) {
		const auto message = result.error().message();
		std::fprintf(stderr, "%.*s (%u)\n", static_cast<int>(message.size()), message.data(),
					 static_cast<unsigned>(result.error().site));
	}
	FLOWUI_RUNTIME_CHECK(result);
	return std::move(*result);
}

[[nodiscard]] AppConfig configuration() {
	AppConfig config;
	config.window.width = 320;
	config.window.height = 200;
	config.renderer.enableValidation = false;
	config.prefer_baked_capacities = false;
	config.errors.observer.mode = ErrorReportingMode::SinkOnly;
	return config;
}

[[nodiscard]] detail::OwnedLaunch makeLaunch(AppConfig config, detail::WindowBuild build,
											 detail::AppSetup setup = {}) {
	return {.admission = require(detail::reserveManagedLaunch()),
			.config = std::move(config),
			.initialBuild = std::move(build),
			.setup = std::move(setup)};
}

[[nodiscard]] std::unique_ptr<AppRuntime> bind(detail::OwnedLaunch launch) {
	auto runtime = require(detail::prepare(std::move(launch)));
	FLOWUI_RUNTIME_CHECK(!RuntimeAccess::hasState(*runtime));
	FLOWUI_RUNTIME_CHECK(runtime->bindOwnerThread());
	return runtime;
}

[[nodiscard]] RuntimeWake live(RuntimeProgress progress) {
	FLOWUI_RUNTIME_CHECK(std::holds_alternative<RuntimeWake>(progress));
	return std::get<RuntimeWake>(progress);
}

void start(AppRuntime& runtime, unsigned& setupCalls) {
	for (unsigned turn = 0; turn < 32 && !setupCalls; ++turn)
		FLOWUI_RUNTIME_CHECK(
			std::holds_alternative<RuntimeWake>(runtime.advance(FrameOpportunity::None)));
	FLOWUI_RUNTIME_CHECK(setupCalls == 1);
}

[[nodiscard]] Status finish(AppRuntime& runtime) {
	for (unsigned turn = 0; turn < 64; ++turn) {
		auto progress = runtime.advance(FrameOpportunity::None);
		if (auto* status = std::get_if<Status>(&progress))
			return *status;
	}
	FLOWUI_RUNTIME_CHECK(false);
	std::abort();
}

[[nodiscard]] Status stopFromSetup(AppService& app) {
	return app.requestStop();
}
[[nodiscard]] Status draw(AppService& app, UiManager& ui) {
	buildFixture(app, ui);
	return {};
}

struct LifecycleTrace {
	std::array<recording::LifecycleEvent, 256> events{};
	std::size_t count = 0;

	LifecycleTrace() {
		FLOWUI_RUNTIME_CHECK(!recording::lifecycleEventSink.record);
		recording::lifecycleEventSink = {
			this, [](void* context, const recording::LifecycleEvent& event) noexcept {
				auto& trace = *static_cast<LifecycleTrace*>(context);
				FLOWUI_RUNTIME_CHECK(trace.count < trace.events.size());
				trace.events[trace.count++] = event;
			}};
	}
	~LifecycleTrace() { recording::lifecycleEventSink = {}; }

	[[nodiscard]] std::size_t index(recording::LifecycleEventKind kind,
									WindowId window = InvalidWindowId) const noexcept {
		const auto range = std::span(events).first(count);
		const auto found = std::ranges::find_if(range, [kind, window](const auto& event) {
			return event.kind == kind && (window == InvalidWindowId || window == event.window);
		});
		return static_cast<std::size_t>(found - range.begin());
	}
};

struct ThrowOnCopy {
	ThrowOnCopy() = default;
	ThrowOnCopy(const ThrowOnCopy&) { throw std::runtime_error("callback retention"); }
	void operator()(AppService&, UiManager&) const {}
};

struct CopyAdmissionProbe {
	const AppConfig& config;
	unsigned& attempts;

	CopyAdmissionProbe(const AppConfig& source, unsigned& count)
		: config(source), attempts(count) {}
	CopyAdmissionProbe(const CopyAdmissionProbe& source)
		: config(source.config), attempts(source.attempts) {
		++attempts;
		FLOWUI_RUNTIME_CHECK(rejected(run(config, buildFixture, stopFromSetup)).code ==
							 ErrorCode::ObjectAlreadyInitialized);
	}
	CopyAdmissionProbe(CopyAdmissionProbe&&) noexcept = default;
	void operator()(AppService& app, UiManager& ui) const { buildFixture(app, ui); }
};

struct AdmissionProbe {
	const AppConfig& config;
	bool& destroyedUnderAdmission;
	~AdmissionProbe() {
		const auto nested = run(config, buildFixture, stopFromSetup);
		destroyedUnderAdmission = rejected(nested).code == ErrorCode::ObjectAlreadyInitialized &&
								  Renderer::activeService() == nullptr;
	}
};

void verifyLaunch() {
	const auto config = configuration();
	{
		LifecycleTrace lifecycle;
		FLOWUI_RUNTIME_CHECK(rejected(detail::attach(nullptr)).code == ErrorCode::AppUnavailable);
		auto invalid = config;
		invalid.renderer.framesInFlight = 0;
		const auto invalidConfiguration = run(invalid, buildFixture, stopFromSetup);
		FLOWUI_RUNTIME_CHECK(rejected(invalidConfiguration).code ==
							 ErrorCode::RendererConfigurationInvalid);
		auto unsupported = config;
		unsupported.renderer.initializationModel = RendererInitializationModel::Deferred;
		const auto invalidModel = run(unsupported, buildFixture, stopFromSetup);
		FLOWUI_RUNTIME_CHECK(rejected(invalidModel).code ==
							 ErrorCode::RendererConfigurationInvalid);
		void (*nullBuilder)(AppService&, UiManager&) = nullptr;
		std::function<void(AppService&, UiManager&)> emptyBuilder;
		std::move_only_function<Status(AppService&)> emptySetup;
		FLOWUI_RUNTIME_CHECK(rejected(run(config, nullBuilder)));
		FLOWUI_RUNTIME_CHECK(rejected(run(config, emptyBuilder)));
		FLOWUI_RUNTIME_CHECK(rejected(run(config, buildFixture, std::move(emptySetup))));
		unsigned reports = 0;
		auto observed = config;
		observed.errors.observer.sink = {&reports,
										 [](void* context, const ErrorEventView&) noexcept {
											 ++*static_cast<unsigned*>(context);
										 }};
		ThrowOnCopy throws;
		const auto rejectedCapture = run(observed, throws, stopFromSetup);
		FLOWUI_RUNTIME_CHECK(rejected(rejectedCapture).code == ErrorCode::ForeignExceptionObserved);
		FLOWUI_RUNTIME_CHECK(reports == 1);

		// Copying a long title forces an allocation before ownership transfer.
		observed.window.title.assign(256, 'x');
		rejectAllocationCountdown = 1;
		const auto rejectedCopy = run(observed, buildFixture, stopFromSetup);
		FLOWUI_RUNTIME_CHECK(rejected(rejectedCopy).code == ErrorCode::AllocationFailed);
		FLOWUI_RUNTIME_CHECK(reports == 2);

		// Fail each allocation through the final cold-owner allocation, including both faces.
		const std::array<std::byte, 3> bytes{};
		observed.ui.defaultFontFamily.faces.resize(2);
		for (auto& face : observed.ui.defaultFontFamily.faces)
			face.baked_data = bytes;
		std::size_t failures = 0;
		for (std::size_t ordinal = 1; ordinal <= 128; ++ordinal) {
			auto launch = makeLaunch(observed, draw, stopFromSetup);
			rejectAllocationCountdown = ordinal;
			auto prepared = detail::prepare(std::move(launch));
			rejectAllocationCountdown = 0;
			if (prepared)
				break;
			++failures;
			FLOWUI_RUNTIME_CHECK(prepared.error().code == ErrorCode::AllocationFailed);
		}
		FLOWUI_RUNTIME_CHECK(failures >= 5 && failures < 128);
		FLOWUI_RUNTIME_CHECK(!Renderer::activeService() && lifecycle.count == 0);
	}

	unsigned copies = 0;
	CopyAdmissionProbe copying{config, copies};
	FLOWUI_RUNTIME_CHECK(completed(run(config, copying, stopFromSetup)) && copies == 1);

	const auto current = std::this_thread::get_id();
	unsigned setupCalls = 0;
	bool destroyedUnderAdmission = false;
	const auto duplicate = run(
		config,
		[ownership = std::make_unique<AdmissionProbe>(config, destroyedUnderAdmission)](
			AppService& app, UiManager& ui) { buildFixture(app, ui); },
		[&, owned = std::make_unique<int>(21)](AppService& app) -> Status {
			FLOWUI_RUNTIME_CHECK(*owned == 21 && std::this_thread::get_id() == current);
			const auto* rendererOwner = Renderer::activeService();
			FLOWUI_RUNTIME_CHECK(++setupCalls == 1 && app.fonts() && app.actions() &&
								 app.elements());
			FLOWUI_RUNTIME_CHECK(rendererOwner && rendererOwner->runtimeSnapshot().state ==
													  renderer::RendererDomainState::Ready);
			const auto nested = run(config, buildFixture, stopFromSetup);
			FLOWUI_RUNTIME_CHECK(rejected(nested).code == ErrorCode::ObjectAlreadyInitialized);
			FLOWUI_RUNTIME_CHECK(Renderer::activeService() == rendererOwner);
			std::thread conflicting([&] {
				const auto launchedElsewhere = run(config, buildFixture, stopFromSetup);
				FLOWUI_RUNTIME_CHECK(rejected(launchedElsewhere).code ==
									 ErrorCode::ObjectAlreadyInitialized);
			});
			conflicting.join();
			return app.requestStop();
		});
	FLOWUI_RUNTIME_CHECK(completed(duplicate) && setupCalls == 1 && destroyedUnderAdmission);
	FLOWUI_RUNTIME_CHECK(completed(run(config, buildFixture, stopFromSetup)));

	{
		auto fontsConfig = config;
		const auto fontPath = require(locate_resource("fonts/Inter.arfont", fontsConfig.resources));
		auto fontBytes = require(read_file_bytes(fontPath));
		fontsConfig.ui.defaultFontFamily.faces.front().baked_data =
			std::as_bytes(std::span(fontBytes));
		fontsConfig.errors.policy.defaultFont = DefaultFontFailurePolicy::FailAppImmediately;
		auto runtime = require(detail::prepare(makeLaunch(fontsConfig, draw, [](AppService& app) {
			auto fonts = app.fonts();
			FLOWUI_RUNTIME_CHECK(fonts && fonts->get().getFontById(0));
			return app.requestStop();
		})));
		const auto original = std::as_bytes(std::span(fontBytes));
		const auto owned =
			RuntimeAccess::launch(*runtime).config.ui.defaultFontFamily.faces.front().baked_data;
		FLOWUI_RUNTIME_CHECK(owned.data() != original.data() &&
							 std::ranges::equal(owned, original));
		std::ranges::fill(fontBytes, 0);
		FLOWUI_RUNTIME_CHECK(completed(detail::attach(std::move(runtime))));
	}

	for (const bool afterAcquisition : {false, true}) {
		LifecycleTrace lifecycle;
		setupCalls = 0;
		auto runtime = require(detail::prepare(makeLaunch(config, draw, [&](AppService& app) {
			++setupCalls;
			return app.requestStop();
		})));
		if (afterAcquisition) {
			RuntimeAccess::setStartupCheckpoint(*runtime,
												[](AppRuntime& owner, bool afterTarget) noexcept {
													if (afterTarget)
														FLOWUI_RUNTIME_CHECK(owner.requestStop());
												});
		} else {
			RuntimeAccess::setStartupCheckpoint(*runtime,
												[](AppRuntime& owner, bool afterTarget) noexcept {
													if (!afterTarget)
														FLOWUI_RUNTIME_CHECK(owner.requestStop());
												});
		}
		FLOWUI_RUNTIME_CHECK(completed(detail::attach(std::move(runtime))));
		FLOWUI_RUNTIME_CHECK(setupCalls == 0 && !Renderer::activeService());
		const auto released =
			lifecycle.index(recording::LifecycleEventKind::HostReleased, MainWindowId);
		FLOWUI_RUNTIME_CHECK(afterAcquisition == (released < lifecycle.count));
	}
}

void verifyWindows() {
	auto config = configuration();
	config.stopOnMainWindowClose = false;
	std::vector<std::pair<WindowId, unsigned>> dispatch;
	dispatch.reserve(24);
	unsigned setupCalls = 0;
	WindowId canceled = InvalidWindowId, secondary = InvalidWindowId, failed = InvalidWindowId;
	struct FailureEvidence {
		WindowId failedId = InvalidWindowId;
		FlowUiError error;
	} failure;
	config.errors.observer.sink = {
		&failure, [](void* context, const ErrorEventView& event) noexcept {
			auto& evidence = *static_cast<FailureEvidence*>(context);
			if (evidence.failedId != InvalidWindowId && event.error.subject == evidence.failedId)
				evidence.error = event.error;
		}};
	auto runtime = bind(makeLaunch(
		config,
		[&, mainState = 0u](AppService& app, UiManager& ui) mutable -> Status {
			dispatch.emplace_back(ui.windowId(), ++mainState);
			if (mainState == 1) {
				secondary = require(app.requestWindow(
					WindowConfigOverrides{.title = "Recording secondary"},
					[&, local = 0u](AppService& service, UiManager& secondaryUi) mutable {
						FLOWUI_RUNTIME_CHECK(secondaryUi.windowId() == secondary);
						dispatch.emplace_back(secondaryUi.windowId(), ++local);
						buildFixture(service, secondaryUi);
					}));
				FLOWUI_RUNTIME_CHECK(!app.hasWindow(secondary));
			}
			return draw(app, ui);
		},
		[&](AppService& app) {
			++setupCalls;
			canceled = require(app.requestWindow(
				WindowConfig{}, [](AppService&, UiManager&) { FLOWUI_RUNTIME_CHECK(false); }));
			FLOWUI_RUNTIME_CHECK(!app.hasWindow(canceled));
			return app.requestWindowClose(canceled);
		}));
	start(*runtime, setupCalls);
	auto& app = RuntimeAccess::service(*runtime);
	auto& provider = RuntimeAccess::renderer(*runtime);
	const auto main = app.mainWindowId();
	const auto pumpBefore = RuntimeAccess::eventPumpCount(*runtime);
	FLOWUI_RUNTIME_CHECK(live(runtime->advance(FrameOpportunity::None)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(RuntimeAccess::eventPumpCount(*runtime) == pumpBefore + 1);
	FLOWUI_RUNTIME_CHECK(dispatch.empty() && !app.hasWindow(canceled));
	FLOWUI_RUNTIME_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
	FLOWUI_RUNTIME_CHECK(dispatch.size() == 1 && dispatch[0].first == main &&
						 !app.hasWindow(secondary));
	provider.advanceCompletions();
	FLOWUI_RUNTIME_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
	FLOWUI_RUNTIME_CHECK(app.hasWindow(secondary) && secondary > canceled && dispatch.size() == 3);
	FLOWUI_RUNTIME_CHECK(
		(dispatch[1] == std::pair{main, 2u} && dispatch[2] == std::pair{secondary, 1u}));

	failed = require(app.requestWindow(
		WindowConfig{}, [](AppService&, UiManager&) { FLOWUI_RUNTIME_CHECK(false); }));
	failure.failedId = failed;
	provider.setTerminalFault(Boundary::WindowCreation, 1, failed);
	FLOWUI_RUNTIME_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::None)));
	FLOWUI_RUNTIME_CHECK(failed > secondary && !app.hasWindow(failed) && app.hasWindow(secondary));
	FLOWUI_RUNTIME_CHECK(failure.error && failure.error.subject == failed);

	auto* mainRecord = RuntimeAccess::record(*runtime, main);
	FLOWUI_RUNTIME_CHECK(mainRecord &&
						 mainRecord->platformState.resizeForTest({320.f, 200.f}, {0, 0}, {1, 1}));
	provider.advanceCompletions();
	FLOWUI_RUNTIME_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
	FLOWUI_RUNTIME_CHECK(dispatch.size() == 4 && (dispatch.back() == std::pair{secondary, 2u}));

	FLOWUI_RUNTIME_CHECK(app.requestWindowClose(main));
	provider.advanceCompletions();
	for (unsigned turn = 0; turn < 16 && RuntimeAccess::record(*runtime, main); ++turn)
		FLOWUI_RUNTIME_CHECK(
			std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::None)));
	FLOWUI_RUNTIME_CHECK(!app.hasWindow(main) && app.mainWindowId() == InvalidWindowId &&
						 app.hasWindow(secondary));
	FLOWUI_RUNTIME_CHECK(!app.requestWindowClose(canceled));
	FLOWUI_RUNTIME_CHECK(app.requestWindowClose(secondary));
	for (unsigned turn = 0; turn < 16 && RuntimeAccess::record(*runtime, secondary); ++turn)
		FLOWUI_RUNTIME_CHECK(
			std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::None)));
	FLOWUI_RUNTIME_CHECK(!app.hasWindow(secondary));
	FLOWUI_RUNTIME_CHECK(!live(runtime->advance(FrameOpportunity::None)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(app.requestStop() && finish(*runtime));
	runtime.reset();

	config.stopOnMainWindowClose = true;
	unsigned builders = 0;
	const auto result = run(config, [&](AppService& ready, UiManager& ui) -> Status {
		++builders;
		buildFixture(ready, ui);
		return ready.requestWindowClose(ready.mainWindowId());
	});
	FLOWUI_RUNTIME_CHECK(completed(result) && builders == 1);
}

void verifyFrames() {
	auto config = configuration();
	config.renderer.framesInFlight = 1;
	std::vector<char> order;
	order.reserve(24);
	unsigned setupCalls = 0;
	unsigned actions = 0;
	AppActionCall action;
	auto runtime = bind(makeLaunch(
		config,
		[&](AppService& app, UiManager& ui) {
			order.emplace_back('B');
			FLOWUI_RUNTIME_CHECK(require(app.actions()).get().appActions().invoke(action) ==
								 ActionInvocationStatus::Invoked);
			return draw(app, ui);
		},
		[&](AppService& app) {
			++setupCalls;
			action = require(require(app.actions())
								 .get()
								 .appActions()
								 .bind(
									 ResourceKey{"verification/runtime/action"},
									 [](unsigned& count) { ++count; }, std::ref(actions)));
			return RuntimeAccess::setFrameObservers(
				app,
				[&](AppService&, WindowId) -> Status {
					order.emplace_back('L');
					return {};
				},
				[&](AppService&, WindowId) -> Status {
					order.emplace_back('P');
					return {};
				});
		}));
	start(*runtime, setupCalls);
	auto& app = RuntimeAccess::service(*runtime);
	auto& provider = RuntimeAccess::renderer(*runtime);
	const auto main = app.mainWindowId();
	const auto initialCleanup = provider.acquisitionCleanupCount();
	provider.setNextAcquisitionState(renderer::FrameAcquisitionState::Pending);
	FLOWUI_RUNTIME_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
	FLOWUI_RUNTIME_CHECK(provider.traces().empty() &&
						 provider.acquisitionCleanupCount() == initialCleanup + 1);
	FLOWUI_RUNTIME_CHECK((order == std::vector<char>{'B', 'L'}));
	RuntimeAccess::expireFrameRetry(*runtime, main);
	const auto cleanupAfterPending = provider.acquisitionCleanupCount();
	provider.setNextAcquisitionState(renderer::FrameAcquisitionState::Skipped);
	FLOWUI_RUNTIME_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
	FLOWUI_RUNTIME_CHECK(provider.traces().empty() &&
						 provider.acquisitionCleanupCount() == cleanupAfterPending);

	RuntimeAccess::expireFrameRetry(*runtime, main);
	provider.setNextAcquisitionState(renderer::FrameAcquisitionState::Suboptimal);
	provider.deferNextPresentation();
	FLOWUI_RUNTIME_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
	FLOWUI_RUNTIME_CHECK(provider.pendingPresentationCount() == 1 && provider.traces().size() == 1);
	const auto& record = *RuntimeAccess::record(*runtime, main);
	FLOWUI_RUNTIME_CHECK(record.acceptedVisibleFrames == 1 && record.presentedVisibleFrames == 0);
	FLOWUI_RUNTIME_CHECK(provider.traces().back()->receipt && !provider.traces().back()->presented);
	FLOWUI_RUNTIME_CHECK(std::ranges::count(order, 'P') == 0);
	const auto builderCalls = std::ranges::count(order, 'B');
	FLOWUI_RUNTIME_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
	FLOWUI_RUNTIME_CHECK(std::ranges::count(order, 'B') == builderCalls &&
						 provider.traces().size() == 1);
	provider.advanceCompletions();
	FLOWUI_RUNTIME_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::None)));
	FLOWUI_RUNTIME_CHECK(provider.traces().back()->completed &&
						 !provider.traces().back()->presented);
	const auto generation = provider.traces().back()->targetGeneration;
	auto& platform = RuntimeAccess::record(*runtime, main)->platformState;
	for (const auto width : {360u, 400u}) {
		FLOWUI_RUNTIME_CHECK(platform.resizeForTest(
			{static_cast<float>(width), 250.f}, {width, 250}, {1, 1}));
		FLOWUI_RUNTIME_CHECK(
			std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
		FLOWUI_RUNTIME_CHECK(provider.traces().size() == 1 &&
							 std::ranges::count(order, 'B') == builderCalls);
	}
	provider.advancePresentations();
	FLOWUI_RUNTIME_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::None)));
	FLOWUI_RUNTIME_CHECK(provider.traces().back()->presented);
	FLOWUI_RUNTIME_CHECK(record.acceptedVisibleFrames == 1 && record.presentedVisibleFrames == 1);
	RuntimeAccess::expireFrameRetry(*runtime, main);
	FLOWUI_RUNTIME_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
	FLOWUI_RUNTIME_CHECK(provider.traces().size() == 2 &&
						 provider.traces().back()->targetGeneration == generation + 1);
	FLOWUI_RUNTIME_CHECK((provider.traces().back()->extent == PixelExtent{400, 250}));
	FLOWUI_RUNTIME_CHECK(record.acceptedVisibleFrames == 2 && record.presentedVisibleFrames == 2);
	FLOWUI_RUNTIME_CHECK(std::ranges::count(order, 'P') == 1 && order.back() == 'P' &&
						 actions == 4);
	FLOWUI_RUNTIME_CHECK(app.requestStop() && finish(*runtime));
	runtime.reset();

	setupCalls = 0;
	runtime = bind(makeLaunch(config, draw, [&](AppService& ready) {
		++setupCalls;
		return RuntimeAccess::setFrameObservers(ready, {}, [](AppService&, WindowId) -> Status {
			FLOWUI_RUNTIME_CHECK(false);
			return {};
		});
	}));
	start(*runtime, setupCalls);
	auto& failingProvider = RuntimeAccess::renderer(*runtime);
	auto* acceptedWindow = RuntimeAccess::record(*runtime, MainWindowId);
	const auto acceptedGeneration = acceptedWindow->graphics.generation;
	RuntimeAccess::setBeforePresent(*runtime, [](AppRuntime& owner, WindowId id) noexcept {
		auto* record = RuntimeAccess::record(owner, id);
		auto& selected = RuntimeAccess::renderer(owner);
		FLOWUI_RUNTIME_CHECK(record->lastSubmissionSerial != 0 && selected.traces().size() == 1);
		FLOWUI_RUNTIME_CHECK(selected.traces().front()->receipt.serial ==
							 record->lastSubmissionSerial);
		++record->graphics.generation;
	});
	FLOWUI_RUNTIME_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
	FLOWUI_RUNTIME_CHECK(failingProvider.traces().size() == 1 &&
						 !failingProvider.traces().front()->presented &&
						 !failingProvider.traces().front()->completed);
	acceptedWindow->graphics.generation = acceptedGeneration;
	failingProvider.setTerminalFault(Boundary::Graphics, 1);
	FLOWUI_RUNTIME_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::None)));
	FLOWUI_RUNTIME_CHECK(Renderer::activeService() == &failingProvider &&
						 failingProvider.traces().size() == 1);
	const auto presentationFailure = finish(*runtime);
	FLOWUI_RUNTIME_CHECK(!presentationFailure &&
						 presentationFailure.error().code == ErrorCode::RendererGenerationStale &&
						 presentationFailure.error().site == ErrorSite::AppPresent);
	runtime.reset();

	config.stopOnMainWindowClose = false;
	for (const bool throws : {false, true}) {
		unsigned calls = 0;
		FlowUiError reported{};
		config.errors.observer.sink = {
			&reported, [](void* context, const ErrorEventView& event) noexcept {
				if (event.error.code == ErrorCode::InvalidWindowConfiguration ||
					event.error.code == ErrorCode::ForeignExceptionObserved)
					*static_cast<FlowUiError*>(context) = event.error;
			}};
		const auto status = run(config, [&](AppService& service, UiManager&) -> Status {
			if (++calls > 1)
				return service.requestStop();
			if (throws)
				throw std::runtime_error("builder fault");
			return unexpectedError(
				makeError(ErrorCode::InvalidWindowConfiguration, ErrorSite::WindowCreate));
		});
		FLOWUI_RUNTIME_CHECK(completed(status) && calls == 2);
		FLOWUI_RUNTIME_CHECK(reported.code == (throws ? ErrorCode::ForeignExceptionObserved
													  : ErrorCode::InvalidWindowConfiguration));
	}
	config.errors.observer.sink = {};
	config.stopOnMainWindowClose = true;
	const auto rejectedMain = run(config, [](AppService&, UiManager&) -> Status {
		return unexpectedError(
			makeError(ErrorCode::InvalidWindowConfiguration, ErrorSite::WindowCreate));
	});
	FLOWUI_RUNTIME_CHECK(!completed(rejectedMain) && completed(rejectedMain).error().code ==
														 ErrorCode::InvalidWindowConfiguration);
	unsigned userAttempts = 0;
	const auto userFailure = run(config, [&](AppService& service, UiManager&) -> Status {
		if (++userAttempts > 1)
			return service.requestStop();
		return unexpectedError(makeError(ErrorCode::FrameNotReady, ErrorSite::AppAcquireFrame));
	});
	FLOWUI_RUNTIME_CHECK(userAttempts == 1 && !completed(userFailure) &&
						 completed(userFailure).error().code == ErrorCode::FrameNotReady &&
						 completed(userFailure).error().site == ErrorSite::AppAcquireFrame);
	unsigned layouts = 0, presentations = 0;
	const auto stopping = run(
		config, [](AppService& service, UiManager&) { return service.requestStop(); },
		[&](AppService& ready) {
			return RuntimeAccess::setFrameObservers(
				ready,
				[&](AppService&, WindowId) -> Status {
					++layouts;
					return {};
				},
				[&](AppService&, WindowId) -> Status {
					++presentations;
					return {};
				});
		});
	FLOWUI_RUNTIME_CHECK(completed(stopping) && layouts == 0 && presentations == 0);
}

void verifyWake() {
	auto config = configuration();
	config.renderer.framesInFlight = 1;
	config.stopOnMainWindowClose = false;
	unsigned setupCalls = 0, builds = 0;
	auto runtime = bind(makeLaunch(
		config,
		[&](AppService& app, UiManager& ui) {
			auto& owner = RuntimeAccess::runtime(app);
			auto* record = RuntimeAccess::record(owner, ui.windowId());
			FLOWUI_RUNTIME_CHECK(record);
			const auto pumps = RuntimeAccess::eventPumpCount(owner);
			FLOWUI_RUNTIME_CHECK(
				std::holds_alternative<RuntimeWake>(owner.advance(FrameOpportunity::Available)));
			FLOWUI_RUNTIME_CHECK(RuntimeAccess::eventPumpCount(owner) == pumps);
			++builds;
			if (builds == 1) {
				FLOWUI_RUNTIME_CHECK(
					(record->frameInput.text == std::vector<char32_t>{U'a', U'b'}));
				FLOWUI_RUNTIME_CHECK(record->platformState.queueInputForTest(
					TextInputEvent{.target = ui.windowId(), .codepoint = U'c'}));
			} else {
				FLOWUI_RUNTIME_CHECK((record->frameInput.text == std::vector<char32_t>{U'c'}));
			}
			return draw(app, ui);
		},
		[&](AppService& app) -> Status {
			++setupCalls;
			const auto main = app.mainWindowId();
			auto& host = RuntimeAccess::record(RuntimeAccess::runtime(app), main)->platformState;
			FLOWUI_RUNTIME_CHECK(
				host.queueInputForTest(TextInputEvent{.target = main, .codepoint = U'a'}));
			return host.queueInputForTest(TextInputEvent{.target = main, .codepoint = U'b'});
		}));
	start(*runtime, setupCalls);
	auto& app = RuntimeAccess::service(*runtime);
	auto& provider = RuntimeAccess::renderer(*runtime);
	const auto main = app.mainWindowId();
	const auto pumps = RuntimeAccess::eventPumpCount(*runtime);
	FLOWUI_RUNTIME_CHECK(live(runtime->advance(FrameOpportunity::Available)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(builds == 1 && RuntimeAccess::eventPumpCount(*runtime) == pumps + 1);
	const auto blocked = live(runtime->advance(FrameOpportunity::Available));
	FLOWUI_RUNTIME_CHECK(!blocked.wantsVisualTurn && blocked.maintenanceAt);
	provider.advanceCompletions();
	RuntimeAccess::expireFrameRetry(*runtime, main);
	FLOWUI_RUNTIME_CHECK(live(runtime->advance(FrameOpportunity::None)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
	FLOWUI_RUNTIME_CHECK(builds == 2 && RuntimeAccess::eventPumpCount(*runtime) == pumps + 4);
	auto* record = RuntimeAccess::record(*runtime, main);
	FLOWUI_RUNTIME_CHECK(record->platformState.resizeForTest({320.f, 200.f}, {0, 0}, {1, 1}));
	provider.advanceCompletions();
	FLOWUI_RUNTIME_CHECK(!live(runtime->advance(FrameOpportunity::None)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(builds == 2 && provider.traces().back()->completed);
	FLOWUI_RUNTIME_CHECK(app.requestWindowClose(main));
	for (unsigned turn = 0; turn < 16 && RuntimeAccess::record(*runtime, main); ++turn)
		FLOWUI_RUNTIME_CHECK(!live(runtime->advance(FrameOpportunity::None)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(app.mainWindowId() == InvalidWindowId &&
						 !RuntimeAccess::record(*runtime, main));

	namespace storage = FlowUi::detail::storage;
	auto& uploads = RuntimeAccess::storageSystem(*runtime);
	const auto buffer = uploads.createBuffer({
		.size = 16,
		.usage = storage::BufferUsage::Storage | storage::BufferUsage::TransferDestination,
		.memory = storage::MemoryPreference::HostVisible,
		.access = storage::AccessMode::CpuWrite,
	});
	const std::array bytes{std::byte{17}, std::byte{29}, std::byte{43}};
	const auto source = uploads.createBlob(bytes, 0);
	const auto transfer = uploads.enqueueUpload({
		.byteCount = bytes.size(),
		.source = source,
		.destinationBuffer = buffer,
		.destination = storage::UploadDestination::Buffer,
		.releaseSourceWhenComplete = true,
	});
	const auto submitted = live(runtime->advance(FrameOpportunity::None));
	FLOWUI_RUNTIME_CHECK(!submitted.wantsVisualTurn && submitted.maintenanceAt &&
						 uploads.uploadState(transfer) == storage::ResourceState::Uploading);
	FLOWUI_RUNTIME_CHECK(!live(runtime->advance(FrameOpportunity::None)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(uploads.uploadState(transfer) == storage::ResourceState::Ready);
	uploads.releaseBuffer(buffer);
	FLOWUI_RUNTIME_CHECK(app.requestStop() && finish(*runtime));
}

void verifyTeardown() {
	using Event = recording::LifecycleEventKind;
	const auto config = configuration();
	{
		LifecycleTrace startup;
		Renderer::failNextStorageAttachmentForTesting();
		const auto failed = run(config, buildFixture, stopFromSetup);
		FLOWUI_RUNTIME_CHECK(!completed(failed) && !Renderer::activeService());
		FLOWUI_RUNTIME_CHECK(startup.index(Event::HostReleased, MainWindowId) < startup.count);
	}
	for (const bool afterAcquisition : {false, true}) {
		unsigned setupCalls = 0;
		auto runtime = bind(makeLaunch(
			config,
			[afterAcquisition](AppService& app, UiManager& ui) {
				return afterAcquisition ? draw(app, ui) : app.requestStop();
			},
			[&](AppService&) -> Status {
				++setupCalls;
				return {};
			}));
		start(*runtime, setupCalls);
		auto& provider = RuntimeAccess::renderer(*runtime);
		const auto failedReturns = afterAcquisition ? 3u : 2u;
		provider.setTerminalFault(Boundary::Cancellation, failedReturns, MainWindowId);
		if (afterAcquisition)
			provider.setNextAcquisitionState(renderer::FrameAcquisitionState::Pending);
		FLOWUI_RUNTIME_CHECK(
			std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
		const auto* main = RuntimeAccess::record(*runtime, MainWindowId);
		FLOWUI_RUNTIME_CHECK(main && main->storageFrame && provider.traces().empty());
		FLOWUI_RUNTIME_CHECK(provider.terminalBoundaryCallCount(Boundary::Cancellation) == failedReturns);
		FLOWUI_RUNTIME_CHECK(Renderer::activeService() == &provider);
		const auto canceled = finish(*runtime);
		FLOWUI_RUNTIME_CHECK(!canceled && canceled.error().subject == MainWindowId);
		FLOWUI_RUNTIME_CHECK(provider.terminalBoundaryCallCount(Boundary::Cancellation) > failedReturns);
	}
	{
		LifecycleTrace lifecycle;
		unsigned setupCalls = 0;
		AppRuntime* setupAddress = nullptr;
		auto runtime = bind(makeLaunch(config, draw, [&](AppService& app) -> Status {
			++setupCalls;
			setupAddress = &RuntimeAccess::runtime(app);
			return {};
		}));
		const auto ownerAddress = runtime.get();
		auto transferred = std::move(runtime);
		start(*transferred, setupCalls);
		FLOWUI_RUNTIME_CHECK(ownerAddress == transferred.get() && ownerAddress == setupAddress);
		auto& app = RuntimeAccess::service(*transferred);
		std::thread wrongThread([&] {
			const auto invalid = app.requestStop();
			FLOWUI_RUNTIME_CHECK(!invalid && invalid.error().code == ErrorCode::WrongThread);
		});
		wrongThread.join();
		const auto main = app.mainWindowId();
		const auto secondary = require(app.requestWindow(WindowConfig{}, draw));
		FLOWUI_RUNTIME_CHECK(
			std::holds_alternative<RuntimeWake>(transferred->advance(FrameOpportunity::Available)));
		auto& provider = RuntimeAccess::renderer(*transferred);
		FLOWUI_RUNTIME_CHECK(provider.traces().size() == 2 &&
							 !provider.traces().front()->completed);
		FLOWUI_RUNTIME_CHECK(app.requestWindowClose(secondary));
		FLOWUI_RUNTIME_CHECK(
			std::holds_alternative<RuntimeWake>(transferred->advance(FrameOpportunity::None)));
		const auto attemptsBeforeFault = provider.terminalBoundaryCallCount(Boundary::Graphics);
		provider.setTerminalFault(Boundary::Graphics, 1);
		FLOWUI_RUNTIME_CHECK(app.requestStop());
		FLOWUI_RUNTIME_CHECK(
			std::holds_alternative<RuntimeWake>(transferred->advance(FrameOpportunity::None)));
		FLOWUI_RUNTIME_CHECK(Renderer::activeService() == &provider);
		FLOWUI_RUNTIME_CHECK(provider.terminalBoundaryCallCount(Boundary::Graphics) >
							 attemptsBeforeFault);
		FLOWUI_RUNTIME_CHECK(lifecycle.index(Event::RootsDestroyed) == lifecycle.count);
		const auto fault = provider.terminalReleaseSnapshot().error;
		FLOWUI_RUNTIME_CHECK(fault);
		const auto terminal = finish(*transferred);
		FLOWUI_RUNTIME_CHECK(!terminal && terminal.error().code == fault.code &&
							 terminal.error().site == fault.site);
		FLOWUI_RUNTIME_CHECK(lifecycle.index(Event::Fault) < lifecycle.index(Event::PermitIssued));
		FLOWUI_RUNTIME_CHECK(lifecycle.index(Event::PermitIssued) <
							 lifecycle.index(Event::PermitConsumed));
		FLOWUI_RUNTIME_CHECK(lifecycle.index(Event::ProviderChildrenReleased) <
							 lifecycle.index(Event::WindowReferencesReleased, main));
		FLOWUI_RUNTIME_CHECK(lifecycle.index(Event::WindowReferencesReleased, main) <
							 lifecycle.index(Event::AttachmentReleased, main));
		FLOWUI_RUNTIME_CHECK(lifecycle.index(Event::AttachmentReleased, main) <
							 lifecycle.index(Event::HostReleased, main));
		FLOWUI_RUNTIME_CHECK(lifecycle.index(Event::AttachmentReleased, secondary) <
							 lifecycle.index(Event::HostReleased, secondary));
		FLOWUI_RUNTIME_CHECK(lifecycle.index(Event::ProviderChildrenReleased) <
							 lifecycle.index(Event::StorageDetached));
		FLOWUI_RUNTIME_CHECK(lifecycle.index(Event::StorageDetached) <
							 lifecycle.index(Event::RootsDestroyed));
		transferred.reset();
		FLOWUI_RUNTIME_CHECK(!Renderer::activeService());
	}
	FLOWUI_RUNTIME_CHECK(completed(run(config, buildFixture, stopFromSetup)));

#if defined(__unix__) || defined(__APPLE__)
	const pid_t child = fork();
	FLOWUI_RUNTIME_CHECK(child >= 0);
	if (child == 0) {
		std::set_terminate([] { std::_Exit(86); });
		unsigned setupCalls = 0;
		auto runtime = bind(makeLaunch(config, draw, [&](AppService&) -> Status {
			++setupCalls;
			return {};
		}));
		start(*runtime, setupCalls);
		FLOWUI_RUNTIME_CHECK(
			std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
		runtime.reset();
		std::_Exit(87);
	}
	int status = 0;
	FLOWUI_RUNTIME_CHECK(waitpid(child, &status, 0) == child);
	FLOWUI_RUNTIME_CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 86);
#endif
}
} // namespace

int main(int argumentCount, char** arguments) {
	if (argumentCount != 2)
		return EXIT_FAILURE;
	const std::string_view scenario = arguments[1];
	if (scenario == "launch")
		verifyLaunch();
	else if (scenario == "windows")
		verifyWindows();
	else if (scenario == "frame")
		verifyFrames();
	else if (scenario == "wake")
		verifyWake();
	else if (scenario == "teardown")
		verifyTeardown();
	else
		return EXIT_FAILURE;
	std::printf("recording runtime verified %s\n", arguments[1]);
	return EXIT_SUCCESS;
}
