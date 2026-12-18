#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "FlowUi/Private/Contracts/renderer/RenderPacket.hpp"
#include "FlowUi/Public/Core/Service/graphics/TextureRef.hpp"
#include "FlowUi/Public/Core/Service/managers/types/FontTypes.hpp"

namespace FlowUi::devSystems::tooling {

/** @brief Semantic overlay bounds in layout coordinates. */
using OverlayBounds = ::FlowUi::detail::render::RenderRect;

/** @brief Renderer-only primitive recorded by the overlay generator. */
enum class DevOverlayPrimitiveKind : uint8_t {
	/** @brief Filled bounds rectangle. */
	FilledRect,
	/** @brief Outlined bounds rectangle. */
	StrokedRect,
	/** @brief Line segment. */
	Line,
	/** @brief Owned debug text. */
	TextLabel,
	/** @brief Textured inspection quad. */
	TextureQuad,
};

/** @brief Owned renderer-only debug primitive in UI layout coordinates. */
struct DevOverlayPrimitive {
	/** @brief Primitive shape or text/texture operation. */
	DevOverlayPrimitiveKind kind = DevOverlayPrimitiveKind::FilledRect;
	/** @brief Layout-space rectangle, or line endpoints encoded by the renderer. */
	OverlayBounds bounds{};
	/** @brief Packed RGBA debug color. */
	uint32_t colorRGBA = 0xFFFFFFFFu;
	/** @brief Per-corner radius in UI layout units. */
	float cornerRadius[4]{0.0f, 0.0f, 0.0f, 0.0f};
	/** @brief Per-edge stroke widths in UI layout units. */
	float borderWidth[4]{0.0f, 0.0f, 0.0f, 0.0f};
	/** @brief Owned text for a TextLabel primitive. */
	std::string textLabel{};
	/** @brief Concrete font used for text primitives. */
	FontId fontId = 0;
	/** @brief Text size in points. */
	float textSizePoints = 11.0f;
	/** @brief Additional text spacing consumed by the text layout service. */
	uint16_t letterSpacing = 0;
	/** @brief Logical texture publication for a TextureQuad primitive. */
	TextureRef texture{};
};

/** @brief Owned semantic packet backing reused across overlay frames. */
struct DevOverlayCommandBuffer {
	/** @brief Authoring primitives generated from the inspection selection. */
	std::vector<DevOverlayPrimitive> primitives{};
	/** @brief Contiguous semantic visuals produced from authoring primitives. */
	std::vector<::FlowUi::detail::render::RenderPrimitive> compiledPrimitives{};
	/** @brief Ordered semantic clip intervals referencing compiled primitives. */
	std::vector<::FlowUi::detail::render::ClipInterval> clipIntervals{};
	/** @brief Logical texture references resolved by normal frame preparation. */
	std::vector<::FlowUi::detail::render::PacketResource> resources{};

	/** Standalone compilation scratch; live frame layers borrow their shared frame context. */
	std::vector<uint32_t> canonicalIndices{};

	/** Checked candidate, invalidated before any compiled backing mutation. */
	std::optional<::FlowUi::detail::render::FinalizedRenderPacket> packet{};

	/** @brief Clear authoring and compiled semantic packet backing while retaining vector capacity.
	 */
	void clear() noexcept {
		packet.reset();
		primitives.clear();
		compiledPrimitives.clear();
		clipIntervals.clear();
		resources.clear();
		canonicalIndices.clear();
	}
};

} // namespace FlowUi::devSystems::tooling

#endif
