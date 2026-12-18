#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ErrorReporting.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererCompletionProof.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.hpp"
#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"
#include "VulkanCpuTiming.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/timing/DevTiming.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp"
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanAgenticFrameCapture.hpp"
#endif

namespace FlowUi::detail::renderer {
namespace {
template <typename OnLoss>
[[nodiscard]] Status nativeStatus(VkResult result, ErrorSite site, WindowId window,
								  OnLoss&& onLoss) noexcept {
	if (result == VK_SUCCESS)
		return {};
	if (result == VK_ERROR_DEVICE_LOST)
		onLoss();
	const auto code =
		result == VK_ERROR_DEVICE_LOST
			? ErrorCode::VulkanDeviceLost
			: ((result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY)
				   ? ErrorCode::AllocationFailed
				   : ErrorCode::VulkanNativeCallFailed);
	return unexpectedError(makeError(code, site, window, 0, static_cast<std::uint32_t>(result)));
}
void transitionSwapchainImageLayout(VkCommandBuffer commandBuffer, VkImage image,
									VkImageLayout oldLayout, VkImageLayout newLayout) {
	if (oldLayout == newLayout) {
		return;
	}

	VkPipelineStageFlags sourceStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
	VkPipelineStageFlags destinationStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
	VkAccessFlags sourceAccessMask = 0;
	VkAccessFlags destinationAccessMask = 0;

	if ((oldLayout == VK_IMAGE_LAYOUT_UNDEFINED || oldLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) &&
		newLayout == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL) {
		sourceStageMask = (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED)
							  ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT
							  : VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
		destinationStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
		sourceAccessMask = (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED) ? 0 : VK_ACCESS_MEMORY_READ_BIT;
		destinationAccessMask =
			VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	} else if (oldLayout == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL &&
			   newLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
		sourceStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
		destinationStageMask = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
		sourceAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		destinationAccessMask = VK_ACCESS_MEMORY_READ_BIT;
	} else {
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::RenderCommandInvalid,
														FlowUi::ErrorSite::AppDrawFrame));
	}

	VkImageMemoryBarrier imageBarrier{};
	imageBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	imageBarrier.oldLayout = oldLayout;
	imageBarrier.newLayout = newLayout;
	imageBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	imageBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	imageBarrier.image = image;
	imageBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	imageBarrier.subresourceRange.baseMipLevel = 0;
	imageBarrier.subresourceRange.levelCount = 1;
	imageBarrier.subresourceRange.baseArrayLayer = 0;
	imageBarrier.subresourceRange.layerCount = 1;
	imageBarrier.srcAccessMask = sourceAccessMask;
	imageBarrier.dstAccessMask = destinationAccessMask;

	vkCmdPipelineBarrier(commandBuffer, sourceStageMask, destinationStageMask, 0, 0, nullptr, 0,
						 nullptr, 1, &imageBarrier);
}

} // namespace

Status VulkanRendererService::beginFrame(WindowState& window) noexcept {
	if (const auto valid = validateWindowDomain(window); !valid)
		return unexpectedError(valid.error());
	if (snapshot_.state != RendererDomainState::Ready || window.frames.frames.empty() ||
		window.acquisitionCapability || window.pendingPreparations != 0 ||
		window.pendingOutputs != 0)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::AppAcquireFrame));
	auto& frame = window.frames.getCurrentFrame();
	if (frame.acquisitionPending) {
		const auto completed = nativeStatus(
			FLOWUI_VULKAN_WAIT(timingRecorder_, window.windowId, "flowui.wait.frame_slot_acquire_fence",
				vkWaitForFences(context_.device, 1, &frame.imageAcquired, VK_TRUE, UINT64_MAX)),
			ErrorSite::AppAcquireFrame, frame.storageSubmission.window, [this]() noexcept {
				context_.observeNativeResult(VK_ERROR_DEVICE_LOST, ErrorSite::AppAcquireFrame);
				markLost();
			});
		if (!completed)
			return completed;
		frame.acquisitionPending = false;
	}
	if (frame.submissionPending) {
		const auto completed = nativeStatus(
			FLOWUI_VULKAN_WAIT(timingRecorder_, window.windowId, "flowui.wait.frame_slot_fence",
				vkWaitForFences(context_.device, 1, &frame.inFlight, VK_TRUE, UINT64_MAX)),
			ErrorSite::AppAcquireFrame, frame.storageSubmission.window, [this]() noexcept {
				context_.observeNativeResult(VK_ERROR_DEVICE_LOST, ErrorSite::AppAcquireFrame);
				markLost();
			});
		if (!completed)
			return completed;
		frame.submissionPending = false;
	}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	if (gpuTiming_) {
		FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder_, devSystems::TimingCategory::DevTool,
			devSystems::TimingZoneRole::DevToolWork, "flowui.dev.resolve_gpu_timing");
		gpuTiming_->resolveCompleted(context_, frame.gpuTiming);
	}
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	{
		FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder_, devSystems::TimingCategory::DevTool,
			devSystems::TimingZoneRole::DevToolWork, "flowui.dev.complete_frame_readback");
		devSystems::agentic::frame_capture::complete_slot(context_, window.windowId,
														  window.frames.currentFrame);
	}
