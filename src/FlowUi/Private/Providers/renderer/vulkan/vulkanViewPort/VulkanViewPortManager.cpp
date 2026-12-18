#include "FlowUi/Private/Core/Service/managers/storage/StorageBinding.hpp"
#define FLOWUI_INTERNAL_VIEWPORT_MANAGER 1
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#include "FlowUi/Public/Core/Service/managers/IconManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ImageManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"
#if FLOWUI_CONFIG_DEV_MODE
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
#include "FlowUi/Private/Core/Service/managers/storage/ManagerStateAccess.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyNormalization.hpp"
#include "FlowUi/Private/Core/Service/managers/viewports/ViewportManagerAccess.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp"
#if FLOWUI_CONFIG_DEV_MODE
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

void recordOutputDependency(VkCommandBuffer commands, VkImage image,
							const FlowUi::VulkanNativeResourceState& source,
							const FlowUi::VulkanNativeResourceState& destination) noexcept {
	const VkImageMemoryBarrier barrier{
		.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
		.srcAccessMask = source.access,
		.dstAccessMask = destination.access,
		.oldLayout = source.layout,
		.newLayout = destination.layout,
		.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.image = image,
		.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
	};
	vkCmdPipelineBarrier(commands, source.stages, destination.stages, 0, 0, nullptr,
						 0, nullptr, 1, &barrier);
}

constexpr FlowUi::VulkanNativeResourceState colorOutput{
	VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
	VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
	VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL};
constexpr FlowUi::VulkanNativeResourceState transferOutput{
	VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL};
constexpr FlowUi::VulkanNativeResourceState transferSource{
	VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
constexpr FlowUi::VulkanNativeResourceState sampledOutput{
	VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
	VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};

[[nodiscard]] bool
validRawBoundary(const FlowUi::vulkan::OutputBoundary& boundary,
				 const FlowUi::vulkan::VulkanNativeViewportSettings& settings) noexcept {
	const auto stages = boundary.finalStages;
	const auto access = boundary.finalAccess;
	if (boundary.finalLayout == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL ||
		boundary.finalLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
		constexpr VkPipelineStageFlags stagesWithColorWrites =
			VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT |
			VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
		return (stages & stagesWithColorWrites) && (access & VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT) &&
			!(access & ~colorOutput.access);
	}
	return boundary.finalLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL &&
		(settings.outputUsage & VK_IMAGE_USAGE_TRANSFER_DST_BIT) &&
		(stages & (VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT)) &&
		access == VK_ACCESS_TRANSFER_WRITE_BIT;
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
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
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

#if FLOWUI_CONFIG_VIEWPORT_INTEROP
namespace vulkan::viewport_detail {
Result<bool>
registerLegacyViewport(ViewPortManager& manager, ResourceKey key,
					   const VulkanViewportCreateInfo& info,
					   std::unique_ptr<VulkanViewportProducer> producer) noexcept
	try {
	using detail::renderer::NativeViewportBinding;
	using detail::renderer::ViewportManagerAccess;
	auto* controller = ViewportManagerAccess::registry(manager);
	if (!controller)
		return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportCreate));
	if (controller->owningThread != std::this_thread::get_id())
		return unexpectedError(makeError(ErrorCode::WrongThread, ErrorSite::ViewportCreate));
	if (!producer || controller->vk->authoritativeDeviceLost())
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
	const auto configuration = controller->negotiateViewport(info.colorFormat, info.outputUsage);
	if (!configuration)
		return unexpectedError(configuration.error());
	std::vector<ViewportImageSource> declaredInputs(info.common.inputs.viewports.begin(),
													info.common.inputs.viewports.end());
	declaredInputs.reserve(declaredInputs.size() + producer->inputs.size());
	producer->viewportInputs.resize(producer->inputs.size());
	const auto storageDomain = controller->storage->storageDomainIdentity();
	for (size_t inputIndex = 0; inputIndex < producer->inputs.size(); ++inputIndex) {
		const auto& input = producer->inputs[inputIndex];
		if (!input.handle || (input.storageDomainIdentity && input.storageDomainIdentity != storageDomain))
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportCreate));
		const auto owner = controller->textureOwners.find(input.handle.packed());
		if (owner == controller->textureOwners.end())
			continue;
		const auto* record = owner->second.producer.index < controller->recordSlots.size()
								 ? controller->recordSlots[owner->second.producer.index]
								 : nullptr;
		if (!record || record->state.id != owner->second.producer)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportCreate));
		producer->viewportInputs[inputIndex] = ViewportImageSource{
			controller->window, record->state.id, storageDomain};
		declaredInputs.emplace_back(producer->viewportInputs[inputIndex]);
	}
	auto copiedInfo = info;
	copiedInfo.common.inputs.viewports = declaredInputs;
	auto* registered = producer.get();
	const auto created = ViewportManagerAccess::registerNative(
		manager, key, copiedInfo.common, *configuration, NativeViewportBinding::take(std::move(producer)));
	if (created && *created)
		registered->markRegistered();
	return created;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportCreate));
}

