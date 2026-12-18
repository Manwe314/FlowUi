#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanAgenticFrameCapture.hpp"
#endif

namespace FlowUi::detail::renderer {
#if FLOWUI_CONFIG_DEV_MODE
Status VulkanRendererService::initializeDiagnostics(
	devSystems::DevMonitoringAndReporting& monitoring,
	devSystems::DevTimingRecorder& timingRecorder) noexcept {
	if (snapshot_.state != RendererDomainState::Ready)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::AppInitialize));
	if (monitoring_)
		return unexpectedError(
			makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::AppInitialize));
	try {
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
		if (!monitoring.memory().registerSource(
				devSystems::memory_sources::kVulkanInstanceDescriptors) ||
			!monitoring.memory().registerSource(
				devSystems::memory_sources::kVulkanSampledDescriptors))
			return unexpectedError(makeError(ErrorCode::ResourceCreationFailed, ErrorSite::AppInitialize));
#endif
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		gpuTiming_.emplace(monitoring.gpuTiming(), resourceOps_.domainIdentity(), 1u);
		gpuTiming_->initialize(context_);
#endif
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
		gpuMemoryProbe_.emplace(context_);
		if (const auto bound =
				monitoring.memory().initializeEnvironmentProbes(gpuMemoryProbe_->binding());
			!bound) {
			gpuMemoryProbe_.reset();
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
			gpuTiming_.reset();
#endif
			return bound;
		}
#endif
		monitoring_ = &monitoring;
		timingRecorder_ = &timingRecorder;
		return {};
	} catch (...) {
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
		monitoring.memory().detachEnvironmentProbes();
		gpuMemoryProbe_.reset();
#endif
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		gpuTiming_.reset();
#endif
		return unexpectedError(detail::currentExceptionError(ErrorSite::AppInitialize));
	}
}
void VulkanRendererService::releaseDiagnostics() noexcept {
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
	if (monitoring_)
		monitoring_->memory().detachEnvironmentProbes();
	gpuMemoryProbe_.reset();
#endif
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	gpuTiming_.reset();
#endif
	monitoring_ = nullptr;
	timingRecorder_ = nullptr;
}
Status VulkanRendererService::markObservationSubmitted(
	WindowState& window, const storage::SubmissionToken& receipt,
	devSystems::DevMonitoringAndReporting& monitoring) noexcept {
	if (!receipt || receipt.frameSlot >= window.frames.frames.size())
		return unexpectedError(
			makeError(ErrorCode::StorageSubmissionProtocolViolation, ErrorSite::AppSubmitFrame));
	auto& frame = window.frames.frames[receipt.frameSlot];
	if (!frame.submissionPending || frame.storageSubmission != receipt)
		return unexpectedError(makeError(ErrorCode::StorageSubmissionProtocolViolation,
										 ErrorSite::AppSubmitFrame, receipt.window));
	if (&monitoring != monitoring_)
		return unexpectedError(makeError(ErrorCode::RendererGenerationStale,
										 ErrorSite::AppSubmitFrame, receipt.window));
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	if (gpuTiming_)
		gpuTiming_->markSubmitted(frame.gpuTiming, frame.workReport);
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	devSystems::agentic::frame_capture::mark_submitted(
		context_, receipt.window, receipt.frameSlot, receipt.serial, resourceOps_.domainIdentity(),
		static_cast<std::uint64_t>(receipt.completionLane) + 1u);
#endif
	return {};
}
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
Status VulkanRendererService::configureReadback(bool enabled) noexcept {
	return devSystems::agentic::frame_capture::configure_resources(context_, enabled);
}
Status VulkanRendererService::beginReadback(
	WindowState& window, WindowId windowId,
	const devSystems::agentic::frame_capture::AgenticFrameCaptureRequest& request) noexcept {
	return devSystems::agentic::frame_capture::begin_frame(context_, windowId,
														   window.frames.currentFrame, request);
}
void VulkanRendererService::cancelReadback(WindowId windowId, std::uint32_t frameSlot) noexcept {
	devSystems::agentic::frame_capture::cancel_frame(context_, windowId, frameSlot);
}
void VulkanRendererService::quarantineReadback(WindowState& window, WindowId windowId) noexcept {
	devSystems::agentic::frame_capture::quarantine_frame(context_, windowId,
														 window.frames.currentFrame);
}
#endif
} // namespace FlowUi::detail::renderer

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
namespace FlowUi::detail::renderer {
void VulkanRendererService::appendWindowMemorySamples(
	const WindowState& window, devSystems::MemorySampleSink& sink,
	const PreparedFrame* prepared) const noexcept {
	window.renderer.appendDevMemorySamples(sink, prepared);
	devSystems::DevContainerMemoryAccumulator memory{};
	memory.add(window.frames.frames);
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	for (const auto& frame : window.frames.frames) {
		memory.add(frame.gpuTiming.zones);
		memory.add(frame.gpuTiming.activeZones);
		memory.add(frame.gpuTiming.queryResults);
	}
#endif
	const auto addTarget = [](devSystems::DevContainerMemoryAccumulator& backing,
							  const SwapchainGeneration& generation) noexcept {
		backing.add(generation.swapchain.images);
		backing.add(generation.swapchain.views);
		backing.add(generation.layouts);
		backing.add(generation.imageInFlight);
		backing.add(generation.renderFinished);
		backing.add(generation.presentComplete);
		backing.add(generation.presentPending);
	};
	addTarget(memory, window.swapchain);
	memory.add(window.retiredSwapchains);
	devSystems::DevContainerMemoryAccumulator retired{};
	for (const auto& generation : window.retiredSwapchains)
		addTarget(retired, generation);
	memory.liveBytes += retired.liveBytes;
	memory.capacityBytes += retired.capacityBytes;
	memory.objectCount += retired.objectCount;
	memory.capacityCount += retired.capacityCount;
	auto sample = memory.sample(devSystems::memory_sources::kVulkanWindowMetadata.id, window.windowId);
	sample.retiredBytes = retired.capacityBytes +
		window.retiredSwapchains.size() * sizeof(SwapchainGeneration);
	sample.value_fields |= uint16_t(devSystems::MemoryValueField::Retired);
	(void)sink.append(sample);
}
} // namespace FlowUi::detail::renderer
#endif

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
namespace FlowUi::detail::renderer {
void VulkanRendererService::appendDomainMemorySamples(
	devSystems::MemorySampleSink& sink) const noexcept {
	devSystems::DevContainerMemoryAccumulator cacheMemory;
	cacheMemory.liveBytes = sharedUiResources_.rendererCache.metadataLiveBytes();
	cacheMemory.capacityBytes = sharedUiResources_.rendererCache.metadataCapacityBytes();
	cacheMemory.objectCount = sharedUiResources_.rendererCache.metadataObjectCount();
	context_.nativeViewportUses.appendMemory(cacheMemory);
	cacheMemory.add(pendingTransfers_);
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	const auto addGpuQueries = [&](const devSystems::VulkanIndependentGpuQueries& queries) noexcept {
		cacheMemory.add(queries.slot.zones);
		cacheMemory.add(queries.slot.activeZones);
		cacheMemory.add(queries.slot.queryResults);
	};
	for (const auto& pending : pendingTransfers_)
		addGpuQueries(pending.gpuQueries);
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	const auto captureMemory = devSystems::agentic::frame_capture::metadataMemoryFacts(context_);
	cacheMemory.liveBytes += captureMemory.liveBytes;
	cacheMemory.capacityBytes += captureMemory.capacityBytes;
#endif
	cacheMemory.add(activeWindows_);
	cacheMemory.add(ownedWindows_);
	cacheMemory.add(readbacks_);
	for (const auto& record : readbacks_) {
		cacheMemory.liveBytes += sizeof(VulkanReadbackRecord);
		cacheMemory.capacityBytes += sizeof(VulkanReadbackRecord);
		++cacheMemory.objectCount;
		cacheMemory.add(record->image.bytes);
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		addGpuQueries(record->gpuQueries);
#endif
	}
	devSystems::appendManagerSample(sink, devSystems::memory_sources::kRenderer.id, cacheMemory);
	// Report occupancy of the queue embedded in the application-owned service.
	const auto occupied = workReports_.pendingReports() + workReports_.reservedReports();
	(void)sink.append(devSystems::MemoryValueSample{
		.source = devSystems::memory_sources::kVulkanReportQueue.id,
		.logicalLiveBytes = static_cast<uint64_t>(occupied) * sizeof(RuntimeEvent),
		.objectCount = occupied,
		.capacityCount = WorkReportQueue::capacity,
		.flags = devSystems::MemorySampleFlag::TuningAggregate,
		.value_fields = uint16_t(devSystems::MemoryValueField::LogicalLive) |
			uint16_t(devSystems::MemoryValueField::Objects) |
			uint16_t(devSystems::MemoryValueField::Capacity),
	});
}
} // namespace FlowUi::detail::renderer
#endif
