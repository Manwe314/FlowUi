#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererContractTypes.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/VulkanRendererFwd.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/VulkanGraphicsTypes.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/RendererConfig.hpp"

#include "FlowUi/Private/Providers/renderer/vulkan/VulkanOptions.hpp"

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
	using ViewportController = manager_storage::ViewportStorageController;
	using DeviceContext = ::VulkanContext;
	using CommandBuffer = ::VkCommandBuffer_T*;
	using ResourceOps = VulkanResourceOps;
	static constexpr std::uint32_t contractRevision = 6;
	static constexpr uint32_t packetRevision = render::renderPacketRevision;
	static constexpr uint32_t commonViewportRevision = commonViewportContractRevision;
	static constexpr uint32_t resourceOpsRevision = 1u;
	static constexpr RendererFeature requiredFeatures =
		requiredRendererFeatures | RendererFeature::Readback;
	static constexpr RendererFeature supportedFeatures = requiredFeatures;
	static constexpr std::uint32_t storageBridgeRevision = rendererStorageBridgeContractRevision;
	static constexpr std::uint32_t platformBridgeRevision = 1;
	static constexpr std::string_view providerIdentity = "FlowUi.Vulkan";
	static constexpr bool visualRenderingAvailable = true;
	static constexpr bool nativeViewportAvailable = true;
	static constexpr bool mayDeferInitializationCancel = false;
	static constexpr bool mayDeferWindowAttach = false;
	static constexpr bool mayDeferSharedResources = false;
	static constexpr bool mayDeferWindowCreation = false;
	static constexpr bool mayDeferViewportInitialization = false;
	static constexpr bool mayDeferWindowCancel = false;
	static constexpr bool usesStartupUploadTickets = false;
	static constexpr bool mayDeferFrameStart = false;
	static constexpr bool mayDeferWindowDrain = false;
	static constexpr bool mayDeferTerminalRelease = false;
	static constexpr RendererInitializationModel initializationModel =
		RendererInitializationModel::Immediate;
};

} // namespace FlowUi::detail::renderer
