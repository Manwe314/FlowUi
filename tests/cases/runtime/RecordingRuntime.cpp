#include "../resources/DeferredService.hpp"
#include "LaunchFixture.hpp"

#if defined(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
#include "FlowUi/Private/Core/Service/managers/viewports/ViewportManagerAccess.hpp"
#endif
#include "recording/RecordingPlatformProvider.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#if defined(__unix__) || defined(__APPLE__)
#include <sys/wait.h>
#include <unistd.h>
#endif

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
	test::requireCheck(false, "shutdown exceeded 64 turns");
	std::abort();
}

struct ThrowOnCopy {
	ThrowOnCopy() = default;
	ThrowOnCopy(const ThrowOnCopy&) { throw std::runtime_error("callback retention"); }
	void operator()(AppService&, UiManager&) const {
		test::requireCheck(false, "rejected builder invoked");
	}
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
	AdmissionProbe(const AppConfig& source, bool& destroyed) noexcept
		: config(source), destroyedUnderAdmission(destroyed) {}
	const AppConfig& config;
	bool& destroyedUnderAdmission;
	~AdmissionProbe() {
		const auto nested = run(config, buildFixture, stopFromSetup);
		destroyedUnderAdmission = rejected(nested).code == ErrorCode::ObjectAlreadyInitialized &&
								  Renderer::activeService() == nullptr;
	}
};

void verifyRendererOptions() {
	for (const auto mode : {PresentMode::Fifo, PresentMode::Mailbox, PresentMode::Immediate,
							static_cast<PresentMode>(255)}) {
		for (const auto frames :
			 {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, std::numeric_limits<unsigned>::max()}) {
			auto config = configuration();
			config.renderer.presentMode = mode;
			config.renderer.framesInFlight = frames;
			LifecycleTrace lifecycle;
			const auto outcome = run(config, buildFixture, stopFromSetup);
			if (frames == 0 || frames > 8 || static_cast<unsigned>(mode) == 255) {
				const auto reason = rejected(outcome);
				FLOWUI_RUNTIME_CHECK(reason.code == ErrorCode::RendererConfigurationInvalid &&
									 reason.site == ErrorSite::AppInitialize);
				FLOWUI_RUNTIME_CHECK(lifecycle.count == 0);
			} else {
				FLOWUI_RUNTIME_CHECK(completed(outcome));
			}
		}
	}
	FLOWUI_RUNTIME_CHECK(completed(run(configuration(), buildFixture, stopFromSetup)));
}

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
		::FlowUi::detail::OwnedCallback<Status(AppService&)> emptySetup;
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
			canceled = require(app.requestWindow(WindowConfig{}, [](AppService&, UiManager&) {
				test::requireCheck(false, "canceled window received a build");
			}));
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

	failed = require(app.requestWindow(WindowConfig{}, [](AppService&, UiManager&) {
		test::requireCheck(false, "failed window received a build");
	}));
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

