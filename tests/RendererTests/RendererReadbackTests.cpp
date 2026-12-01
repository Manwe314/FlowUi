#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/VulkanRendererService.hpp"
#include "FlowUi/Private/storageSystem/FlowStorageSystem.hpp"
#include "TestHarness.hpp"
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

void testRealOffscreenReadback(renderer::VulkanRendererService& service) {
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
			const auto drained = service.drainDomain();
			if (!drained)
				service.markLost();
			service.releaseReadbacks();
			resources.shutdown();
			service.detachStorage();
			const auto destroyed = service.destroyDrained();
			if (!destroyed)
				std::terminate();
		}
	} cleanup{service, resources};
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
	service.beginShutdown();
	requireStatus(service.drainDomain());
	service.releaseReadbacks();
	resources.shutdown();
	service.detachStorage();
	requireStatus(service.destroyDrained());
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
		~TerminalCleanup() noexcept {
			const auto drained = service.drainDomain();
			if (!drained)
				service.markLost();
			service.releaseReadbacks();
			resources.shutdown();
			service.detachStorage();
			const auto destroyed = service.destroyDrained();
			if (!destroyed)
				std::terminate();
		}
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
	runner.run("real provider independent readback preserves view layer, padded rows, cancellation "
			   "and source lifetime",
			   [&] { testRealOffscreenReadback(service); });
	runner.run(
		"native loss after accepted readback retains closed source without fabricated completion",
		[&] { testNativeLossAfterAcceptedReadback(configuration); });
	return runner.finish();
}
