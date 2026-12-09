#include "FlowUi.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererDiagnosticConcept.hpp"
#include "FlowUi/Private/Core/managers/viewports/ViewportManagerAccess.hpp"
#include "FlowUi/Private/Core/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Public/Core/application/RendererBuildInfo.hpp"
#include "FlowUi/Public/Core/managers/UiManager.hpp"
#include "RecordingRendererService.hpp"
#include "checks/NamedInputFieldTests.hpp"
#include "checks/NamedShortcutTests.hpp"
#include "checks/SameNameResourceTests.hpp"
#include "TestHarness.hpp"
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <vector>
#if FLOW_UI_DEV_MODE
#include "FlowUi/Private/Contracts/renderer/RetainedRenderPacket.hpp"
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#include "devSystems/devMonitoringAndReporting/errors/DevError.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevMemoryReporting.hpp"
#include "devSystems/devTooling/DevTooling.hpp"
#endif
#ifdef VK_VERSION_1_0
#error "The actual recording application must compile without Vulkan SDK declarations."
#endif
#ifdef GLFW_VERSION_MAJOR
#error "The actual recording application must compile without GLFW declarations."
#endif

#if FLOW_UI_DEV_MODE
namespace snapshotAllocationProbe {
thread_local bool failNext = false;
thread_local bool triggered = false;
thread_local std::size_t failedBytes = 0;
} // namespace snapshotAllocationProbe
void* operator new(std::size_t bytes) {
	if (std::exchange(snapshotAllocationProbe::failNext, false)) {
		snapshotAllocationProbe::triggered = true;
		snapshotAllocationProbe::failedBytes = bytes;
		throw std::bad_alloc{};
	}
	if (auto* allocation = std::malloc(bytes == 0 ? 1 : bytes))
		return allocation;
	throw std::bad_alloc{};
}
void* operator new[](std::size_t bytes) {
	return ::operator new(bytes);
}
void* operator new(std::size_t bytes, const std::nothrow_t&) noexcept {
	try {
		return ::operator new(bytes);
	} catch (const std::bad_alloc&) {
		return nullptr;
	}
}
void* operator new[](std::size_t bytes, const std::nothrow_t&) noexcept {
	try {
		return ::operator new[](bytes);
	} catch (const std::bad_alloc&) {
		return nullptr;
	}
}
void operator delete(void* allocation, const std::nothrow_t&) noexcept {
	::operator delete(allocation);
}
void operator delete[](void* allocation, const std::nothrow_t&) noexcept {
	::operator delete[](allocation);
}
void operator delete(void* allocation) noexcept {
	std::free(allocation);
}
void operator delete[](void* allocation) noexcept {
	std::free(allocation);
}
void operator delete(void* allocation, std::size_t) noexcept {
	std::free(allocation);
}
void operator delete[](void* allocation, std::size_t) noexcept {
	std::free(allocation);
}
#endif

namespace FlowUi::test::recording_resources {
void rejectNextRecordingForTest() noexcept;
}

namespace {
using namespace FlowUi;
namespace recording = FlowUi::test::recording_resources;
namespace renderer = FlowUi::detail::renderer;

void requireOperation(Status status) {
	if (!status)
		throw FlowUiException(status.error());
}

struct MissingDiagnosticConfiguration : recording::RendererService {
	void configureDiagnostics(bool, bool) = delete;
};
struct WrongHardwareSnapshot : recording::RendererService {
	[[nodiscard]] int hardwareSnapshot() const noexcept;
};
static_assert(renderer::RendererDiagnosticConcept<recording::RendererService>);
static_assert(!renderer::RendererDiagnosticConcept<MissingDiagnosticConfiguration>);
static_assert(!renderer::RendererDiagnosticConcept<WrongHardwareSnapshot>);
#if FLOW_UI_DEV_MODE
struct ThrowingDiagnosticInitialization : recording::RendererService {
	[[nodiscard]] Status initializeDiagnostics(devSystems::DevMonitoringAndReporting&,
											   devSystems::DevTimingRecorder&);
};
static_assert(!renderer::RendererDiagnosticConcept<ThrowingDiagnosticInitialization>);
#if FLOWUI_DEV_MEMORY_LEVEL >= 2
struct MissingWindowMemoryObservation : recording::RendererService {
	void appendWindowMemorySamples(const WindowState&, devSystems::MemorySampleSink&,
								   const PreparedFrame*) const = delete;
};
static_assert(!renderer::RendererDiagnosticConcept<MissingWindowMemoryObservation>);
#endif
#endif
#if FLOW_UI_AGENTIC_WORKFLOW
struct MissingReadbackObservation : recording::RendererService {
	void readbackSnapshot() const = delete;
};
static_assert(!renderer::RendererDiagnosticConcept<MissingReadbackObservation>);
#endif

void drawWindow(App& app, WindowId id, const ViewPort* viewport = nullptr) {
	FLOWUI_CHECK(app.beginFrame(id));
	auto& ui = test::requireValue(app.ui(id)).get();
	Clay_ElementDeclaration panel{};
	panel.layout.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0)};
	panel.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
	panel.backgroundColor = {12, 24, 40, 255};
	CLAY(ui.toClaySID("recording/panel"), panel) {
		Clay_TextElementConfig style{};
		style.fontSize = 18;
		style.textColor = {240, 245, 250, 255};
		CLAY_TEXT(ui.toClayString("Actual SDK-free FlowUi application"), CLAY_TEXT_CONFIG(style));
		if (viewport) {
			Clay_ElementDeclaration image{};
			image.layout.sizing = {CLAY_SIZING_FIXED(160), CLAY_SIZING_FIXED(96)};
			image.image.imageData = ui.imageData(viewport->textureRef());
			CLAY(ui.toClaySID("recording/common-output"), image) {}
		}
	}
	requireOperation(app.endFrame(id));
	requireOperation(app.drawFrame(id));
}
void verifyActualApplication() {
	for (const auto frames : {0u, maximumRendererFramesInFlight + 1}) {
		AppConfig invalid;
		invalid.renderer.framesInFlight = frames;
		const auto rejected = makeApplication(invalid);
		FLOWUI_CHECK(!rejected && rejected.error().code == ErrorCode::RendererConfigurationInvalid);
		FLOWUI_CHECK(recording::RendererService::activeService() == nullptr);
	}
	AppConfig config;
	config.window.width = 320;
	config.window.height = 200;
	config.resources.roots.emplace_back(std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) /
										"assets");
	config.ui.defaultFontFamily.faces.front().path =
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets/fonts/Inter.arfont";
	config.renderer.enableValidation = false;
	uint32_t callbacks = 0;
	{
		auto app = test::requireValue(makeApplication(config));
		auto& fonts = test::requireValue(app.fonts()).get();
		FLOWUI_CHECK(fonts.getFontById(0));
		const auto* mainHost = static_cast<recording::RecordingWindowState*>(
			test::requireValue(app.nativeWindowHandle()));
		const auto initialHosts = mainHost->liveHostWindowCount();
		const auto invalidSecondary = app.createWindow(WindowConfigOverrides{.width = 0});
		FLOWUI_CHECK(!invalidSecondary && mainHost->liveHostWindowCount() == initialHosts);
		const auto build = rendererBuildInformation();
		FLOWUI_CHECK(build.providerIdentity == recording::RendererService::Manifest::providerIdentity &&
			build.nativeViewportAvailable ==
				renderer::nativeViewportExtensionEnabled<recording::RendererService::Manifest> &&
			!build.visualRenderingAvailable);
		auto* service = recording::RendererService::activeService();
		FLOWUI_CHECK(service &&
					 service->runtimeSnapshot().state == renderer::RendererDomainState::Ready);
		const auto unavailablePixels = service->requestReadback(renderer::ReadbackRequest{});
		FLOWUI_CHECK(!unavailablePixels &&
					 unavailablePixels.error().code == ErrorCode::UnsupportedBuildFeature);
#if FLOW_UI_AGENTIC_WORKFLOW
		const auto unavailableCapture = service->configureReadback(true);
		FLOWUI_CHECK(!unavailableCapture &&
					 unavailableCapture.error().code == ErrorCode::UnsupportedBuildFeature);
		FLOWUI_CHECK(service->readbackSnapshot().failureCount == 1);
		FLOWUI_CHECK(service->configureReadback(false));
#endif
		auto& viewports = test::requireValue(app.viewPorts()).get();
		FLOWUI_CHECK(viewports.capabilities().nativeViewports == build.nativeViewportAvailable);
		FLOWUI_CHECK(test::requireValue(viewports.create("common.canvas")));
		auto* canvas = test::requireValue(viewports.getViewPort("common.canvas"));
		FLOWUI_CHECK(canvas);
		const auto catalogue =
			test::requireValue(test::requireValue(app.fonts()).get().glyphCatalogue(0));
		FLOWUI_CHECK(!catalogue.empty());
		const auto glyph = catalogue.front().reference;
		FLOWUI_CHECK(canvas->setPrepareCallback(
			[owned = std::make_unique<uint32_t>(0), &callbacks,
			 glyph](CommonViewportContext& context) mutable noexcept -> Status {
				++*owned;
				++callbacks;
				const std::array glyphs{PositionedGlyph{glyph, {80, 12, 20, 28}}};
				auto managedGlyphs = context.resources().useGlyphRun({glyphs, 0xffffffffu});
				if (!managedGlyphs)
					return unexpectedError(managedGlyphs.error());
				const std::array<ViewportCommand, 3> commands{
					ViewportRectangle{.bounds = {0, 0, 160, 96}, .colorRgba8 = 0xff302010u},
					ViewportRectangle{.bounds = {8, 8, 62, 62}, .colorRgba8 = 0xff80ffffu},
					*managedGlyphs};
				return context.draw(commands);
			}));
		const auto texture = test::requireValue(viewports.getTexture("common.canvas"));
		const auto unavailableReadback = service->requestReadback({.source = texture});
		FLOWUI_CHECK(!unavailableReadback &&
					 unavailableReadback.error().code == ErrorCode::UnsupportedBuildFeature);
		const renderer::ReadbackTicket staleReadback{17, service->resourceOps().domainIdentity(),
													 service->resourceOps().deviceEpoch()};
		FLOWUI_CHECK(!service->pollReadback(staleReadback));
		FLOWUI_CHECK(!service->cancelReadback(staleReadback));
		FLOWUI_CHECK(!service->releaseReadback(staleReadback));
		const auto second = test::requireValue(
			app.createWindow(WindowConfigOverrides{.width = 240, .height = 160}));
		requireOperation(app.pollEvents());
		drawWindow(app, app.mainWindowId(), canvas);
		requireOperation(app.pollEvents());
		const auto acceptedDiagnostics = test::requireValue(app.rendererDiagnostics());
		FLOWUI_CHECK(acceptedDiagnostics.acceptedSubmissionCount >
					 acceptedDiagnostics.completedSubmissionCount);
		FLOWUI_CHECK(acceptedDiagnostics.highestAcceptedSerial >
					 acceptedDiagnostics.highestCompletedSerial);
		FLOWUI_CHECK(callbacks == 1);
		FLOWUI_CHECK(!service->traces().empty());
		FLOWUI_CHECK(
			std::any_of(service->traces().begin(), service->traces().end(), [](const auto& trace) {
				return trace->offscreen && trace->receipt && trace->primitives.size() == 3 &&
					   trace->primitives.back().kind == detail::render::PrimitiveKind::Glyph &&
					   !trace->completed;
			}));
		drawWindow(app, second);
		service->advanceCompletions();
#if FLOW_UI_DEV_MODE && FLOW_UI_DEV_CAPTURE_CLAY
		size_t mainPrimitivesBeforeOverlay = 0;
		for (const auto& trace : service->traces())
			if (trace->window == app.mainWindowId() && !trace->offscreen)
				mainPrimitivesBeforeOverlay = trace->primitives.size();
		devSystems::tooling::DevOverlaySelectionSpec selection;
		selection.primaryTarget.kind = devSystems::tooling::DevInspectTargetKind::Clay;
		selection.primaryTarget.clayNodeIndex = 0;
		selection.modeFlags = devSystems::tooling::DevOverlayModeFlags::BoxModel;
		test::requireValue(app.devTooling())
			.get()
			.setOverlaySelection(app.mainWindowId(), selection);
#endif
		drawWindow(app, app.mainWindowId(), canvas);
#if FLOW_UI_DEV_MODE && FLOW_UI_DEV_CAPTURE_CLAY
		size_t mainPrimitivesWithOverlay = 0;
		for (const auto& trace : service->traces())
			if (trace->window == app.mainWindowId() && !trace->offscreen)
				mainPrimitivesWithOverlay = trace->primitives.size();
		FLOWUI_CHECK(mainPrimitivesWithOverlay > mainPrimitivesBeforeOverlay);
		test::requireValue(app.devTooling()).get().clearOverlaySelection(app.mainWindowId());
#endif
		FLOWUI_CHECK(callbacks == 2);
		FLOWUI_CHECK(
			std::any_of(service->traces().begin(), service->traces().end(),
						[](const auto& trace) { return trace->completed && trace->presented; }));
		service->advanceCompletions();
		requireOperation(app.pollEvents());
		const auto completedDiagnostics = test::requireValue(app.rendererDiagnostics());
		FLOWUI_CHECK(completedDiagnostics.lastEventSequence >
					 acceptedDiagnostics.lastEventSequence);
		FLOWUI_CHECK(completedDiagnostics.acceptedSubmissionCount ==
					 completedDiagnostics.completedSubmissionCount);
		FLOWUI_CHECK(app.destroyWindow(second));
		const auto oldSource = canvas->imageSource();
		FLOWUI_CHECK(test::requireValue(viewports.remove("common.canvas")));
		FLOWUI_CHECK(!test::requireValue(viewports.contains("common.canvas")));
		FLOWUI_CHECK(test::requireValue(viewports.create("common.canvas")));
		const auto* replacement = test::requireValue(viewports.getViewPort("common.canvas"));
		FLOWUI_CHECK(replacement && replacement->imageSource().producer != oldSource.producer);
		service->advanceCompletions();
	}
	FLOWUI_CHECK(callbacks == 2);
	FLOWUI_CHECK(recording::RendererService::activeService() == nullptr);
}
void verifyDeferredOwnership() {
	recording::RecordingPlatformProviderService platform;
	FLOWUI_CHECK(platform.initialize({}));
	InputSink sink;
	FLOWUI_CHECK(sink.initialize());
	recording::RecordingPlatformProviderService::WindowState host;
	FLOWUI_CHECK(platform.initializeWindow(host, 31, WindowConfig{}, sink));
	recording::RecordingPlatformBridge bridge;
	recording::RendererService::WindowState window;
	recording::RendererService service;
	AppConfig config;
	config.renderer.initializationModel = RendererInitializationModel::Deferred;
	auto pending = service.initializeDomain(bridge, platform, platform.presentationTarget(host),
											window, config);
	FLOWUI_CHECK(pending && *pending == renderer::DomainInitializationState::Pending);
	FLOWUI_CHECK(service.runtimeSnapshot().state == renderer::RendererDomainState::Initializing);
	renderer::RuntimeEventSink lifecycleSink{
		nullptr, [](void*, const renderer::RuntimeEvent&) noexcept { return true; }};
	FLOWUI_CHECK(test::requireValue(service.progress({0}, lifecycleSink)).remaining);
	FLOWUI_CHECK(service.cancelInitialization());
	FLOWUI_CHECK(!window.attachment);
	pending = service.initializeDomain(bridge, platform, platform.presentationTarget(host), window,
									   config);
	FLOWUI_CHECK(pending && *pending == renderer::DomainInitializationState::Pending);
	FLOWUI_CHECK(!test::requireValue(service.progress({8}, lifecycleSink)).remaining);
	FLOWUI_CHECK(service.runtimeSnapshot().state == renderer::RendererDomainState::Ready &&
				 window.attachment);
	FLOWUI_CHECK(service.releaseWindow(window, 31, 0));
	FLOWUI_CHECK(service.destroyDrained());
	platform.shutdownWindow(host);
	platform.shutdown();
}

