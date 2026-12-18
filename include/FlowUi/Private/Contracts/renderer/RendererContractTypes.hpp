#pragma once
#include "FlowUi/Private/Contracts/renderer/RenderPacket.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include <cstdint>
namespace FlowUi::detail::renderer {
inline constexpr uint32_t commonViewportContractRevision = 2u;
/** Source contract for the complete renderer/storage integration, including shared owners. */
inline constexpr uint32_t rendererStorageBridgeContractRevision = 3u;
/** Semantic implementation upper bounds. Actual device/target availability is queried at runtime.
 */
enum class RendererFeature : uint64_t {
	None = 0,
	SemanticPackets = 1ull << 0u,
	RectanglesAndBorders = 1ull << 1u,
	SampledImages = 1ull << 2u,
	PositionedGlyphs = 1ull << 3u,
	AxisAlignedTransforms = 1ull << 4u,
	RectangularClips = 1ull << 5u,
	ProducerGraph = 1ull << 6u,
	OffscreenJobs = 1ull << 7u,
	AccountedTransfers = 1ull << 8u,
	ExactCompletion = 1ull << 9u,
	Readback = 1ull << 10u,
	Presentation = 1ull << 14u,
};
/** Combine semantic feature declarations without an unchecked integer conversion. */
[[nodiscard]] constexpr RendererFeature operator|(RendererFeature first,
												  RendererFeature second) noexcept {
	return static_cast<RendererFeature>(static_cast<uint64_t>(first) |
										static_cast<uint64_t>(second));
}
/** Whether every requested semantic feature is implemented. */
[[nodiscard]] constexpr bool supportsRendererFeatures(RendererFeature supported,
													  RendererFeature requested) noexcept {
	return (static_cast<uint64_t>(supported) & static_cast<uint64_t>(requested)) ==
		   static_cast<uint64_t>(requested);
}
inline constexpr RendererFeature requiredRendererFeatures =
	RendererFeature::SemanticPackets | RendererFeature::RectanglesAndBorders |
	RendererFeature::SampledImages | RendererFeature::PositionedGlyphs |
	RendererFeature::AxisAlignedTransforms | RendererFeature::RectangularClips |
	RendererFeature::ProducerGraph | RendererFeature::OffscreenJobs |
	RendererFeature::AccountedTransfers | RendererFeature::ExactCompletion |
	RendererFeature::Presentation;
inline constexpr RendererFeature allRendererFeatures =
	requiredRendererFeatures | RendererFeature::Readback;

/** Whether the configured build exposes a native viewport extension implemented by the provider. */
template <typename Manifest>
inline constexpr bool nativeViewportExtensionEnabled =
	FLOWUI_CONFIG_VIEWPORT_INTEROP && Manifest::nativeViewportAvailable;
} // namespace FlowUi::detail::renderer
