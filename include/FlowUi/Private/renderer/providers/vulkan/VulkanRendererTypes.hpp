#pragma once

#include "FlowUi/Private/renderer/RendererContractTypes.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/vulkanStorageBridge/VulkanGraphicsTypes.hpp"
#include "FlowUi/Public/BuildConfig.hpp"
#include "FlowUi/Public/configurationStructs/RendererConfig.hpp"

#include "FlowUi/Private/renderer/providers/vulkan/VulkanOptions.hpp"

#include <cstdint>
#include <string_view>

namespace FlowUi::detail::renderer {

class VulkanRendererService;
class VulkanResourceOps;
struct VulkanViewportTypes;

/** Coherent native family selected for the complete Vulkan renderer package. */
struct VulkanRendererManifest final {
	using Service = VulkanRendererService;
	using Options = ::FlowUi::vulkan::Options;
	using GraphicsTypes = VulkanGraphicsTypes;
	using ViewportTypes = VulkanViewportTypes;
	using ResourceOps = VulkanResourceOps;
	static constexpr std::uint32_t contractRevision = 2;
	static constexpr uint32_t packetRevision = render::renderPacketRevision;
	static constexpr uint32_t commonViewportRevision = commonViewportContractRevision;
	static constexpr uint32_t resourceOpsRevision = 1u;
	static constexpr RendererFeature requiredFeatures =
		requiredRendererFeatures | RendererFeature::Readback |
		(FLOWUI_VIEWPORT_INTEROP ? nativeViewportFeatures : RendererFeature::None);
	static constexpr RendererFeature supportedFeatures = requiredFeatures;
	static constexpr std::uint32_t storageBridgeRevision = 1;
	static constexpr std::uint32_t platformBridgeRevision = 1;
	static constexpr std::string_view providerIdentity = "FlowUi.Vulkan";
	static constexpr bool visualRenderingAvailable = true;
	static constexpr bool nativeViewportAvailable = FLOWUI_VIEWPORT_INTEROP != 0;
	static constexpr RendererInitializationModel initializationModel =
		RendererInitializationModel::Immediate;
};

} // namespace FlowUi::detail::renderer