void verifyAcquiredImageLifetime() {
	recording::RecordingPlatformProviderService platform;
	FLOWUI_CHECK(platform.initialize({}));
	InputSink sink;
	FLOWUI_CHECK(sink.initialize());
	recording::RecordingPlatformProviderService::WindowState host;
	FLOWUI_CHECK(platform.initializeWindow(host, 47, WindowConfig{}, sink));
	recording::RecordingPlatformBridge bridge;
	recording::RendererService service;
	recording::RendererService::WindowState window;
	AppConfig configuration;
	FLOWUI_CHECK(service.initializeDomain(bridge, platform, platform.presentationTarget(host),
										  window, configuration));
	detail::storage::ActiveStorageSystem storage(service.resourceOps());
	storage.initialize({});
	FLOWUI_CHECK(service.attachStorage(storage));
	storage.registerWindow(47, {.framesInFlight = configuration.renderer.framesInFlight,
								.initialTextureBindings = 32,
								.maxTextureBindings = 32});
	const auto buffer =
		storage.createBuffer({.size = 16,
							  .usage = detail::storage::BufferUsage::Storage |
									   detail::storage::BufferUsage::TransferDestination,
							  .memory = detail::storage::MemoryPreference::HostVisible,
							  .access = detail::storage::AccessMode::CpuWrite});
	const std::array bytes{std::byte{17}, std::byte{29}, std::byte{43}};
	const auto sourceBytes = storage.createBlob(bytes, 0);
	const auto uploaded =
		storage.enqueueUpload({.byteCount = bytes.size(),
							   .destinationBufferOffset = 4,
							   .source = sourceBytes,
							   .destinationBuffer = buffer,
							   .destination = detail::storage::UploadDestination::Buffer,
							   .releaseSourceWhenComplete = true});
	const auto beforeTransfer = storage.completedSerial();
	const auto acceptedTransfer = test::requireValue(service.progressTransfers({1}));
	FLOWUI_CHECK(acceptedTransfer.remaining && acceptedTransfer.deliveredCompletions == 0);
	FLOWUI_CHECK(storage.completedSerial() == beforeTransfer &&
				 storage.uploadState(uploaded) == detail::storage::ResourceState::Uploading);
	FLOWUI_CHECK(test::requireValue(service.progressTransfers({0})).remaining);
	FLOWUI_CHECK(test::requireValue(service.progressTransfers({1})).deliveredCompletions == 1);
	FLOWUI_CHECK(storage.uploadState(uploaded) == detail::storage::ResourceState::Ready);
	FLOWUI_CHECK(storage.completedSerial() > beforeTransfer);
	storage.collect();
	FLOWUI_CHECK(storage.readBlob(sourceBytes).empty());
	const auto nativeBuffer = storage.nativeBuffer(buffer).nativeBuffer;
	FLOWUI_CHECK(nativeBuffer && nativeBuffer.bytes[4] == bytes[0] &&
				 nativeBuffer.bytes[6] == bytes[2]);
	storage.releaseBuffer(buffer);
	storage.collect();
	FLOWUI_CHECK(service.createWindow(window, 47, configuration.window, configuration.renderer,
									  configuration.ui, configuration.resources, {96, 64}, 4096, 32,
									  true));
	{
		auto acquisition = test::requireValue(service.acquireFrame(window, 47));
		FLOWUI_CHECK(acquisition && window.acquisitionCapability == &acquisition);
		FLOWUI_CHECK(!service.advanceFrame(window));
		FLOWUI_CHECK(!service.releaseWindow(window, 47, 0));
		FLOWUI_CHECK(!service.requestTargetConfiguration(window, 47, configuration.window,
														 configuration.renderer, {128, 80}, 0));
		renderer::FrameAcquisition relocated(std::move(acquisition));
		FLOWUI_CHECK(!acquisition && relocated && window.acquisitionCapability == &relocated);
		renderer::FrameAcquisition assigned;
		assigned = std::move(relocated);
		FLOWUI_CHECK(!relocated && assigned && window.acquisitionCapability == &assigned);
	}
	FLOWUI_CHECK(!window.acquisitionCapability && !window.frames[window.currentFrame].acquired);
	{
		const auto frame =
			storage.beginFrame(47, {.frameSlot = window.currentFrame, .frameNumber = 1});
		auto acquisition = test::requireValue(service.acquireFrame(window, 47));
		ViewPortManager unusedViewports;
		auto foreign = frame;
		++foreign.domainIdentity;
		FLOWUI_CHECK(!service.cancelFrame(window, foreign, unusedViewports) && acquisition);
		foreign = frame;
		foreign.scope = detail::storage::FrameScope::TransferJob;
		FLOWUI_CHECK(!service.cancelFrame(window, foreign, unusedViewports) && acquisition);
		FLOWUI_CHECK(service.cancelFrame(window, frame, unusedViewports));
		FLOWUI_CHECK(!acquisition && !window.acquisitionCapability);
		FLOWUI_CHECK(service.cancelFrame(window, frame, unusedViewports));
	}
	const auto previousTarget = service.targetSnapshot(window);
	FLOWUI_CHECK(previousTarget.availability == renderer::TargetAvailability::Ready);
	FLOWUI_CHECK(!test::requireValue(service.requestTargetConfiguration(
		window, 47, configuration.window, configuration.renderer, {}, 0)));
	const auto unavailableTarget = service.targetSnapshot(window);
	FLOWUI_CHECK(unavailableTarget.availability == renderer::TargetAvailability::Unavailable);
	FLOWUI_CHECK(unavailableTarget.activeExtent == previousTarget.activeExtent &&
				 !unavailableTarget.requestedExtent.drawable());
	FLOWUI_CHECK(!test::requireValue(service.acquireFrame(window, 47)));
	FLOWUI_CHECK(test::requireValue(service.requestTargetConfiguration(
		window, 47, configuration.window, configuration.renderer, {128, 80}, 0)));
	FLOWUI_CHECK(service.targetSnapshot(window).availability ==
				 renderer::TargetAvailability::Ready);
	FLOWUI_CHECK(service.advanceFrame(window));
	FLOWUI_CHECK(service.drainWindow(window, 47));
	FLOWUI_CHECK(storage.quiesceForTerminalRelease());
	auto permit = test::requireValue(service.prepareTerminalRelease());
	FLOWUI_CHECK(service.beginTerminalDisposal(std::move(permit)));
	FLOWUI_CHECK(service.releaseWindowReferences(window, 47, 0));
	FLOWUI_CHECK(service.releaseTerminalChildren());
	FLOWUI_CHECK(storage.shutdown(test::requireValue(service.terminalDisposalAccess())));
	FLOWUI_CHECK(service.releaseWindow(window, 47, 0));
	service.detachStorage();
	FLOWUI_CHECK(service.destroyDrained());
	struct ObservedEvents {
		uint64_t first = 0, last = 0, acceptedAttempt = 0, completedAttempt = 0;
		uint32_t transfersAccepted = 0, transfersCompleted = 0;
		bool blocked = true, invalidSequence = false;
	} observed;
	renderer::RuntimeEventSink sinkEvents{
		&observed, [](void* state, const renderer::RuntimeEvent& event) noexcept {
			auto& destination = *static_cast<ObservedEvents*>(state);
			if (!destination.first)
				destination.first = event.sequence;
			if (destination.blocked)
				return false;
			if (event.sequence <= destination.last)
				destination.invalidSequence = true;
			destination.last = event.sequence;
			if (event.kind == renderer::RuntimeEventKind::Work &&
				event.work.operation == renderer::WorkOperation::Transfer) {
				if (event.work.outcome == renderer::WorkReportOutcome::Accepted) {
					++destination.transfersAccepted;
					destination.acceptedAttempt = event.work.attemptIdentity;
				} else if (event.work.outcome == renderer::WorkReportOutcome::Completed) {
					++destination.transfersCompleted;
					destination.completedAttempt = event.work.attemptIdentity;
				}
			}
			return true;
		}};
	const auto blockedReports = test::requireValue(service.collectWorkReports({32}, sinkEvents));
	FLOWUI_CHECK(blockedReports.deliveredReports == 0 && blockedReports.remaining &&
				 observed.first != 0);
	observed.blocked = false;
	const auto deliveredReports = test::requireValue(service.collectWorkReports({32}, sinkEvents));
	FLOWUI_CHECK(deliveredReports.deliveredReports != 0 && !deliveredReports.remaining &&
				 !observed.invalidSequence);
	FLOWUI_CHECK(observed.transfersAccepted == 1 && observed.transfersCompleted == 1);
	FLOWUI_CHECK(observed.acceptedAttempt != 0 &&
				 observed.acceptedAttempt == observed.completedAttempt);
	platform.shutdownWindow(host);
	platform.shutdown();
}

void verifyOffscreenJobsWithoutPresentation() {
	AppConfig configuration;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	auto& viewports = test::requireValue(app.viewPorts()).get();
	constexpr ResourceKey sourceName{"job.source"};
	const auto invalidName = viewports.create(ResourceKey{});
	FLOWUI_CHECK(!invalidName && invalidName.error().code == ErrorCode::InvalidResourceKey);
	const auto wrongDomain = viewports.create(sourceName.withDomain(ResourceDomain::Image));
	FLOWUI_CHECK(!wrongDomain && wrongDomain.error().code == ErrorCode::ResourceKindMismatch);
	FLOWUI_CHECK(
		test::requireValue(viewports.create(ResourceKey::fromName(std::string{"job.source"}))));
	auto* producer = test::requireValue(viewports.getViewPort("job.source"));
	const auto source = producer->imageSource();
    FLOWUI_CHECK(producer->getKey().value == sourceName.value);
	FLOWUI_CHECK(producer->getKey().window == app.mainWindowId());
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(producer->getKey().debugName == "job.source");
#endif
	uint32_t producerCalls = 0;
	uint32_t consumerCalls = 0;
	FLOWUI_CHECK(producer->setPrepareCallback(
		[&producerCalls](CommonViewportContext& context) noexcept -> Status {
			++producerCalls;
			const std::array<ViewportCommand, 1> commands{
				ViewportRectangle{.bounds = {0, 0, 64, 32}}};
			return context.draw(commands);
		}));
	const std::array dependencies{source};
	ViewPortCreateInfo consumerConfiguration;
	consumerConfiguration.inputs.viewports = dependencies;
	FLOWUI_CHECK(test::requireValue(viewports.create("job.consumer", consumerConfiguration)));
	auto* consumer = test::requireValue(viewports.getViewPort("job.consumer"));
	FLOWUI_CHECK(consumer->setPrepareCallback(
		[&consumerCalls, source](CommonViewportContext& context) noexcept -> Status {
			++consumerCalls;
			auto image = context.resources().useViewport(source);
			if (!image)
				return unexpectedError(image.error());
			const std::array<ViewportCommand, 1> commands{ViewportImage{*image, {0, 0, 64, 32}}};
			return context.draw(commands);
		}));
	const auto first =
		test::requireValue(viewports.requestProduction(consumer->imageSource(), {64, 32}));
	const auto shared =
		test::requireValue(viewports.requestProduction(consumer->imageSource(), {64, 32}));
	const auto canceled = test::requireValue(viewports.requestProduction(source, {64, 32}));
	FLOWUI_CHECK(viewports.cancelProduction(canceled));
	FLOWUI_CHECK(app.minimize_window(app.mainWindowId()));
	requireOperation(app.pollEvents());
	FLOWUI_CHECK(producerCalls == 1 && consumerCalls == 1);
	const auto accepted = test::requireValue(viewports.pollProduction(first));
	FLOWUI_CHECK(accepted.state == ViewportProductionState::Accepted &&
				 accepted.submissionSerial != 0);
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(shared)).submissionSerial ==
				 accepted.submissionSerial);
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(canceled)).state ==
				 ViewportProductionState::Canceled);
	FLOWUI_CHECK(
		std::all_of(service->traces().begin(), service->traces().end(), [](const auto& trace) {
			return trace->offscreen && !trace->presented &&
				   trace->receipt.scope == detail::storage::FrameScope::OffscreenJob;
		}));
	service->advanceCompletions();
	requireOperation(app.pollEvents());
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(first)).state ==
				 ViewportProductionState::Completed);
	FLOWUI_CHECK(producerCalls == 1 && consumerCalls == 1);
	FLOWUI_CHECK(viewports.releaseProduction(first));
	FLOWUI_CHECK(viewports.releaseProduction(shared));
	FLOWUI_CHECK(viewports.releaseProduction(canceled));
}

void verifyPendingProductionRetriesAndStaleFailure() {
	AppConfig configuration;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	auto& viewports = test::requireValue(app.viewPorts()).get();
	FLOWUI_CHECK(test::requireValue(viewports.create("pending.canvas")));
	auto* viewport = test::requireValue(viewports.getViewPort("pending.canvas"));
	auto* registry = renderer::ViewportManagerAccess::registry(viewports);
	FLOWUI_CHECK(viewport && registry && registry->storage);
	auto& storage = *registry->storage;
	const auto image =
		storage.createImage({.width = 1,
							 .height = 1,
							 .format = detail::storage::PixelFormat::Rgba8Unorm,
							 .usage = detail::storage::ImageUsage::Sampled |
									  detail::storage::ImageUsage::TransferDestination,
							 .sharing = detail::storage::ResourceSharing::WindowLocal,
							 .window = app.mainWindowId()});
	const auto view =
		storage.createImageView(image, {.format = detail::storage::PixelFormat::Rgba8Unorm});
	const auto texture = storage.createAnonymousTexture(
		{.imageView = view, .sampler = registry->sampler, .sourceWidth = 1, .sourceHeight = 1});
	TextureRef source{.handle = texture,
					  .storageDomainIdentity = storage.storageDomainIdentity(),
					  .sourceWidth = 1,
					  .sourceHeight = 1};
	const std::array bytes{std::byte{21}, std::byte{34}, std::byte{55}, std::byte{255}};
	auto blob = storage.createBlob(bytes, 0);
	detail::storage::UploadTicket upload{};
	uint32_t callbacks = 0;
	FLOWUI_CHECK(
		viewport->setPrepareCallback([&](CommonViewportContext& context) noexcept -> Status {
			try {
				++callbacks;
				if (!upload) {
					upload = storage.enqueueUpload({.byteCount = bytes.size(),
													.imageRegion = {.width = 1, .height = 1},
													.source = blob,
													.destinationImage = image,
													.releaseSourceWhenComplete = true});
					blob = {};
				}
				auto sampled = context.resources().useTexture(source);
				if (!sampled)
					return unexpectedError(sampled.error());
				const std::array<ViewportCommand, 1> commands{
					ViewportImage{*sampled, {0, 0, 32, 32}}};
				return context.draw(commands);
			} catch (...) {
				return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
			}
		}));
	const auto ticket =
		test::requireValue(viewports.requestProduction(viewport->imageSource(), {32, 32}));
	FLOWUI_CHECK(app.minimize_window(app.mainWindowId()));
	requireOperation(app.pollEvents());
	FLOWUI_CHECK(callbacks == 1 && upload && !blob && service->traces().empty());
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(ticket)).state ==
				 ViewportProductionState::Pending);
	ViewportProductionSnapshot observation;
	for (uint32_t pump = 0; pump < 8; ++pump) {
		requireOperation(app.pollEvents());
		observation = test::requireValue(viewports.pollProduction(ticket));
		FLOWUI_CHECK(observation.state != ViewportProductionState::Failed &&
					 observation.state != ViewportProductionState::Canceled);
		if (observation.state == ViewportProductionState::Accepted)
			break;
	}
	FLOWUI_CHECK(observation.state == ViewportProductionState::Accepted && callbacks >= 2);
	FLOWUI_CHECK(storage.uploadState(upload) == detail::storage::ResourceState::Ready);
	service->advanceCompletions();
	requireOperation(app.pollEvents());
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(ticket)).state ==
				 ViewportProductionState::Completed);
	FLOWUI_CHECK(viewports.releaseProduction(ticket));
	storage.releaseAnonymousTexture(texture);
	storage.collect();
	const auto acceptedTraces = service->traces().size();
	const auto stale =
		test::requireValue(viewports.requestProduction(viewport->imageSource(), {32, 32}));
	requireOperation(app.pollEvents());
	const auto rejected = test::requireValue(viewports.pollProduction(stale));
	FLOWUI_CHECK(rejected.state == ViewportProductionState::Failed &&
				 rejected.error.code == ErrorCode::ResourceHandleInvalid);
	FLOWUI_CHECK(service->traces().size() == acceptedTraces &&
				 service->runtimeSnapshot().state == renderer::RendererDomainState::Ready);
	FLOWUI_CHECK(viewports.releaseProduction(stale));
	FLOWUI_CHECK(
		viewport->setPrepareCallback([](CommonViewportContext& context) noexcept -> Status {
			auto sampled = context.resources().useImage(
				ResourceKey{"recording/absent.image"}.withDomain(ResourceDomain::Image));
			if (!sampled)
				return unexpectedError(sampled.error());
			const std::array<ViewportCommand, 1> commands{ViewportImage{*sampled, {0, 0, 32, 32}}};
			return context.draw(commands);
		}));
	const auto missing =
		test::requireValue(viewports.requestProduction(viewport->imageSource(), {32, 32}));
	requireOperation(app.pollEvents());
	const auto unresolved = test::requireValue(viewports.pollProduction(missing));
	FLOWUI_CHECK(unresolved.state == ViewportProductionState::Failed &&
				 unresolved.error.code == ErrorCode::ResourceNotFound &&
				 service->traces().size() == acceptedTraces);
	FLOWUI_CHECK(viewports.releaseProduction(missing));
	FLOWUI_CHECK(test::requireValue(viewports.remove("pending.canvas")));
	storage.releaseImageView(view);
	storage.releaseImage(image);
	storage.collect();
}