Result<bool> registerViewport(ViewPortManager& manager, ResourceKey key,
	const NativeViewportUiSettings& ui, const VulkanNativeViewportSettings& native,
	std::unique_ptr<RecordingCallbacks> callbacks) noexcept try {
	using detail::renderer::NativeViewportBinding;
	using detail::renderer::ViewportManagerAccess;
	const auto roots = getNativeResources(manager);
	if (!roots)
		return unexpectedError(roots.error());
	const bool inPass = native.mode == VulkanViewportMode::InPass;
	const bool separatePass = native.mode == VulkanViewportMode::SeparatePass;
	const bool clear = native.outputContents == OutputContents::Clear;
	const bool load = native.outputContents == OutputContents::Load;
	const bool discard = native.outputContents == OutputContents::Discard;
	const bool attachment = native.initialAccess == OutputAccess::ColorAttachment;
	const bool transfer = native.initialAccess == OutputAccess::TransferDestination;
	if (!callbacks || (!inPass && !separatePass) || (!clear && !load && !discard) ||
		(!attachment && !transfer) || (discard && !separatePass) ||
		(transfer && (!discard || !(native.outputUsage & VK_IMAGE_USAGE_TRANSFER_DST_BIT))) ||
		(native.outputUsage & VK_IMAGE_USAGE_STORAGE_BIT))
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	if (!discard &&
		(!std::ranges::all_of(native.clearColor, [](float channel) noexcept {
			return std::isfinite(channel) && channel >= 0.0f && channel <= 1.0f;
		}) || std::ranges::any_of(std::span(native.clearColor).first<3>(),
			 [&](float channel) noexcept { return channel > native.clearColor[3]; })))
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	const auto* controller = ViewportManagerAccess::registry(manager);
	const auto configuration = controller->negotiateViewport(native.colorFormat, native.outputUsage);
	if (!configuration)
		return unexpectedError(configuration.error());
	const ViewPortCreateInfo common{
		.clearColor = native.clearColor,
		.inputs = ui.inputs,
		.pixelExtent = ui.pixelExtent,
		.sizingPolicy = ui.sizingPolicy,
		.limitPolicy = ui.limitPolicy,
		.resizeHysteresisPixels = ui.resizeHysteresisPixels,
		.clearEveryFrame = !load,
	};
	return ViewportManagerAccess::registerNative(manager, key, common, *configuration,
		NativeViewportBinding::take(VulkanViewportProducer::createRaw(native, std::move(callbacks))));
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportCreate));
}
} // namespace vulkan::viewport_detail
#endif

namespace vulkan {
Result<std::reference_wrapper<const VulkanResources>>
getNativeResources(const ViewPortManager& manager) noexcept {
	const auto* controller = detail::renderer::ViewportManagerAccess::registry(manager);
	if (!controller)
		return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportLookup));
	if (controller->owningThread != std::this_thread::get_id())
		return unexpectedError(makeError(ErrorCode::WrongThread, ErrorSite::ViewportLookup));
	if (!controller->nativeViewportsAvailable())
		return unexpectedError(makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportLookup));
	return std::cref(controller->interop);
}
Result<VulkanNativeViewportCapabilities>
nativeViewportCapabilities(const ViewPortManager& manager) noexcept {
	const auto roots = getNativeResources(manager);
	if (!roots)
		return unexpectedError(roots.error());
	const auto* controller = detail::renderer::ViewportManagerAccess::registry(manager);
	return VulkanNativeViewportCapabilities{controller->maximumExtent, true, true};
}

