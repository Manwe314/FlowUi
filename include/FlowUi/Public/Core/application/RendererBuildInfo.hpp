#pragma once
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/configuration/RendererConfig.hpp"
#include <cstdint>
#include <string_view>
namespace FlowUi {
/** Compiled whole-build renderer identity. This describes the linked package, without native SDK
 * types. */
struct RendererBuildInfo {
	std::string_view providerIdentity{};
	uint64_t configurationIdentity = 0;
	uint64_t requiredFeatureMask = 0;
	uint64_t supportedFeatureMask = 0;
	uint32_t contractRevision = 0;
	uint32_t packetRevision = 0;
	uint32_t commonViewportRevision = 0;
	uint32_t resourceOpsRevision = 0;
	uint32_t storageBridgeRevision = 0;
	uint32_t platformBridgeRevision = 0;
	RendererInitializationModel initializationModel = RendererInitializationModel::Immediate;
	bool nativeViewportAvailable = false;
	bool visualRenderingAvailable = false;
};
/** Observe linked renderer metadata rather than caller preprocessor guesses. */
[[nodiscard]] RendererBuildInfo rendererBuildInformation() noexcept;
} // namespace FlowUi

namespace FlowUi::detail {
/** The configured symbol makes mixed renderer/profile construction fail at the link boundary. */
extern "C" [[nodiscard]] uint64_t FLOWUI_RENDERER_ABI_SYMBOL() noexcept;
} // namespace FlowUi::detail