void verifyViewportResizeAllocationRollback() {
	AppConfig configuration;
	configuration.renderer.framesInFlight = 2;
	configuration.window.width = 320;
	configuration.window.height = 200;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	auto& viewports = test::requireValue(app.viewPorts()).get();
	uint32_t callbacks = 0;
	auto render = [&callbacks](ViewportContext&, const std::monostate&) noexcept
		-> Result<std::array<ViewportPrimitive, 1>> {
		++callbacks;
		return std::array<ViewportPrimitive, 1>{ViewportSolid{
			.placement = {.bounds = {0, 0, 40, 24}, .space = ViewportSpace::SurfacePixels}}};
	};
	const auto producer = test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<std::monostate, decltype(render)>{
			.key = "rollback.canvas", .render = std::move(render)}));
	const auto* viewport = test::requireValue(viewports.getViewPort("rollback.canvas"));
	FLOWUI_CHECK(viewport);
	const auto secondary =
		test::requireValue(app.createWindow(WindowConfigOverrides{.width = 160, .height = 120}));
	const auto prepareImage = [&](float width, float height) -> Status {
		const auto begun = app.beginFrame(app.mainWindowId());
		if (!begun)
			return begun;
		auto& ui = test::requireValue(app.ui()).get();
		const auto id = ui.toClaySID("rollback/image");
		Clay_ElementDeclaration image{};
		image.layout.sizing = {CLAY_SIZING_FIXED(width), CLAY_SIZING_FIXED(height)};
		image.image.imageData = test::requireValue(ui.imageData(producer, id));
		CLAY(id, image) {}
		return app.endFrame(app.mainWindowId());
	};
	FLOWUI_CHECK(prepareImage(96, 64));
	FLOWUI_CHECK(app.drawFrame(app.mainWindowId()));
	service->advanceCompletions();
	requireOperation(app.pollEvents());
	auto* registry = renderer::ViewportManagerAccess::registry(viewports);
	FLOWUI_CHECK(registry && registry->storage);
	registry->collectRetired();
	registry->storage->collect();
	registry->collectRetired();
	registry->storage->collect();
	const auto original = viewport->metrics();
	FLOWUI_CHECK(original.pixelExtent == PixelExtent{96, 64});
	const auto originalTraces = service->traces().size();
	const auto originalLive = service->resourceOps().counters().live;
	const auto originalCreated = service->resourceOps().counters().created;
	const auto originalDestroyed = service->resourceOps().counters().destroyed;
	const auto originalFailures = service->resourceOps().counters().injectedFailures;
	// First image+view complete; the second image's post-allocation checkpoint rejects it.
	service->resourceOps().setFailureCountdown(6);
	const auto failed = prepareImage(176, 112);
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::AllocationFailed);
	FLOWUI_CHECK(!app.drawFrame(app.mainWindowId()));
	FLOWUI_CHECK(service->traces().size() == originalTraces && callbacks == 1);
	const auto retained = viewport->metrics();
	FLOWUI_CHECK(retained.targetGeneration == original.targetGeneration &&
				 retained.pixelExtent == original.pixelExtent);
	registry->storage->collect();
	registry->storage->collect();
	const auto& rollback = service->resourceOps().counters();
	FLOWUI_CHECK(rollback.injectedFailures == originalFailures + 1);
	FLOWUI_CHECK(rollback.created[static_cast<size_t>(recording::Family::Image)] ==
				 originalCreated[static_cast<size_t>(recording::Family::Image)] + 2);
	FLOWUI_CHECK(rollback.created[static_cast<size_t>(recording::Family::ImageView)] ==
				 originalCreated[static_cast<size_t>(recording::Family::ImageView)] + 1);
	FLOWUI_CHECK(rollback.live == originalLive);
	for (size_t family = 0; family < originalCreated.size(); ++family)
		FLOWUI_CHECK(rollback.created[family] - originalCreated[family] ==
					 rollback.destroyed[family] - originalDestroyed[family]);
	drawWindow(app, secondary);
	FLOWUI_CHECK(service->runtimeSnapshot().state == renderer::RendererDomainState::Ready);
	FLOWUI_CHECK(prepareImage(176, 112));
	FLOWUI_CHECK(app.drawFrame(app.mainWindowId()));
	const auto replacement = viewport->metrics();
	FLOWUI_CHECK(replacement.targetGeneration != original.targetGeneration &&
				 replacement.pixelExtent == PixelExtent{176, 112} && callbacks == 2);
	FLOWUI_CHECK(
		std::any_of(service->traces().begin(), service->traces().end(), [&](const auto& trace) {
			return trace->offscreen && trace->viewport == viewport->imageSource().producer &&
				   trace->targetGeneration == replacement.targetGeneration &&
				   trace->extent == PixelExtent{176, 112};
		}));
	service->advanceCompletions();
	requireOperation(app.pollEvents());
}

void verifyCallbackFailureRestoresPriorViewportTarget() {
	AppConfig configuration;
	configuration.renderer.framesInFlight = 1;
	configuration.window.width = 320;
	configuration.window.height = 200;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	auto& viewports = test::requireValue(app.viewPorts()).get();
	FLOWUI_CHECK(test::requireValue(viewports.create("cancel.canvas")));
	auto* viewport = test::requireValue(viewports.getViewPort("cancel.canvas"));
	bool failPreparation = false;
	uint32_t successfulCallbacks = 0;
	FLOWUI_CHECK(
		viewport->setPrepareCallback([&](CommonViewportContext& context) noexcept -> Status {
			if (failPreparation)
				return unexpectedError(
					makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportPrepare));
			++successfulCallbacks;
			const std::array<ViewportCommand, 1> commands{
				ViewportRectangle{.bounds = {0, 0, 40, 24}}};
			return context.draw(commands);
		}));
	const auto prepareImage = [&](float width, float height) -> Status {
		const auto begun = app.beginFrame(app.mainWindowId());
		if (!begun)
			return begun;
		auto& ui = test::requireValue(app.ui()).get();
		Clay_ElementDeclaration image{};
		image.layout.sizing = {CLAY_SIZING_FIXED(width), CLAY_SIZING_FIXED(height)};
		image.image.imageData = ui.imageData(viewport->textureRef());
		CLAY(ui.toClaySID("cancel/image"), image) {}
		return app.endFrame(app.mainWindowId());
	};
	FLOWUI_CHECK(prepareImage(96, 64));
	FLOWUI_CHECK(app.drawFrame(app.mainWindowId()));
	service->advanceCompletions();
	requireOperation(app.pollEvents());
	auto* registry = renderer::ViewportManagerAccess::registry(viewports);
	FLOWUI_CHECK(registry && registry->storage);
	registry->collectRetired();
	registry->storage->collect();
	registry->collectRetired();
	registry->storage->collect();
	auto& record = registry->records.at(ResourceKey{"cancel.canvas"}.value);
	const auto original = viewport->metrics();
	const auto originalTexture = viewport->textureRef().handle;
	const auto originalImage = record.active.images.front();
	const auto originalAccepted = record.state.acceptedRevision;
	const auto originalOwners = registry->textureOwners.size();
	const auto originalTraces = service->traces().size();
	const auto originalLive = service->resourceOps().counters().live;
	failPreparation = true;
	const auto failed = prepareImage(176, 112);
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::ViewportRecordingFailed);
	FLOWUI_CHECK(!app.drawFrame(app.mainWindowId()));
	FLOWUI_CHECK(service->traces().size() == originalTraces && successfulCallbacks == 1);
	const auto retained = viewport->metrics();
	FLOWUI_CHECK(retained.targetGeneration == original.targetGeneration &&
				 retained.pixelExtent == original.pixelExtent &&
				 viewport->textureRef().handle == originalTexture);
	const auto& restored = record.active.images.front();
	FLOWUI_CHECK(restored.image == originalImage.image && restored.view == originalImage.view &&
				 restored.contentRevision == originalImage.contentRevision &&
				 restored.initialized == originalImage.initialized &&
				 restored.layout == originalImage.layout &&
				 restored.pendingFrameEpoch == originalImage.pendingFrameEpoch &&
				 record.state.acceptedRevision == originalAccepted);
	FLOWUI_CHECK(record.previousTargets.images.empty() &&
				 registry->textureOwners.size() == originalOwners);
	registry->storage->collect();
	registry->storage->collect();
	FLOWUI_CHECK(service->resourceOps().counters().live == originalLive);
	failPreparation = false;
	FLOWUI_CHECK(prepareImage(176, 112));
	FLOWUI_CHECK(app.drawFrame(app.mainWindowId()));
	FLOWUI_CHECK(viewport->metrics().targetGeneration != original.targetGeneration &&
				 viewport->metrics().pixelExtent == PixelExtent{176, 112} &&
				 successfulCallbacks == 2);
	service->advanceCompletions();
	requireOperation(app.pollEvents());
}

#if FLOW_UI_DEV_MODE
void verifyViewportSnapshotAllocationFailure() {
	AppConfig configuration;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto& manager = test::requireValue(app.viewPorts()).get();
	FLOWUI_CHECK(manager.create("snap",
								{.logicalExtent = {64, 32},
								 .pixelExtent = {64, 32},
								 .sizingPolicy = ViewportSizingPolicy::FixedPixels},
								[](CommonViewportContext& context) noexcept -> Status {
									const std::array<ViewportCommand, 1> commands{
										ViewportRectangle{.bounds = {0, 0, 64, 32}}};
									return context.draw(commands);
								}));
	auto* viewport = test::requireValue(manager.getViewPort("snap"));
	FLOWUI_CHECK(viewport);
	drawWindow(app, app.mainWindowId(), viewport);
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	const auto tracesBefore = service->traces().size();
	const auto metrics = viewport->metrics();
	struct FailNextAllocation {
		FailNextAllocation() noexcept {
			snapshotAllocationProbe::triggered = false;
			snapshotAllocationProbe::failedBytes = 0;
			snapshotAllocationProbe::failNext = true;
		}
		~FailNextAllocation() noexcept { snapshotAllocationProbe::failNext = false; }
	};
	{
		FailNextAllocation failure;
		const auto snapshot = app.devViewportSnapshot(app.mainWindowId());
		FLOWUI_CHECK(snapshotAllocationProbe::triggered &&
					 snapshotAllocationProbe::failedBytes == sizeof(DevViewportInfo));
		FLOWUI_CHECK(!snapshot && snapshot.error().code == ErrorCode::AllocationFailed);
	}
	const auto restored = test::requireValue(app.devViewportSnapshot(app.mainWindowId()));
	FLOWUI_CHECK(restored.size() == 1 && restored.front().key == "snap" &&
				 restored.front().generation == metrics.targetGeneration &&
				 restored.front().width == metrics.pixelExtent.width &&
				 restored.front().height == metrics.pixelExtent.height);
	FLOWUI_CHECK(service->traces().size() == tracesBefore);
}

void verifyReplayCanonicalTextureOwnershipAndFailureCleanup() {
	AppConfig configuration;
	configuration.renderer.framesInFlight = 1;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	const auto window = test::requireValue(app.createWindowLikeMain());
	auto& viewports = test::requireValue(app.viewPorts()).get();
	auto* registry = renderer::ViewportManagerAccess::registry(viewports);
	auto& storage = *registry->storage;
	const auto image = storage.createImage({.width = 1,
											.height = 1,
											.format = detail::storage::PixelFormat::Rgba8Unorm,
											.usage = detail::storage::ImageUsage::Sampled});
	const auto imageView =
		storage.createImageView(image, {.format = detail::storage::PixelFormat::Rgba8Unorm});
	const auto firstSource = storage.createAnonymousTexture({.imageView = imageView,
															 .sampler = registry->sampler,
															 .sourceWidth = 1,
															 .sourceHeight = 1});
	const auto secondSource = storage.createAnonymousTexture({.imageView = imageView,
															  .sampler = registry->sampler,
															  .sourceWidth = 1,
															  .sourceHeight = 1});
	const auto makeReference = [&](TextureHandle handle) {
		return TextureRef{.handle = handle,
						  .storageDomainIdentity = storage.storageDomainIdentity(),
						  .sourceWidth = 1,
						  .sourceHeight = 1};
	};
	const auto textureCount = [&]() {
		detail::storage::StorageMemorySnapshot snapshot;
		storage.appendMemorySnapshot({}, snapshot);
		return snapshot.resources[static_cast<size_t>(detail::storage::ResourceKind::TextureView)].live;
	};
	constexpr std::array<std::string_view, 6> names{"replay/shared-0", "replay/shared-1",
													"replay/shared-2", "replay/shared-3",
													"replay/shared-4", "replay/other"};
	uint64_t requestKey = 700;
	const auto prepare = [&](TextureHandle other, bool includeOther) {
		service->advanceCompletions();
		requireOperation(app.pollEvents());
		requireOperation(app.beginFrame(window));
		auto& ui = test::requireValue(app.ui(window)).get();
		std::array<uint32_t, 6> commandIds{};
		Clay_ElementDeclaration root{};
		root.layout.sizing = {CLAY_SIZING_FIXED(80), CLAY_SIZING_FIXED(80)};
		root.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
		const size_t count = includeOther ? names.size() : names.size() - 1u;
		CLAY(ui.toClaySID("replay/shared-root"), root) {
			for (size_t elementIndex = 0u; elementIndex < count; ++elementIndex) {
				const auto identifier = ui.toClaySID(names[elementIndex]);
				commandIds[elementIndex] = identifier.id;
				Clay_ElementDeclaration visual{};
				visual.layout.sizing = {CLAY_SIZING_FIXED(8), CLAY_SIZING_FIXED(8)};
				visual.image.imageData = ui.imageData(
					makeReference(elementIndex == names.size() - 1u ? other : firstSource));
				CLAY(identifier, visual) {}
			}
		}
		requireOperation(app.requestDevUiReplay(
			window, ++requestKey, std::span(commandIds).first(count), {0, 0, 80, 80}));
		return app.endFrame(window);
	};

	requireOperation(prepare({}, false));
	requireOperation(app.drawFrame(window));
	auto repeated = app.devUiReplaySource(window);
	FLOWUI_CHECK(repeated && repeated.publication->resources.size() == 1 &&
				 repeated.publication->primitives.size() == 5);
	const auto firstAlias = repeated.publication->resources[0].texture;
	FLOWUI_CHECK(firstAlias != firstSource && storage.nativeTextureSource(firstAlias));
	for (const auto& primitive : repeated.publication->primitives)
		FLOWUI_CHECK(primitive.resourceIndex == 0);

#if FLOWUI_DEV_MEMORY_LEVEL >= 2
	requireOperation(app.pollEvents());
	const auto samples =
		test::requireValue(app.devMonitoring()).get().memoryReporting().managerSamples();
	const auto resourceSample =
		std::find_if(samples.begin(), samples.end(), [&](const auto& sample) {
			return sample.window == window &&
				   sample.source == devSystems::memory_sources::kRenderCompilerResources.id;
		});
	const auto indexSample = std::find_if(samples.begin(), samples.end(), [&](const auto& sample) {
		return sample.window == window &&
			   sample.source == devSystems::memory_sources::kRenderCompilerResourceIndex.id;
	});
	FLOWUI_CHECK(resourceSample != samples.end() && indexSample != samples.end());
	FLOWUI_CHECK(resourceSample->objectCount == 1 &&
				 resourceSample->logicalLiveBytes == sizeof(detail::render::PacketResource));
	FLOWUI_CHECK(indexSample->capacityCount == 2 * resourceSample->capacityCount);
	FLOWUI_CHECK((static_cast<uint16_t>(resourceSample->flags) &
				  static_cast<uint16_t>(devSystems::MemorySampleFlag::TuningAggregate)) != 0);
	FLOWUI_CHECK((static_cast<uint16_t>(indexSample->flags) &
				  static_cast<uint16_t>(devSystems::MemorySampleFlag::TuningAggregate)) != 0);
#endif

	// Fail the replay snapshot after retaining the first texture. The live frame still draws.
	service->advanceCompletions();
	requireOperation(app.pollEvents());
	const auto beforeFailure = textureCount();
	requireOperation(prepare(TextureHandle{UINT32_MAX - 1u, 1u}, true));
	requireOperation(app.drawFrame(window));
	FLOWUI_CHECK(app.devUiReplaySource(window).publication == repeated.publication);
	storage.collect();
	FLOWUI_CHECK(textureCount() == beforeFailure);
	FLOWUI_CHECK(storage.nativeTextureSource(firstAlias));

	requireOperation(prepare(secondSource, true));
	requireOperation(app.drawFrame(window));
	auto distinct = app.devUiReplaySource(window);
	FLOWUI_CHECK(distinct && distinct.publication->resources.size() == 2 &&
				 distinct.publication->primitives.size() == 6);
	const auto secondAlias = distinct.publication->resources[0].texture;
	const auto thirdAlias = distinct.publication->resources[1].texture;
	FLOWUI_CHECK(secondAlias != thirdAlias);
	FLOWUI_CHECK(test::requireValue(storage.nativeTextureSource(secondAlias)).image ==
				 test::requireValue(storage.nativeTextureSource(thirdAlias)).image);
	service->advanceCompletions();
	requireOperation(app.pollEvents());
	requireOperation(app.destroyWindow(window));
	FLOWUI_CHECK(storage.nativeTextureSource(firstAlias) &&
				 storage.nativeTextureSource(secondAlias));
	repeated.publication.reset();
	storage.collect();
	FLOWUI_CHECK(!storage.nativeTextureSource(firstAlias));
	distinct.publication.reset();
	storage.collect();
	FLOWUI_CHECK(!storage.nativeTextureSource(secondAlias) &&
				 !storage.nativeTextureSource(thirdAlias));
	FLOWUI_CHECK(storage.nativeTextureSource(firstSource) &&
				 storage.nativeTextureSource(secondSource));
	storage.releaseAnonymousTexture(firstSource);
	storage.releaseAnonymousTexture(secondSource);
	storage.releaseImageView(imageView);
	storage.releaseImage(image);
	storage.collect();
}

