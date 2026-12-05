#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererViewportConcept.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/VulkanGraphicsTypes.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanViewportTypes.hpp"

namespace FlowUi::detail::renderer {
class VulkanRendererService;

/** Embedded native role borrowing the same selected renderer domain and storage authority. */
class VulkanNativeViewportApi : public VulkanViewportApiTypes {
public:
	static constexpr uint32_t contractRevision = nativeViewportContractRevision;
	using Renderer = VulkanRendererService;
	using GraphicsTypes = VulkanGraphicsTypes;
	using CreateInfo = VulkanViewportCreateInfo;
	using Producer = VulkanViewportProducer;
	explicit VulkanNativeViewportApi(Renderer& renderer) noexcept : renderer_(&renderer) {}
	[[nodiscard]] NativeViewportCapabilities nativeViewportCapabilities() const noexcept;
	[[nodiscard]] Status validateNativeViewport(const CreateInfo& info) const noexcept;
	[[nodiscard]] Result<bool> registerNativeProducer(ViewPortManager& manager, ResourceKey key,
													  const CreateInfo& info,
													  std::unique_ptr<Producer> producer) noexcept;
	[[nodiscard]] Status prepareNativeViewport(ViewPortManager& manager,
											   const storage::FrameToken& frame) noexcept;
	[[nodiscard]] Result<bool> detachNativeViewport(ViewPortManager& manager, ResourceKey key,
													ReleaseReason reason) noexcept;

private:
	Renderer* renderer_;
};
} // namespace FlowUi::detail::renderer