#endif
	adoptPendingNativeLoss();
	if (snapshot_.state == RendererDomainState::Lost)
		return unexpectedError(
			makeError(ErrorCode::VulkanDeviceLost, ErrorSite::AppAcquireFrame, window.windowId));
	if (storage_ != nullptr && frame.storageSubmission) {
		try {
			storage_->noteCompleted(CompletionProofAuthority::observe(frame.storageSubmission));
			context_.nativeViewportUses.complete(frame.storageSubmission);
		} catch (...) {
			return unexpectedError(detail::currentExceptionError(ErrorSite::AppAcquireFrame));
		}
		frame.workReport.outcome = WorkReportOutcome::Completed;
		frame.workReport.stage = WorkReportStage::Completion;
		frame.workReports.publish(frame.workReport);
		frame.workReports.reset();
		frame.storageSubmission = {};
	}
	window.recordingPrepared = false;
	return {};
}

Result<FrameAcquisition> VulkanRendererService::acquireFrame(WindowState& window,
															 WindowId id) noexcept {
	if (const auto valid = validateWindowDomain(window); !valid)
		return unexpectedError(valid.error());
	if (snapshot_.state != RendererDomainState::Ready || window.frames.frames.empty() ||
		window.requiresTargetReplacement || window.acquisitionCapability)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::AppAcquireFrame, id));
	auto& frame = window.frames.getCurrentFrame();
	const auto reset = nativeStatus(vkResetFences(context_.device, 1, &frame.imageAcquired),
									ErrorSite::AppAcquireFrame, id, [this]() noexcept {
										context_.observeNativeResult(VK_ERROR_DEVICE_LOST,
																	 ErrorSite::AppAcquireFrame);
										markLost();
									});
	if (!reset)
		return unexpectedError(reset.error());
	std::uint32_t imageIndex = 0;
	context_.nativeWorkMayHaveEscaped.store(true, std::memory_order_release);
	nativeGraphicsRetired_ = false;
	const VkResult result = FLOWUI_VULKAN_WAIT(timingRecorder_, id, "flowui.wait.acquire_image",
		vkAcquireNextImageKHR(context_.device, window.swapchain.swapchain.swapchain, UINT64_MAX,
							  frame.imageAvailable, frame.imageAcquired, &imageIndex));
	context_.observeNativeResult(result, ErrorSite::AppAcquireFrame);
	frame.acquisitionPending = result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR;
	window.acquiredForAttempt = frame.acquisitionPending;
	if (result == VK_ERROR_OUT_OF_DATE_KHR)
		return FrameAcquisition{0, static_cast<std::uint32_t>(result),
								FrameAcquisitionState::OutOfDate};
	if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
		return unexpectedError(
			nativeStatus(result, ErrorSite::AppAcquireFrame, id, [this]() noexcept {
				markLost();
			}).error());
	FrameAcquisition acquisition{imageIndex, static_cast<uint32_t>(result),
								 result == VK_SUCCESS ? FrameAcquisitionState::Ready
													  : FrameAcquisitionState::Suboptimal};
	window.acquisitionOwner = this;
	RendererAcquisitionAccess::attach(acquisition, &window, &acquisitionLifetime);
	if (imageIndex >= window.swapchain.swapchain.views.size() ||
		imageIndex >= window.swapchain.imageInFlight.size() ||
		imageIndex >= window.swapchain.layouts.size() ||
		imageIndex >= window.swapchain.renderFinished.size())
		return unexpectedError(makeError(ErrorCode::SwapchainImageInvalid,
										 ErrorSite::AppAcquireFrame, id, imageIndex));
	if (window.swapchain.imageInFlight[imageIndex] != VK_NULL_HANDLE) {
		const auto completed = nativeStatus(
			FLOWUI_VULKAN_WAIT(timingRecorder_, id, "flowui.wait.swapchain_image_fence",
				vkWaitForFences(context_.device, 1, &window.swapchain.imageInFlight[imageIndex],
								VK_TRUE, UINT64_MAX)),
			ErrorSite::AppAcquireFrame, id, [this]() noexcept {
				context_.observeNativeResult(VK_ERROR_DEVICE_LOST, ErrorSite::AppAcquireFrame);
				markLost();
			});
		if (!completed)
			return unexpectedError(completed.error());
	}
	window.swapchain.imageInFlight[imageIndex] = frame.inFlight;
	return acquisition;
}