void verifyReplayPublishesOnlyAfterAcceptance() {
	AppConfig configuration;
	configuration.renderer.framesInFlight = 1;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	const auto window = app.mainWindowId();
	constexpr uint64_t requestKey = 42;
	uint64_t requestedKey = requestKey;
	auto prepareReplay = [&](uint8_t red, bool request) {
		requireOperation(app.beginFrame(window));
		auto& ui = test::requireValue(app.ui(window)).get();
		const auto identifier = ui.toClaySID("recording/replay-root");
		Clay_ElementDeclaration panel{};
		panel.layout.sizing = {CLAY_SIZING_FIXED(80), CLAY_SIZING_FIXED(48)};
		panel.backgroundColor = {float(red), 30, 40, 255};
		CLAY(identifier, panel) {}
		if (request) {
			const std::array<uint32_t, 1> commandIds{identifier.id};
			requireOperation(
				app.requestDevUiReplay(window, requestedKey, commandIds, {0, 0, 80, 48}));
		}
		requireOperation(app.endFrame(window));
	};
	prepareReplay(40, true);
	FLOWUI_CHECK(!app.devUiReplaySource(window));
	requireOperation(app.drawFrame(window));
	const auto original = app.devUiReplaySource(window);
	FLOWUI_CHECK(original && original.requestKey == requestKey && original.captureSerial != 0 &&
				 !original.publication->primitives.empty());
	const auto originalColor = original.publication->primitives.front().colorRgba8;
	const auto acceptedBefore = service->traces().size();
	service->advanceCompletions();
	requireOperation(app.pollEvents());

	prepareReplay(80, true);
	FLOWUI_CHECK(app.devUiReplaySource(window).publication == original.publication);
	service->setNextAcquisitionState(renderer::FrameAcquisitionState::Pending);
	requireOperation(app.drawFrame(window));
	const auto canceled = app.devUiReplaySource(window);
	FLOWUI_CHECK(canceled.publication == original.publication &&
				 canceled.captureSerial == original.captureSerial &&
				 service->traces().size() == acceptedBefore);

	// A different selection key also preserves the delivered packet until acceptance.
	requestedKey = requestKey + 1;
	prepareReplay(100, true);
	const auto newlyRequested = app.devUiReplaySource(window);
	FLOWUI_CHECK(newlyRequested.publication == original.publication &&
				 newlyRequested.requestKey == requestKey);
	service->setNextAcquisitionState(renderer::FrameAcquisitionState::Pending);
	requireOperation(app.drawFrame(window));
	FLOWUI_CHECK(app.devUiReplaySource(window).publication == original.publication &&
				 app.devUiReplaySource(window).requestKey == requestKey &&
				 service->traces().size() == acceptedBefore);

	// Retry without requesting again: cancellation preserves the outstanding replay request.
	prepareReplay(120, false);
	FLOWUI_CHECK(app.devUiReplaySource(window).publication == original.publication);
	requireOperation(app.drawFrame(window));
	const auto accepted = app.devUiReplaySource(window);
	FLOWUI_CHECK(accepted && accepted.publication != original.publication &&
				 accepted.requestKey == requestedKey &&
				 accepted.captureSerial == original.captureSerial + 1 &&
				 service->traces().size() == acceptedBefore + 1);
	FLOWUI_CHECK(!accepted.publication->primitives.empty() &&
				 accepted.publication->primitives.front().colorRgba8 != originalColor &&
				 original.publication->primitives.front().colorRgba8 == originalColor);
	FLOWUI_CHECK(accepted.publication->packet.frameEpoch == service->traces().back()->frameEpoch);
}
#endif

void verifyRecordingRejectionRetriesActualApplication() {
	AppConfig configuration;
	configuration.renderer.framesInFlight = 1;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	const auto secondary = test::requireValue(app.createWindowLikeMain());
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	const auto acceptedBefore =
		test::requireValue(app.rendererDiagnostics()).acceptedSubmissionCount;
	const auto tracesBefore = service->traces().size();
	requireOperation(app.beginFrame());
	requireOperation(app.endFrame());
	recording::rejectNextRecordingForTest();
	const auto rejected = app.drawFrame();
	FLOWUI_CHECK(!rejected && rejected.error().code == ErrorCode::ViewportRecordingFailed);
	auto* window = service->windowForTesting(app.mainWindowId());
	FLOWUI_CHECK(window && !window->acquisitionCapability && window->preparedOwners == 0 &&
				 window->pendingOutputs == 0 && service->traces().size() == tracesBefore);
	FLOWUI_CHECK(!test::requireValue(app.shouldClose()) &&
				 !test::requireValue(app.shouldClose(secondary)));
	FLOWUI_CHECK(test::requireValue(app.rendererDiagnostics()).acceptedSubmissionCount ==
				 acceptedBefore);
	requireOperation(app.beginFrame());
	requireOperation(app.endFrame());
	requireOperation(app.drawFrame());
	requireOperation(app.pollEvents());
	FLOWUI_CHECK(service->traces().size() == tracesBefore + 1);
	FLOWUI_CHECK(test::requireValue(app.rendererDiagnostics()).acceptedSubmissionCount ==
				 acceptedBefore + 1);
	requireOperation(app.runFrame(secondary, [](UiManager&, WindowId) {}));
	FLOWUI_CHECK(service->traces().size() == tracesBefore + 2 &&
				 !test::requireValue(app.shouldClose()) &&
				 !test::requireValue(app.shouldClose(secondary)));
}

void verifyFontCaptureGenerationReuse() {
	AppConfig configuration;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto* service = recording::RendererService::activeService();
	auto& viewports = test::requireValue(app.viewPorts()).get();
	auto& storage = *renderer::ViewportManagerAccess::registry(viewports)->storage;
	detail::manager_storage::FontCatalogController controller(storage, 4u);
	const std::vector<uint8_t> pixels(4u * 4u * 4u, 127u);
	controller.uploadLayerTransactional(0u, pixels);
	FLOWUI_CHECK(service->drainTransfers());
	const auto creations = controller.captureGenerationCreations;
	TextureHandle alias{};
	{
#if FLOW_UI_DEV_MODE
		struct CaptureAllocationProbe {
			CaptureAllocationProbe() noexcept {
				snapshotAllocationProbe::triggered = false;
				snapshotAllocationProbe::failNext = true;
			}
			~CaptureAllocationProbe() noexcept { snapshotAllocationProbe::failNext = false; }
		} allocationProbe;
#endif
		for (uint32_t captureIndex = 0u; captureIndex < 100u; ++captureIndex) {
			auto capture = test::requireValue(controller.captureAtlas());
			if (captureIndex == 0u)
				alias = capture.texture();
			FLOWUI_CHECK(capture.texture() == alias);
			FLOWUI_CHECK(storage.nativeTextureSource(alias));
		}
	}
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(!snapshotAllocationProbe::triggered);
#endif
	FLOWUI_CHECK(controller.captureCount == 100u);
	FLOWUI_CHECK(controller.captureGenerationCreations == creations);
	FLOWUI_CHECK(controller.currentCaptureGeneration->activeCaptures == 0u);
	{
		auto capture = test::requireValue(controller.captureAtlas());
		const auto original = test::requireValue(storage.nativeTextureSource(capture.texture()));
		const auto frozen = test::requireValue(storage.snapshotTexture(controller.atlasTexture));
		controller.uploadLayerTransactional(1u, pixels);
		FLOWUI_CHECK(controller.captureGenerationCreations == creations + 1u);
		FLOWUI_CHECK(controller.retiredCaptureGenerations.size() == 1u);
		FLOWUI_CHECK(test::requireValue(storage.nativeTextureSource(capture.texture())).image ==
					 original.image);
		storage.releaseAnonymousTexture(frozen);
	}
	controller.collectCaptureGenerations();
	FLOWUI_CHECK(controller.retiredCaptureGenerations.empty());
	FLOWUI_CHECK(!storage.nativeTextureSource(alias));
	FLOWUI_CHECK(service->drainTransfers());
}

void verifyNeutralLayersKeepLocalResourcesAndRejectForeignTargets() {
	AppConfig configuration;
	configuration.renderer.framesInFlight = 2;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	auto* window = service->windowForTesting(app.mainWindowId());
	auto& viewports = test::requireValue(app.viewPorts()).get();
	auto* registry = renderer::ViewportManagerAccess::registry(viewports);
	FLOWUI_CHECK(window && registry && registry->storage);
	auto& storage = *registry->storage;
	std::array<detail::storage::ImageHandle, 2> images{};
	std::array<detail::storage::ImageViewHandle, 2> views{};
	std::array<TextureHandle, 2> textures{};
	const std::array bytes{std::byte{21}, std::byte{34}, std::byte{55}, std::byte{255}};
	for (size_t resourceIndex = 0; resourceIndex < textures.size(); ++resourceIndex) {
		images[resourceIndex] =
			storage.createImage({.width = 1,
								 .height = 1,
								 .format = detail::storage::PixelFormat::Rgba8Unorm,
								 .usage = detail::storage::ImageUsage::Sampled |
										  detail::storage::ImageUsage::TransferDestination,
								 .sharing = detail::storage::ResourceSharing::WindowLocal,
								 .window = app.mainWindowId()});
		views[resourceIndex] = storage.createImageView(
			images[resourceIndex], {.format = detail::storage::PixelFormat::Rgba8Unorm});
		textures[resourceIndex] = storage.createAnonymousTexture({.imageView = views[resourceIndex],
																  .sampler = registry->sampler,
																  .sourceWidth = 1,
																  .sourceHeight = 1});
		const auto blob = storage.createBlob(bytes, 0);
		const auto upload = storage.enqueueUpload({.byteCount = bytes.size(),
												   .imageRegion = {.width = 1, .height = 1},
												   .source = blob,
												   .destinationImage = images[resourceIndex],
												   .releaseSourceWhenComplete = true});
		FLOWUI_CHECK(upload);
	}
	FLOWUI_CHECK(service->drainTransfers());
	FLOWUI_CHECK(service->beginFrame(*window));
	const auto frame = storage.beginFrame(
		app.mainWindowId(), {.frameSlot = service->frameSlot(*window), .frameNumber = 1});
	FLOWUI_CHECK(service->beginViewportFrame(viewports, frame.frameSlot));
	const auto extent = service->targetExtent(*window);
	const std::array<detail::render::RenderPrimitive, 1> primitives{detail::render::RenderPrimitive{
		.bounds = {0, 0, 8, 8}, .resourceIndex = 0, .kind = detail::render::PrimitiveKind::Image}};
	const std::array<detail::render::ClipInterval, 1> intervals{detail::render::ClipInterval{
		.clip = {0, 0, float(extent.width), float(extent.height)}, .primitiveCount = 1}};
	const std::array<detail::render::PacketResource, 1> firstResources{{{textures[0]}}};
	const std::array<detail::render::PacketResource, 1> secondResources{{{textures[1]}}};
	const detail::render::PacketTarget expected{frame.domainIdentity, frame.window, frame.epoch, 7,
												extent};
	detail::render::RenderPacket packet{.primitives = primitives,
										.clipIntervals = intervals,
										.resources = firstResources,
										.domainIdentity = frame.domainIdentity,
										.window = frame.window,
										.frameEpoch = frame.epoch,
										.publicationRevision = 7,
										.targetExtent = extent};
	std::array<uint32_t, 2> validationIndices{};
	const auto first =
		test::requireValue(detail::render::admitRenderPacket(packet, validationIndices));
	packet.resources = secondResources;
	const std::array layers{
		first, test::requireValue(detail::render::admitRenderPacket(packet, validationIndices))};
#ifndef NDEBUG
	const auto scans = detail::render::renderPacketValidationScanCount();
#endif
	auto wrongTarget = expected;
	++wrongTarget.publicationRevision;
	const auto rejected = service->prepare(*window, viewports, frame, wrongTarget, {layers}
#if FLOW_UI_DEV_MODE
										   ,
										   nullptr
#endif
	);
	FLOWUI_CHECK(!rejected && window->boundEpoch == 0 && window->preparedOwners == 0);
	auto prepared =
		test::requireValue(service->prepare(*window, viewports, frame, expected, {layers}
#if FLOW_UI_DEV_MODE
											,
											nullptr
#endif
											));
#ifndef NDEBUG
	FLOWUI_CHECK(detail::render::renderPacketValidationScanCount() == scans);
#endif
	auto acquisition = test::requireValue(service->acquireFrame(*window, app.mainWindowId()));
	FLOWUI_CHECK(service->recordFrame(*window, app.mainWindowId(), acquisition.imageIndex, prepared,
									  viewports
#if FLOW_UI_DEV_MODE
									  ,
									  test::requireValue(app.devMonitoring()).get(),
									  devSystems::WindowFrameKey{app.mainWindowId(), 1}, 1
#endif
									  ));
	FLOWUI_CHECK(window->recorded && window->recorded->primitives.size() == 2 &&
				 window->recorded->resources.size() == 2 &&
				 window->recorded->clipIntervals.size() == 2);
	FLOWUI_CHECK(window->recorded->primitives[0].resourceIndex == 0 &&
				 window->recorded->primitives[1].resourceIndex == 1 &&
				 window->recorded->resources[0].texture == textures[0] &&
				 window->recorded->resources[1].texture == textures[1] &&
				 window->recorded->clipIntervals[1].firstPrimitive == 1);
	FLOWUI_CHECK(service->cancelPrepared(std::move(prepared)));
	for (size_t resourceIndex = 0; resourceIndex < textures.size(); ++resourceIndex) {
		storage.releaseAnonymousTexture(textures[resourceIndex]);
		storage.releaseImageView(views[resourceIndex]);
		storage.releaseImage(images[resourceIndex]);
	}
}

