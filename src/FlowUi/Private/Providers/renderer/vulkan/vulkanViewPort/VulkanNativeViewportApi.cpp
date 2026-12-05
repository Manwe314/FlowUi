#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanNativeViewportApi.hpp"
#include "FlowUi/Private/Core/managers/viewports/ViewportManagerAccess.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/ViewportStorageController.hpp"
#include "FlowUi/Public/Providers/renderer/vulkan/ExternalImage.hpp"

#include <cmath>

namespace FlowUi {
VulkanBorrowedImageGroup::~VulkanBorrowedImageGroup() noexcept {
	releaseBorrow();
}
VulkanBorrowedImageGroup::VulkanBorrowedImageGroup(VulkanBorrowedImageGroup&& other) noexcept
	: lease_(std::move(other.lease_)), description_(std::exchange(other.description_, {})) {}
VulkanBorrowedImageGroup&
VulkanBorrowedImageGroup::operator=(VulkanBorrowedImageGroup&& other) noexcept {
	if (this != &other) {
		releaseBorrow();
		lease_ = std::move(other.lease_);
		description_ = std::exchange(other.description_, {});
	}
	return *this;
}
void VulkanBorrowedImageGroup::releaseBorrow() noexcept {
	if (lease_) {
		lease_->release(description_.state);
		lease_.reset();
	}
}
Status VulkanBorrowedImageGroup::validateBorrow() const noexcept {
	if (!lease_ || !lease_->exclusionHeld())
		return unexpectedError(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
	const auto current = lease_->description();
	if (current.image != description_.image || current.view != description_.view ||
		current.sampler != description_.sampler || current.device != description_.device ||
		current.extent != description_.extent || current.format != description_.format ||
		current.state != description_.state ||
		current.graphicsDomainIdentity != description_.graphicsDomainIdentity ||
		current.deviceEpoch != description_.deviceEpoch)
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportPrepare));
	return {};
}
Result<NativeObjectGroupOwner<VulkanBorrowedImageGroup>>
importVulkanImage(NativeResourceAccess& resources, const ViewPortVulkanInterop& domain,
				  std::unique_ptr<VulkanExternalImageLease> lease,
				  NativeGroupScope scope) noexcept {
	VulkanBorrowedImageGroup candidate{};
	if (!lease)
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
	candidate.description_ = lease->description();
	candidate.lease_ = std::move(lease);
	const auto& description = candidate.description_;
	const bool shaderRead =
		description.state.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
		description.state.access == VK_ACCESS_SHADER_READ_BIT && description.sampler &&
		(description.state.stages &
		 (VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT |
		  VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
		  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT |
		  VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT |
		  VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT)) != 0;
	const bool transferRead =
		description.state.layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL &&
		description.state.access == VK_ACCESS_TRANSFER_READ_BIT &&
		(description.state.stages &
		 (VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT)) != 0;
	if (!description.image || !description.view || !description.extent.drawable() ||
		description.format == VK_FORMAT_UNDEFINED || !description.state.stages ||
		(!shaderRead && !transferRead) || description.device != domain.device ||
		description.graphicsDomainIdentity != domain.graphicsDomainIdentity ||
		description.deviceEpoch != domain.deviceEpoch ||
		description.state.queueFamily != domain.graphicsQueueFamily)
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
	const auto valid = candidate.validateBorrow();
	if (!valid)
		return unexpectedError(valid.error());
	return resources.adopt(std::move(candidate), {}, scope);
}
} // namespace FlowUi