void verifyFrameMeasurements() {
	unsigned setups = 0;
	unsigned layouts = 0;
	auto runtime = bind(makeLaunch(configuration(), draw, [&](AppService& app) {
		++setups;
		return RuntimeAccess::setFrameObservers(
			app,
			[&](AppService& service, WindowId id) -> Status {
				auto& window = *RuntimeAccess::record(RuntimeAccess::runtime(service), id);
				// Neither change alters the requested pixel dimensions. Both invalidate this frame.
				if (++layouts == 1)
					return window.platformState.resizeForTest({160, 100}, {320, 200}, {2, 2});
				if (layouts == 2)
					++window.graphics.generation;
				return {};
			},
			{});
	}));
	start(*runtime, setups);
	auto& provider = RuntimeAccess::renderer(*runtime);
	auto& window = *RuntimeAccess::record(*runtime, MainWindowId);
	const auto generation = window.graphics.generation;
	window.platformState.targetAvailable = false;
	FLOWUI_RUNTIME_CHECK(!live(runtime->advance(FrameOpportunity::Available)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(!window.observedHost.available && layouts == 0);
	window.platformState.targetAvailable = true;
	FLOWUI_RUNTIME_CHECK(live(runtime->advance(FrameOpportunity::None)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(window.graphics.generation == generation + 1);
	for (unsigned attempt = 1; attempt <= 2; ++attempt) {
		FLOWUI_RUNTIME_CHECK(live(runtime->advance(FrameOpportunity::Available)).wantsVisualTurn);
		FLOWUI_RUNTIME_CHECK(layouts == attempt && provider.traces().empty());
		FLOWUI_RUNTIME_CHECK(!window.storageFrame && !window.graphics.preparedOwners &&
							 !window.graphics.acquisitionCapability);
	}
	// Model negotiated backing smaller than the drawable. Layout still uses logical units.
	window.graphics.extent = {240, 150};
	FLOWUI_RUNTIME_CHECK(live(runtime->advance(FrameOpportunity::Available)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(window.graphics.generation == generation + 2);
	FLOWUI_RUNTIME_CHECK(window.uiToFramebufferScaleX == 1.5f &&
						 window.uiToFramebufferScaleY == 1.5f);
	FLOWUI_RUNTIME_CHECK(provider.traces().size() == 1 &&
						 provider.traces().back()->extent == window.graphics.extent);
	provider.advanceCompletions();
	FLOWUI_RUNTIME_CHECK(RuntimeAccess::service(*runtime).requestStop() && finish(*runtime));
}

void verifyPresentationReceipts() {
	unsigned setups = 0;
	auto runtime = bind(makeLaunch(configuration(), draw, [&](AppService&) -> Status {
		++setups;
		return {};
	}));
	start(*runtime, setups);
	auto& provider = RuntimeAccess::renderer(*runtime);
	auto& window = *RuntimeAccess::record(*runtime, MainWindowId);
	const auto defer = [&] {
		provider.deferNextPresentation();
		FLOWUI_RUNTIME_CHECK(live(runtime->advance(FrameOpportunity::Available)).wantsVisualTurn);
		FLOWUI_RUNTIME_CHECK(window.pendingPresentationCount == 1);
		const auto& entry = window.presentations.front();
		return renderer::RuntimeEvent{.work = {.receipt = entry.receipt},
									  .graphicsDomainIdentity = entry.graphicsDomainIdentity,
									  .deviceEpoch = entry.deviceEpoch,
									  .targetGeneration = entry.targetGeneration,
									  .window = window.id,
									  .kind = renderer::RuntimeEventKind::Presented};
	};
	const auto first = defer();
	provider.advancePresentations();
	provider.advanceCompletions();
	FLOWUI_RUNTIME_CHECK(live(runtime->advance(FrameOpportunity::None)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(window.pendingPresentationCount == 0 &&
						 window.presentedVisibleFrames == 1);
	auto second = defer();
	// A repeated report for A has a new event sequence. It cannot consume B.
	FLOWUI_RUNTIME_CHECK(provider.publishForTesting(first));
	auto foreign = second;
	++foreign.work.receipt.completionLane;
	FLOWUI_RUNTIME_CHECK(provider.publishForTesting(foreign));
	foreign = second;
	++foreign.targetGeneration;
	FLOWUI_RUNTIME_CHECK(provider.publishForTesting(foreign));
	foreign = second;
	++foreign.deviceEpoch;
	foreign.domainState = renderer::RendererDomainState::Lost;
	FLOWUI_RUNTIME_CHECK(provider.publishForTesting(foreign));
	foreign = second;
	++foreign.graphicsDomainIdentity;
	FLOWUI_RUNTIME_CHECK(provider.publishForTesting(foreign));
	FLOWUI_RUNTIME_CHECK(live(runtime->advance(FrameOpportunity::None)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(window.pendingPresentationCount == 1 &&
						 window.presentedVisibleFrames == 1);
	++window.graphics.generation;
	provider.advancePresentations();
	FLOWUI_RUNTIME_CHECK(live(runtime->advance(FrameOpportunity::None)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(window.pendingPresentationCount == 0 &&
						 window.presentedVisibleFrames == 2);
	FLOWUI_RUNTIME_CHECK(!provider.traces().back()->completed);
	provider.advanceCompletions();

	// Fill the bounded list independently of frame slots. A withdrawal releases capacity
	// without incrementing presentation or completion counts.
	for (auto& pending : window.presentations) {
		++second.work.receipt.serial;
		pending = {second.work.receipt, second.graphicsDomainIdentity, second.deviceEpoch,
				   second.targetGeneration};
	}
	window.pendingPresentationCount = window.presentations.size();
	FLOWUI_RUNTIME_CHECK(!live(runtime->advance(FrameOpportunity::Available)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(provider.traces().size() == 2);
	second.kind = renderer::RuntimeEventKind::Work;
	second.work.stage = renderer::WorkReportStage::Presentation;
	second.work.outcome = renderer::WorkReportOutcome::Cancelled;
	FLOWUI_RUNTIME_CHECK(provider.publishForTesting(second));
	FLOWUI_RUNTIME_CHECK(live(runtime->advance(FrameOpportunity::None)).wantsVisualTurn);
	FLOWUI_RUNTIME_CHECK(window.pendingPresentationCount == window.presentations.size() - 1 &&
						 window.presentedVisibleFrames == 2);
	FLOWUI_RUNTIME_CHECK(RuntimeAccess::service(*runtime).requestStop() && finish(*runtime));
}

void verifyFrames() {
	verifyFrameMeasurements();
	verifyPresentationReceipts();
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
	for (const auto width : {360u, 320u, 400u}) {
		const auto height = width == 320u ? 200u : 250u;
		FLOWUI_RUNTIME_CHECK(platform.resizeForTest(
			{static_cast<float>(width), static_cast<float>(height)}, {width, height}, {1, 1}));
		FLOWUI_RUNTIME_CHECK(
			std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
		FLOWUI_RUNTIME_CHECK(record.targetPending &&
							 record.graphics.requestedExtent.width == width);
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
			test::requireCheck(false, "frame observer called after rejected submission");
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

#include "PointerRecording.hpp"
#if FLOWUI_CONFIG_FSELI
#include "../values/PointerPolicyRecording.hpp"
#endif

void verifyClipboard() {
	using Mode = recording::RecordingWindowState::ClipboardMode;
	struct ClipboardCase {
		std::optional<std::string_view> payload{};
		std::string_view clipboard = "clipboard";
		std::string_view expected = "original";
		Mode mode = Mode::Available;
		unsigned reads = 0;
		TextCommand command = TextCommand::Paste;
		bool readOnly = false;
	};
	constexpr ClipboardCase cases[]{
		{.expected = "clipboard", .reads = 1},
		{.clipboard = "", .reads = 1},
		{.payload = ""},
		{.mode = Mode::Unsupported},
		{.payload = "supplied", .expected = "supplied", .mode = Mode::Unsupported},
		{.readOnly = true},
		{.payload = "supplied", .readOnly = true},
		{.mode = Mode::Failing, .reads = 1},
		{.mode = Mode::Failing, .command = TextCommand::Cut},
	};
	for (const auto& test : cases) {
		unsigned builds = 0;
		const auto result = run(configuration(), [&](AppService& app, UiManager& ui) -> Status {
			auto& fields = ui.inputFields();
			const ResourceKey key{"verification/runtime/clipboard"};
			FieldRequest request{.initialText = "original"};
			if (++builds == 1) {
				const auto initial = fields.requestField(key, request);
				FLOWUI_RUNTIME_CHECK(require(initial.text.copy()) == "original");
				fields.requestCaret(key, CaretRequestKind::SetPrimary);
				FLOWUI_RUNTIME_CHECK(ui.setClipboardText(test.clipboard));
				return draw(app, ui);
			}
			auto& owner = RuntimeAccess::runtime(app);
			auto& host = RuntimeAccess::record(owner, ui.windowId())->platformState;
			host.clipboardMode = test.mode;
			request.config.readOnly = test.readOnly;
			FLOWUI_RUNTIME_CHECK(fields.enqueueCommand(TextCommand::SelectAll));
			if (test.payload) {
				std::string source(*test.payload);
				FLOWUI_RUNTIME_CHECK(fields.enqueueCommand(test.command, source));
				source.clear();
			} else {
				FLOWUI_RUNTIME_CHECK(fields.enqueueCommand(test.command));
			}
			try {
				const auto field = fields.requestField(key, request);
				FLOWUI_RUNTIME_CHECK(require(field.text.copy()) == test.expected);
				const bool changed = test.expected != "original";
				FLOWUI_RUNTIME_CHECK(field.hasSelection == !changed);
				FLOWUI_RUNTIME_CHECK(field.transactions.size() == (changed ? 1u : 0u));
				if (changed)
					FLOWUI_RUNTIME_CHECK(field.transactions.front().origin == EditOrigin::Paste);
			} catch (const FlowUiException&) {
				FLOWUI_RUNTIME_CHECK(host.clipboardReads == test.reads);
				FLOWUI_RUNTIME_CHECK(fields.getSelectedText() == "original");
				throw;
			}
			FLOWUI_RUNTIME_CHECK(host.clipboardReads == test.reads);
			return app.requestStop();
		});
		const auto status = completed(result);
		FLOWUI_RUNTIME_CHECK(builds == 2);
		if (test.mode == Mode::Failing) {
			const auto site = test.command == TextCommand::Cut ? ErrorSite::WindowWriteClipboard
															   : ErrorSite::WindowReadClipboard;
			FLOWUI_RUNTIME_CHECK(!status &&
								 status.error().code == ErrorCode::WindowOperationUnsupported &&
								 status.error().site == site);
		} else {
			FLOWUI_RUNTIME_CHECK(status);
		}
	}
}

void verifySuspension() {
	unsigned setups = 0, childBuilds = 0, presses = 0, clicks = 0, keyReleases = 0;
	WindowId childId = InvalidWindowId;
	std::u32string typed;
	typed.reserve(100);
	auto runtime = bind(makeLaunch(
		configuration(),
		[&](AppService& app, UiManager& ui) {
			const auto& text =
				RuntimeAccess::record(RuntimeAccess::runtime(app), ui.windowId())->frameInput.text;
			typed.append(text.begin(), text.end());
			return draw(app, ui);
		},
		[&](AppService& app) -> Status {
			++setups;
			childId =
				require(app.requestWindow(WindowConfig{}, [&](AppService& service, UiManager& ui) {
					if (++childBuilds == 1) {
						FLOWUI_RUNTIME_CHECK(ui.shortcuts().registerShortcut(
							{.key = keyCode(Key::F6), .trigger = ShortcutTrigger::Release},
							ShortcutScope::Global, 100, [&](const ShortcutContext&) {
								++keyReleases;
								return true;
							}));
					}
					const auto button = CLAY_ID("Runtime verification rectangle");
					const auto& previous = ui.getPreviousFramesInteraction();
					presses += previous.isPressed(button);
					clicks += previous.isReleased(button);
					ui.setPointerPolicy(button, {});
					buildFixture(service, ui);
				}));
			return {};
		}));
	start(*runtime, setups);
	auto& app = RuntimeAccess::service(*runtime);
	auto& provider = RuntimeAccess::renderer(*runtime);
	const auto advance = [&](FrameOpportunity opportunity = FrameOpportunity::Available) {
		provider.advanceCompletions();
		FLOWUI_RUNTIME_CHECK(std::holds_alternative<RuntimeWake>(runtime->advance(opportunity)));
	};
	advance();
	FLOWUI_RUNTIME_CHECK(childBuilds == 1);
	auto& child = *RuntimeAccess::record(*runtime, childId);
	auto& parent = *RuntimeAccess::record(*runtime, app.mainWindowId());
	const auto queue = [&](InputEvent event) {
		FLOWUI_RUNTIME_CHECK(child.platformState.queueInputForTest(std::move(event)));
	};
	const auto controls = [&](bool down) {
		queue(KeyEvent{.key = Key::F6, .pressed = down});
		queue(PointerButtonEvent{.pressed = down});
	};
	queue(PointerMoveEvent{.x = 15, .y = 15});
	controls(true);
	advance();
	FLOWUI_RUNTIME_CHECK(child.frameInput.mouseDown[0] && child.inputState.keyDown(Key::F6));
	FLOWUI_RUNTIME_CHECK(app.minimizeWindow(childId));
	for (unsigned turn = 0; turn < 100; ++turn) {
		for (unsigned sample = 0; sample < 200; ++sample)
			queue(PointerMoveEvent{.x = static_cast<float>(turn * 200 + sample), .y = 15});
		queue(TextInputEvent{.codepoint = U'x'});
		queue(ScrollInputEvent{.y = 1});
		FLOWUI_RUNTIME_CHECK(
			parent.platformState.queueInputForTest(TextInputEvent{.codepoint = U'a'}));
		advance(turn % 2 == 0 ? FrameOpportunity::None : FrameOpportunity::Available);
		FLOWUI_RUNTIME_CHECK(childBuilds == 2 && child.inputState.events().empty() &&
							 !child.inputState.keyDown(Key::F6) &&
							 !child.inputState.queue().pointerInside());
	}
	FLOWUI_RUNTIME_CHECK(typed == std::u32string(100, U'a'));

	// The OS pump that restores the window can still contain stale input.
	FLOWUI_RUNTIME_CHECK(child.platformState.restoreForTest());
	queue(TextInputEvent{.codepoint = U'z'});
	queue(PointerMoveEvent{.x = 15, .y = 15});
	advance(FrameOpportunity::None);
	advance();
	FLOWUI_RUNTIME_CHECK(childBuilds == 3 && child.frameInput.windowFocused &&
						 child.frameInput.text.empty() && child.frameInput.scrollY == 0 &&
						 !child.frameInput.pointerInside && !child.frameInput.mouseDown[0]);
	const auto canceled = child.inputState.pointerEvents();
	FLOWUI_RUNTIME_CHECK(canceled.size() == 1 && canceled.front().wholeSource &&
						 canceled.front().kind == detail::input::PointerObservationKind::Cancel);
	// Repeated samples of the old held controls and their eventual up must be inert.
	queue(PointerMoveEvent{.x = 15, .y = 15});
	controls(true);
	advance();
	FLOWUI_RUNTIME_CHECK(!child.frameInput.mouseDown[0] && !child.inputState.keyDown(Key::F6));
	controls(false);
	advance();
	FLOWUI_RUNTIME_CHECK(presses == 0 && clicks == 0 && keyReleases == 0 &&
						 child.inputState.pointerEvents().empty());
	controls(true);
	advance();
	controls(false);
	advance();
	advance();
	FLOWUI_RUNTIME_CHECK(presses == 1 && clicks == 1 && keyReleases == 1);

	// An explicitly hidden host can keep its drawable and return without focus.
	const auto visibleBuilds = childBuilds;
	FLOWUI_RUNTIME_CHECK(child.platformState.setVisibleForTest(false));
	advance();
	FLOWUI_RUNTIME_CHECK(childBuilds == visibleBuilds);
	FLOWUI_RUNTIME_CHECK(child.platformState.setVisibleForTest(true));
	advance();
	FLOWUI_RUNTIME_CHECK(childBuilds == visibleBuilds + 1 && !child.frameInput.windowFocused);
	queue(PointerMoveEvent{.x = 15, .y = 15});
	queue(PointerMoveEvent{.device = 2, .kind = PointerKind::Virtual, .x = 60, .inside = false});
	queue(DeviceResetEvent{.device = 2});
	advance();
	FLOWUI_RUNTIME_CHECK(child.frameInput.pointerInside && child.frameInput.mouseX == 15);
	queue(DeviceResetEvent{.device = NativeInputDevice});
	advance();
	FLOWUI_RUNTIME_CHECK(!child.frameInput.pointerInside);
	provider.advanceCompletions();
	FLOWUI_RUNTIME_CHECK(app.requestStop() && finish(*runtime));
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

void verifyAsynchronousLoss() {
	for (const bool duringShutdown : {false, true}) {
		for (const bool attributed : {false, true}) {
			unsigned setups = 0;
			auto runtime = bind(makeLaunch(configuration(), draw, [&](AppService&) -> Status {
				++setups;
				return {};
			}));
			start(*runtime, setups);
			auto& provider = RuntimeAccess::renderer(*runtime);
			if (duringShutdown)
				FLOWUI_RUNTIME_CHECK(RuntimeAccess::service(*runtime).requestStop());
			const auto cause =
				makeError(ErrorCode::VulkanDeviceLost, ErrorSite::RendererProgress, 0u, 0u, 123u);
			provider.observeNativeLossForTesting(attributed ? cause : FlowUiError{});
			const auto status = finish(*runtime);
			FLOWUI_RUNTIME_CHECK(!status);
			if (attributed) {
				FLOWUI_RUNTIME_CHECK(status.error().code == cause.code &&
									 status.error().site == cause.site &&
									 status.error().nativeCode == cause.nativeCode);
			} else {
				FLOWUI_RUNTIME_CHECK(status.error().code == ErrorCode::RendererDeviceLost);
			}
		}
	}
}

#if defined(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
#include "ViewportPixels.hpp"
#endif

void verifyStartupRecovery() {
	using Event = recording::LifecycleEventKind;
	const auto config = configuration();
	for (const bool upload : {false, true}) {
		LifecycleTrace trace;
		if (upload)
			Renderer::failNextInitialUploadAfterAcceptanceForTesting();
		else
			Renderer::failNextStorageAttachmentForTesting();
		const auto result = completed(run(config, buildFixture, stopFromSetup));
		FLOWUI_RUNTIME_CHECK(!result && result.error().code == ErrorCode::AllocationFailed);
		FLOWUI_RUNTIME_CHECK(result.error().site == (upload ? ErrorSite::RendererInitialize
															: ErrorSite::StorageInitialize));
		FLOWUI_RUNTIME_CHECK(!Renderer::activeService());
		const auto occurrences = [&](Event kind) {
			return std::ranges::count(std::span(trace.events).first(trace.count), kind,
									  &recording::LifecycleEvent::kind);
		};
		FLOWUI_RUNTIME_CHECK(occurrences(Event::NativePayloadCreated) ==
							 occurrences(Event::NativePayloadDestroyed));
		FLOWUI_RUNTIME_CHECK(occurrences(Event::HostReleased) == 1);
		FLOWUI_RUNTIME_CHECK(occurrences(Event::RootsDestroyed) == 1);
		FLOWUI_RUNTIME_CHECK(trace.index(Event::RootsDestroyed) < trace.index(Event::HostReleased));
		if (upload) {
			FLOWUI_RUNTIME_CHECK(occurrences(Event::TransferAccepted) == 1 &&
								 occurrences(Event::TransferCompleted) == 1);
			const auto accepted = trace.index(Event::TransferAccepted);
			const auto completion = trace.index(Event::TransferCompleted);
			FLOWUI_RUNTIME_CHECK(accepted < trace.index(Event::AdmissionStopped));
			FLOWUI_RUNTIME_CHECK(trace.index(Event::AdmissionStopped) < completion);
			FLOWUI_RUNTIME_CHECK(completion < trace.index(Event::PermitIssued));
			FLOWUI_RUNTIME_CHECK(
				trace.events[accepted].generation != 0 &&
				trace.events[accepted].generation == trace.events[completion].generation &&
				trace.events[accepted].domainIdentity == trace.events[completion].domainIdentity &&
				trace.events[accepted].deviceEpoch == trace.events[completion].deviceEpoch);
		}
		FLOWUI_RUNTIME_CHECK(completed(run(config, buildFixture, stopFromSetup)));
		FLOWUI_RUNTIME_CHECK(!Renderer::activeService());
		test::checkpoint(upload ? "upload.retry" : "attachment.retry");
	}
}

// Measure a real two-window shutdown first. For each boundary, block the selected
// invocation across owner turns and ensure a later retry can still finish.
void verifyRetirementFaults() {
	using Event = recording::LifecycleEventKind;
	struct Point {
		std::string_view name;
		Boundary boundary;
		Event completion;
	};
	constexpr std::array points{
		Point{"drain.graphics", Boundary::Graphics, Event::GraphicsRetired},
		Point{"drain.acquisition", Boundary::Acquisition, Event::AcquisitionRetired},
		Point{"drain.presentation", Boundary::Presentation, Event::PresentationRetired},
		Point{"drain.children", Boundary::ProviderChildren, Event::ProviderChildrenReleased},
		Point{"drain.references", Boundary::WindowReferences, Event::WindowReferencesReleased},
		Point{"drain.target", Boundary::TargetRelease, Event::AttachmentReleased},
		Point{"drain.roots", Boundary::RootRelease, Event::RootsDestroyed}};
	std::array<unsigned, points.size()> counts{};
	const auto attempt = [&](std::size_t selected, unsigned ordinal, bool persistent) {
		LifecycleTrace trace;
		const auto occurrences = [&](Event event) {
			return std::ranges::count(std::span(trace.events).first(trace.count), event,
									  &recording::LifecycleEvent::kind);
		};
		unsigned setups = 0;
		auto runtime = bind(makeLaunch(configuration(), draw, [&](AppService&) -> Status {
			++setups;
			return {};
		}));
		start(*runtime, setups);
		auto& app = RuntimeAccess::service(*runtime);
		const auto secondary = require(app.requestWindow(WindowConfig{}, draw));
		FLOWUI_RUNTIME_CHECK(
			std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
		auto& provider = RuntimeAccess::renderer(*runtime);
		FLOWUI_RUNTIME_CHECK(app.hasWindow(secondary) && provider.traces().size() == 2);
		const bool inject = selected < points.size();
		if (inject) {
			const auto& point = points[selected];
			std::printf("[event] %.*s ordinal=%u persistent=%d\n", int(point.name.size()),
						point.name.data(), ordinal + 1, persistent);
			std::fflush(stdout);
			provider.setTerminalFault(point.boundary, persistent ? UINT32_MAX : 1, InvalidWindowId,
									  ordinal);
		}
		FLOWUI_RUNTIME_CHECK(app.requestStop());
		if (persistent) {
			for (unsigned turn = 0; turn < 3; ++turn) {
				FLOWUI_RUNTIME_CHECK(
					std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::None)));
				FLOWUI_RUNTIME_CHECK(occurrences(Event::Fault) > turn);
				FLOWUI_RUNTIME_CHECK(!occurrences(Event::RootsDestroyed));
			}
			provider.clearTerminalFaults();
		}
		const auto terminal = finish(*runtime);
		runtime.reset();
		FLOWUI_RUNTIME_CHECK(!Renderer::activeService());
		if (inject) {
			FLOWUI_RUNTIME_CHECK(!terminal && terminal.error().code == ErrorCode::ResourceInUse &&
								 terminal.error().site == ErrorSite::AppDestroyWindow);
			FLOWUI_RUNTIME_CHECK(persistent ? occurrences(Event::Fault) >= 3
											: occurrences(Event::Fault) == 1);
		} else {
			FLOWUI_RUNTIME_CHECK(terminal && !occurrences(Event::Fault));
		}
		FLOWUI_RUNTIME_CHECK(occurrences(Event::HostReleased) == 2);
		for (std::size_t index = 0; index < points.size(); ++index) {
			const auto completed = occurrences(points[index].completion);
			if (!inject) {
				FLOWUI_RUNTIME_CHECK(completed > 0 && completed <= 2);
				counts[index] = static_cast<unsigned>(completed);
			}
			FLOWUI_RUNTIME_CHECK(completed == counts[index]);
		}
	};
	attempt(points.size(), 0, false);
	for (std::size_t index = 0; index < points.size(); ++index) {
		for (unsigned ordinal = 0; ordinal < counts[index]; ++ordinal)
			for (bool persistent : {false, true})
				attempt(index, ordinal, persistent);
		test::checkpoint(points[index].name);
	}
	FLOWUI_RUNTIME_CHECK(completed(run(configuration(), buildFixture, stopFromSetup)));
}

void verifyTeardown() {
	verifyRetirementFaults();
	verifyAsynchronousLoss();
	using Event = recording::LifecycleEventKind;
	const auto config = configuration();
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
		FLOWUI_RUNTIME_CHECK(provider.terminalBoundaryCallCount(Boundary::Cancellation) ==
							 failedReturns);
		FLOWUI_RUNTIME_CHECK(Renderer::activeService() == &provider);
		const auto canceled = finish(*runtime);
		FLOWUI_RUNTIME_CHECK(!canceled && canceled.error().subject == MainWindowId);
		FLOWUI_RUNTIME_CHECK(provider.terminalBoundaryCallCount(Boundary::Cancellation) >
							 failedReturns);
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

namespace {
using namespace FlowUi;

struct WrongRevision : test::DeferredService {
	static constexpr std::uint32_t contractRevision = 0;
};
struct RuntimeFlag : test::DeferredService {
	static inline bool mayDeferPreparation = false;
};
struct ThrowingPreparation : test::DeferredService {
	detail::StepResult<true> prepare(const ResourceConfig&, detail::ResourceLayout&);
};
struct WrongPreparationResult : test::DeferredService {
	Status prepare(const ResourceConfig&, detail::ResourceLayout&) noexcept;
};

static_assert(detail::ResourceServiceConcept<detail::NativeResourceService>);
static_assert(detail::ResourceServiceConcept<test::DeferredService>);
static_assert(!detail::ResourceServiceConcept<WrongRevision>);
static_assert(!detail::ResourceServiceConcept<RuntimeFlag>);
static_assert(!detail::ResourceServiceConcept<ThrowingPreparation>);
static_assert(!detail::ResourceServiceConcept<WrongPreparationResult>);

void expectUnavailable(AppService& app) {
	const auto result = app.resources();
	FLOWUI_RUNTIME_CHECK(!result && result.error().code == ErrorCode::AppUnavailable);
}

void verifyResourceLifetime(std::string_view scenario) {
	namespace fs = std::filesystem;
	auto config = configuration();
	const auto directory = fs::current_path();
	if (scenario == "R11" || scenario == "R10") {
		config.resources.applicationRoot = directory.parent_path();
		unsigned attempts = 0;
		const auto failed = completed(run(config, draw, [&](AppService& app) -> Status {
			++attempts;
			FLOWUI_RUNTIME_CHECK(require(require(app.resources()).get().resolve(".")) ==
								 directory.parent_path());
			throw std::runtime_error("setup after resource publication");
		}));
		FLOWUI_RUNTIME_CHECK(
			!failed && failed.error().code == ErrorCode::ForeignExceptionObserved && attempts == 1);
	}
	if (scenario == "R03" || scenario == "R04" || scenario == "R11") {
		const auto status = completed(run(configuration(), draw, [](AppService& app) {
			const auto missing = app.resources();
			FLOWUI_RUNTIME_CHECK(!missing && missing.error().code == ErrorCode::ResourceNotFound &&
								 missing.error().site == ErrorSite::AppAccessResources);
			std::thread foreign([&] {
				const auto result = app.resources();
				FLOWUI_RUNTIME_CHECK(!result && result.error().code == ErrorCode::WrongThread);
			});
			foreign.join();
			return app.requestStop();
		}));
		FLOWUI_RUNTIME_CHECK(status);
	}
	unsigned setupCalls = 0;
	unsigned built = 0;
	const ResourceRoot* borrowed = nullptr;
	fs::path retained;
	config.resources.applicationRoot = directory;
	const auto builder = [&](AppService& app, UiManager& ui) {
		FLOWUI_RUNTIME_CHECK(&require(app.resources()).get() == borrowed);
		++built;
		return draw(app, ui);
	};
	auto runtime = bind(makeLaunch(config, builder, [&](AppService& app) -> Status {
		++setupCalls;
		borrowed = &require(app.resources()).get();
		retained = require(borrowed->resolve("retained.txt"));
		FLOWUI_RUNTIME_CHECK(rejected(run(config, draw)).code ==
							 ErrorCode::ObjectAlreadyInitialized);
		return {};
	}));
	config.resources = {};
	auto& app = RuntimeAccess::service(*runtime);
	expectUnavailable(app);
	FLOWUI_RUNTIME_CHECK(!RuntimeAccess::hasState(*runtime));
	start(*runtime, setupCalls);
	const auto& frozen = RuntimeAccess::launch(*runtime).config.resources;
	FLOWUI_RUNTIME_CHECK(!frozen.use_build_directory && !frozen.use_platform_defaults);
	FLOWUI_RUNTIME_CHECK(std::ranges::all_of(frozen.roots, &fs::path::is_absolute));
	FLOWUI_RUNTIME_CHECK(locate_resource("fonts/Inter.arfont", frozen));
	const auto secondary = require(app.requestWindow(WindowConfig{}, builder));
	FLOWUI_RUNTIME_CHECK(live(runtime->advance(FrameOpportunity::Available)).maintenanceAt);
	FLOWUI_RUNTIME_CHECK(built == 2 && app.hasWindow(secondary));
	FLOWUI_RUNTIME_CHECK(app.requestStop() && finish(*runtime));
	expectUnavailable(app);
	runtime.reset();
	FLOWUI_RUNTIME_CHECK(retained == directory / "retained.txt");
}

#if FLOWUI_CONFIG_RESOURCE_SERVICE_CUSTOM
thread_local std::uint64_t currentGeneration = 0;
thread_local bool wakePending = false;

void verifyDeferredLayout(std::string_view scenario) {
	using test::preparation;
	using Kind = recording::LifecycleEventKind;
	unsigned setupCalls = 0;
	const auto launch = [&] {
		preparation = {.pendingTurns = 2};
		wakePending = false;
		auto config = configuration();
		config.resources.applicationRoot = std::filesystem::current_path();
		auto owner = bind(makeLaunch(config, draw, [&](AppService& app) -> Status {
			FLOWUI_RUNTIME_CHECK(app.resources());
			++setupCalls;
			return {};
		}));
		FLOWUI_RUNTIME_CHECK(
			owner->installNotifier({++currentGeneration, [](std::uint64_t generation) noexcept {
										if (generation == currentGeneration)
											wakePending = true;
									}}));
		FLOWUI_RUNTIME_CHECK(!preparation.starts);
		return owner;
	};
	const auto poll = [&](AppRuntime& runtime) {
		const auto wake = live(runtime.advance(FrameOpportunity::None));
		FLOWUI_RUNTIME_CHECK(wake.maintenanceAt && !wake.wantsVisualTurn);
		FLOWUI_RUNTIME_CHECK(preparation.starts == 1 && !preparation.disconnects && !setupCalls);
		FLOWUI_RUNTIME_CHECK(RuntimeAccess::record(runtime, MainWindowId) &&
							 RuntimeAccess::renderer(runtime).runtimeSnapshot().state ==
								 renderer::RendererDomainState::Uninitialized);
		expectUnavailable(RuntimeAccess::service(runtime));
	};
	if (scenario == "R06") {
		for (unsigned turns : {0u, 2u}) {
			LifecycleTrace trace;
			auto runtime = launch();
			preparation.pendingTurns = turns;
			preparation.fail = true;
			for (unsigned turn = 0; turn < turns; ++turn)
				poll(*runtime);
			const auto failure = finish(*runtime);
			FLOWUI_RUNTIME_CHECK(!failure && failure.error().code == ErrorCode::AssetOpenFailed &&
								 failure.error().site == ErrorSite::ResourceLocate &&
								 failure.error().subject == 42);
			FLOWUI_RUNTIME_CHECK(!setupCalls && preparation.polls == turns + 1 &&
								 preparation.starts == 1 && preparation.disconnects == 1);
			runtime.reset();
			FLOWUI_RUNTIME_CHECK(trace.index(Kind::HostReleased) < trace.count &&
								 !Renderer::activeService());
		}
		return;
	}
	auto runtime = launch();
	poll(*runtime);
	const auto stale = preparation.publisher;
	stale.requestMaintenance();
	stale.requestMaintenance();
	FLOWUI_RUNTIME_CHECK(wakePending && preparation.polls == 1);
	wakePending = false;
	poll(*runtime);
	if (scenario == "R09") {
		RuntimeAccess::record(*runtime, MainWindowId)->observedTarget = {};
		const auto failure = finish(*runtime);
		FLOWUI_RUNTIME_CHECK(!failure &&
							 failure.error().code == ErrorCode::RendererGenerationStale &&
							 !setupCalls && preparation.disconnects == 1);
		return;
	}
	if (scenario == "R07" || scenario == "R08") {
		FLOWUI_RUNTIME_CHECK(runtime->requestStop() && runtime->requestStop() && finish(*runtime));
		FLOWUI_RUNTIME_CHECK(!setupCalls && preparation.disconnects == 1 &&
							 !preparation.publisher.dispatch);
		runtime.reset();
		runtime = launch();
		stale.requestMaintenance();
		FLOWUI_RUNTIME_CHECK(!wakePending);
		poll(*runtime);
		poll(*runtime);
	}
	start(*runtime, setupCalls);
	FLOWUI_RUNTIME_CHECK(preparation.starts == 1 && preparation.polls == 3 &&
						 !preparation.disconnects);
	FLOWUI_RUNTIME_CHECK(runtime->requestStop() && finish(*runtime));
	FLOWUI_RUNTIME_CHECK(preparation.disconnects == 1 && !preparation.publisher.dispatch);
}
#endif
} // namespace

int main(int argumentCount, char** arguments) {
	if (argumentCount != 2)
		return EXIT_FAILURE;
	const std::string_view scenario = arguments[1];
	if (scenario == "launch")
		verifyLaunch();
	else if (scenario == "renderer_options")
		verifyRendererOptions();
	else if (scenario == "windows")
		verifyWindows();
	else if (scenario == "frame")
		verifyFrames();
	else if (scenario == "clipboard")
		verifyClipboard();
	else if (scenario == "wake")
		verifyWake();
	else if (scenario == "suspension")
		verifySuspension();
	else if (scenario == "pointer")
		verifyPointers();
#if FLOWUI_CONFIG_FSELI
	else if (scenario == "fsel_pointer")
		verifyFselPointers();
#endif
	else if (scenario == "R01" || scenario == "R02" || scenario == "R03" || scenario == "R04" ||
			 scenario == "R10" || scenario == "R11")
		verifyResourceLifetime(scenario);
#if FLOWUI_CONFIG_RESOURCE_SERVICE_CUSTOM
	else if (scenario == "R05" || scenario == "R06" || scenario == "R07" || scenario == "R08" ||
			 scenario == "R09")
		verifyDeferredLayout(scenario);
#endif
#if defined(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
	else if (scenario == "viewport_pixels")
		verifyCpuViewport();
#endif
	else if (scenario == "recovery")
		verifyStartupRecovery();
	else if (scenario == "teardown")
		verifyTeardown();
	else
		return EXIT_FAILURE;
	FlowUi::test::checkpoint(scenario);
	return FlowUi::test::finish();
}