void verifyPresentableOutputRejectionPreservesOriginalObligation() {
	for (const uint32_t scenario : {0u, 1u, 2u}) {
		AppConfig configuration;
		configuration.renderer.framesInFlight = 1;
		configuration.resources.roots.emplace_back(
			std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
		auto app = test::requireValue(makeApplication(configuration));
		auto* service = recording::RendererService::activeService();
		FLOWUI_CHECK(service);
		auto* window = service->windowForTesting(app.mainWindowId());
		auto& viewports = test::requireValue(app.viewPorts()).get();
		auto* registry = renderer::ViewportManagerAccess::registry(viewports);
		FLOWUI_CHECK(window && registry && registry->storage);
		auto& storage = *registry->storage;
		const auto completedBefore = storage.completedSerial();
		FLOWUI_CHECK(service->beginFrame(*window));
		const auto frame = storage.beginFrame(
			app.mainWindowId(), {.frameSlot = service->frameSlot(*window), .frameNumber = 1});
		FLOWUI_CHECK(service->beginViewportFrame(viewports, frame.frameSlot));
		const auto extent = service->targetExtent(*window);
		const std::array<detail::render::RenderPrimitive, 1> primitives{
			detail::render::RenderPrimitive{.bounds = {0, 0, 8, 8}}};
		const std::array<detail::render::ClipInterval, 1> ranges{detail::render::ClipInterval{
			.clip = {0, 0, float(extent.width), float(extent.height)}, .primitiveCount = 1}};
		const detail::render::RenderPacket packet{.primitives = primitives,
												  .clipIntervals = ranges,
												  .domainIdentity = frame.domainIdentity,
												  .window = frame.window,
												  .frameEpoch = frame.epoch,
												  .targetExtent = extent};
		const std::array layers{test::requireValue(detail::render::admitRenderPacket(packet, {}))};
		const detail::render::PacketTarget expected{frame.domainIdentity, frame.window, frame.epoch,
													0, extent};
		auto prepared = test::requireValue(service->prepare(*window, viewports, frame, expected,
															detail::render::RenderInput{layers}
#if FLOW_UI_DEV_MODE
															,
															nullptr
#endif
															));
		auto acquisition = test::requireValue(service->acquireFrame(*window, app.mainWindowId()));
		FLOWUI_CHECK(service->recordFrame(*window, app.mainWindowId(), acquisition.imageIndex,
										  prepared, viewports
#if FLOW_UI_DEV_MODE
										  ,
										  test::requireValue(app.devMonitoring()).get(),
										  devSystems::WindowFrameKey{app.mainWindowId(), 1}, 1
#endif
										  ));
		auto accepted = test::requireValue(
			service->submit(*window, std::move(prepared), acquisition.imageIndex));
		FLOWUI_CHECK(accepted.output && !acquisition && window->pendingOutputs == 1);
		const auto generation = window->generation;
		if (scenario == 0) {
			recording::RendererService foreign;
			const auto receiverBefore = foreign.runtimeSnapshot();
			const auto nativeOperations = foreign.resourceOps().counters().operationAttempts;
			const auto rejected = foreign.present(*window, std::move(accepted.output));
			FLOWUI_CHECK(!rejected && !accepted.output &&
						 foreign.runtimeSnapshot().state == receiverBefore.state &&
						 foreign.resourceOps().counters().operationAttempts == nativeOperations);
		} else if (scenario == 1) {
			++window->generation; // Simulate an expired target authority without reusing its image
								  // slot.
			const auto rejected = service->present(*window, std::move(accepted.output));
			FLOWUI_CHECK(!rejected && !accepted.output);
			window->generation = generation;
		} else {
			service->advanceCompletions();
			FLOWUI_CHECK(service->progress(*window, {1}));
			FLOWUI_CHECK(service->traces().back()->completed && accepted.output);
			const auto presented = service->present(*window, std::move(accepted.output));
			FLOWUI_CHECK(presented && presented->state == renderer::PresentationState::Presented &&
						 service->runtimeSnapshot().state == renderer::RendererDomainState::Ready);
		}
		if (scenario != 2) {
			FLOWUI_CHECK(
				service->runtimeSnapshot().state == renderer::RendererDomainState::Draining &&
				window->pendingOutputs == 0 && window->frames[accepted.receipt.frameSlot].pending);
			FLOWUI_CHECK(storage.completedSerial() == completedBefore &&
						 !service->traces().back()->completed &&
						 !service->traces().back()->presented);
		}
		FLOWUI_CHECK(service->drainDomain());
		FLOWUI_CHECK(service->releaseWindow(*window, app.mainWindowId(), accepted.receipt.serial));
	}
}

void verifyLostWorkRetainsProofObligations() {
	AppConfig configuration;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	const auto secondary =
		test::requireValue(app.createWindow(WindowConfigOverrides{.width = 160, .height = 120}));
	drawWindow(app, app.mainWindowId());
	FLOWUI_CHECK(service->traces().size() == 1 && !service->traces().back()->completed);
	service->markLost();
	uint32_t lostReports = 0, completedReports = 0;
	struct Counts {
		uint32_t& lost;
		uint32_t& completed;
	} counts{lostReports, completedReports};
	renderer::RuntimeEventSink sink{
		&counts, [](void* state, const renderer::RuntimeEvent& event) noexcept {
			auto& observed = *static_cast<Counts*>(state);
			if (event.kind == renderer::RuntimeEventKind::Work) {
				if (event.work.outcome == renderer::WorkReportOutcome::Lost)
					++observed.lost;
				if (event.work.outcome == renderer::WorkReportOutcome::Completed)
					++observed.completed;
			}
			return true;
		}};
	FLOWUI_CHECK(service->collectWorkReports({128}, sink));
	FLOWUI_CHECK(lostReports == 1 && completedReports == 0);
	FLOWUI_CHECK(!app.pollEvents());
	FLOWUI_CHECK(test::requireValue(app.shouldClose(app.mainWindowId())) &&
				 test::requireValue(app.shouldClose(secondary)));
	FLOWUI_CHECK(!app.beginFrame(secondary));
	FLOWUI_CHECK(!service->drainDomain());
	FLOWUI_CHECK(!service->traces().back()->completed);
	FLOWUI_CHECK(service->collectWorkReports({128}, sink));
	FLOWUI_CHECK(lostReports == 1 && completedReports == 0);
}

void verifyDeferredHostDecisions() {
	AppConfig configuration;
	configuration.window.width = 160;
	configuration.window.height = 100;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	const auto cleanupBefore = service->acquisitionCleanupCount();
	service->setNextAcquisitionState(renderer::FrameAcquisitionState::Pending);
	drawWindow(app, app.mainWindowId());
	FLOWUI_CHECK(service->traces().empty() &&
				 service->acquisitionCleanupCount() == cleanupBefore + 1);
	service->setNextAcquisitionState(renderer::FrameAcquisitionState::Skipped);
	drawWindow(app, app.mainWindowId());
	FLOWUI_CHECK(service->traces().empty() &&
				 service->acquisitionCleanupCount() == cleanupBefore + 1);
	service->deferNextPresentation();
	drawWindow(app, app.mainWindowId());
	FLOWUI_CHECK(service->pendingPresentationCount() == 1 && service->traces().size() == 1);
	FLOWUI_CHECK(!service->traces().back()->completed && !service->traces().back()->presented);
	auto* window = service->windowForTesting(app.mainWindowId());
	FLOWUI_CHECK(window);
	FLOWUI_CHECK(
		!service->releaseWindow(*window, app.mainWindowId(), window->lastSubmissionSerial));
	FLOWUI_CHECK(!service->requestTargetConfiguration(*window, app.mainWindowId(),
													  configuration.window, configuration.renderer,
													  {200, 120}, window->lastSubmissionSerial));
	service->advanceCompletions();
	requireOperation(app.pollEvents());
	FLOWUI_CHECK(service->traces().back()->completed && !service->traces().back()->presented);
	FLOWUI_CHECK(service->pendingPresentationCount() == 1);
	const auto nativeComplete = test::requireValue(app.rendererDiagnostics());
	FLOWUI_CHECK(nativeComplete.acceptedSubmissionCount == nativeComplete.completedSubmissionCount);
	service->advancePresentations();
	requireOperation(app.pollEvents());
	FLOWUI_CHECK(service->pendingPresentationCount() == 0 && service->traces().back()->presented);
	const auto hostComplete = test::requireValue(app.rendererDiagnostics());
	FLOWUI_CHECK(hostComplete.completedSubmissionCount == nativeComplete.completedSubmissionCount);
	FLOWUI_CHECK(hostComplete.lastEventSequence > nativeComplete.lastEventSequence);
}
void verifyNamedResourceWindowState() {
	AppConfig configuration;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	uint32_t missingEvents = 0;
	configuration.errors.observer.sink = {
		.userData = &missingEvents,
		.callback =
			[](void* context, const ErrorEventView& event) noexcept {
				if (event.error.code == ErrorCode::ResourceNotFound)
					++*static_cast<uint32_t*>(context);
			},
	};
	auto app = test::requireValue(makeApplication(configuration));
#if FLOWUI_INCLUDE_ICON_MANAGER
	recording::verifySameNameAcrossResourceDomains(app);
#endif
	recording::verifyNamedInputFieldResources(app, missingEvents);
	recording::verifyNamedShortcutResources(app);
}
struct ViewportInputTestElement {
	struct Parameters {
		ViewPortManager* viewports = nullptr;
		CommonViewportHandle<std::monostate> viewport{};
		std::optional<ViewportPointerEvent>* latest = nullptr;
	};
	static constexpr auto definitionId = DefinitionID("recording.viewport-input");

	static void buildElement(ElementBuildContext<ViewportInputTestElement>& context) {
		const auto id = context.clayID();
		const auto input = test::requireValue(context.params.viewports->input(context.params.viewport, id));
		if (context.params.latest && !input.events.empty())
			*context.params.latest = input.events.back();
		Clay_ElementDeclaration image{};
		image.layout.sizing = {CLAY_SIZING_FIXED(64), CLAY_SIZING_FIXED(48)};
		image.image.imageData = test::requireValue(context.uiManager.imageData(
			context.params.viewport, id, ViewportPresentation{.fit = TextureFitMode::Stretch}));
		CLAY(id, image) {}
	}
};
inline constexpr ViewportInputTestElement viewportInputTestElement{};

void verifyTypedViewportPresentedInput() {
	AppConfig configuration;
	configuration.window.width = 200;
	configuration.window.height = 140;
	configuration.renderer.framesInFlight = 1;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto& viewports = test::requireValue(app.viewPorts()).get();
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	auto* host = static_cast<recording::RecordingWindowState*>(
		test::requireValue(app.nativeWindowHandle()));
	std::optional<ViewportPointerState> renderPointer;
	std::optional<ViewportPointerEvent> authorEvent;
	std::optional<ViewportPointerEvent> renderEvent;
	auto render = [&](ViewportContext& context, const std::monostate&) noexcept
		-> Result<std::array<ViewportPrimitive, 1>> {
		if (!context.pointers().empty())
			renderPointer = context.pointers().front();
		if (!context.pointerEvents().empty())
			renderEvent = context.pointerEvents().back();
		return std::array<ViewportPrimitive, 1>{ViewportSolid{.placement = {.bounds = {0, 0, 1, 1}}}};
	};
	const auto producer = test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<std::monostate, decltype(render)>{
			.settings = {.camera = {.center = {32, 24}}, .fixedPixelExtent = {64, 48},
				.sizingPolicy = ViewportSizingPolicy::FixedPixels},
			.key = "recording.viewport-input", .render = std::move(render)}));
	const auto prepare = [&] {
		service->advanceCompletions();
		requireOperation(app.pollEvents());
		authorEvent.reset();
		renderEvent.reset();
		renderPointer.reset();
		requireOperation(app.beginFrame());
		auto& ui = test::requireValue(app.ui()).get();
		ui.createElement(viewportInputTestElement, "interactive-viewport")
			.setParameters(ViewportInputTestElement::Parameters{&viewports, producer, &authorEvent}).draw();
		requireOperation(app.endFrame());
	};
	prepare();
	requireOperation(app.drawFrame());
	FLOWUI_CHECK(!authorEvent && !renderEvent);

	requireOperation(host->queueInputForTest(PointerMoveEvent{.x = 20, .y = 16}));
	requireOperation(host->queueInputForTest(PointerButtonEvent{.pressed = true}));
	requireOperation(viewports.setCamera(producer, ViewportCamera{.center = {132, 24}}));
	prepare();
	FLOWUI_CHECK(authorEvent && authorEvent->kind == ViewportPointerEventKind::Press);
	FLOWUI_CHECK(authorEvent->presentedPosition && authorEvent->presentedPosition->world == Point2D{20, 16});
	FLOWUI_CHECK(renderEvent && renderEvent->sequence == authorEvent->sequence);
	FLOWUI_CHECK(renderPointer && renderPointer->candidatePosition &&
				 renderPointer->candidatePosition->world == Point2D{120, 16});
	const auto pressedSequence = authorEvent->sequence;
	recording::rejectNextRecordingForTest();
	const auto rejected = app.drawFrame();
	FLOWUI_CHECK(!rejected && rejected.error().code == ErrorCode::ViewportRecordingFailed);

	requireOperation(host->queueInputForTest(PointerMoveEvent{.x = 100, .y = 16}));
	requireOperation(host->queueInputForTest(PointerButtonEvent{}));
	prepare();
	FLOWUI_CHECK(authorEvent && authorEvent->kind == ViewportPointerEventKind::Release);
	FLOWUI_CHECK(authorEvent->sequence > pressedSequence && authorEvent->presentedPosition);
	FLOWUI_CHECK(authorEvent->presentedPosition->world == Point2D{100, 16} &&
				 !authorEvent->presentedPosition->inside);
	requireOperation(app.drawFrame());

	requireOperation(host->queueInputForTest(PointerMoveEvent{.x = 20, .y = 16}));
	requireOperation(host->queueInputForTest(PointerButtonEvent{.pressed = true}));
	prepare();
	FLOWUI_CHECK(authorEvent && authorEvent->presentedPosition &&
				 authorEvent->presentedPosition->world == Point2D{120, 16});
	requireOperation(app.drawFrame());
}

