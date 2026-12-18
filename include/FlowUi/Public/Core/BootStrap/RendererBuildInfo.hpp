#pragma once
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/RendererConfig.hpp"
#include <cstdint>
#include <string_view>
namespace FlowUi {
/**
 * @brief Compiled capabilities and compatibility revisions of the linked renderer.
 *
 * The masks use the RendererFeature bits from RendererContractTypes.hpp. Device support
 * and active window limits must be queried at runtime. Use AppService::rendererDiagnostics()
 * for observed work in a running application.
 */
struct RendererBuildInfo {
	std::string_view providerIdentity{}; /**< Provider name borrowed from the linked manifest. */
	uint64_t configurationIdentity = 0; /**< ABI identity of this build configuration. */
	uint64_t requiredFeatureMask = 0; /**< Features required by the selected profile. */
	uint64_t supportedFeatureMask = 0; /**< Features implemented by the provider. */
	uint32_t contractRevision = 0; /**< Renderer service interface revision. */
	uint32_t packetRevision = 0; /**< Semantic render packet format revision. */
	uint32_t commonViewportRevision = 0; /**< Common viewport producer contract revision. */
	uint32_t resourceOpsRevision = 0; /**< Resource allocation and operations revision. */
	uint32_t storageBridgeRevision = 0; /**< Renderer and storage integration revision. */
	uint32_t platformBridgeRevision = 0; /**< Platform surface integration revision. */
	/** @brief When the provider can become ready. */
	RendererInitializationModel initializationModel = RendererInitializationModel::Immediate;
	/** @brief Whether this package enables the provider's native viewport extension. */
	bool nativeViewportAvailable = false;
	bool visualRenderingAvailable = false; /**< Whether the provider can render visible output. */
};
/** @brief Read linked renderer metadata without starting a run or creating a device. */
[[nodiscard]] RendererBuildInfo rendererBuildInformation() noexcept;
} // namespace FlowUi

namespace FlowUi::detail {
/** @brief The configured symbol makes mixed renderer/profile construction fail at the link boundary. */
extern "C" [[nodiscard]] uint64_t FLOWUI_CONFIG_ABI_SYMBOL() noexcept;
} // namespace FlowUi::detail
