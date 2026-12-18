#pragma once

#include "FlowUi/Private/Contracts/renderer/RenderPacket.hpp"
#include "FlowUi/Public/Core/Service/graphics/TextureRef.hpp"

#include <clay.h>

namespace FlowUi::detail {
struct InputFieldFrameOverrides;
namespace manager_storage {
struct FontFrameView;
}
namespace text {
class TextLayoutService;
}
namespace render {

/** Mapping of managed source UVs into a fitted destination. */
struct TexturedImagePlacement {
	RenderRect drawBounds{};
	float uv0x = 0;
	float uv0y = 0;
	float uv1x = 1;
	float uv1y = 1;
};

/** Resolve the same image fit used by both Clay and typed common viewports. */
[[nodiscard]] TexturedImagePlacement
resolveTexturedImagePlacement(const RenderRect& bounds, const TextureRef& textureRef) noexcept;

/** Checked upper bounds; reserve all backing outside command/glyph loops. */
struct UiPacketCapacity {
	size_t primitives = 0u;
	size_t clipIntervals = 0u;
	size_t resources = 0u;
	size_t scissorDepth = 1u;
	size_t canonicalBuckets = 0u;
};

/** Caller-owned contiguous frame arena spans. No registry or native writes occur here. */
struct UiPacketStorage {
	std::span<RenderPrimitive> primitives{};
	std::span<ClipInterval> clipIntervals{};
	std::span<PacketResource> resources{};
	std::span<RenderRect> scissorStack{};
	std::span<uint32_t> canonicalIndices{};
};

/** Counters from emission before a shared resource table is sealed. */
struct UiPacketEmission {
	uint32_t textGlyphCount = 0u;
	uint32_t imageCommandCount = 0u;
};

/** Emit checked visual semantics into a layer; caller seals resources and finishes later. */
[[nodiscard]] Result<UiPacketEmission>
emitUiPacket(const Clay_RenderCommandArray& commands, const InputFieldFrameOverrides& overrides,
			 const manager_storage::FontFrameView* fontView,
			 text::TextLayoutService& textLayoutService, float pointsToPixelsScale,
			 float uiToFramebufferScaleX, float uiToFramebufferScaleY,
			 std::span<RenderRect> scissorStack, CheckedPacketBuilder& builder) noexcept;

/** Exact compiler output and inexpensive semantic counters. */
struct CompiledUiPacket {
	FinalizedRenderPacket packet;
	uint32_t textGlyphCount = 0u;
	uint32_t imageCommandCount = 0u;
};

/** Measure command/override backing without shaping text or allocating memory. */
[[nodiscard]] Result<UiPacketCapacity>
measureUiPacketCapacity(const Clay_RenderCommandArray& commands,
						const InputFieldFrameOverrides& overrides) noexcept;

/** Compile visual meaning once using the ordinary core text cache and frozen publications.
 * Generated fields are checked before emission; bounded construction establishes ordered
 * coverage and logical references without scanning the finished snapshot again. Borrowed
 * backing must remain unchanged while the returned packet is being consumed.
 */
[[nodiscard]] Result<CompiledUiPacket>
compileUiPacket(const Clay_RenderCommandArray& commands, const InputFieldFrameOverrides& overrides,
				const manager_storage::FontFrameView* fontView,
				text::TextLayoutService& textLayoutService, PixelExtent extent,
				float pointsToPixelsScale, float uiToFramebufferScaleX, float uiToFramebufferScaleY,
				UiPacketStorage storage, uint64_t frameEpoch, uint64_t publicationRevision,
				uint64_t domainIdentity, WindowId window) noexcept;

} // namespace render
} // namespace FlowUi::detail