void verifyTypedViewportOccurrenceFits() {
	AppConfig configuration;
	configuration.window.width = 360;
	configuration.window.height = 140;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto& viewports = test::requireValue(app.viewPorts()).get();
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	auto* host = static_cast<recording::RecordingWindowState*>(test::requireValue(app.nativeWindowHandle()));
	constexpr std::array fits{TextureFitMode::Stretch, TextureFitMode::Contain,
		TextureFitMode::Cover, TextureFitMode::None};
	constexpr std::array<std::string_view, 4> names{
		"recording/fit-stretch", "recording/fit-contain", "recording/fit-cover", "recording/fit-none"};
	std::array<Clay_ElementId, fits.size()> ids{};
	std::array<ViewportImageOccurrence, fits.size()> measured{};
	std::array<ViewportPointerEvent, fits.size()> presses{};
	size_t measuredCount = 0;
	size_t pressCount = 0;
	auto render = [&](ViewportContext& context, const std::monostate&) noexcept
		-> Result<std::array<ViewportPrimitive, 1>> {
		measuredCount = context.occurrences().size();
		if (measuredCount == measured.size())
			std::ranges::copy(context.occurrences(), measured.begin());
		for (const auto& event : context.pointerEvents()) {
			if (event.kind != ViewportPointerEventKind::Press)
				continue;
			if (pressCount < presses.size())
				presses[pressCount] = event;
			++pressCount;
		}
		return std::array<ViewportPrimitive, 1>{ViewportSolid{.placement = {.bounds = {0, 0, 1, 1}}}};
	};
	const auto producer = test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<std::monostate, decltype(render)>{
			.settings = {.camera = {.center = {64, 32}}, .fixedPixelExtent = {128, 64},
				.sizingPolicy = ViewportSizingPolicy::FixedPixels},
			.key = "recording.viewport-fits", .render = std::move(render)}));
	const auto frame = [&] {
		service->advanceCompletions();
		requireOperation(app.pollEvents());
		requireOperation(app.beginFrame());
		auto& ui = test::requireValue(app.ui()).get();
		Clay_ElementDeclaration row{};
		row.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
		row.layout.sizing = {CLAY_SIZING_FIXED(320), CLAY_SIZING_FIXED(48)};
		const auto declare = [&](size_t index) {
			ids[index] = ui.toClaySID(names[index]);
			Clay_ElementDeclaration image{};
			image.layout.sizing = {CLAY_SIZING_FIXED(80), CLAY_SIZING_FIXED(48)};
			image.image.imageData = test::requireValue(ui.imageData(producer, ids[index],
				ViewportPresentation{.fit = fits[index]}));
			CLAY(ids[index], image) {}
		};
		CLAY(ui.toClaySID("recording/fit-row"), row) {
			for (size_t index = 0; index + 1 < fits.size(); ++index)
				declare(index);
			Clay_ElementDeclaration clipped{};
			clipped.clip = {.horizontal = true, .vertical = true};
			clipped.layout.sizing = {CLAY_SIZING_FIXED(60), CLAY_SIZING_FIXED(48)};
			CLAY(ui.toClaySID("recording/fit-clip"), clipped) { declare(fits.size() - 1); }
		}
		requireOperation(app.endFrame());
		requireOperation(app.drawFrame());
	};
	frame();
	FLOWUI_CHECK(measuredCount == measured.size());
	FLOWUI_CHECK(measured[3].bounds.width == 80 && measured[3].clip.width == 60);
	const auto visibleTrace = std::find_if(service->traces().rbegin(), service->traces().rend(),
		[](const auto& trace) { return !trace->offscreen; });
	FLOWUI_CHECK(visibleTrace != service->traces().rend());
	std::optional<uint32_t> imageResource;
	size_t imageCount = 0;
	for (const auto& primitive : (*visibleTrace)->primitives) {
		if (primitive.kind != detail::render::PrimitiveKind::Image)
			continue;
		FLOWUI_CHECK(primitive.resourceIndex < (*visibleTrace)->resources.size());
		if (!imageResource)
			imageResource = primitive.resourceIndex;
		FLOWUI_CHECK(primitive.resourceIndex == *imageResource);
		++imageCount;
	}
	FLOWUI_CHECK(imageCount == fits.size());
	const auto click = [&](float horizontal, float vertical) {
		requireOperation(host->queueInputForTest(PointerMoveEvent{.x = horizontal, .y = vertical}));
		requireOperation(host->queueInputForTest(PointerButtonEvent{.pressed = true}));
		requireOperation(host->queueInputForTest(PointerButtonEvent{}));
	};
	for (size_t index = 0; index < fits.size(); ++index)
		click(measured[index].bounds.x + 20, measured[index].bounds.y + 16);
	click(measured[1].bounds.x + 20, measured[1].bounds.y + 2); // Contain letterbox.
	click(measured[3].bounds.x + 70, measured[3].bounds.y + 16); // Clipped None occurrence.
	frame();
	FLOWUI_CHECK(pressCount == presses.size());
	constexpr std::array expected{Point2D{32, 64.0f / 3}, Point2D{32, 19.2f},
		Point2D{112.0f / 3, 64.0f / 3}, Point2D{44, 24}};
	for (size_t index = 0; index < fits.size(); ++index) {
		const auto& incoming = presses[index];
		FLOWUI_CHECK(incoming.occurrence == ids[index].id && incoming.presentedPosition &&
			incoming.presentedPosition->inside && measured[index].fit == fits[index]);
		const auto mapped = incoming.presentedPosition->world;
		FLOWUI_CHECK(std::fabs(mapped.x - expected[index].x) < 0.001f &&
			std::fabs(mapped.y - expected[index].y) < 0.001f);
	}
}

struct TypedCanvasPayload {
	std::unique_ptr<int> offset{};
};

struct TypedCanvasMirrorElement {
	struct Parameters {
		CommonViewportHandle<TypedCanvasPayload> viewport{};
	};
	static constexpr auto definitionId = DefinitionID("recording.typed-canvas-mirror");
	static void buildElement(ElementBuildContext<TypedCanvasMirrorElement>& context) {
		const auto id = context.clayID();
		Clay_ElementDeclaration image{};
		image.layout.sizing = {CLAY_SIZING_FIXED(96), CLAY_SIZING_FIXED(72)};
		image.image.imageData = test::requireValue(context.uiManager.imageData(
			context.params.viewport, id, ViewportPresentation{.fit = TextureFitMode::Cover}));
		CLAY(id, image) {}
	}
};
inline constexpr TypedCanvasMirrorElement typedCanvasMirror{};

struct TypedCanvasHomeElement {
	struct State { int offset = 80; };
	struct Parameters { CommonViewportHandle<TypedCanvasPayload> viewport{}; };
	static constexpr auto definitionId = DefinitionID("recording.typed-canvas-home");
	static void buildElement(ElementBuildContext<TypedCanvasHomeElement>& context) {
		const auto id = context.clayID();
		auto& state = context.state();
		Clay_ElementDeclaration image{};
		image.layout.sizing = {CLAY_SIZING_FIXED(128), CLAY_SIZING_FIXED(48)};
		image.image.imageData = test::requireValue(context.uiManager.imageData(
			context.params.viewport, TypedCanvasPayload{std::make_unique<int>(state.offset)}, id));
		++state.offset;
		CLAY(id, image) {}
	}
};
inline constexpr TypedCanvasHomeElement typedCanvasHome{};

void verifyTypedViewportFrameBinding() {
	AppConfig configuration;
	constexpr size_t frameScratchCapacity = 128 * 1024;
	configuration.memoryCapacityProfile.storage.transientBytesPerFramePerWindow = frameScratchCapacity;
	configuration.errors.policy.transientCapacity = StorageCapacityPolicy::RejectOperation;
	configuration.renderer.framesInFlight = 1;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto application = test::requireValue(makeApplication(configuration));
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	const auto progress = [&] {
		service->advanceCompletions();
		requireOperation(application.pollEvents());
	};
	auto& viewports = test::requireValue(application.viewPorts()).get();
	PixelExtent observedExtent{};
	ViewportRect observedWorld{};
	unsigned int calls = 0;
	int observedOffset = 0;
	size_t observedOccurrences = 0;
	std::array<uint32_t, 3> observedPaintOrder{};
	auto render = [&, markerWidth = std::make_unique<int>(16)](
		ViewportContext& context, const TypedCanvasPayload& payload) noexcept
		-> Result<std::array<ViewportPrimitive, 1>> {
		++calls;
		observedExtent = context.surfaceExtent();
		observedWorld = context.worldSpaceBounds();
		observedOffset = *payload.offset;
		observedOccurrences = context.occurrences().size();
		if (observedOccurrences == observedPaintOrder.size())
			std::ranges::transform(context.occurrences(), observedPaintOrder.begin(),
				&ViewportImageOccurrence::occurrence);
		return std::array<ViewportPrimitive, 1>{ViewportSolid{
			.placement = {.bounds = {static_cast<float>(observedOffset), 10,
									 static_cast<float>(*markerWidth), 16},
						  .space = ViewportSpace::SurfacePixels}}};
	};
	const auto producer = test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<TypedCanvasPayload, decltype(render)>{
			.settings = {.resizeHysteresisPixels = 12},
			.key = "recording.typed-canvas", .render = std::move(render)}));
	const auto buildMirror = [&](UiManager& ui) {
		const auto branchId = ui.toClaySID("recording/mirror-branch");
		CLAY(branchId, {}) {
			ui.createElement(typedCanvasMirror, "mirror")
				.setParameters(TypedCanvasMirrorElement::Parameters{producer}).draw();
		}
	};
	const auto declareHome = [&](UiManager& ui, std::string_view name, TypedCanvasPayload&& payload,
		int16_t paintLayer = 0) {
		const auto id = ui.toClaySID(name);
		Clay_ElementDeclaration image{};
		image.layout.sizing = {CLAY_SIZING_FIXED(128), CLAY_SIZING_FIXED(48)};
		if (paintLayer != 0) {
			image.floating.attachTo = CLAY_ATTACH_TO_ROOT;
			image.floating.zIndex = paintLayer;
		}
		image.image.imageData = test::requireValue(ui.imageData(producer, std::move(payload), id));
		CLAY(id, image) {}
		return id;
	};

	auto& ui = test::requireValue(application.ui()).get();
	const Clay_ElementId inactiveOccurrence{.id = 1};
	const auto beforeBegin = ui.imageData(producer, inactiveOccurrence);
	FLOWUI_CHECK(!beforeBegin && beforeBegin.error().code == ErrorCode::FramePhaseViolation);
	progress();
	requireOperation(application.beginFrame());
	buildMirror(ui);
	requireOperation(viewports.setCamera(producer, ViewportCamera{.zoom = 2}));
	requireOperation(viewports.setClearColor(producer, {0.1f, 0.2f, 0.3f, 1.0f}));
	TypedCanvasPayload first{std::make_unique<int>(11)};
	TypedCanvasPayload competing{std::make_unique<int>(22)};
	const auto firstId = declareHome(ui, "recording/home", std::move(first), 2);
	const auto competingId = declareHome(ui, "recording/competing-home", std::move(competing), 1);
	TypedCanvasPayload third{std::make_unique<int>(23)};
	requireOperation(ui.supplyPayload(producer, std::move(third)));
	FLOWUI_CHECK(calls == 0 && !first.offset && competing.offset && *competing.offset == 22);
	FLOWUI_CHECK(third.offset && *third.offset == 23);
#if FLOW_UI_DEV_MODE
	if constexpr (devSystems::compiledDevErrorLevel() >= devSystems::DevErrorCaptureLevel::Causal) {
		constexpr auto duplicate = devSystems::makeDevErrorBreadcrumb("flowui.viewport.payload.duplicate");
		auto& errors = test::requireValue(application.devMonitoring()).get().errors();
		const auto breadcrumbs = errors.drainBreadcrumbs();
		const auto diagnostic = std::ranges::find(breadcrumbs, duplicate.id,
			&devSystems::DevErrorBreadcrumb::descriptorId);
		FLOWUI_CHECK(diagnostic != breadcrumbs.end() && diagnostic->primaryValue == firstId.id &&
			diagnostic->secondaryValue == competingId.id);
		FLOWUI_CHECK(std::ranges::count(breadcrumbs, duplicate.id,
			&devSystems::DevErrorBreadcrumb::descriptorId) == 1);
	}
