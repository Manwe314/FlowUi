#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.hpp"
#include "FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.hpp"
#include "TestHarness.hpp"
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_TIMING_LEVEL >= 1
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevTimingReporting.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTiming.hpp"
#endif
#include <algorithm>
#include <array>
#include <iostream>
#include <span>
#include <vector>

namespace {
using namespace FlowUi;
using namespace FlowUi::detail;
namespace storage = FlowUi::detail::storage;
namespace renderer = FlowUi::detail::renderer;
void requireStatus(Status status) {
	if (!status)
		throw FlowUiException(status.error());
}

void finishTerminal(renderer::VulkanRendererService& service,
					storage::FlowStorageSystem& resources) noexcept {
	const auto quiet = resources.quiesceForTerminalRelease();
	if (!quiet)
		std::terminate();
	auto permit = service.prepareTerminalRelease();
	if (!permit || !service.beginTerminalDisposal(std::move(*permit)) ||
		!service.releaseTerminalChildren())
		std::terminate();
	const auto access = service.terminalDisposalAccess();
	if (!access || !resources.shutdown(*access))
		std::terminate();
	service.detachStorage();
	if (!service.destroyDrained())
		std::terminate();
}

#if FLOW_UI_DEV_MODE && FLOWUI_DEV_TIMING_LEVEL >= 1
void testGpuJobTimestampProvenance(renderer::VulkanRendererService& service) {
	using namespace FlowUi::devSystems;
	auto& native = service.deviceContext();
	const auto domain = service.runtimeSnapshot();
	DevTiming timing({.cpuLevel = CpuTimingLevel::OnlyFrameTime});
	DevGpuTiming collector(timing);
	VulkanGpuTiming producer(collector, domain.domainIdentity, 1u);
	producer.initialize(native);
	if (!producer.supported()) {
		FLOWUI_CHECK(!collector.qualitySnapshot().supported);
		std::cout << "D03 GPU timestamp capability unavailable on selected queue\n";
		return;
	}
	struct OwnedFrames {
		VulkanContext& context;
		FrameVk frames{};
		~OwnedFrames() {
			vkDeviceWaitIdle(context.device);
			frames.destroy(context);
		}
	} owner{native};
	owner.frames.create(1, native);
	auto& frame = owner.frames.getCurrentFrame();
	constexpr WindowId window = 3u;
	constexpr AppTickId appTick = 42u;
	const renderer::WorkReport work{
		.receipt = {.window = window, .serial = 11u, .scope = storage::FrameScope::OffscreenJob},
		.graphicsDomainIdentity = domain.domainIdentity, .deviceEpoch = domain.deviceEpoch,
		.attemptIdentity = 12u, .frameEpoch = 13u, .targetGeneration = 2u, .window = window,
		.scope = storage::FrameScope::OffscreenJob, .operation = renderer::WorkOperation::ViewportJob,
	};
	VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
	FLOWUI_CHECK(vkBeginCommandBuffer(frame.cmd, &begin) == VK_SUCCESS);
	auto command = producer.beginFrameRecording(native, frame.gpuTiming, frame.cmd, {}, appTick);
	FLOWUI_CHECK(command.timing == &producer);
	producer.endFrameRecording(command, frame.cmd);
	FLOWUI_CHECK(vkEndCommandBuffer(frame.cmd) == VK_SUCCESS);
	FLOWUI_CHECK(vkResetFences(native.device, 1, &frame.inFlight) == VK_SUCCESS);
	VkSubmitInfo submission{VK_STRUCTURE_TYPE_SUBMIT_INFO};
	submission.commandBufferCount = 1;
	submission.pCommandBuffers = &frame.cmd;
	FLOWUI_CHECK(vkQueueSubmit(native.graphicsQ, 1, &submission, frame.inFlight) == VK_SUCCESS);
	producer.markSubmitted(frame.gpuTiming, work);
	FLOWUI_CHECK(collector.drainCompletedRecords().empty());
	FLOWUI_CHECK(vkWaitForFences(native.device, 1, &frame.inFlight, VK_TRUE, UINT64_MAX) == VK_SUCCESS);
	producer.resolveCompleted(native, frame.gpuTiming);
	const auto captured = collector.drainCompletedRecords();
	FLOWUI_CHECK(captured.size() == 1u);
	const auto& timestamp = captured.front();
	FLOWUI_CHECK(!timestamp.frame && timestamp.appTick == appTick && timestamp.window == window);
	FLOWUI_CHECK(timestamp.scope == GpuTimingScope::ViewportJob && timestamp.device_identity == domain.domainIdentity);
	FLOWUI_CHECK(timestamp.submissionSerial == work.receipt.serial && timestamp.deviceEpoch == work.deviceEpoch);
	FLOWUI_CHECK(timestamp.attemptIdentity == work.attemptIdentity && timestamp.frameEpoch == work.frameEpoch);
	FLOWUI_CHECK(timestamp.targetGeneration == work.targetGeneration && timestamp.queue_identity == 1u);
	FLOWUI_CHECK(timestamp.completionLane == work.receipt.completionLane && timestamp.timestamp_valid_bits != 0u);
}
#endif

void testRealOffscreenReadback(renderer::VulkanRendererService& service) {
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_TIMING_LEVEL >= 1
	using namespace FlowUi::devSystems;
	constexpr AppTickId appTick = 42u;
	DevMonitoringAndReporting monitoring;
	auto timingThread = monitoring.timing().attachCurrentThread("renderer readback test");
	FLOWUI_CHECK(timingThread);
	auto& timingRecorder = timingThread.recorder();
	auto timingConfig = monitoring.timing().config();
	timingConfig.cpuLevel = CpuTimingLevel::OnlyFrameTime;
	timingConfig.gpuTimingEnabled = false;
	monitoring.timing().setConfig(timingConfig);
	timingRecorder.setFrameContext({}, appTick);
#endif
	storage::StorageConfig configuration{};
	configuration.initialPersistentCpuBytes = 4096;
	configuration.cpuSoftBudgetBytes = 64u * 1024u * 1024u;
	configuration.gpuSoftBudgetBytes = 64u * 1024u * 1024u;
	storage::FlowStorageSystem resources(service.resourceOps());
	resources.initialize(configuration);
	requireStatus(service.attachStorage(resources));
	struct OrderedCleanup {
		renderer::VulkanRendererService& service;
		storage::FlowStorageSystem& resources;
		bool active = true;
		~OrderedCleanup() noexcept {
			if (!active)
				return;
			finishTerminal(service, resources);
		}
	} cleanup{service, resources};
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_TIMING_LEVEL >= 1
	requireStatus(service.initializeDiagnostics(monitoring, timingRecorder));
	const auto boundary = monitoring.timing().nowNs();
	monitoring.timingReporting().note_tick_boundary(appTick, boundary);
	FLOWUI_CHECK(monitoring.timingReporting().begin_capture(appTick));
	monitoring.timingReporting().admit_tick(appTick, boundary);
#endif
	resources.registerWindow(1, {.framesInFlight = 1,
								 .initialTextureBindings = 1,
								 .maxTextureBindings = 8,
								 .transientBytesPerFrame = 8192,
								 .transientBytesPerWorker = 128});
	const auto depthImage = resources.createImage(
		{.width = 2,
		 .height = 2,
		 .format = storage::PixelFormat::D32Float,
		 .usage = storage::ImageUsage::Sampled | storage::ImageUsage::TransferSource |
				  storage::ImageUsage::TransferDestination});
	const std::array<float, 4> depthPixels{0.125f, 0.5f, 0.75f, 1.0f};
	const auto depthBlob = resources.createBlob(std::as_bytes(std::span(depthPixels)), 0);
	const auto depthUpload = resources.enqueueUpload({.byteCount = sizeof(depthPixels),
													  .imageRegion = {.width = 2, .height = 2},
													  .source = depthBlob,
													  .destinationImage = depthImage,
													  .releaseSourceWhenComplete = true});
	requireStatus(service.drainTransfers());
	FLOWUI_CHECK(resources.uploadState(depthUpload) == storage::ResourceState::Ready);
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_TIMING_LEVEL >= 1
	FLOWUI_CHECK(monitoring.gpuTiming().drainCompletedRecords().empty());
	timingConfig.gpuTimingEnabled = true;
	monitoring.timing().setConfig(timingConfig);
#endif
	FLOWUI_CHECK_THROWS(resources.createImageView(depthImage, {}));
	FLOWUI_CHECK_THROWS(resources.createImageView(
		depthImage, {.format = storage::PixelFormat::Rgba8Unorm, .depthAspect = true}));
	const auto depthView = resources.createImageView(depthImage, {.depthAspect = true});
	const auto depthSampler = resources.acquireSampler({});
	const auto depthTexture =
		resources.createAnonymousTexture({.imageView = depthView, .sampler = depthSampler});
	TextureRef depthReference{};
	depthReference.handle = depthTexture;
	depthReference.storageDomainIdentity = resources.storageDomainIdentity();
	const auto rejectedDepth = service.requestReadback({.source = depthReference});
	FLOWUI_CHECK(!rejectedDepth &&
				 rejectedDepth.error().code == ErrorCode::UnsupportedBuildFeature);
	FLOWUI_CHECK(!resources.imageReadbackPinned(depthImage));
	resources.releaseAnonymousTexture(depthTexture);
	resources.releaseImageView(depthView);
	resources.releaseImage(depthImage);
	resources.releaseSampler(depthSampler);
	resources.collect();
	const auto image = resources.createImage({.width = 7,
											  .height = 3,
											  .layers = 2,
											  .format = storage::PixelFormat::Rgba8Unorm,
											  .type = storage::ImageType::Image2DArray,
											  .usage = storage::ImageUsage::Sampled |
													   storage::ImageUsage::TransferDestination |
													   storage::ImageUsage::TransferSource,
											  .sharing = storage::ResourceSharing::WindowLocal,
											  .window = 1});
	std::vector<std::byte> pixels(7u * 3u * 2u * 4u);
	for (size_t offset = 0; offset < pixels.size(); ++offset)
		pixels[offset] = std::byte((offset * 37u + 11u) & 255u);
	const auto source = resources.createBlob(pixels, 0);
	const auto upload =
		resources.enqueueUpload({.byteCount = pixels.size(),
								 .imageRegion = {.width = 7, .height = 3, .layerCount = 2},
								 .source = source,
								 .destinationImage = image,
								 .releaseSourceWhenComplete = true});
	requireStatus(service.drainTransfers());
	FLOWUI_CHECK(resources.uploadState(upload) == storage::ResourceState::Ready);
	const auto view = resources.createImageView(
		image,
		{.type = storage::ImageType::Image2DArray, .baseArrayLayer = 1, .arrayLayerCount = 1});
	const auto sampler = resources.acquireSampler({});
	const auto texture = resources.createAnonymousTexture(
		{.imageView = view, .sampler = sampler, .sourceWidth = 7, .sourceHeight = 3});
	TextureRef reference{};
	reference.handle = texture;
	reference.storageDomainIdentity = resources.storageDomainIdentity();
	const renderer::ReadbackRequest request{
		.source = reference, .extent = {3, 2}, .maximumBytes = 4096, .x = 2, .y = 1};
	const auto serialBeforeRequest = resources.completedSerial();
	const auto ticket = FlowUi::test::requireValue(service.requestReadback(request));
	FLOWUI_CHECK(resources.imageReadbackPinned(image));
	FLOWUI_CHECK(resources.completedSerial() == serialBeforeRequest);
	FLOWUI_CHECK(FlowUi::test::requireValue(service.pollReadback(ticket)).state ==
				 renderer::ReadbackState::Pending);
	auto wrongTicket = ticket;
	++wrongTicket.domainIdentity;
	FLOWUI_CHECK(!service.pollReadback(wrongTicket) && !service.cancelReadback(wrongTicket));
	const auto extraBlob = resources.createBlob(pixels, 0);
	FLOWUI_CHECK_THROWS(
		resources.enqueueUpload({.byteCount = pixels.size(),
								 .imageRegion = {.width = 7, .height = 3, .layerCount = 2},
								 .source = extraBlob,
								 .destinationImage = image}));
	resources.releaseBlob(extraBlob);
	const auto queuedCancellation = FlowUi::test::requireValue(service.requestReadback(request));
	requireStatus(service.cancelReadback(queuedCancellation));
	requireStatus(service.releaseReadback(queuedCancellation));
	FLOWUI_CHECK(resources.imageReadbackPinned(image));
	FLOWUI_CHECK(service.progressReadbacks({.maximumCompletions = 1}));
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_TIMING_LEVEL >= 1
	monitoring.timingReporting().consumeThrough(appTick);
	const auto startingReadback = monitoring.timingReporting().appTickReport(appTick);
	FLOWUI_CHECK(startingReadback);
	FLOWUI_CHECK(std::none_of(startingReadback->applicationGpuZones.begin(),
		startingReadback->applicationGpuZones.end(),
		[](const auto& timestamp) { return timestamp.scope == GpuTimingScope::Readback; }));
#endif
	FLOWUI_CHECK(!resources.imageReadbackPinned(image));
	const auto canceledAccepted = FlowUi::test::requireValue(service.requestReadback(request));
	for (unsigned attempt = 0; resources.imageReadbackPinned(image) && attempt < 8; ++attempt)
		FLOWUI_CHECK(service.progressReadbacks({.maximumCompletions = 1}));
	FLOWUI_CHECK(!resources.imageReadbackPinned(image));
	requireStatus(service.cancelReadback(canceledAccepted));
	requireStatus(service.releaseReadback(canceledAccepted));
	FLOWUI_CHECK(!service.pollReadback(canceledAccepted));
	const auto queuedBeforeSourceClose =
		FlowUi::test::requireValue(service.requestReadback(request));
	FLOWUI_CHECK(resources.imageReadbackPinned(image));
	resources.releaseAnonymousTexture(texture);
	resources.releaseImageView(view);
	resources.releaseSampler(sampler);
	resources.releaseImage(image);
	resources.unregisterWindow(1, 0);
	resources.collect();
	requireStatus(service.drainReadbacks());
	auto completed = FlowUi::test::requireValue(service.pollReadback(ticket));
	FLOWUI_CHECK(completed.state == renderer::ReadbackState::Ready && completed.image.has_value());
	FLOWUI_CHECK(completed.submissionSerial > serialBeforeRequest);
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_TIMING_LEVEL >= 1
	monitoring.timingReporting().consumeThrough(appTick);
	const auto report = monitoring.timingReporting().appTickReport(appTick);
	FLOWUI_CHECK(report);
	if (monitoring.gpuTiming().qualitySnapshot().supported) {
		std::vector<renderer::RuntimeEvent> events;
		events.reserve(64);
		renderer::RuntimeEventSink sink{
			&events, +[](void* userData, const renderer::RuntimeEvent& event) noexcept {
				auto& target = *static_cast<std::vector<renderer::RuntimeEvent>*>(userData);
				if (target.size() == target.capacity())
					return false;
				target.emplace_back(event);
				return true;
			}};
		FLOWUI_CHECK(service.collectWorkReports({.maximumCompletions = 64}, sink));
		const auto& timestamps = report->applicationGpuZones;
		const auto acceptedSerial = completed.submissionSerial;
		FLOWUI_CHECK(std::count_if(timestamps.begin(), timestamps.end(), [](const auto& timestamp) {
			return timestamp.scope == GpuTimingScope::Transfer;
		}) == 1);
		FLOWUI_CHECK(std::any_of(timestamps.begin(), timestamps.end(), [&](const auto& timestamp) {
			return timestamp.scope == GpuTimingScope::Readback &&
				   timestamp.submissionSerial == acceptedSerial;
		}));
		for (const auto& timestamp : timestamps) {
			const auto matched = std::find_if(events.begin(), events.end(), [&](const auto& event) {
				return event.kind == renderer::RuntimeEventKind::Work &&
					   event.work.outcome == renderer::WorkReportOutcome::Accepted &&
					   event.work.receipt.serial == timestamp.submissionSerial;
			});
			FLOWUI_CHECK(matched != events.end());
			const auto& work = matched->work;
			FLOWUI_CHECK(!timestamp.frame && timestamp.appTick == appTick && timestamp.depth == 0);
			FLOWUI_CHECK(timestamp.device_identity == work.graphicsDomainIdentity &&
						 timestamp.deviceEpoch == work.deviceEpoch && timestamp.window == work.window);
			FLOWUI_CHECK(timestamp.attemptIdentity == work.attemptIdentity &&
						 timestamp.completionLane == work.receipt.completionLane &&
						 timestamp.queue_identity == work.receipt.completionLane + 1u);
			FLOWUI_CHECK(timestamp.scope == (work.operation == renderer::WorkOperation::Transfer
				? GpuTimingScope::Transfer : GpuTimingScope::Readback));
		}
	} else {
		FLOWUI_CHECK(report->applicationGpuZones.empty());
	}
#endif
	const auto& copied = *completed.image;
	auto closedSourceCopy =
		FlowUi::test::requireValue(service.pollReadback(queuedBeforeSourceClose));
	FLOWUI_CHECK(closedSourceCopy.state == renderer::ReadbackState::Ready &&
				 closedSourceCopy.image.has_value());
	FLOWUI_CHECK(closedSourceCopy.image->bytes == copied.bytes);
	requireStatus(service.releaseReadback(queuedBeforeSourceClose));
	FLOWUI_CHECK(copied.extent == PixelExtent{3, 2});
	FLOWUI_CHECK(copied.rowStrideBytes == 12 && copied.bytes.size() == 24);
	FLOWUI_CHECK(copied.format == storage::PixelFormat::Rgba8Unorm &&
				 copied.orientation == renderer::ReadbackOrientation::TopLeft);
	for (uint32_t row = 0; row < 2; ++row)
		for (uint32_t byte = 0; byte < 12; ++byte)
			FLOWUI_CHECK(copied.bytes[row * 12 + byte] ==
						 pixels[((3u + 1u + row) * 7u + 2u) * 4u + byte]);
	FLOWUI_CHECK(FlowUi::test::requireValue(service.pollReadback(ticket)).state ==
				 renderer::ReadbackState::Consumed);
	requireStatus(service.releaseReadback(ticket));
	resources.collect();
	finishTerminal(service, resources);
	cleanup.active = false;
	FLOWUI_CHECK(completed.image->bytes.size() == 24);
}
void testNativeLossAfterAcceptedReadback(const AppConfig& configuration) {
	renderer::VulkanRendererService service;
	requireStatus(service.initializeOffscreenDomain(configuration));
	storage::FlowStorageSystem resources(service.resourceOps());
	resources.initialize({.initialPersistentCpuBytes = 4096});
	requireStatus(service.attachStorage(resources));
	struct TerminalCleanup {
		renderer::VulkanRendererService& service;
		storage::FlowStorageSystem& resources;
		~TerminalCleanup() noexcept { finishTerminal(service, resources); }
	} cleanup{service, resources};
	resources.registerWindow(7, {.framesInFlight = 1,
								 .initialTextureBindings = 1,
								 .maxTextureBindings = 8,
								 .transientBytesPerFrame = 1024,
								 .transientBytesPerWorker = 128});
	const auto image = resources.createImage({.width = 2,
											  .height = 2,
											  .format = storage::PixelFormat::Rgba8Unorm,
											  .usage = storage::ImageUsage::Sampled |
													   storage::ImageUsage::TransferDestination |
													   storage::ImageUsage::TransferSource,
											  .sharing = storage::ResourceSharing::WindowLocal,
											  .window = 7});
	const std::array<std::byte, 16> pixels{};
	const auto blob = resources.createBlob(pixels, 0);
	const auto uploaded = resources.enqueueUpload({.byteCount = pixels.size(),
												   .imageRegion = {.width = 2, .height = 2},
												   .source = blob,
												   .destinationImage = image,
												   .releaseSourceWhenComplete = true});
	requireStatus(service.drainTransfers());
	FLOWUI_CHECK(resources.uploadState(uploaded) == storage::ResourceState::Ready);
	const auto view = resources.createImageView(image, {});
	const auto sampler = resources.acquireSampler({});
	const auto texture = resources.createAnonymousTexture(
		{.imageView = view, .sampler = sampler, .sourceWidth = 2, .sourceHeight = 2});
	TextureRef source{};
	source.handle = texture;
	source.storageDomainIdentity = resources.storageDomainIdentity();
	const auto beforeObservation = resources.completedSerial();
	const auto ticket = FlowUi::test::requireValue(service.requestReadback({.source = source}));
	FLOWUI_CHECK(service.progressReadbacks({.maximumCompletions = 1}));
	const auto accepted = FlowUi::test::requireValue(service.pollReadback(ticket));
	FLOWUI_CHECK(accepted.state == renderer::ReadbackState::Pending &&
				 accepted.submissionSerial > beforeObservation && !accepted.image);
	resources.releaseAnonymousTexture(texture);
	resources.releaseImageView(view);
	resources.releaseSampler(sampler);
	resources.releaseImage(image);
	resources.unregisterWindow(7, 0);
	resources.collect();
	FLOWUI_CHECK(resources.nativeImage(image).nativeImage != VK_NULL_HANDLE);
	// Inject the provider's native result observation after genuine queue acceptance.
	// The physical device remains healthy, allowing the later idle wait to prove that
	// terminal logical loss cannot be converted into a successful observation report.
	service.deviceContext().observeNativeResult(VK_ERROR_DEVICE_LOST);
	FLOWUI_CHECK(service.runtimeSnapshot().state == renderer::RendererDomainState::Lost);
	service.deviceContext().observeNativeResult(VK_ERROR_DEVICE_LOST);
	std::vector<renderer::RuntimeEvent> events;
	events.reserve(64);
	renderer::RuntimeEventSink sink{
		&events, +[](void* owner, const renderer::RuntimeEvent& event) noexcept {
			auto& target = *static_cast<std::vector<renderer::RuntimeEvent>*>(owner);
			if (target.size() == target.capacity())
				return false;
			target.emplace_back(event);
			return true;
		}};
	FLOWUI_CHECK(service.collectWorkReports({.maximumCompletions = 64}, sink));
	const auto failed = FlowUi::test::requireValue(service.pollReadback(ticket));
	FLOWUI_CHECK(failed.state == renderer::ReadbackState::Failed && !failed.image);
	FLOWUI_CHECK(failed.error.code == ErrorCode::VulkanDeviceLost);
	const auto idle = service.drainDomain();
	FLOWUI_CHECK(!idle && service.runtimeSnapshot().state == renderer::RendererDomainState::Lost);
	FLOWUI_CHECK(resources.completedSerial() == beforeObservation);
	requireStatus(service.releaseReadback(ticket));
	resources.collect();
	FLOWUI_CHECK(resources.nativeImage(image).nativeImage != VK_NULL_HANDLE);
	service.deviceContext().observeNativeResult(VK_ERROR_DEVICE_LOST);
	FLOWUI_CHECK(service.collectWorkReports({.maximumCompletions = 64}, sink));
	unsigned acceptedReports = 0, completedReports = 0, lostReports = 0, lostDomains = 0;
	for (const auto& event : events) {
		if (event.kind == renderer::RuntimeEventKind::DomainState &&
			event.domainState == renderer::RendererDomainState::Lost)
			++lostDomains;
		if (event.kind != renderer::RuntimeEventKind::Work ||
			event.work.operation != renderer::WorkOperation::Observation ||
			event.work.receipt.serial != accepted.submissionSerial)
			continue;
		if (event.work.outcome == renderer::WorkReportOutcome::Accepted)
			++acceptedReports;
		if (event.work.outcome == renderer::WorkReportOutcome::Completed)
			++completedReports;
		if (event.work.outcome == renderer::WorkReportOutcome::Lost)
			++lostReports;
	}
	FLOWUI_CHECK(acceptedReports == 1 && lostReports == 1 && completedReports == 0);
	FLOWUI_CHECK(lostDomains == 1);
}

} // namespace
int main() {
	renderer::VulkanRendererService service;
	AppConfig configuration{};
	configuration.renderer.enableValidation = true;
	const auto initialized = service.initializeOffscreenDomain(configuration);
	if (!initialized) {
		std::cerr << "Offscreen Vulkan initialization: " << errorMessage(initialized.error().code)
				  << '\n';
#if FLOWUI_TEST_REQUIRE_VULKAN_DEVICE
		return 1;
#else
		return 77;
#endif
	}
	FlowUi::test::Runner runner;
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_TIMING_LEVEL >= 1
	runner.run("D03 retains timestamp provenance for real GPU work without a window frame",
			   [&] { testGpuJobTimestampProvenance(service); });
#endif
	runner.run("real provider independent readback preserves view layer, padded rows, cancellation "
			   "and source lifetime",
			   [&] { testRealOffscreenReadback(service); });
	runner.run(
		"native loss after accepted readback retains closed source without fabricated completion",
		[&] { testNativeLossAfterAcceptedReadback(configuration); });
	return runner.finish();
}
