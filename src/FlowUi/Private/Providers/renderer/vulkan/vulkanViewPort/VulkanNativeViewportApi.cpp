#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanNativeViewportApi.hpp"
#include "FlowUi/Private/Core/Service/managers/viewports/ViewportManagerAccess.hpp"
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
Result<std::reference_wrapper<const vulkan::VulkanResources>>
VulkanNativeViewportApi::getNativeResources(const ViewPortManager& manager) const noexcept {
	const auto* registry = ViewportManagerAccess::registry(manager);
	if (!registry || !registry->storage->usesResourceOps(renderer_->resourceOps()))
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportLookup));
	return vulkan::getNativeResources(manager);
}

bool VulkanNativeViewportApi::nativeViewportsAvailable() const noexcept {
	return renderer_->viewportCapabilities().nativeViewports;
}
#if FLOWUI_CONFIG_VIEWPORT_INTEROP
static_assert(NativeViewportApiConcept<VulkanNativeViewportApi, VulkanRendererService>);
#endif
} // namespace FlowUi::detail::renderer
