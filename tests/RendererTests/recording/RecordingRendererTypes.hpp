#pragma once

#include "FlowUi/Private/renderer/RendererContractTypes.hpp"
#include "FlowUi/Public/configurationStructs/RendererConfig.hpp"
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
	using ResourceOps = recording_resources::ResourceOps;
	using Service = recording_resources::RendererService;
	using Options = RecordingRendererOptions;
	static constexpr std::uint32_t contractRevision = 2;
	static constexpr std::uint32_t storageBridgeRevision = 1;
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
	static constexpr RendererInitializationModel initializationModel =
		RendererInitializationModel::Immediate;
};
} // namespace FlowUi::test::recording_resources