Status VulkanRendererService::beginCommandRecording(FrameVk::Frame& frame, WindowId window) noexcept {
#if FLOWUI_CONFIG_DEV_MODE
	FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder_, devSystems::TimingCategory::RendererCpu,
		devSystems::TimingZoneRole::Work, "flowui.renderer.command_buffer_begin");
#endif
	const auto onLoss = [this]() noexcept {
		context_.observeNativeResult(VK_ERROR_DEVICE_LOST, ErrorSite::AppDrawFrame);
		markLost();
	};
	const auto reset = nativeStatus(vkResetCommandPool(context_.device, frame.pool, 0),
		ErrorSite::AppDrawFrame, window, onLoss);
	if (!reset)
		return reset;
	VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	return nativeStatus(vkBeginCommandBuffer(frame.cmd, &beginInfo),
		ErrorSite::AppDrawFrame, window, onLoss);
}

Result<FrameRecordingResult>
VulkanRendererService::recordFrame(WindowState& window, WindowId id, std::uint32_t imageIndex,
								   const PreparedFrame& prepared, ViewPortManager& viewports
#if FLOWUI_CONFIG_DEV_MODE
								   ,
								   devSystems::DevMonitoringAndReporting& monitoring,
								   devSystems::WindowFrameKey timingFrame,
								   devSystems::AppTickId tick
#endif
								   ) noexcept {
	if (snapshot_.state != RendererDomainState::Ready || window.frames.frames.empty() ||
		!window.acquiredForAttempt || !window.acquisitionCapability ||
		window.acquisitionCapability->imageIndex != imageIndex || window.recordingPrepared ||
		prepared.lease_.frame.frameSlot != window.frames.currentFrame ||
		imageIndex >= window.swapchain.layouts.size() || prepared.epoch == 0 ||
		prepared.jobsOnly_ || prepared.owner_ != this || prepared.window_ != &window ||
		prepared.targetGeneration_ != window.targetGeneration ||
		prepared.deviceEpoch_ != snapshot_.deviceEpoch)
		return unexpectedError(
			makeError(ErrorCode::PreparedFrameStale, ErrorSite::AppDrawFrame, id));
	if (const auto valid = validateWindowDomain(window); !valid)
		return unexpectedError(valid.error());
	window.recordingPrepared = false;
	try {
		auto& frame = window.frames.getCurrentFrame();
		if (const auto begun = beginCommandRecording(frame, id); !begun)
			return unexpectedError(begun.error());
#if FLOWUI_CONFIG_DEV_MODE
		auto* recorder = timingRecorder_;
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		auto gpuTiming = gpuTiming_ ? gpuTiming_->beginFrameRecording(context_, frame.gpuTiming,
																	  frame.cmd, timingFrame, tick)
									: devSystems::GpuTimingCommandContext{};
#endif
#endif
		transitionSwapchainImageLayout(frame.cmd, window.swapchain.swapchain.images[imageIndex],
									   window.swapchain.layouts[imageIndex],
									   VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL);
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		const auto observationFailuresBefore =
			devSystems::agentic::frame_capture::failure_count(context_);
#endif
		const auto viewportStatus =
			recordViewport(viewports, {.commandBuffer = frame.cmd,
									   .frameSlot = window.frames.currentFrame
#if FLOWUI_CONFIG_DEV_MODE
									   ,
										   .timing = recorder
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
										   ,
									   .gpuTiming = &gpuTiming
#endif
#endif
									  });
		if (!viewportStatus)
			return unexpectedError(viewportStatus.error());
		window.renderer.recordPreparedFrame(context_, frame.cmd, window.swapchain.swapchain.extent,
											window.swapchain.swapchain.views[imageIndex],
											window.frames.currentFrame, prepared
#if FLOWUI_CONFIG_DEV_MODE
											,
												recorder
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
												, &gpuTiming
#endif
#endif
		);
		FrameRecordingResult outcome{};
		outcome.observationInterrupted = window.observationPreparationInterrupted;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		outcome.observationInterrupted =
			outcome.observationInterrupted || devSystems::agentic::frame_capture::failure_count(
												  context_) != observationFailuresBefore;
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		if (devSystems::agentic::frame_capture::requested(context_) &&
			devSystems::agentic::frame_capture::supports_surface(context_, window.surface)) {
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder_, devSystems::TimingCategory::DevTool,
				devSystems::TimingZoneRole::DevToolWork, "flowui.dev.record_frame_readback");
			const auto captured = devSystems::agentic::frame_capture::record(
				context_, frame.cmd, window.swapchain.swapchain.images[imageIndex],
				window.swapchain.swapchain.extent, window.swapchain.swapchain.format,
				VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, id, window.frames.currentFrame, "window", {},
				window.swapchain.swapchain.colorSpace);
			outcome.observationInterrupted = outcome.observationInterrupted || !captured;
		}
#endif
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(recorder, devSystems::TimingCategory::RendererCpu,
				devSystems::TimingZoneRole::Work, "flowui.renderer.command_buffer_end");
#endif
			transitionSwapchainImageLayout(frame.cmd, window.swapchain.swapchain.images[imageIndex],
									   VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
									   VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
			if (gpuTiming_)
				gpuTiming_->endFrameRecording(gpuTiming, frame.cmd);
#endif
			const auto ended = nativeStatus(
				vkEndCommandBuffer(frame.cmd), ErrorSite::AppDrawFrame, id, [this]() noexcept {
					context_.observeNativeResult(VK_ERROR_DEVICE_LOST, ErrorSite::AppDrawFrame);
					markLost();
				});
			if (!ended)
				return unexpectedError(ended.error());
		}
		window.prospectiveLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
		window.recordingImageIndex = imageIndex;
		window.recordingPrepared = true;
		return outcome;
	} catch (...) {
		return unexpectedError(detail::currentExceptionError(ErrorSite::AppDrawFrame));
	}
}

} // namespace FlowUi::detail::renderer