#if FLOWUI_CONFIG_VIEWPORT_INTEROP
Result<NativeRetirementReceipt>
detachNativeViewport(ViewPortManager& manager, ResourceKey key) noexcept {
	auto* controller = detail::renderer::ViewportManagerAccess::registry(manager);
	if (!controller)
		return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportDestroy));
	if (controller->owningThread != std::this_thread::get_id())
		return unexpectedError(makeError(ErrorCode::WrongThread, ErrorSite::ViewportDestroy));
	const auto selected = manager.getViewPort(key);
	if (!selected)
		return unexpectedError(selected.error());
	if (!*selected)
		return unexpectedError(makeError(ErrorCode::ViewportNotFound, ErrorSite::ViewportDestroy));
	const auto source = (*selected)->imageSource();
	const auto* record = source.producer.index < controller->recordSlots.size()
		? controller->recordSlots[source.producer.index] : nullptr;
	const auto* producer = record ? record->state.nativeBinding.get<VulkanViewportProducer>() : nullptr;
	if (!producer || !producer->rawSettings())
		return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportDestroy));
	const auto removed = manager.remove(key);
	if (!removed)
		return unexpectedError(removed.error());
	if (!*removed)
		return unexpectedError(makeError(ErrorCode::ViewportNotFound, ErrorSite::ViewportDestroy));
	return controller->vk->nativeViewportUses.detached(
		source, controller->interop.graphicsDomainIdentity, controller->interop.deviceEpoch);
}
#endif
} // namespace vulkan