#endif
	requireOperation(application.endFrame());
	FLOWUI_CHECK(calls == 1 && observedOffset == 11 && observedOccurrences == 3);
	FLOWUI_CHECK(observedPaintOrder[1] == competingId.id && observedPaintOrder[2] == firstId.id);
	FLOWUI_CHECK(observedExtent == PixelExtent(128, 72));
	FLOWUI_CHECK(observedWorld.width == 64 && observedWorld.height == 36);
	const auto afterEnd = ui.imageData(producer, inactiveOccurrence);
	FLOWUI_CHECK(!afterEnd && afterEnd.error().code == ErrorCode::FramePhaseViolation);
	requireOperation(application.drawFrame());

	progress();
	requireOperation(application.beginFrame());
	buildMirror(ui);
	const auto imagesCreated = service->resourceOps().counters().created[static_cast<size_t>(recording::Family::Image)];
	const auto missing = application.endFrame();
	FLOWUI_CHECK(!missing && missing.error().code == ErrorCode::ViewportPayloadMissing);
	FLOWUI_CHECK(missing.error().subject == producer.key().value &&
		missing.error().auxiliary == application.mainWindowId());
	FLOWUI_CHECK(service->resourceOps().counters().created[static_cast<size_t>(recording::Family::Image)] ==
		imagesCreated);
	FLOWUI_CHECK(calls == 1);

	requireOperation(application.beginFrame());
	const auto emptyId = ui.toClaySID("recording/zero-viewport-image");
	Clay_ElementDeclaration emptyImage{};
	emptyImage.layout.sizing = {CLAY_SIZING_FIXED(0), CLAY_SIZING_FIXED(0)};
	emptyImage.image.imageData = test::requireValue(ui.imageData(producer, emptyId));
	CLAY(emptyId, emptyImage) {}
	requireOperation(application.endFrame());
	requireOperation(application.drawFrame());
	FLOWUI_CHECK(calls == 1);

	progress();
	requireOperation(application.beginFrame());
	const auto plainId = ui.toClaySID("recording/plain-viewport-image");
	Clay_ElementDeclaration plainImage{};
	plainImage.layout.sizing = {CLAY_SIZING_FIXED(128), CLAY_SIZING_FIXED(48)};
	const auto plainFacade = test::requireValue(viewports.getViewPort(producer.key()));
	plainImage.image.imageData = ui.imageData(plainFacade->textureRef());
	requireOperation(ui.supplyPayload(producer, TypedCanvasPayload{std::make_unique<int>(31)}));
	CLAY(plainId, plainImage) {}
	buildMirror(ui);
	requireOperation(application.endFrame());
	requireOperation(application.drawFrame());
	FLOWUI_CHECK(calls == 2 && observedOffset == 31 && observedOccurrences == 1);

	progress();
	requireOperation(application.beginFrame());
	const auto culledId = ui.toClaySID("recording/culled-home");
	const auto culled = ui.imageData(producer, TypedCanvasPayload{std::make_unique<int>(41)}, culledId);
	FLOWUI_CHECK(culled);
	buildMirror(ui);
	requireOperation(application.endFrame());
	FLOWUI_CHECK(calls == 3 && observedOffset == 41 && observedOccurrences == 1);
	requireOperation(application.drawFrame());

	progress();
	requireOperation(application.beginFrame());
	const auto expectedId = ui.toClaySID("recording/expected-image");
	const auto wrongId = ui.toClaySID("recording/wrong-image");
	Clay_ElementDeclaration wrong{};
	wrong.layout.sizing = {CLAY_SIZING_FIXED(96), CLAY_SIZING_FIXED(72)};
	wrong.image.imageData = test::requireValue(ui.imageData(
		producer, TypedCanvasPayload{std::make_unique<int>(51)}, expectedId));
	CLAY(wrongId, wrong) {}
	const auto mismatched = application.endFrame();
	FLOWUI_CHECK(!mismatched && mismatched.error().code == ErrorCode::ViewportConfigurationInvalid);
	FLOWUI_CHECK(calls == 3);

	requireOperation(application.beginFrame());
	const auto duplicateOccurrence = ui.toClaySID("recording/duplicate-image");
	FLOWUI_CHECK(ui.imageData(producer, duplicateOccurrence) && ui.imageData(producer, duplicateOccurrence));
	const auto duplicateDeclaration = application.endFrame();
	FLOWUI_CHECK(!duplicateDeclaration && duplicateDeclaration.error().code == ErrorCode::ViewportConfigurationInvalid);
	FLOWUI_CHECK(calls == 3);

	const auto facade = test::requireValue(viewports.getViewPort(producer.key()));
	FLOWUI_CHECK(facade);
	const auto accepted = facade->metrics();
	progress();
	requireOperation(application.beginFrame());
	const auto resizeId = ui.toClaySID("recording/resize-home");
	Clay_ElementDeclaration resize{};
	resize.layout.sizing = {CLAY_SIZING_FIXED(176), CLAY_SIZING_FIXED(112)};
	resize.image.imageData = test::requireValue(ui.imageData(
		producer, TypedCanvasPayload{std::make_unique<int>(61)}, resizeId));
	CLAY(resizeId, resize) {}
	service->resourceOps().setFailureCountdown(1);
	const auto failedResize = application.endFrame();
	FLOWUI_CHECK(!failedResize && failedResize.error().code == ErrorCode::AllocationFailed);
	FLOWUI_CHECK(calls == 3 && facade->metrics().targetGeneration == accepted.targetGeneration &&
		facade->getSize() == accepted.pixelExtent);

	progress();
	requireOperation(application.beginFrame());
	declareHome(ui, "recording/home", TypedCanvasPayload{std::make_unique<int>(71)});
	const auto hiddenTicket = test::requireValue(viewports.requestProduction(
		producer, TypedCanvasPayload{std::make_unique<int>(72)}, PixelExtent{64, 32}));
	requireOperation(application.endFrame());
	FLOWUI_CHECK(calls == 4 && observedOffset == 71 && observedOccurrences == 1);
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(hiddenTicket)).state == ViewportProductionState::Pending);
	requireOperation(application.drawFrame());
	progress();
	FLOWUI_CHECK(calls == 5 && observedOffset == 72 && observedOccurrences == 0);
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(hiddenTicket)).state == ViewportProductionState::Accepted);
	progress();
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(hiddenTicket)).state == ViewportProductionState::Completed);
	FLOWUI_CHECK(viewports.releaseProduction(hiddenTicket));

	requireOperation(application.beginFrame());
	const auto exhaustedId = ui.toClaySID("recording/exhausted-frame-image");
	const std::string arenaBlock(sizeof(TextureRef) - 1, 'x');
	bool scratchExhausted = false;
	for (size_t blockIndex = 0; blockIndex <= frameScratchCapacity / sizeof(TextureRef); ++blockIndex) {
		try {
			const auto block = ui.toClayString(arenaBlock);
			FLOWUI_CHECK(block.length == static_cast<int32_t>(arenaBlock.size()));
		} catch (const FlowUiException& failure) {
			FLOWUI_CHECK(failure.error().code == ErrorCode::StorageCapacityExceeded);
			scratchExhausted = true;
			break;
		}
	}
	FLOWUI_CHECK(scratchExhausted);
	TypedCanvasPayload unaffected{std::make_unique<int>(73)};
	const auto blockedImage = ui.imageData(producer, std::move(unaffected), exhaustedId);
	FLOWUI_CHECK(!blockedImage && blockedImage.error().code == ErrorCode::StorageCapacityExceeded &&
		unaffected.offset && *unaffected.offset == 73);
	const auto exhaustedFrame = application.endFrame();
	FLOWUI_CHECK(!exhaustedFrame && exhaustedFrame.error().code == ErrorCode::StorageCapacityExceeded);
	FLOWUI_CHECK(calls == 5);

	const auto buildStateHome = [&] {
		CLAY(ui.toClaySID("recording/home-outer"), {}) {
			CLAY(ui.toClaySID("recording/home-inner"), {}) {
				ui.createElement(typedCanvasHome, "home").setParameters({producer}).draw();
			}
		}
	};
	const auto buildRawMirror = [&](float width) {
		const auto id = ui.toClaySID("recording/raw-mirror");
		Clay_ElementDeclaration image{};
		image.layout.sizing = {CLAY_SIZING_FIXED(width), CLAY_SIZING_FIXED(72)};
		image.image.imageData = test::requireValue(ui.imageData(producer, id));
		CLAY(id, image) {}
	};
	const std::array rawWidths{96.0f, 132.0f, 145.0f};
	const std::array<uint32_t, 3> outputWidths{128, 128, 152};
	uint64_t firstGeneration = 0;
	for (size_t frameIndex = 0; frameIndex < rawWidths.size(); ++frameIndex) {
		progress();
		requireOperation(application.beginFrame());
		if (frameIndex == 1) {
			buildStateHome();
			buildRawMirror(rawWidths[frameIndex]);
		} else {
			buildRawMirror(rawWidths[frameIndex]);
			buildStateHome();
		}
		const auto previousCalls = calls;
		requireOperation(application.endFrame());
		FLOWUI_CHECK(calls == previousCalls + 1 && observedOccurrences == 2 &&
			observedOffset == 80 + static_cast<int>(frameIndex));
		FLOWUI_CHECK(observedExtent == PixelExtent(outputWidths[frameIndex], 72));
		requireOperation(application.drawFrame());
		if (frameIndex == 0)
			firstGeneration = facade->metrics().targetGeneration;
		else
			FLOWUI_CHECK((facade->metrics().targetGeneration == firstGeneration) == (frameIndex == 1));
	}

	const auto secondary = test::requireValue(application.createWindow(WindowConfigOverrides{.width = 160, .height = 120}));
	requireOperation(application.beginFrame(secondary));
	auto& otherUi = test::requireValue(application.ui(secondary)).get();
	const auto foreign = otherUi.imageData(producer, otherUi.toClaySID("recording/foreign-viewport"));
	FLOWUI_CHECK(!foreign && foreign.error().code == ErrorCode::ResourceHandleInvalid);
	const auto rejectedWindow = application.endFrame(secondary);
	FLOWUI_CHECK(!rejectedWindow && rejectedWindow.error().code == ErrorCode::ResourceHandleInvalid);
	const auto wrongType = viewports.getCommon<std::monostate>(producer.key());
	FLOWUI_CHECK(!wrongType && wrongType.error().code == ErrorCode::ResourceHandleInvalid);
	const auto duplicateKey = viewports.create(producer.key());
	FLOWUI_CHECK(!duplicateKey && duplicateKey.error().code == ErrorCode::ViewportKeyCollision);
	FLOWUI_CHECK(viewports.remove(producer));
	const auto replacement = test::requireValue(viewports.registerCommon(CommonViewportDefinition<>{
		.key = "recording.typed-canvas",
		.render = [](ViewportContext& context, const std::monostate&) noexcept
			-> Result<std::span<const ViewportPrimitive>> { return context.buffer().finish(); }}));
	FLOWUI_CHECK(producer.imageSource().producer != replacement.imageSource().producer);
	const auto stale = viewports.setCamera(producer, ViewportCamera{.zoom = 3});
	FLOWUI_CHECK(!stale && stale.error().code == ErrorCode::ResourceHandleInvalid);

	const auto rendererExtent = service->viewportCapabilities().maximumExtent;
	CommonViewportDefinition<> fixed{
		.settings = {.fixedPixelExtent = {rendererExtent.width + 1, 8},
			.sizingPolicy = ViewportSizingPolicy::FixedPixels},
		.key = "recording.typed-extent-limit",
		.render = [](ViewportContext& context, const std::monostate&) noexcept
			-> Result<std::span<const ViewportPrimitive>> { return context.buffer().finish(); }};
	const auto rejectedExtent = viewports.registerCommon(CommonViewportDefinition<>{fixed});
	FLOWUI_CHECK(!rejectedExtent && rejectedExtent.error().code == ErrorCode::ViewportConfigurationInvalid);
	FLOWUI_CHECK(!test::requireValue(viewports.getViewPort(fixed.key)));
	fixed.settings.limitPolicy = ViewportLimitPolicy::ClampToCapabilities;
	const auto clamped = test::requireValue(viewports.registerCommon(std::move(fixed)));
	const auto clampedFacade = test::requireValue(viewports.getViewPort(clamped.key()));
	FLOWUI_CHECK(clampedFacade->getSize() == PixelExtent(rendererExtent.width, 8));
}
struct TypedPayloadProbe {
	uint32_t copies = 0;
	uint32_t copiedValuesDestroyed = 0;
	bool throwOnCopy = false;
	bool throwOnMove = false;
};

struct alignas(128) TypedAlignedPayload {
	TypedPayloadProbe& probe;
	int value;
	bool copy = false;

	TypedAlignedPayload(TypedPayloadProbe& counter, int input) noexcept : probe(counter), value(input) {}
	TypedAlignedPayload(const TypedAlignedPayload& other)
		: probe(other.probe), value(other.value), copy(true) {
		if (probe.throwOnCopy)
			throw std::bad_alloc{};
		++probe.copies;
	}
	TypedAlignedPayload(TypedAlignedPayload&& other) noexcept(false)
		: probe(other.probe), value(other.value), copy(true) {
		if (probe.throwOnMove)
			throw std::bad_alloc{};
		++probe.copies;
	}
	~TypedAlignedPayload() noexcept {
		if (copy)
			++probe.copiedValuesDestroyed;
	}
};

struct TypedPrimitiveOwner {
	std::unique_ptr<std::array<ViewportPrimitive, 1>> primitives;

	[[nodiscard]] const ViewportPrimitive* begin() const noexcept { return primitives->begin(); }
	[[nodiscard]] const ViewportPrimitive* end() const noexcept { return primitives->end(); }
	[[nodiscard]] const ViewportPrimitive* data() const noexcept { return begin(); }
	[[nodiscard]] size_t size() const noexcept { return primitives->size(); }
};

struct ThrowingViewportData : TypedPrimitiveOwner {
	[[nodiscard]] const ViewportPrimitive* data() const { return begin(); }
};

struct ThrowingViewportSize : TypedPrimitiveOwner {
	[[nodiscard]] size_t size() const { return primitives->size(); }
};

struct ThrowingViewportDestruction : TypedPrimitiveOwner {
	~ThrowingViewportDestruction() noexcept(false) = default;
};

static_assert(renderer::ViewportContiguousOutput<std::span<const ViewportPrimitive>>);
static_assert(renderer::ViewportContiguousOutput<std::array<ViewportPrimitive, 1>>);
static_assert(renderer::ViewportContiguousOutput<std::vector<ViewportPrimitive>>);
static_assert(renderer::ViewportContiguousOutput<TypedPrimitiveOwner>);
static_assert(!renderer::ViewportContiguousOutput<ThrowingViewportData>);
static_assert(!renderer::ViewportContiguousOutput<ThrowingViewportSize>);
static_assert(!renderer::ViewportContiguousOutput<ThrowingViewportDestruction>);

void verifyTypedVisibleGraphAndPayloadFailures() {
	AppConfig configuration;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto& viewports = test::requireValue(app.viewPorts()).get();
	TypedPayloadProbe probe{};
	TypedAlignedPayload input{probe, 45};
	const auto nullCallback = viewports.registerCommon(CommonViewportDefinition<TypedAlignedPayload>{
		.key = "typed.visible.null"});
	FLOWUI_CHECK(!nullCallback && nullCallback.error().code == ErrorCode::ViewportConfigurationInvalid);
	FLOWUI_CHECK(!test::requireValue(viewports.contains("typed.visible.null")));
	uint32_t sourceCalls = 0;
	uint32_t consumerCalls = 0;
	uint32_t siblingCalls = 0;
	uint32_t rootCalls = 0;
	PixelExtent sourceExtent{};
	bool aligned = false;
	bool mutationRejected = false;
	int observed = 0;
	CommonViewportHandle<TypedAlignedPayload> source{};
	std::vector<ViewportPrimitive> sourcePrimitives{ViewportSolid{.placement = {.bounds = {0, 0, 4, 4}}}};
	auto renderSource = [&, primitives = std::move(sourcePrimitives)](
		ViewportContext& context, const TypedAlignedPayload& payload) mutable noexcept
		-> Result<std::vector<ViewportPrimitive>> {
		++sourceCalls;
		observed = payload.value;
		sourceExtent = context.surfaceExtent();
		const auto mutation = viewports.setCamera(source, ViewportCamera{.zoom = 2});
		mutationRejected = !mutation && mutation.error().code == ErrorCode::FramePhaseViolation;
		return std::move(primitives);
	};
	source = test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<TypedAlignedPayload, decltype(renderSource)>{
			.key = ResourceKey::fromName(std::string{"typed.visible.source"}), .render = std::move(renderSource)}));
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(source.key().debugName == "typed.visible.source");
#endif
	TypedPrimitiveOwner output{std::make_unique<std::array<ViewportPrimitive, 1>>()};
	auto renderConsumer = [&, output = std::move(output)](
		ViewportContext& context, const TypedAlignedPayload& payload) mutable noexcept
		-> Result<TypedPrimitiveOwner> {
		++consumerCalls;
		aligned = (reinterpret_cast<std::uintptr_t>(std::addressof(payload)) % alignof(TypedAlignedPayload)) == 0;
		if (sourceCalls != consumerCalls || observed != 45 || payload.value != 31)
			return unexpectedError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportPrepare));
		const auto sampled = context.resources().useViewport(source.imageSource());
		if (!sampled)
			return unexpectedError(sampled.error());
		output.primitives->front() = ViewportTexturedSolid{
			.image = *sampled, .placement = {.bounds = {0, 0, 8, 8}}};
		return std::move(output);
	};
	const std::array inputs{source.imageSource()};
	const auto consumer = test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<TypedAlignedPayload, decltype(renderConsumer)>{
			.settings = {.inputs = {inputs}}, .key = "typed.visible.consumer",
			.render = std::move(renderConsumer)}));
	auto renderSibling = [&](ViewportContext& context, const std::monostate&) noexcept
		-> Result<std::array<ViewportPrimitive, 1>> {
		++siblingCalls;
		if (sourceCalls != siblingCalls)
			return unexpectedError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportPrepare));
		const auto sampled = context.resources().useViewport(source.imageSource());
		if (!sampled)
			return unexpectedError(sampled.error());
		return std::array<ViewportPrimitive, 1>{ViewportTexturedSolid{
			.image = *sampled, .placement = {.bounds = {0, 0, 8, 8}}}};
	};
	const auto sibling = test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<std::monostate, decltype(renderSibling)>{
			.settings = {.inputs = {inputs}, .fixedPixelExtent = {96, 32},
				.sizingPolicy = ViewportSizingPolicy::FixedPixels},
			.key = "typed.visible.sibling", .render = std::move(renderSibling)}));
	const std::array rootInputs{consumer.imageSource(), sibling.imageSource()};
	auto renderRoot = [&](ViewportContext& context, const std::monostate&) noexcept
		-> Result<std::array<ViewportPrimitive, 2>> {
		++rootCalls;
		if (rootCalls != sourceCalls || rootCalls != consumerCalls || rootCalls != siblingCalls)
			return unexpectedError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportPrepare));
		const auto left = context.resources().useViewport(rootInputs[0]);
		if (!left)
			return unexpectedError(left.error());
		const auto right = context.resources().useViewport(rootInputs[1]);
		if (!right)
			return unexpectedError(right.error());
		return std::array<ViewportPrimitive, 2>{
			ViewportTexturedSolid{.image = *left, .placement = {.bounds = {0, 0, 8, 8}}},
			ViewportTexturedSolid{.image = *right, .placement = {.bounds = {8, 0, 8, 8}}}};
	};
	const auto root = test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<std::monostate, decltype(renderRoot)>{
			.settings = {.inputs = {rootInputs}}, .key = "typed.visible.root", .render = std::move(renderRoot)}));
	const std::array cycleInput{root.imageSource()};
	const auto cycle = viewports.setInputs(source, {cycleInput});
	FLOWUI_CHECK(!cycle && cycle.error().code == ErrorCode::ViewportConfigurationInvalid);
	const std::array selfInput{source.imageSource()};
	const auto self = viewports.setInputs(source, {selfInput});
	FLOWUI_CHECK(!self && self.error().code == ErrorCode::ViewportConfigurationInvalid);
	auto stale = source.imageSource();
	++stale.producer.generation;
	const std::array staleInput{stale};
	const auto staleEdge = viewports.setInputs(root, {staleInput});
	FLOWUI_CHECK(!staleEdge && staleEdge.error().code == ErrorCode::ResourceHandleInvalid);
	const auto secondWindow = test::requireValue(app.createWindow(WindowConfigOverrides{.width = 160, .height = 120}));
	auto& foreignViewports = test::requireValue(app.viewPorts(secondWindow)).get();
	const auto foreignProducer = test::requireValue(foreignViewports.registerCommon(CommonViewportDefinition<>{
		.key = "typed.visible.foreign",
		.render = [](ViewportContext& context, const std::monostate&) noexcept
			-> Result<std::span<const ViewportPrimitive>> { return context.buffer().finish(); }}));
	const std::array foreignInput{foreignProducer.imageSource()};
	const auto foreignEdge = viewports.setInputs(root, {foreignInput});
	FLOWUI_CHECK(!foreignEdge && foreignEdge.error().code == ErrorCode::ViewportConfigurationInvalid);
	auto* sourceFacade = test::requireValue(viewports.getViewPort(source.key()));
	FLOWUI_CHECK(sourceFacade);
	const auto legacyCamera = sourceFacade->setView({});
	const auto legacyCallback = sourceFacade->clearPrepareCallback();
	FLOWUI_CHECK(!legacyCamera && legacyCamera.error().code == ErrorCode::ViewportConfigurationInvalid);
	FLOWUI_CHECK(!legacyCallback && legacyCallback.error().code == ErrorCode::ViewportConfigurationInvalid);
	TypedAlignedPayload consumerInput{probe, 31};
	const auto declareRoot = [&] {
		auto& ui = test::requireValue(app.ui()).get();
		const auto id = ui.toClaySID("typed.visible.image");
		Clay_ElementDeclaration image{};
		image.layout.sizing = {CLAY_SIZING_FIXED(64), CLAY_SIZING_FIXED(64)};
		requireOperation(ui.supplyPayload(consumer, consumerInput));
		image.image.imageData = test::requireValue(ui.imageData(root, id));
		CLAY(id, image) {}
	};

	requireOperation(app.beginFrame());
	declareRoot();
	const auto missing = app.endFrame();
	FLOWUI_CHECK(!missing && missing.error().code == ErrorCode::ViewportPayloadMissing);
	FLOWUI_CHECK(missing.error().subject == source.key().value && sourceCalls == 0 &&
		consumerCalls == 0 && siblingCalls == 0 && rootCalls == 0);
	FLOWUI_CHECK(probe.copies == 1 && probe.copiedValuesDestroyed == 1);

	requireOperation(app.beginFrame());
	auto& ui = test::requireValue(app.ui()).get();
	probe.throwOnCopy = true;
	const auto failedCopy = ui.supplyPayload(source, input);
	FLOWUI_CHECK(!failedCopy && failedCopy.error().code == ErrorCode::AllocationFailed);
	const auto failedFrame = app.endFrame();
	FLOWUI_CHECK(!failedFrame && failedFrame.error().code == ErrorCode::AllocationFailed);
	probe.throwOnCopy = false;
	FLOWUI_CHECK(probe.copies == 1 && probe.copiedValuesDestroyed == 1);

	requireOperation(app.beginFrame());
	probe.throwOnMove = true;
	const auto failedMove = ui.supplyPayload(source, std::move(input));
	FLOWUI_CHECK(!failedMove && failedMove.error().code == ErrorCode::AllocationFailed);
	const auto failedMoveFrame = app.endFrame();
	FLOWUI_CHECK(!failedMoveFrame && failedMoveFrame.error().code == ErrorCode::AllocationFailed);
	probe.throwOnMove = false;
	FLOWUI_CHECK(input.value == 45 && probe.copies == 1 && probe.copiedValuesDestroyed == 1);

	requireOperation(app.beginFrame());
	declareRoot();
	requireOperation(ui.supplyPayload(source, input));
	input.value = 89;
	const auto inBuildRemove = viewports.remove(source);
	FLOWUI_CHECK(!inBuildRemove && inBuildRemove.error().code == ErrorCode::FramePhaseViolation);
	requireOperation(app.endFrame());
	FLOWUI_CHECK(sourceCalls == 1 && consumerCalls == 1 && aligned && mutationRejected && observed == 45);
	FLOWUI_CHECK(siblingCalls == 1 && rootCalls == 1 && sourceExtent == PixelExtent{96, 64});
	FLOWUI_CHECK(probe.copies == 3 && probe.copiedValuesDestroyed == 3);
	requireOperation(app.drawFrame());

	auto renderUndeclared = [sourceFacade](ViewportContext& context, const std::monostate&) noexcept
		-> Result<std::span<const ViewportPrimitive>> {
		const auto unauthorized = context.resources().useTexture(sourceFacade->textureRef());
		if (!unauthorized)
			return context.buffer().finish(); // An ignored resolver failure must still fail the frame.
		return unexpectedError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportPrepare));
	};
	const auto undeclared = test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<std::monostate, decltype(renderUndeclared)>{
			.key = "typed.visible.undeclared", .render = std::move(renderUndeclared)}));
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	service->advanceCompletions();
	requireOperation(app.pollEvents());
	requireOperation(app.beginFrame());
	const auto undeclaredId = ui.toClaySID("typed.visible.undeclared-image");
	Clay_ElementDeclaration invalidImage{};
	invalidImage.layout.sizing = {CLAY_SIZING_FIXED(64), CLAY_SIZING_FIXED(64)};
	invalidImage.image.imageData = test::requireValue(ui.imageData(undeclared, undeclaredId));
	CLAY(undeclaredId, invalidImage) {}
	const auto rejected = app.endFrame();
	FLOWUI_CHECK(!rejected && rejected.error().code == ErrorCode::ViewportConfigurationInvalid);
	FLOWUI_CHECK(sourceCalls == 1 && consumerCalls == 1 && siblingCalls == 1 && rootCalls == 1);
}

