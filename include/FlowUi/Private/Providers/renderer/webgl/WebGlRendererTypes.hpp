#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererContractTypes.hpp"
#include "FlowUi/Private/Providers/renderer/webgl/WebGlGraphicsTypes.hpp"
#include "FlowUi/Private/Providers/renderer/webgl/WebGlViewportTypes.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/RendererConfig.hpp"
#include <string_view>

namespace FlowUi::detail::webgl {
class ResourceOps;
class RendererService;
/** WebGL 2 uses the canvas supplied by the platform. */
struct WebGlRendererOptions {};

/** Single-canvas package with callback-driven lifecycle and storage-owned CPU shadows. */
struct WebGlRendererManifest {
	using GraphicsTypes = webgl::GraphicsTypes;
	using ViewportTypes = webgl::WebGlViewportTypes;
	using ViewportController = webgl::WebGlViewportController;
	using DeviceContext = webgl::WebGlDeviceContext;
	using CommandBuffer = webgl::WebGlCommandContext*;
	using ResourceOps = webgl::ResourceOps;
	using Service = webgl::RendererService;
	using Options = WebGlRendererOptions;
	static constexpr std::uint32_t contractRevision = 6;
	static constexpr std::uint32_t storageBridgeRevision =
		::FlowUi::detail::renderer::rendererStorageBridgeContractRevision;
	static constexpr std::uint32_t platformBridgeRevision = 1;
	static constexpr std::uint32_t packetRevision = ::FlowUi::detail::render::renderPacketRevision;
	static constexpr std::uint32_t commonViewportRevision =
		::FlowUi::detail::renderer::commonViewportContractRevision;
	static constexpr std::uint32_t resourceOpsRevision = 1;
	static constexpr auto requiredFeatures = ::FlowUi::detail::renderer::requiredRendererFeatures;
	static constexpr auto supportedFeatures = ::FlowUi::detail::renderer::allRendererFeatures;
	static constexpr std::string_view providerIdentity = "FlowUi.WebGl";
	static constexpr bool nativeViewportAvailable = false;
	static constexpr bool visualRenderingAvailable = true;
	static constexpr bool mayDeferInitializationCancel = true;
	static constexpr bool mayDeferWindowAttach = true;
	static constexpr bool mayDeferSharedResources = true;
	static constexpr bool mayDeferWindowCreation = true;
	static constexpr bool mayDeferViewportInitialization = true;
	static constexpr bool mayDeferWindowCancel = true;
	static constexpr bool usesStartupUploadTickets = true;
	static constexpr bool mayDeferFrameStart = true;
	static constexpr bool mayDeferWindowDrain = true;
	static constexpr bool mayDeferTerminalRelease = true;
	static constexpr RendererInitializationModel initializationModel =
		RendererInitializationModel::Deferred;
};

} // namespace FlowUi::detail::webgl