namespace FlowUi::detail::renderer {
NativeViewportCapabilities VulkanNativeViewportApi::nativeViewportCapabilities() const noexcept {
	const auto runtime = renderer_->runtimeSnapshot();
	if (!FLOWUI_VIEWPORT_INTEROP || runtime.state != RendererDomainState::Ready ||
		!runtime.storageAttached)
		return {};
	return {.maximumExtent = renderer_->viewportCapabilities().maximumExtent,
			.inPass = true,
			.separatePass = true,
			.registeredGroups = true,
			.registeredRanges = true,
			.borrowedReadOnlyImages = true};
}
Status VulkanNativeViewportApi::validateNativeViewport(const CreateInfo& info) const noexcept {
	const auto capabilities = nativeViewportCapabilities();
	if (!capabilities.inPass ||
		(info.mode != VulkanViewportMode::InPass && info.mode != VulkanViewportMode::SeparatePass))
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	auto common = info.common;
	common.clearColor = {};
	const auto validSettings = renderer_->validateViewport(common, {1, 1});
	if (!validSettings)
		return validSettings;
	for (const auto channel : info.common.clearColor)
		if (!std::isfinite(channel))
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	const VkFormat format =
		info.colorFormat == VK_FORMAT_UNDEFINED ? VK_FORMAT_R8G8B8A8_UNORM : info.colorFormat;
	if (format != VK_FORMAT_R8G8B8A8_UNORM && format != VK_FORMAT_R8G8B8A8_SRGB &&
		format != VK_FORMAT_B8G8R8A8_UNORM && format != VK_FORMAT_B8G8R8A8_SRGB &&
		format != VK_FORMAT_R16G16B16A16_SFLOAT)
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	const VkImageUsageFlags usage = info.outputUsage | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
									VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
	VkImageFormatProperties properties{};
	const auto result = vkGetPhysicalDeviceImageFormatProperties(
		renderer_->deviceContext().phys, format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage,
		0, &properties);
	if (result != VK_SUCCESS || properties.maxExtent.width == 0 || properties.maxExtent.height == 0)
		return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid,
										 ErrorSite::ViewportConfigure, 0, 0,
										 static_cast<uint32_t>(result)));
	return {};
}
Result<bool>
VulkanNativeViewportApi::registerNativeProducer(ViewPortManager& manager, ResourceKey key,
												const CreateInfo& info,
												std::unique_ptr<Producer> producer) noexcept {
	const auto valid = validateNativeViewport(info);
	if (!valid)
		return unexpectedError(valid.error());
#if FLOWUI_VIEWPORT_INTEROP
	auto* registry = ViewportManagerAccess::registry(manager);
	if (!registry || !registry->storage->usesResourceOps(renderer_->resourceOps()))
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportCreate));
	return ViewportManagerAccess::registerNative(manager, key, info, std::move(producer));
#else
	if (producer)
		producer->setReleaseReason(NativeViewportReleaseReason::RegistrationFailed);
	return unexpectedError(
		makeError(ErrorCode::UnsupportedBuildFeature, ErrorSite::ViewportCreate));
#endif
}
Status VulkanNativeViewportApi::prepareNativeViewport(ViewPortManager& manager,
													  const storage::FrameToken& frame) noexcept
	try {
	auto* registry = ViewportManagerAccess::registry(manager);
	if (!registry || registry->window != frame.window ||
		!registry->storage->usesResourceOps(renderer_->resourceOps()))
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportPrepare));
	for (auto* record : registry->recordOrder)
		if (record->state.native)
			registry->prepareNativeInputs(*record, frame);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
}
Result<bool> VulkanNativeViewportApi::detachNativeViewport(ViewPortManager& manager,
														   ResourceKey key,
														   ReleaseReason reason) noexcept {
	auto* registry = ViewportManagerAccess::registry(manager);
	if (!registry || !registry->storage->usesResourceOps(renderer_->resourceOps()))
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportDestroy));
	const auto selected = manager.getViewPort(key);
	if (!selected)
		return unexpectedError(selected.error());
	if (!*selected)
		return false;
	const auto source = (*selected)->imageSource();
	if (source.producer.index >= registry->recordSlots.size())
		return unexpectedError(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportDestroy));
	auto* record = registry->recordSlots[source.producer.index];
	if (!record || !record->state.nativeProducer)
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportDestroy));
	const auto previousReason = record->state.nativeProducer->releaseReason();
	record->state.nativeProducer->setReleaseReason(reason);
	const auto removed = manager.remove(key);
	if (!removed)
		record->state.nativeProducer->setReleaseReason(previousReason);
	return removed;
}
#if FLOWUI_VIEWPORT_INTEROP
static_assert(NativeViewportApiConcept<VulkanNativeViewportApi, VulkanRendererService>);
#endif
} // namespace FlowUi::detail::renderer
