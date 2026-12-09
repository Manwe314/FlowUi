#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererViewportConcept.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/VulkanGraphicsTypes.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanViewportTypes.hpp"

namespace FlowUi::detail::renderer {
class VulkanRendererService;

/** Embedded native role borrowing the same selected renderer domain and storage authority. */
class VulkanNativeViewportApi {
public:
	static constexpr uint32_t contractRevision = nativeViewportContractRevision;
	using Renderer = VulkanRendererService;
	using GraphicsTypes = VulkanGraphicsTypes;
	explicit VulkanNativeViewportApi(Renderer& renderer) noexcept : renderer_(&renderer) {}
	[[nodiscard]] Result<std::reference_wrapper<const vulkan::VulkanResources>>
	getNativeResources(const ViewPortManager& manager) const noexcept;
	[[nodiscard]] bool nativeViewportsAvailable() const noexcept;

private:
	Renderer* renderer_;
};
} // namespace FlowUi::detail::renderer
