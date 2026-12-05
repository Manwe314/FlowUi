#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.hpp"
#if FLOW_UI_DEV_MODE
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#endif
#if FLOW_UI_AGENTIC_WORKFLOW
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanAgenticFrameCapture.hpp"
#endif

namespace FlowUi::detail::renderer {
#if FLOW_UI_DEV_MODE
Status VulkanRendererService::initializeDiagnostics(
	devSystems::DevMonitoringAndReporting& monitoring,
	devSystems::DevTimingRecorder& timingRecorder) noexcept {
	if (snapshot_.state != RendererDomainState::Ready)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::AppInitialize));
	if (monitoring_ || gpuTiming_)
		return unexpectedError(
			makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::AppInitialize));
	try {
		if (!monitoring.memory().registerSource(
				devSystems::memory_sources::kVulkanInstanceDescriptors) ||
			!monitoring.memory().registerSource(
				devSystems::memory_sources::kVulkanSampledDescriptors))
			return unexpectedError(makeError(ErrorCode::ResourceCreationFailed, ErrorSite::AppInitialize));
		gpuTiming_.emplace(monitoring.gpuTiming(), resourceOps_.domainIdentity(), 1u);
		gpuTiming_->initialize(context_);
#if FLOWUI_DEV_MEMORY_LEVEL >= 1
		gpuMemoryProbe_.emplace(context_);
		if (const auto bound =
				monitoring.memory().initializeEnvironmentProbes(gpuMemoryProbe_->binding());
			!bound) {
			gpuMemoryProbe_.reset();
			gpuTiming_.reset();
			return bound;
		}
#endif
		monitoring_ = &monitoring;
		timingRecorder_ = &timingRecorder;
		return {};
	} catch (...) {
#if FLOWUI_DEV_MEMORY_LEVEL >= 1
		monitoring.memory().detachEnvironmentProbes();
		gpuMemoryProbe_.reset();
#endif
		gpuTiming_.reset();
		return unexpectedError(detail::currentExceptionError(ErrorSite::AppInitialize));
	}
}
void VulkanRendererService::releaseDiagnostics() noexcept {
#if FLOWUI_DEV_MEMORY_LEVEL >= 1
	if (monitoring_)
		monitoring_->memory().detachEnvironmentProbes();
	gpuMemoryProbe_.reset();
#endif
	gpuTiming_.reset();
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
	if (gpuTiming_)
		gpuTiming_->markSubmitted(frame.gpuTiming, receipt.serial);
#if FLOW_UI_AGENTIC_WORKFLOW
	devSystems::agentic::frame_capture::mark_submitted(
		context_, receipt.window, receipt.frameSlot, receipt.serial, resourceOps_.domainIdentity(),
		static_cast<std::uint64_t>(receipt.completionLane) + 1u);
#endif
	return {};
}
#endif
#if FLOW_UI_AGENTIC_WORKFLOW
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

#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
namespace FlowUi::detail::renderer {
void VulkanRendererService::appendWindowMemorySamples(
	const WindowState& window, devSystems::MemorySampleSink& sink,
	const PreparedFrame* prepared) const noexcept {
	window.renderer.appendDevMemorySamples(sink, prepared);
}
} // namespace FlowUi::detail::renderer
#endif

#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
namespace FlowUi::detail::renderer {
void VulkanRendererService::appendDomainMemorySamples(
	devSystems::MemorySampleSink& sink) const noexcept {
	devSystems::DevContainerMemoryAccumulator cacheMemory;
	cacheMemory.liveBytes = sharedUiResources_.rendererCache.metadataLiveBytes();
	cacheMemory.capacityBytes = sharedUiResources_.rendererCache.metadataCapacityBytes();
	cacheMemory.objectCount = sharedUiResources_.rendererCache.metadataObjectCount();
	cacheMemory.capacityBytes += sizeof(workReports_);
	cacheMemory.liveBytes +=
		static_cast<uint64_t>(workReports_.pendingReports() + workReports_.reservedReports()) *
		sizeof(RuntimeEvent);
	cacheMemory.objectCount += workReports_.pendingReports() + workReports_.reservedReports();
#if FLOW_UI_AGENTIC_WORKFLOW
	const auto captureMemory = devSystems::agentic::frame_capture::metadataMemoryFacts(context_);
	cacheMemory.liveBytes += captureMemory.liveBytes;
	cacheMemory.capacityBytes += captureMemory.capacityBytes;
#endif
	cacheMemory.add(activeWindows_);
	cacheMemory.add(readbacks_);
	for (const auto& record : readbacks_) {
		cacheMemory.liveBytes += sizeof(VulkanReadbackRecord);
		cacheMemory.capacityBytes += sizeof(VulkanReadbackRecord);
		++cacheMemory.objectCount;
		cacheMemory.add(record->image.bytes);
	}
	devSystems::appendManagerSample(sink, devSystems::memory_sources::kRenderer.id, cacheMemory);
}
} // namespace FlowUi::detail::renderer
#endif