namespace FlowUi::detail::renderer {

void VulkanRendererService::configureDiagnostics(bool gpuTiming, bool gpuMemory) noexcept {
	context_.flags.set_flag(VulkanContext::Flag::dev_gpu_timing_requested, gpuTiming);
	context_.flags.set_flag(VulkanContext::Flag::dev_gpu_memory_requested, gpuMemory);
}

RendererHardwareSnapshot VulkanRendererService::hardwareSnapshot() const noexcept {
	RendererHardwareSnapshot result{};
	if (context_.phys == VK_NULL_HANDLE)
		return result;
	VkPhysicalDeviceProperties properties{};
	vkGetPhysicalDeviceProperties(context_.phys, &properties);
	std::copy_n(properties.deviceName, result.deviceName.size(), result.deviceName.begin());
	result.vendorId = properties.vendorID;
	result.deviceId = properties.deviceID;
	result.driverVersion = properties.driverVersion;
	return result;
}

PixelExtent VulkanRendererService::targetExtent(const WindowState& window) const noexcept {
	return {window.swapchain.swapchain.extent.width, window.swapchain.swapchain.extent.height};
}
RendererTargetSnapshot
VulkanRendererService::targetSnapshot(const WindowState& window) const noexcept {
	const auto format = window.swapchain.swapchain.format;
	const bool srgb = format == VK_FORMAT_R8G8B8A8_SRGB || format == VK_FORMAT_B8G8R8A8_SRGB;
	return {.targetGeneration = window.targetGeneration,
			.deviceEpoch = window.deviceEpoch,
			.requestedExtent = window.requestedExtent,
			.activeExtent = targetExtent(window),
			.framesInFlight = static_cast<uint32_t>(window.frames.frames.size()),
			.actualPresentMode = presentationMode(window),
			.availability = snapshot_.state == RendererDomainState::Lost ? TargetAvailability::Lost
							: snapshot_.state == RendererDomainState::Draining
								? TargetAvailability::Closing
							: drawable(window) ? TargetAvailability::Ready
											   : TargetAvailability::Unavailable,
			.colorProfile = srgb ? OutputColorProfile::Srgb : OutputColorProfile::Linear};
}

std::uint32_t VulkanRendererService::frameSlot(const WindowState& window) const noexcept {
	return window.frames.currentFrame;
}
bool VulkanRendererService::drawable(const WindowState& window) const noexcept {
	return window.requestedExtent.drawable() && !window.frames.frames.empty() &&
		   window.swapchain.swapchain.swapchain != VK_NULL_HANDLE &&
		   !window.swapchain.swapchain.views.empty() && targetExtent(window).drawable();
}
Result<VulkanRendererService::PreparedFrame>
VulkanRendererService::prepare(WindowState& window, ViewPortManager& viewports,
							   const storage::FrameToken& frame,
							   const render::PacketTarget& expectedTarget, render::RenderInput input
#if FLOWUI_CONFIG_DEV_MODE
							   ,
							   devSystems::DevTimingRecorder* timingRecorder
#endif
							   ) noexcept {
	if (const auto valid = validateWindowDomain(window); !valid)
		return unexpectedError(valid.error());
	if (storage_ == nullptr || snapshot_.state != RendererDomainState::Ready ||
		frame.scope != storage::FrameScope::WindowFrame || window.pendingPreparations != 0 ||
		window.pendingOutputs != 0)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::RendererConvertCommands));
	const auto activeExtent = targetExtent(window);
	if (frame.frameSlot != window.frames.currentFrame || frame.window != window.windowId ||
		frame.domainIdentity != storage_->storageDomainIdentity() ||
		expectedTarget.domainIdentity != frame.domainIdentity ||
		expectedTarget.window != frame.window || expectedTarget.frameEpoch != frame.epoch ||
		expectedTarget.extent.width != activeExtent.width ||
		expectedTarget.extent.height != activeExtent.height)
		return unexpectedError(makeError(ErrorCode::RendererGenerationStale,
										 ErrorSite::RendererConvertCommands, frame.window));
	auto reporting = workReports_.reserve();
	if (!reporting)
		return unexpectedError(reporting.error());
	WorkReport report{.graphicsDomainIdentity = snapshot_.domainIdentity,
					  .deviceEpoch = snapshot_.deviceEpoch,
					  .attemptIdentity = reporting->attemptIdentity(),
					  .frameEpoch = frame.epoch,
					  .targetGeneration = window.targetGeneration,
					  .window = frame.window,
					  .scope = frame.scope,
					  .operation = WorkOperation::WindowFrame};
	try {
		// Validate actual storage admission and every layer before progressing native work.
		const auto admittedArena =
			storage_->frameArena(frame, storage::MemoryClass::FrameTransient);
		if (admittedArena.epoch != frame.epoch || admittedArena.allocateFunction == nullptr)
			throw FlowUiException(makeError(ErrorCode::RendererGenerationStale,
											ErrorSite::RendererConvertCommands, frame.window));
		for (const auto& layer : input.layers)
			if (const auto valid = render::validatePacketTarget(layer.view(), expectedTarget);
				!valid)
				throw FlowUiException(valid.error());
		while (storage_->queuedUploadCount() != 0) {
			const auto submitted = progressTransfers({.maximumCompletions = 32});
			if (!submitted) {
				report.error = submitted.error();
				report.outcome = WorkReportOutcome::RejectedNoWork;
				report.stage = WorkReportStage::Preparation;
				reporting->publish(report);
				return unexpectedError(submitted.error());
			}
		}

		auto encoded =
			window.renderer.prepareFrame(context_, *storage_, frame, expectedTarget, input
#if FLOWUI_CONFIG_DEV_MODE
										 ,
										 timingRecorder
#endif
			);
		while (storage_->queuedUploadCount() != 0) {
			const auto submitted = progressTransfers({.maximumCompletions = 32});
			if (!submitted) {
				report.error = submitted.error();
				report.outcome = WorkReportOutcome::RejectedNoWork;
				report.stage = WorkReportStage::Preparation;
				reporting->publish(report);
				return unexpectedError(submitted.error());
			}
		}
		window.observationPreparationInterrupted = false;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		if (devSystems::agentic::frame_capture::requested(context_)) {
			const auto observation = devSystems::agentic::frame_capture::prepareFrame(
				context_, *storage_, frame, viewports, window.swapchain.swapchain.extent,
				window.swapchain.swapchain.format, window.swapchain.swapchain.colorSpace,
				window.surface);
			window.observationPreparationInterrupted = !observation;
		}
#endif
		adoptPendingNativeLoss();
		if (snapshot_.state == RendererDomainState::Lost)
			return unexpectedError(
				makeError(ErrorCode::VulkanDeviceLost, ErrorSite::AppSubmitFrame, frame.window));
		PreparedSubmission prepared{};
		static_cast<PreparedUiFrame&>(prepared) = encoded;
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder, devSystems::TimingCategory::Prepare,
				devSystems::TimingZoneRole::Work, "flowui.storage.seal_frame");
