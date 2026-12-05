#include "FlowUi/Private/Core/managers/storage/StorageBinding.hpp"
#define FLOWUI_INTERNAL_VIEWPORT_MANAGER 1
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#include "FlowUi/Public/Core/managers/IconManager.hpp"
#include "FlowUi/Public/Core/managers/ImageManager.hpp"
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"
#if FLOW_UI_DEV_MODE
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>

#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanAgenticFrameCapture.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/StorageFormatConversions.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/ViewportStorageController.hpp"
#include "FlowUi/Private/Core/managers/storage/ManagerStateAccess.hpp"
#include "FlowUi/Private/Core/managers/storage/ResourceKeyNormalization.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp"
#if FLOW_UI_DEV_MODE
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanGpuTiming.hpp"
#endif

namespace {

using FlowUi::detail::manager_storage::ViewportRecordFlag;

void vkCheck(VkResult result, const VulkanContext& context) {
	context.observeNativeResult(result, FlowUi::ErrorSite::ViewportRecord);
	if (result == VK_SUCCESS)
		return;
	FlowUi::ErrorCode code = result == VK_ERROR_DEVICE_LOST
								 ? FlowUi::ErrorCode::VulkanDeviceLost
								 : FlowUi::ErrorCode::VulkanNativeCallFailed;
	if (result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
		code = FlowUi::ErrorCode::AllocationFailed;
	}
	throw FlowUi::FlowUiException(FlowUi::makeError(code, FlowUi::ErrorSite::ViewportRecord, 0u, 0u,
													static_cast<std::uint32_t>(result)));
}

void transitionViewportImageLayout(VkCommandBuffer commandBuffer, VkImage image,
								   VkImageLayout oldLayout, VkImageLayout newLayout) {
	if (oldLayout == newLayout || !image || !commandBuffer)
		return;
	VkPipelineStageFlags srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
	VkPipelineStageFlags dstStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
	VkAccessFlags srcAccess = 0, dstAccess = 0;
	if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED && newLayout == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL) {
		dstStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
		dstAccess = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	} else if (oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
			   newLayout == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL) {
		srcStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
		dstStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
		srcAccess = VK_ACCESS_SHADER_READ_BIT;
		dstAccess = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	} else if (oldLayout == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL &&
			   newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
		srcStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
		dstStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
		srcAccess = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		dstAccess = VK_ACCESS_SHADER_READ_BIT;
	} else if (oldLayout == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL &&
			   newLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
		srcStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
		dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
		srcAccess = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		dstAccess = VK_ACCESS_TRANSFER_READ_BIT;
	} else if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED &&
			   newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
		dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
		dstAccess = VK_ACCESS_TRANSFER_WRITE_BIT;
	} else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL &&
			   newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
		srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
		dstStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
		srcAccess = VK_ACCESS_TRANSFER_READ_BIT;
		dstAccess = VK_ACCESS_SHADER_READ_BIT;
	} else if (oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
			   newLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
		srcStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
		dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
		srcAccess = VK_ACCESS_SHADER_READ_BIT;
		dstAccess = VK_ACCESS_TRANSFER_READ_BIT;
	} else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL &&
			   newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
		srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
		dstStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
		srcAccess = VK_ACCESS_TRANSFER_WRITE_BIT;
		dstAccess = VK_ACCESS_SHADER_READ_BIT;
	} else {
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::ViewportRecordingFailed,
														FlowUi::ErrorSite::ViewportRecord));
	}
	VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
	barrier.oldLayout = oldLayout;
	barrier.newLayout = newLayout;
	barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.image = image;
	barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	barrier.subresourceRange.levelCount = 1;
	barrier.subresourceRange.layerCount = 1;
	barrier.srcAccessMask = srcAccess;
	barrier.dstAccessMask = dstAccess;
	vkCmdPipelineBarrier(commandBuffer, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

void recordPreservedTargetCopies(FlowUi::detail::manager_storage::ViewportRecord& record,
								 VkCommandBuffer commands, uint64_t frameEpoch) {
	if (!record.preservePreviousTargets)
		return;
	for (size_t slot = 0; slot < record.previousTargets.images.size(); ++slot) {
		const auto& source = record.previousTargets.images[slot];
		if (!source.initialized)
			continue;
		auto& destination = record.active.images[slot];
		if (destination.pendingFrameEpoch ||
			source.layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
			throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::FramePhaseViolation,
															FlowUi::ErrorSite::ViewportRecord));
		transitionViewportImageLayout(commands, source.nativeImage, source.layout,
									  VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
		transitionViewportImageLayout(commands, destination.nativeImage, destination.layout,
									  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
		VkImageCopy region{};
		region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		region.extent = {source.width, source.height, 1};
		vkCmdCopyImage(commands, source.nativeImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
					   destination.nativeImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
		transitionViewportImageLayout(commands, source.nativeImage,
									  VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, source.layout);
		transitionViewportImageLayout(commands, destination.nativeImage,
									  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
									  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
		destination.pendingFrameEpoch = frameEpoch;
		destination.pendingLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		destination.pendingPreservedContentRevision = source.contentRevision;
#if FLOW_UI_AGENTIC_WORKFLOW
		destination.agentic_producer_app_tick = source.agentic_producer_app_tick;
		destination.agentic_producer_window_frame = source.agentic_producer_window_frame;
		destination.agentic_producer_submission_serial = source.agentic_producer_submission_serial;
		destination.agentic_content_revision = source.agentic_content_revision;
#endif
	}
}

} // namespace

namespace FlowUi {
namespace manager_storage = detail::manager_storage;
namespace storage = detail::storage;

#if FLOWUI_VIEWPORT_INTEROP
Result<bool>
ViewPortManager::registerNativeProducer(ResourceKey key, const NativeViewportCreateInfo& info,
										std::unique_ptr<NativeViewportProducer> producer) noexcept
	try {
	if (!producer)
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
	const auto nameValue = key.value;
	std::vector<ViewportImageSource> declaredInputs(info.common.inputs.viewports.begin(),
													info.common.inputs.viewports.end());
	declaredInputs.reserve(declaredInputs.size() + producer->inputs.size());
	producer->viewportInputs.resize(producer->inputs.size());
	for (size_t inputIndex = 0; inputIndex < producer->inputs.size(); ++inputIndex) {
		const auto& input = producer->inputs[inputIndex];
		if (!input.handle)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportCreate));
		if (!controller_)
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportCreate));
		const auto owner = controller_->textureOwners.find(input.handle.packed());
		if (owner == controller_->textureOwners.end())
			continue;
		const auto* record = owner->second.producer.index < controller_->recordSlots.size()
								 ? controller_->recordSlots[owner->second.producer.index]
								 : nullptr;
		if (!record || record->state.id != owner->second.producer)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportCreate));
		producer->viewportInputs[inputIndex] = ViewportImageSource{
			windowId_, record->state.id, storage_->system().storageDomainIdentity()};
		declaredInputs.emplace_back(producer->viewportInputs[inputIndex]);
	}
	auto copiedInfo = info;
	copiedInfo.common.inputs.viewports = declaredInputs;
	const auto created = createInternal(key, copiedInfo.common, &copiedInfo);
	if (!created)
		return unexpectedError(created.error());
	const auto record = controller_->records.find(nameValue);
	if (record == controller_->records.end())
		detail::terminateForFatalError(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportCreate));
	record->second.state.nativeProducer = std::move(producer);
	record->second.state.nativeProducer->markRegistered();
	return *created;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportCreate));
}
#endif
#if FLOWUI_VIEWPORT_INTEROP
Result<std::reference_wrapper<const ViewPortVulkanInterop>>
ViewPortManager::getVulkanInterop() const noexcept {
	if (!controller_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportLookup));
	return std::cref(controller_->interop);
}