void verifyTypedOffscreenClosures() {
	AppConfig configuration;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = test::requireValue(makeApplication(configuration));
	auto& viewports = test::requireValue(app.viewPorts()).get();
	auto* service = recording::RendererService::activeService();
	FLOWUI_CHECK(service);
	struct Observations {
		std::array<int, 4> payloads{};
		std::array<float, 2> widths{};
		size_t calls = 0;
		size_t transientAttempts = 0;
		bool transientReady = false;
		bool hasInput = false;
	} observations;
	auto renderSource = [&](ViewportContext& context, const TypedCanvasPayload& payload) noexcept
		-> Result<std::array<ViewportPrimitive, 1>> {
		observations.hasInput |= !context.occurrences().empty() || !context.pointerEvents().empty();
		if (*payload.offset == 41) {
			++observations.transientAttempts;
			if (!observations.transientReady)
				return unexpectedError(makeError(ErrorCode::FrameNotReady, ErrorSite::ViewportPrepare));
		}
		if (observations.calls < observations.payloads.size()) {
			observations.widths[observations.calls / 2] = context.worldSpaceBounds().width;
			observations.payloads[observations.calls] = *payload.offset;
		}
		++observations.calls;
		return std::array<ViewportPrimitive, 1>{ViewportSolid{.placement = {.bounds = {0, 0, 4, 4}}}};
	};
	const auto source = test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<TypedCanvasPayload, decltype(renderSource)>{
			.settings = {.fixedPixelExtent = {64, 32}, .sizingPolicy = ViewportSizingPolicy::FixedPixels},
			.key = "typed.offscreen.source", .render = std::move(renderSource)}));
	auto renderConsumer = [&](ViewportContext& context, const TypedCanvasPayload& payload) noexcept
		-> Result<std::array<ViewportPrimitive, 1>> {
		observations.hasInput |= !context.occurrences().empty() || !context.pointerEvents().empty();
		if (observations.calls < observations.payloads.size())
			observations.payloads[observations.calls] = *payload.offset;
		++observations.calls;
		const auto image = context.resources().useViewport(source.imageSource());
		if (!image)
			return unexpectedError(image.error());
		return std::array<ViewportPrimitive, 1>{ViewportTexturedSolid{
			.image = *image, .placement = {.bounds = {0, 0, 8, 8}}}};
	};
	const std::array dependencies{source.imageSource()};
	const auto consumer = test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<TypedCanvasPayload, decltype(renderConsumer)>{
			.settings = {.inputs = {dependencies}}, .key = "typed.offscreen.consumer",
			.render = std::move(renderConsumer)}));
	const auto missing = viewports.requestProduction(consumer,
		TypedCanvasPayload{std::make_unique<int>(99)}, PixelExtent{64, 32});
	FLOWUI_CHECK(!missing && missing.error().code == ErrorCode::ViewportPayloadMissing);

	auto first = test::requireValue(viewports.productionRequest());
	const auto firstRoot = test::requireValue(first.bind(consumer, TypedCanvasPayload{std::make_unique<int>(12)}));
	const auto missingDependency = first.submit(firstRoot, {64, 32});
	FLOWUI_CHECK(!missingDependency && missingDependency.error().code == ErrorCode::ViewportPayloadMissing);
	FLOWUI_CHECK(first.bind(source, TypedCanvasPayload{std::make_unique<int>(11)}));
	TypedCanvasPayload duplicate{std::make_unique<int>(98)};
	FLOWUI_CHECK(!first.bind(source, std::move(duplicate)) && duplicate.offset);
	const auto firstTicket = test::requireValue(first.submit(firstRoot, {64, 32}));
	requireOperation(viewports.setCamera(source, ViewportCamera{.zoom = 2}));
	auto second = test::requireValue(viewports.productionRequest());
	FLOWUI_CHECK(second.bind(source, TypedCanvasPayload{std::make_unique<int>(21)}));
	const auto secondRoot = test::requireValue(second.bind(consumer, TypedCanvasPayload{std::make_unique<int>(22)}));
	FLOWUI_CHECK(!second.submit(firstRoot, {64, 32}));
	const auto secondTicket = test::requireValue(second.submit(secondRoot, {64, 32}));

	FLOWUI_CHECK(app.minimize_window(app.mainWindowId()));
	requireOperation(app.pollEvents());
	const auto firstAccepted = test::requireValue(viewports.pollProduction(firstTicket));
	FLOWUI_CHECK(firstAccepted.state == ViewportProductionState::Accepted);
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(secondTicket)).state == ViewportProductionState::Pending);
	FLOWUI_CHECK(observations.calls == 2 && observations.widths[0] == 64);
	service->advanceCompletions();
	requireOperation(app.pollEvents());
	const auto secondAccepted = test::requireValue(viewports.pollProduction(secondTicket));
	FLOWUI_CHECK(secondAccepted.state == ViewportProductionState::Accepted);
	FLOWUI_CHECK(secondAccepted.submissionSerial != firstAccepted.submissionSerial);
	FLOWUI_CHECK((observations.payloads == std::array{11, 12, 21, 22}));
	FLOWUI_CHECK(observations.calls == 4 && observations.widths[1] == 32 && !observations.hasInput);
	service->advanceCompletions();
	requireOperation(app.pollEvents());
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(secondTicket)).state == ViewportProductionState::Completed);
	FLOWUI_CHECK(viewports.releaseProduction(firstTicket));
	FLOWUI_CHECK(viewports.releaseProduction(secondTicket));

	auto oversized = test::requireValue(viewports.productionRequest());
	FLOWUI_CHECK(oversized.bind(source, TypedCanvasPayload{std::make_unique<int>(35)}));
	const auto oversizedRoot = test::requireValue(oversized.bind(consumer, TypedCanvasPayload{std::make_unique<int>(36)}));
	const auto failingTicket = test::requireValue(oversized.submit(oversizedRoot, {160, 96}));
	const auto blockedTicket = test::requireValue(viewports.requestProduction(source,
		TypedCanvasPayload{std::make_unique<int>(41)}, PixelExtent{64, 32}));
	const auto availableTicket = test::requireValue(viewports.requestProduction(source,
		TypedCanvasPayload{std::make_unique<int>(51)}, PixelExtent{64, 32}));
	service->resourceOps().setFailureCountdown(6);
	requireOperation(app.pollEvents());
	const auto allocationFailure = test::requireValue(viewports.pollProduction(failingTicket));
	FLOWUI_CHECK(allocationFailure.state == ViewportProductionState::Failed &&
		allocationFailure.error.code == ErrorCode::AllocationFailed && observations.calls == 4);
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(blockedTicket)).state == ViewportProductionState::Pending);
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(availableTicket)).state == ViewportProductionState::Pending);
	requireOperation(app.pollEvents());
	FLOWUI_CHECK(observations.transientAttempts == 1 && observations.calls == 4);
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(blockedTicket)).state == ViewportProductionState::Pending);
	requireOperation(app.pollEvents());
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(availableTicket)).state == ViewportProductionState::Accepted);
	FLOWUI_CHECK(observations.calls == 5 && observations.transientAttempts == 1);
	observations.transientReady = true;
	service->advanceCompletions();
	requireOperation(app.pollEvents());
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(blockedTicket)).state == ViewportProductionState::Accepted);
	FLOWUI_CHECK(observations.calls == 6 && observations.transientAttempts == 2);
	service->advanceCompletions();
	requireOperation(app.pollEvents());
	FLOWUI_CHECK(viewports.releaseProduction(failingTicket));
	FLOWUI_CHECK(viewports.releaseProduction(blockedTicket));
	FLOWUI_CHECK(viewports.releaseProduction(availableTicket));

	auto canceled = test::requireValue(viewports.productionRequest());
	FLOWUI_CHECK(canceled.bind(source, TypedCanvasPayload{std::make_unique<int>(31)}));
	const auto canceledRoot = test::requireValue(canceled.bind(consumer, TypedCanvasPayload{std::make_unique<int>(32)}));
	const auto canceledTicket = test::requireValue(canceled.submit(canceledRoot, {64, 32}));
	FLOWUI_CHECK(viewports.remove(source));
	FLOWUI_CHECK(test::requireValue(viewports.pollProduction(canceledTicket)).state == ViewportProductionState::Canceled);
	requireOperation(app.pollEvents());
	FLOWUI_CHECK(observations.calls == 6);
	FLOWUI_CHECK(viewports.releaseProduction(canceledTicket));
}
} // namespace
int main() {
	FlowUi::test::Runner runner;
	runner.run("SDK-free font capture generations reuse ordinary aliases and retain replacement",
			   verifyFontCaptureGenerationReuse);
#if FLOWUI_INCLUDE_ICON_MANAGER
	runner.run("two Apps isolate image publications and leases while logical keys remain portable",
			   recording::verifyIndependentApplicationResources);
#endif
	runner.run("one spelling reaches nine domains; named fields and shortcuts remain window local",
			   verifyNamedResourceWindowState);
	runner.run("actual no-native application, shared compiler, fonts, viewport and two windows",
			   verifyActualApplication);
	runner.run("typed viewport snapshots the first supplied payload after nested image layout",
			   verifyTypedViewportFrameBinding);
	runner.run("typed visible graph preflights payloads and transactionally owns aligned copies",
			   verifyTypedVisibleGraphAndPayloadFailures);
	runner.run("typed offscreen closures own distinct payloads and freeze configuration",
			   verifyTypedOffscreenClosures);
	runner.run("typed viewport routes accepted input across a rejected presentation",
			   verifyTypedViewportPresentedInput);
	runner.run("typed repeated images share one publication and map each accepted fit independently",
			   verifyTypedViewportOccurrenceFits);
	runner.run("durable deferred bootstrap, bounded progress and cancellation",
			   verifyDeferredOwnership);
	runner.run("acquired image move, drop, explicit cancellation and target guards",
			   verifyAcquiredImageLifetime);
	runner.run("minimized window executes a shared offscreen DAG using independent job receipts",
			   verifyOffscreenJobsWithoutPresentation);
	runner.run("pending and skipped acquisition plus consumed deferred presentation",
			   verifyDeferredHostDecisions);
	runner.run("hidden production retries pending uploads and rejects stale resources",
			   verifyPendingProductionRetriesAndStaleFailure);
	runner.run("viewport resize candidate failure rolls back, isolates and retries",
			   verifyViewportResizeAllocationRollback);
	runner.run("failed resized callback restores prior target, texture and content",
			   verifyCallbackFailureRestoresPriorViewportTarget);
#if FLOW_UI_DEV_MODE
	runner.run("viewport snapshot propagates vector allocation failure and recovers",
			   verifyViewportSnapshotAllocationFailure);
	runner.run("semantic replay publishes only accepted frames and retries canceled requests",
			   verifyReplayPublishesOnlyAfterAcceptance);
	runner.run("replay canonical texture aliases survive captures and release after "
			   "failure/ownership ends",
			   verifyReplayCanonicalTextureOwnershipAndFailureCleanup);
#endif
	runner.run("post-acquisition recording rejection cancels and retries the actual application",
			   verifyRecordingRejectionRetriesActualApplication);
	runner.run("neutral layers retain local resources and reject foreign context before writes",
			   verifyNeutralLayersKeepLocalResourcesAndRejectForeignTargets);
	runner.run("rejected output keeps original abandonment authority and permits late presentation",
			   verifyPresentableOutputRejectionPreservesOriginalObligation);
	runner.run("lost work reports retain proof obligations through terminal teardown",
			   verifyLostWorkRetainsProofObligations);
	return runner.finish();
}