#endif
			prepared.lease_ = storage_->sealFrame(frame);
		}
		prepared.owner_ = this;
		prepared.window_ = &window;
		prepared.viewports_ = &viewports;
		prepared.targetGeneration_ = window.targetGeneration;
		prepared.deviceEpoch_ = snapshot_.deviceEpoch;
		prepared.reports_ = std::move(*reporting);
		prepared.report_ = report;
		++window.pendingPreparations;
		return prepared;
	} catch (...) {
		report.error = detail::currentExceptionError(ErrorSite::RendererConvertCommands);
		report.outcome = WorkReportOutcome::RejectedNoWork;
		report.stage = WorkReportStage::Preparation;
		reporting->publish(report);
		return unexpectedError(report.error);
	}
}

} // namespace FlowUi::detail::renderer

namespace FlowUi::detail::renderer {
void VulkanRendererService::consumeAcquisition(WindowState& window) noexcept {
	if (window.acquisitionCapability)
		RendererAcquisitionAccess::consume(*window.acquisitionCapability);
	window.acquisitionCapability = nullptr;
	window.acquisitionOwner = nullptr;
	window.acquiredForAttempt = false;
}
Status VulkanRendererService::cancelAcquisition(WindowState& window) noexcept {
	if (!window.acquiredForAttempt) {
		consumeAcquisition(window);
		return {};
	}
	if (context_.authoritativeDeviceLost()) {
		consumeAcquisition(window);
		return {};
	}
	const uint32_t resourceSlot = window.frames.currentFrame;
	if (resourceSlot >= window.frames.frames.size())
		return unexpectedError(
			makeError(ErrorCode::PreparedFrameStale, ErrorSite::AppAcquireFrame, window.windowId));
	auto& slot = window.frames.frames[resourceSlot];
	const auto acquired = nativeStatus(
		FLOWUI_VULKAN_WAIT(timingRecorder_, window.windowId, "flowui.wait.cancel_acquire_fence",
			vkWaitForFences(context_.device, 1, &slot.imageAcquired, VK_TRUE, UINT64_MAX)),
		ErrorSite::AppAcquireFrame, window.windowId, [this]() noexcept {
			context_.observeNativeResult(VK_ERROR_DEVICE_LOST, ErrorSite::AppAcquireFrame);
			markLost();
		});
	if (!acquired) {
		markLost();
		return acquired;
	}
	slot.acquisitionPending = false;
	if (terminalPreparing_) {
		window.requiresTargetReplacement = true;
		consumeAcquisition(window);
		return {};
	}
	vkDestroySemaphore(context_.device, slot.imageAvailable, nullptr);
	slot.imageAvailable = VK_NULL_HANDLE;
	VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
	const auto replacement = nativeStatus(
		vkCreateSemaphore(context_.device, &semaphoreInfo, nullptr, &slot.imageAvailable),
		ErrorSite::AppAcquireFrame, window.windowId, [this]() noexcept {
			context_.observeNativeResult(VK_ERROR_DEVICE_LOST, ErrorSite::AppAcquireFrame);
			markLost();
		});
	window.requiresTargetReplacement = true;
	consumeAcquisition(window);
	return replacement;
}
void VulkanRendererService::acquisitionLifetime(void* context, const FrameAcquisition* acquisition,
												AcquisitionLifetimeAction action) noexcept {
	auto& window = *static_cast<WindowState*>(context);
	if (action == AcquisitionLifetimeAction::Relocated) {
		window.acquisitionCapability = acquisition;
		return;
	}
	if (window.acquisitionCapability != acquisition || !window.acquisitionOwner)
		return;
	// The CPU value is being destroyed. Retain any failed native acquire retirement in
	// the window, but never retain a hook address into the destroyed value.
	window.acquisitionCapability = nullptr;
	const auto status = window.acquisitionOwner->cancelAcquisition(window);
	window.acquisitionOwner = nullptr;
	if (!status)
		detail::reportErrorEvent({.error = status.error(), .kind = ErrorEventKind::Reported});
}

Status VulkanRendererService::cancelFrame(WindowState& window, const storage::FrameToken& frame,
										  ViewPortManager& viewports) noexcept {
	if (!frame)
		return {};
	if (const auto valid = validateWindowDomain(window); !valid)
		return valid;
	if (!storage_ || frame.window != window.windowId ||
		frame.domainIdentity != storage_->storageDomainIdentity() ||
		(frame.scope != storage::FrameScope::WindowFrame &&
		 frame.scope != storage::FrameScope::OffscreenJob))
		return unexpectedError(
			makeError(ErrorCode::PreparedFrameStale, ErrorSite::AppSubmitFrame, frame.window));
	if (window.canceledFrameEpoch == frame.epoch)
		return {};
	if (frameWorkEscaped(window, frame))
		return unexpectedError(makeError(ErrorCode::StorageSubmissionProtocolViolation,
										 ErrorSite::AppSubmitFrame, frame.window));
	if (storage_ == nullptr)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::AppSubmitFrame, frame.window));
	try {
		if (const auto acquisition = cancelAcquisition(window); !acquisition)
			return acquisition;
		cancelViewport(viewports, frame.epoch);
		storage_->cancelFrame(frame);
		window.canceledFrameEpoch = frame.epoch;
		window.recordingPrepared = false;
		context_.nativeViewportUses.discard(frame);
		return {};
	} catch (...) {
		return unexpectedError(detail::currentExceptionError(ErrorSite::AppSubmitFrame));
	}
}

