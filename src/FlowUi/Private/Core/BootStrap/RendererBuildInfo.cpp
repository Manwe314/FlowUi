#include "FlowUi/Public/Core/BootStrap/RendererBuildInfo.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererTypesSelection.hpp"
namespace FlowUi {
RendererBuildInfo rendererBuildInformation() noexcept {
	using Manifest = detail::renderer::ActiveRendererManifest;
	return {.providerIdentity = Manifest::providerIdentity,
			.configurationIdentity = FLOWUI_CONFIG_ABI_ID,
			.requiredFeatureMask = static_cast<uint64_t>(Manifest::requiredFeatures),
			.supportedFeatureMask = static_cast<uint64_t>(Manifest::supportedFeatures),
			.contractRevision = Manifest::contractRevision,
			.packetRevision = Manifest::packetRevision,
			.commonViewportRevision = Manifest::commonViewportRevision,
			.resourceOpsRevision = Manifest::resourceOpsRevision,
			.storageBridgeRevision = Manifest::storageBridgeRevision,
			.platformBridgeRevision = Manifest::platformBridgeRevision,
			.initializationModel = Manifest::initializationModel,
			.nativeViewportAvailable = detail::renderer::nativeViewportExtensionEnabled<Manifest>,
			.visualRenderingAvailable = Manifest::visualRenderingAvailable};
}
} // namespace FlowUi

namespace FlowUi::detail {
extern "C" uint64_t FLOWUI_CONFIG_ABI_SYMBOL() noexcept {
	return FLOWUI_CONFIG_ABI_ID;
}
} // namespace FlowUi::detail
