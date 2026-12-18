#pragma once

#include "FlowUi/Private/Contracts/renderer/RenderPacket.hpp"
#include "FlowUi/Public/Contracts/renderer/ViewportTypes.hpp"

#include <array>
#include <vector>

namespace FlowUi::detail::manager_storage { struct FontFrameView; }
namespace FlowUi::detail::text { class TextLayoutService; }

namespace FlowUi::detail::renderer {

/** Preparation callbacks supplied by the owning window's resource managers. */
struct CommonViewportResolvers {
	void* state = nullptr;
	TextureHandle atlasTexture{};
	uint32_t atlasLayerCount = 1u;
	Result<ViewportImageUse> (*image)(void*, ResourceKey, PixelExtent, bool) noexcept = nullptr;
	Result<ViewportImageUse> (*texture)(void*, const TextureRef&) noexcept = nullptr;
	Result<ViewportImageUse> (*viewport)(void*, ViewportImageSource) noexcept = nullptr;
	Result<ViewportFontUse> (*font)(void*, FontId) noexcept = nullptr;
	Result<ViewportGlyphUse> (*glyphs)(void*, const PositionedGlyphRun&) noexcept = nullptr;
	Result<render::RenderPrimitive> (*glyph)(void*, const PositionedGlyph&,
											 uint32_t) noexcept = nullptr;
	text::TextLayoutService* textLayout = nullptr;
	const manager_storage::FontFrameView* fontView = nullptr;
};

/** Validate camera authoring independently of the yet unknown drawable extent. */
[[nodiscard]] Status validateViewportCamera(ViewportCamera camera,
													ViewportWorldYAxis worldYAxis) noexcept;
/** Freeze and validate one world camera against the actual selected output extent. */
[[nodiscard]] Result<ViewportCameraSnapshot>
resolveViewportCamera(ViewportCamera camera, ViewportWorldYAxis worldYAxis, PixelExtent extent,
					  uint64_t configurationRevision = 0) noexcept;

/** Narrow construction access; applications cannot create successful resource-use tokens. */
struct CommonViewportAccess {
	/** Construct authority only after a private resolver has validated and retained the
	 * publication. */
	[[nodiscard]] static ViewportImageUse imageUse(TextureRef texture, uint64_t attempt) noexcept {
		return ViewportImageUse(texture, attempt);
	}
	[[nodiscard]] static ViewportFontUse fontUse(uint64_t attempt, uint64_t revision,
												 FontId face) noexcept {
		return ViewportFontUse(attempt, revision, face);
	}
	[[nodiscard]] static ViewportGlyphUse glyphUse(PositionedGlyphRun run,
												   uint64_t attempt) noexcept {
		return ViewportGlyphUse(run, attempt);
	}
	[[nodiscard]] static CommonViewportContext
	create(const ViewportMetrics& metrics, CommonViewportResolvers resolvers, void* drawState,
		   Status (*draw)(void*, std::span<const ViewportCommand>) noexcept) noexcept;
	/** Append retained, already mapped semantic pixels while declaring every frozen publication. */
	[[nodiscard]] static Status appendFrozenPacket(CommonViewportContext& context,
												   const render::RenderPacket& packet) noexcept;
	/** Ingest typed scratch followed by the privately translated frozen packet. */
	[[nodiscard]] static Status appendFrozenPacket(ViewportContext& context,
												   const render::RenderPacket& packet) noexcept;
};

/** Reusable bounded candidate arena. Failed callbacks never expose a partial successful packet. */
class CommonViewportCompiler {
public:
	/** Configure bounded reusable arenas; their backing is reserved before first callback entry. */
	CommonViewportCompiler(size_t maximumPrimitives = 16384, size_t maximumResources = 2048);
	/** Compile and freeze one candidate; all borrowed nested spans are consumed during this call.
	 */
	[[nodiscard]] Result<render::FinalizedRenderPacket>
	prepare(OwnedCommonViewportCallback& callback, const ViewportMetrics& metrics,
			CommonViewportResolvers resolvers, uint64_t domainIdentity, WindowId window,
			uint64_t frameEpoch, uint64_t publicationRevision) noexcept;
	/** Invoke and immediately ingest a typed contiguous output. */
	[[nodiscard]] Result<render::FinalizedRenderPacket>
	prepare(CommonViewportInvocation callback, const ViewportMetrics& metrics,
			CommonViewportResolvers resolvers, const ViewportCameraSnapshot& camera,
			ViewportContextInput input, uint64_t domainIdentity, WindowId window,
			uint64_t frameEpoch, uint64_t publicationRevision) noexcept;
	/** Observe frame resource declarations before binding preparation and sealing. */
	[[nodiscard]] std::span<const render::PacketResource> resources() const noexcept {
		return std::span(resources_).first(resourceCount_);
	}
	/** Unique identity preventing use tokens from escaping their preparation attempt. */
	[[nodiscard]] uint64_t attemptIdentity() const noexcept { return attempt_; }
	/** Observe exact resource lookup work for the most recent preparation attempt. */
	[[nodiscard]] const render::PacketResourceStats& resourceStats() const noexcept {
		return resourceStats_;
	}
	/** Observe semantic candidate and initialized scratch bytes for developer reporting. */
	[[nodiscard]] uint64_t liveBytes() const noexcept {
		return primitiveCount_ * sizeof(render::RenderPrimitive) +
			   leafCount_ * sizeof(ViewportPrimitive) +
			   clipIntervalCount_ * sizeof(render::ClipInterval) +
			   resourceCount_ * sizeof(render::PacketResource) +
			   (resourceRemapping_.size() + canonicalIndices_.size() +
				sourceValidationIndices_.size()) *
				   sizeof(uint32_t);
	}
	/** Observe retained candidate arena capacity. */
	[[nodiscard]] uint64_t capacityBytes() const noexcept {
		return primitives_.capacity() * sizeof(render::RenderPrimitive) +
			   leafScratch_.capacity() * sizeof(ViewportPrimitive) +
			   clipIntervals_.capacity() * sizeof(render::ClipInterval) +
			   resources_.capacity() * sizeof(render::PacketResource) +
			   (resourceRemapping_.capacity() + canonicalIndices_.capacity() +
				sourceValidationIndices_.capacity()) *
				   sizeof(uint32_t);
	}

private:
	friend struct CommonViewportAccess;
	[[nodiscard]] Result<render::FinalizedRenderPacket>
	prepareImpl(OwnedCommonViewportCallback* legacy, CommonViewportInvocation callback,
				const ViewportMetrics& metrics, CommonViewportResolvers resolvers,
				const ViewportCameraSnapshot* camera, ViewportContextInput input,
				uint64_t domainIdentity, WindowId window, uint64_t frameEpoch,
				uint64_t publicationRevision) noexcept;
	[[nodiscard]] Status invokeTyped(CommonViewportInvocation callback,
									const ViewportCameraSnapshot& camera,
									ViewportContextInput input) noexcept;
	[[nodiscard]] Status appendFrozenPacket(const render::RenderPacket& packet) noexcept;
	[[nodiscard]] Status append(std::span<const ViewportCommand> commands) noexcept;
	[[nodiscard]] Status append(std::span<const ViewportPrimitive> primitives,
								const ViewportCameraSnapshot& camera) noexcept;
	[[nodiscard]] Status emit(render::RenderPrimitive primitive) noexcept;
	[[nodiscard]] Status emit(render::RenderPrimitive primitive, render::RenderRect clip) noexcept;
	[[nodiscard]] Status emitQuad(render::RenderPrimitive primitive, ViewportRect bounds) noexcept;
	[[nodiscard]] Status emitRectangle(const ViewportRectangle& rectangle) noexcept;
	[[nodiscard]] Result<uint32_t> resource(const ViewportImageUse& use) noexcept;
	[[nodiscard]] Result<uint32_t> glyphAtlas() noexcept;
	[[nodiscard]] Result<ViewportGlyphSample> sampleGlyph(ManagedGlyphReference glyph) noexcept;
	[[nodiscard]] Result<ViewportTextMetrics> appendText(ViewportContext& context,
		ViewportPrimitiveBuffer& buffer, const ViewportTextRequest& request) noexcept;
	[[nodiscard]] ViewportTransform transform() const noexcept;
	[[nodiscard]] render::RenderRect map(ViewportRect rectangle) const noexcept;
	CommonViewportResolvers resolvers_{};
	ViewportMetrics metrics_{};
	std::vector<render::RenderPrimitive> primitives_{};
	std::vector<ViewportPrimitive> leafScratch_{};
	std::vector<render::ClipInterval> clipIntervals_{};
	std::vector<render::PacketResource> resources_{};
	std::vector<uint32_t> resourceRemapping_{};
	std::vector<uint32_t> canonicalIndices_{};
	std::vector<uint32_t> sourceValidationIndices_{};
	render::PacketResourceStats resourceStats_{};
	render::CheckedPacketBuilder* builder_ = nullptr;
	size_t primitiveCount_ = 0;
	size_t leafCount_ = 0;
	size_t clipIntervalCount_ = 0;
	size_t resourceCount_ = 0;
	uint32_t atlasResourceIndex_ = render::noPacketResource;
	std::array<ViewportTransform, 32> transforms_{};
	std::array<render::RenderRect, 32> clips_{};
	size_t transformDepth_ = 0;
	size_t clipDepth_ = 0;
	size_t maximumPrimitives_ = 0;
	size_t maximumResources_ = 0;
	uint64_t attempt_ = 0;
	uint64_t domainIdentity_ = 0;
	bool importedFrozen_ = false;
};

} // namespace FlowUi::detail::renderer
