#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererContractTypes.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/RendererConfig.hpp"
#include "RecordingGraphicsTypes.hpp"
#include "RecordingViewportTypes.hpp"
#include <string_view>

namespace FlowUi::test::recording_resources {
class ResourceOps;
class RendererService;
/** This CPU recording package has no additional startup features to negotiate. */
struct RecordingRendererOptions {};

/** SDK-free selected package used to compile and execute the actual storage implementation. */
struct RecordingRendererManifest {
	using GraphicsTypes = recording_resources::GraphicsTypes;
	using ViewportTypes = recording_resources::RecordingViewportTypes;
	using ViewportController = recording_resources::RecordingViewportController;
	using DeviceContext = recording_resources::RecordingDeviceContext;
	using CommandBuffer = recording_resources::RecordingCommandContext*;
	using ResourceOps = recording_resources::ResourceOps;
	using Service = recording_resources::RendererService;
	using Options = RecordingRendererOptions;
	static constexpr std::uint32_t contractRevision = 6;
	static constexpr std::uint32_t storageBridgeRevision =
		::FlowUi::detail::renderer::rendererStorageBridgeContractRevision;
	static constexpr std::uint32_t platformBridgeRevision = 1;
	static constexpr std::uint32_t packetRevision = ::FlowUi::detail::render::renderPacketRevision;
	static constexpr std::uint32_t commonViewportRevision =
		::FlowUi::detail::renderer::commonViewportContractRevision;
	static constexpr std::uint32_t resourceOpsRevision = 1;
	static constexpr auto requiredFeatures = ::FlowUi::detail::renderer::requiredRendererFeatures;
	static constexpr auto supportedFeatures = requiredFeatures;
	static constexpr std::string_view providerIdentity = "FlowUi.Recording";
	static constexpr bool nativeViewportAvailable = false;
	static constexpr bool visualRenderingAvailable = false;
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

/** Byte-backed native viewport profile for the SDK-free renderer contract fixture. */
struct CpuNativeRendererManifest : RecordingRendererManifest {
	static constexpr std::string_view providerIdentity = "FlowUi.CpuNativeFixture";
	static constexpr bool nativeViewportAvailable = true;
};
#if defined(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
using SelectedRecordingRendererManifest = CpuNativeRendererManifest;
#else
using SelectedRecordingRendererManifest = RecordingRendererManifest;
#endif
} // namespace FlowUi::test::recording_resources