#endif

void ViewPortManager::recordFramePasses(VulkanContext& vk, VkCommandBuffer primary,
										uint32_t frameIndex
#if FLOW_UI_DEV_MODE
										,
										devSystems::DevTimingRecorder* timingRecorder,
										devSystems::GpuTimingCommandContext* gpuTiming
#endif
) {
#if FLOW_UI_DEV_MODE
	FLOWUI_DEV_TIMING_ZONE_IF(timingRecorder, devSystems::TimingCategory::RendererCpu,
							  devSystems::TimingZoneRole::Work, "flowui.viewport.record_all");
#endif
	if (!controller_ || !primary || !vk.device)
		return;
	const uint32_t slot = frameIndex % controller_->framesInFlight;
	for (auto* selected : controller_->recordOrder) {
		auto& record = *selected;
		const auto& key = record.state.key;
		const VkFormat viewportFormat = storage::toVkFormat(record.state.colorFormat);
		if (!record.flags.has_flag(ViewportRecordFlag::referenced_this_frame))
			continue;
#if FLOW_UI_DEV_MODE
		devSystems::GpuCommandTimingZone gpuZone(
			gpuTiming, primary, devSystems::gpu_timing_zones::kViewportPass,
			devSystems::TimingEntityRef{
				.kind = devSystems::TimingEntityKind::Viewport,
				.primaryId = key.value,
			});
#endif
		FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder, devSystems::TimingCategory::RendererCpu,
										   devSystems::TimingZoneRole::Work,
										   "flowui.viewport.record");
		if (slot >= record.active.commands.size() || slot >= record.active.images.size()) {
			detail::terminateForFatalError(makeError(ErrorCode::ViewportGenerationIncomplete,
													 ErrorSite::ViewportRecord,
													 key.value));
		}
		manager_storage::ViewportFrameCommands& frame = record.active.commands[slot];
		manager_storage::ViewportImageResource& image = record.active.images[slot];
		recordPreservedTargetCopies(record, primary, controller_->currentFrameEpoch);
		if (image.pendingFrameEpoch && (image.pendingFrameEpoch != controller_->currentFrameEpoch ||
										!image.pendingPreservedContentRevision))
			throw FlowUiException(
				makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportRecord));
		VkImageLayout recordingLayout =
			image.pendingFrameEpoch ? image.pendingLayout : image.layout;
		const bool separatePass =
			record.state.nativeProducer &&
			record.state.nativeProducer->mode == VulkanViewportMode::SeparatePass;
		if (record.state.native && !separatePass) {
			vkCheck(vkResetCommandPool(vk.device, frame.pool, 0), vk);
			VkCommandBufferInheritanceRenderingInfo inheritanceRendering{
				VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO};
			inheritanceRendering.colorAttachmentCount = 1;
			inheritanceRendering.pColorAttachmentFormats = &viewportFormat;
			inheritanceRendering.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
			VkCommandBufferInheritanceInfo inheritance{
				VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO};
			inheritance.pNext = &inheritanceRendering;
			VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
			begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT |
						  VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
			begin.pInheritanceInfo = &inheritance;
			vkCheck(vkBeginCommandBuffer(frame.commandBuffer, &begin), vk);
			if (record.state.nativeProducer) {
				const ViewPortRenderContext context{
					.commandBuffer = frame.commandBuffer,
					.extent = {image.width, image.height},
					.colorFormat = viewportFormat,
					.frameIndex = slot,
					.key = record.state.key,
					.vulkan = &controller_->interop,
					.inputs = record.state.nativeProducer->preparedInputs,
				};
				FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder, devSystems::TimingCategory::User,
												   devSystems::TimingZoneRole::Work,
												   "flowui.viewport.callback");
				const auto status = record.state.nativeProducer->record(context);
				if (!status)
					throw FlowUiException(status.error());
			}
			vkCheck(vkEndCommandBuffer(frame.commandBuffer), vk);
		} else if (!separatePass && !record.commonPreparedValid) {
			throw FlowUiException(
				makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
		}
		const VkImageLayout previousLayout = recordingLayout;
#if FLOW_UI_AGENTIC_WORKFLOW
		mark_agentic_recorded(record.state.id, slot);
#endif
		controller_->recordNativeAccessBarriers(record, primary, true);
		transitionViewportImageLayout(primary, image.nativeImage, recordingLayout,
									  VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL);
		recordingLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
		VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
		attachment.imageView = image.nativeView;
		attachment.imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
		attachment.loadOp =
			record.state.clearEveryFrame || previousLayout == VK_IMAGE_LAYOUT_UNDEFINED
				? VK_ATTACHMENT_LOAD_OP_CLEAR
				: VK_ATTACHMENT_LOAD_OP_LOAD;
		attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		std::copy(record.state.clearColor.begin(), record.state.clearColor.end(),
				  attachment.clearValue.color.float32);
		VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
		rendering.flags = record.state.native && !separatePass
							  ? VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT
							  : 0;
		rendering.renderArea.extent = {image.width, image.height};
		rendering.layerCount = 1;
		rendering.colorAttachmentCount = 1;
		rendering.pColorAttachments = &attachment;
		vkCmdBeginRendering(primary, &rendering);
		if (record.state.nativeProducer && !separatePass)
			vkCmdExecuteCommands(primary, 1, &frame.commandBuffer);
		vkCmdEndRendering(primary);
		if (separatePass) {
			VkMemoryBarrier preparationDependency{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
			preparationDependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			preparationDependency.dstAccessMask =
				VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
			vkCmdPipelineBarrier(primary, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
								 VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &preparationDependency,
								 0, nullptr, 0, nullptr);
			VulkanSeparatePassContext context{.commandBuffer = primary,
											  .outputImage = image.nativeImage,
											  .outputView = image.nativeView,
											  .extent = {image.width, image.height},
											  .colorFormat = viewportFormat,
											  .frameIndex = slot,
											  .key = record.state.key,
											  .vulkan = &controller_->interop,
											  .inputs =
												  record.state.nativeProducer->preparedInputs};
			const auto result = record.state.nativeProducer->record(context);
			if (!result)
				throw FlowUiException(result.error());
			if (!controller_->nativeStagesSupported(result->finalStages) ||
				result->finalLayout == VK_IMAGE_LAYOUT_UNDEFINED ||
				result->finalLayout == VK_IMAGE_LAYOUT_PREINITIALIZED ||
				result->finalLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)
				throw FlowUiException(
					makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
			VkImageMemoryBarrier finalDependency{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
			finalDependency.srcAccessMask = result->finalAccess;
			finalDependency.dstAccessMask =
				VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			finalDependency.oldLayout = result->finalLayout;
			finalDependency.newLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
			finalDependency.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			finalDependency.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			finalDependency.image = image.nativeImage;
			finalDependency.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
			vkCmdPipelineBarrier(primary, result->finalStages,
								 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0,
								 nullptr, 1, &finalDependency);
		}
		if (!record.state.native && record.commonRenderer) {
			VkMemoryBarrier dependency{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
			dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			dependency.dstAccessMask =
				VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			vkCmdPipelineBarrier(primary, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
								 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 1, &dependency,
								 0, nullptr, 0, nullptr);
			record.commonRenderer->recordPreparedFrame(vk, primary, {image.width, image.height},
													   image.nativeView, slot, record.commonPrepared
#if FLOW_UI_DEV_MODE
													   ,
													   timingRecorder, gpuTiming
#endif
			);
		}
		controller_->recordNativeAccessBarriers(record, primary, false);
#if FLOW_UI_DEV_MODE
		auto& capture = record.pending_capture;
		if (capture.texture && !capture.recorded && !capture.submission &&
			capture.frame_slot == slot && capture.source_generation == record.active.generation) {
			transitionViewportImageLayout(primary, image.nativeImage, recordingLayout,
										  VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
			recordingLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			transitionViewportImageLayout(primary, capture.image.nativeImage,
										  VK_IMAGE_LAYOUT_UNDEFINED,
										  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
			VkImageCopy region{};
			region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
			region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
			region.extent = {image.width, image.height, 1};
			vkCmdCopyImage(primary, image.nativeImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
						   capture.image.nativeImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
						   &region);
			transitionViewportImageLayout(primary, capture.image.nativeImage,
										  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
										  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
			capture.image.pendingLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
			capture.image.pendingFrameEpoch = controller_->currentFrameEpoch;
			capture.recorded = true;
		}
#endif
		transitionViewportImageLayout(primary, image.nativeImage, recordingLayout,
									  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
		recordingLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		image.pendingLayout = recordingLayout;
		image.pendingFrameEpoch = controller_->currentFrameEpoch;
#if FLOW_UI_AGENTIC_WORKFLOW
		const devSystems::agentic::AgenticImageProducerStamp producer{
			.source_image_revision = image.agentic_pending_revision
										 ? image.agentic_pending_revision
										 : image.agentic_content_revision,
			.app_tick = image.agentic_pending_revision ? image.agentic_pending_app_tick
													   : image.agentic_producer_app_tick,
			.window_frame = image.agentic_pending_revision ? image.agentic_pending_window_frame
														   : image.agentic_producer_window_frame,
			.submission_serial =
				image.agentic_pending_revision ? 0u : image.agentic_producer_submission_serial,
			.available =
				image.agentic_pending_revision != 0u || image.agentic_content_revision != 0u,
			.current_submission = image.agentic_pending_revision != 0u,
		};
		// The producer counts failures for the service's visual coverage report.
		static_cast<void>(devSystems::agentic::frame_capture::record(
			vk, primary, image.nativeImage, {image.width, image.height}, viewportFormat,
			recordingLayout, windowId_, slot, "viewport", key, VK_COLOR_SPACE_MAX_ENUM_KHR,
			producer));
#endif
	}
}

} // namespace FlowUi