bool VulkanRendererService::frameWorkEscaped(const WindowState& window,
											 const storage::FrameToken& frame) const noexcept {
	return storage_ && frame && frame.window == window.windowId &&
		   frame.domainIdentity == storage_->storageDomainIdentity() &&
		   (window.acceptedFrameEpoch == frame.epoch || window.uncertainFrameEpoch == frame.epoch);
}
} // namespace FlowUi::detail::renderer

namespace FlowUi::detail::renderer {
Status VulkanRendererService::advanceFrame(WindowState& window) noexcept {
	if (const auto valid = validateWindowDomain(window); !valid)
		return valid;
	if (snapshot_.state != RendererDomainState::Ready || window.frames.frames.empty() ||
		window.acquisitionCapability || window.pendingOutputs != 0 ||
		window.pendingPreparations != 0)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppSubmitFrame, window.windowId));
	window.frames.advance();
	return {};
}
PresentMode VulkanRendererService::presentationMode(const WindowState& window) const noexcept {
	if (window.swapchain.swapchain.present_mode == VK_PRESENT_MODE_MAILBOX_KHR)
		return PresentMode::Mailbox;
	if (window.swapchain.swapchain.present_mode == VK_PRESENT_MODE_IMMEDIATE_KHR)
		return PresentMode::Immediate;
	return PresentMode::Fifo;
}
VulkanRendererService::UiEncoder& VulkanRendererService::uiEncoder(WindowState& window) noexcept {
	return window.renderer;
}
} // namespace FlowUi::detail::renderer