void ViewPortManager::recordFramePasses(VulkanContext& vk, VkCommandBuffer primary,
										uint32_t frameIndex
#if FLOWUI_CONFIG_DEV_MODE
										,
										devSystems::DevTimingRecorder* timingRecorder,
										devSystems::GpuTimingCommandContext* gpuTiming
#endif
) {
#if FLOWUI_CONFIG_DEV_MODE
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
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		devSystems::GpuCommandTimingZone gpuZone(
			gpuTiming, primary, devSystems::gpu_timing_zones::kViewportPass,
			devSystems::TimingEntityRef{
				.kind = devSystems::TimingEntityKind::Viewport,
				.primaryId = key.value,
					.secondaryId = record.active.generation,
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
		auto* producer = record.state.nativeBinding.get<VulkanViewportProducer>();
		const auto* raw = producer ? producer->rawSettings() : nullptr;
		const bool separatePass = producer && producer->mode == VulkanViewportMode::SeparatePass;
		const bool discard = raw && raw->outputContents == vulkan::OutputContents::Discard;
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
			if (producer) {
				const ViewPortRenderContext context{
					.commandBuffer = frame.commandBuffer,
					.extent = {image.width, image.height},
					.colorFormat = viewportFormat,
					.frameIndex = slot,
					.key = record.state.key,
					.vulkan = &controller_->interop,
					.inputs = producer->preparedInputs,
				};
				FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder, devSystems::TimingCategory::User,
												   devSystems::TimingZoneRole::Work,
												   "flowui.viewport.callback");
				const auto status = producer->record(context);
				if (!status)
					throw FlowUiException(status.error());
			}
			vkCheck(vkEndCommandBuffer(frame.commandBuffer), vk);
		} else if (!separatePass && !record.commonPreparedValid) {
			throw FlowUiException(
				makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
		}
		const VkImageLayout previousLayout = recordingLayout;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		mark_agentic_recorded(record.state.id, slot);
#endif
		if (producer && !raw)
			controller_->recordNativeAccessBarriers(record, primary, true);
		if (discard) {
			auto source = VulkanNativeResourceState{};
			if (previousLayout != VK_IMAGE_LAYOUT_UNDEFINED)
				source = {VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
						  VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, previousLayout};
			const auto& destination = raw->initialAccess == vulkan::OutputAccess::TransferDestination
				? transferOutput : colorOutput;
			recordOutputDependency(primary, image.nativeImage, source, destination);
			recordingLayout = destination.layout;
		} else {
			transitionViewportImageLayout(primary, image.nativeImage, recordingLayout, colorOutput.layout);
			recordingLayout = colorOutput.layout;
			VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
			attachment.imageView = image.nativeView;
			attachment.imageLayout = colorOutput.layout;
			attachment.loadOp =
				record.state.clearEveryFrame || previousLayout == VK_IMAGE_LAYOUT_UNDEFINED
					? VK_ATTACHMENT_LOAD_OP_CLEAR
					: VK_ATTACHMENT_LOAD_OP_LOAD;
			attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
			const auto& clearColor = record.productionInput ? record.productionInput->clearColor
														   : record.state.clearColor;
			std::copy(clearColor.begin(), clearColor.end(), attachment.clearValue.color.float32);
			VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
			rendering.flags = record.state.native && !separatePass
								  ? VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT
								  : 0;
			rendering.renderArea.extent = {image.width, image.height};
			rendering.layerCount = 1;
			rendering.colorAttachmentCount = 1;
			rendering.pColorAttachments = &attachment;
			vkCmdBeginRendering(primary, &rendering);
			if (producer && !separatePass)
				vkCmdExecuteCommands(primary, 1, &frame.commandBuffer);
			vkCmdEndRendering(primary);
		}
		std::optional<VulkanNativeResourceState> rawBoundary;
		if (separatePass) {
			if (!discard) {
				VkMemoryBarrier preparationDependency{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
				preparationDependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
				preparationDependency.dstAccessMask =
					VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
				vkCmdPipelineBarrier(primary, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
					VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &preparationDependency, 0, nullptr, 0,
					nullptr);
			}
			VulkanSeparatePassContext context{.commandBuffer = primary,
											  .outputImage = image.nativeImage,
											  .outputView = image.nativeView,
											  .extent = {image.width, image.height},
											  .colorFormat = viewportFormat,
											  .initialLayout = recordingLayout,
											  .frameIndex = slot,
											  .key = record.state.key,
											  .vulkan = &controller_->interop,
											  .inputs = producer->preparedInputs};
			const auto result = [&] {
				FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder, devSystems::TimingCategory::User,
					devSystems::TimingZoneRole::Work, "flowui.viewport.separate_callback");
				return producer->record(context);
			}();
			if (!result)
				throw FlowUiException(result.error());
			if (!controller_->nativeStagesSupported(result->finalStages) ||
				result->finalLayout == VK_IMAGE_LAYOUT_UNDEFINED ||
				result->finalLayout == VK_IMAGE_LAYOUT_PREINITIALIZED ||
				result->finalLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR ||
				(raw && !validRawBoundary(*result, *raw)))
				throw FlowUiException(
					makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
			const VulkanNativeResourceState boundary{
				result->finalStages, result->finalAccess, result->finalLayout};
			if (raw) {
				rawBoundary = boundary;
				recordingLayout = boundary.layout;
			} else {
				recordOutputDependency(primary, image.nativeImage, boundary, colorOutput);
			}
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
#if FLOWUI_CONFIG_DEV_MODE
													   ,
													   timingRecorder, gpuTiming
#endif
			);
		}
		if (producer && !raw)
			controller_->recordNativeAccessBarriers(record, primary, false);
#if FLOWUI_CONFIG_DEV_MODE
		auto& capture = record.pending_capture;
		if (capture.texture && !capture.recorded && !capture.submission &&
			capture.frame_slot == slot && capture.source_generation == record.active.generation) {
			if (rawBoundary) {
				recordOutputDependency(primary, image.nativeImage, *rawBoundary, transferSource);
				rawBoundary.reset();
			} else {
				transitionViewportImageLayout(primary, image.nativeImage, recordingLayout,
											  transferSource.layout);
			}
			recordingLayout = transferSource.layout;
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
		if (rawBoundary)
			recordOutputDependency(primary, image.nativeImage, *rawBoundary, sampledOutput);
		else
			transitionViewportImageLayout(primary, image.nativeImage, recordingLayout, sampledOutput.layout);
		recordingLayout = sampledOutput.layout;
		image.pendingLayout = recordingLayout;
		image.pendingFrameEpoch = controller_->currentFrameEpoch;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		const devSystems::agentic::AgenticImageProducerStamp producerStamp{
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
			producerStamp));
#endif
	}
}

} // namespace FlowUi