namespace FlowUi::detail::renderer {
void VulkanRendererService::PreparedSubmission::disarm() noexcept {
	if (owner_ != nullptr && window_ != nullptr && window_->pendingPreparations != 0)
		--window_->pendingPreparations;
	owner_ = nullptr;
	window_ = nullptr;
	viewports_ = nullptr;
	lease_ = {};
	reports_.reset();
}
VulkanRendererService::PreparedSubmission::~PreparedSubmission() noexcept {
	if (owner_ != nullptr) {
		const auto canceled = owner_->cancelPrepared(std::move(*this));
		if (!canceled)
			detail::terminateForFatalError(canceled.error());
	}
}
VulkanRendererService::PreparedSubmission::PreparedSubmission(PreparedSubmission&& other) noexcept
	: PreparedUiFrame(std::exchange(static_cast<PreparedUiFrame&>(other), {})),
	  owner_(std::exchange(other.owner_, nullptr)), window_(std::exchange(other.window_, nullptr)),
	  viewports_(std::exchange(other.viewports_, nullptr)), reports_(std::move(other.reports_)),
	  report_(other.report_), lease_(std::exchange(other.lease_, {})),
	  targetGeneration_(other.targetGeneration_), deviceEpoch_(other.deviceEpoch_),
	  jobsOnly_(other.jobsOnly_) {}
VulkanRendererService::PreparedSubmission&
VulkanRendererService::PreparedSubmission::operator=(PreparedSubmission&& other) noexcept {
	if (this != &other) {
		if (owner_ != nullptr) {
			const auto canceled = owner_->cancelPrepared(std::move(*this));
			if (!canceled)
				detail::terminateForFatalError(canceled.error());
		}
		static_cast<PreparedUiFrame&>(*this) =
			std::exchange(static_cast<PreparedUiFrame&>(other), {});
		owner_ = std::exchange(other.owner_, nullptr);
		window_ = std::exchange(other.window_, nullptr);
		viewports_ = std::exchange(other.viewports_, nullptr);
		reports_ = std::move(other.reports_);
		report_ = other.report_;
		lease_ = std::exchange(other.lease_, {});
		targetGeneration_ = other.targetGeneration_;
		deviceEpoch_ = other.deviceEpoch_;
		jobsOnly_ = other.jobsOnly_;
	}
	return *this;
}
Status VulkanRendererService::cancelPrepared(PreparedSubmission&& prepared) noexcept {
	PreparedSubmission& owned = prepared;
	if (owned.owner_ == nullptr)
		return {};
	if (owned.owner_ != this || owned.window_ == nullptr || owned.viewports_ == nullptr)
		return unexpectedError(
			makeError(ErrorCode::StorageSubmissionProtocolViolation, ErrorSite::AppSubmitFrame));
	const auto canceled = cancelFrame(*owned.window_, owned.lease_.frame, *owned.viewports_);
	if (!canceled)
		return canceled;
	owned.report_.outcome = WorkReportOutcome::Cancelled;
	owned.report_.stage = WorkReportStage::Recording;
	owned.reports_.publish(owned.report_);
	owned.disarm();
	return canceled;
}
} // namespace FlowUi::detail::renderer

namespace FlowUi::detail::renderer {
Result<VulkanRendererService::PreparedFrame>
VulkanRendererService::prepareJobs(WindowState& window, ViewPortManager& viewports,
								   const storage::FrameToken& frame) noexcept {
	if (const auto valid = validateWindowDomain(window); !valid)
		return unexpectedError(valid.error());
	if (!storage_ || snapshot_.state != RendererDomainState::Ready || !frame ||
		frame.scope != storage::FrameScope::OffscreenJob || frame.window != window.windowId ||
		frame.frameSlot != window.frames.currentFrame || window.acquiredForAttempt ||
		window.pendingPreparations != 0 || window.pendingOutputs != 0 ||
		frame.frameSlot >= window.frames.frames.size() ||
		window.frames.frames[frame.frameSlot].submissionPending)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppSubmitFrame, frame.window));
	auto reporting = workReports_.reserve();
	if (!reporting)
		return unexpectedError(reporting.error());
	WorkReport report{.graphicsDomainIdentity = snapshot_.domainIdentity,
					  .deviceEpoch = snapshot_.deviceEpoch,
					  .attemptIdentity = reporting->attemptIdentity(),
					  .frameEpoch = frame.epoch,
					  .targetGeneration = window.targetGeneration,
					  .window = frame.window,
					  .scope = frame.scope,
					  .operation = WorkOperation::ViewportJob};
	try {
		while (storage_->queuedUploadCount() != 0) {
			const auto submitted = progressTransfers({.maximumCompletions = 32});
			if (!submitted) {
				report.error = submitted.error();
				report.outcome = WorkReportOutcome::RejectedNoWork;
				report.stage = WorkReportStage::Preparation;
				reporting->publish(report);
				return unexpectedError(submitted.error());
			}
		}

		PreparedSubmission prepared{};
		prepared.epoch = frame.epoch;
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder_, devSystems::TimingCategory::Prepare,
				devSystems::TimingZoneRole::Work, "flowui.storage.seal_job");
#endif
			prepared.lease_ = storage_->sealJob(frame);
		}
		prepared.owner_ = this;
		prepared.window_ = &window;
		prepared.viewports_ = &viewports;
		prepared.targetGeneration_ = window.targetGeneration;
		prepared.deviceEpoch_ = snapshot_.deviceEpoch;
		prepared.jobsOnly_ = true;
		prepared.reports_ = std::move(*reporting);
		prepared.report_ = report;
		window.recordingPrepared = false;
		++window.pendingPreparations;
		return prepared;
	} catch (...) {
		report.error = detail::currentExceptionError(ErrorSite::AppSubmitFrame);
		report.outcome = WorkReportOutcome::RejectedNoWork;
		report.stage = WorkReportStage::Preparation;
		reporting->publish(report);
		return unexpectedError(report.error);
	}
}

Result<FrameRecordingResult>
VulkanRendererService::recordJobs(WindowState& window, const PreparedFrame& prepared,
								  ViewPortManager& viewports) noexcept {
	if (const auto valid = validateWindowDomain(window); !valid)
		return unexpectedError(valid.error());
	if (snapshot_.state != RendererDomainState::Ready || !prepared.jobsOnly_ || !prepared.lease_ ||
		prepared.owner_ != this || prepared.window_ != &window ||
		prepared.viewports_ != &viewports || prepared.deviceEpoch_ != snapshot_.deviceEpoch ||
		window.recordingPrepared || window.acquiredForAttempt ||
		prepared.lease_.frame.frameSlot != window.frames.currentFrame ||
		prepared.lease_.frame.frameSlot >= window.frames.frames.size())
		return unexpectedError(
			makeError(ErrorCode::PreparedFrameStale, ErrorSite::AppDrawFrame, window.windowId));
	try {
		auto& frame = window.frames.frames[prepared.lease_.frame.frameSlot];
		if (const auto begun = beginCommandRecording(frame, window.windowId); !begun)
			return unexpectedError(begun.error());
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		const auto appTick = timingRecorder_ ? timingRecorder_->currentAppTick() : 0u;
		devSystems::GpuTimingCommandContext gpuTiming{};
		if (gpuTiming_) {
			if (appTick != 0u)
				gpuTiming = gpuTiming_->beginFrameRecording(context_, frame.gpuTiming, frame.cmd,
														   {}, appTick);
			else
				gpuTiming_->cancelRecording(frame.gpuTiming);
		}
#endif
		const auto recorded =
			recordViewport(viewports, {.commandBuffer = frame.cmd,
									   .frameSlot = prepared.lease_.frame.frameSlot
#if FLOWUI_CONFIG_DEV_MODE
									   ,
										   .timing = timingRecorder_
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
										   ,
										   .gpuTiming = &gpuTiming
#endif
#endif
									  });
		if (!recorded)
			return unexpectedError(recorded.error());
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder_, devSystems::TimingCategory::RendererCpu,
				devSystems::TimingZoneRole::Work, "flowui.renderer.job_command_buffer_end");
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
			if (gpuTiming_)
				gpuTiming_->endFrameRecording(gpuTiming, frame.cmd);
#endif
#endif
			const auto ended = nativeStatus(vkEndCommandBuffer(frame.cmd), ErrorSite::AppDrawFrame,
											window.windowId, [this]() noexcept {
												context_.observeNativeResult(VK_ERROR_DEVICE_LOST,
																			 ErrorSite::AppDrawFrame);
												markLost();
											});
			if (!ended)
				return unexpectedError(ended.error());
		}
		window.recordingPrepared = true;
		return FrameRecordingResult{};
	} catch (...) {
		return unexpectedError(detail::currentExceptionError(ErrorSite::AppDrawFrame));
	}
}
} // namespace FlowUi::detail::renderer
