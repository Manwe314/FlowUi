#pragma once

#include "FlowUi/Public/GraphicsTypes.hpp"
#include "FlowUi/Public/errorManagement/Result.hpp"
#include "FlowUi/Public/identificationTypes/TextureHandle.hpp"
#include "FlowUi/Public/identificationTypes/WindowId.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace FlowUi::detail::render {

inline constexpr uint32_t renderPacketRevision = 3u;
inline constexpr uint32_t noPacketResource = std::numeric_limits<uint32_t>::max();

/** Semantic drawing families; these values do not specify a shader ABI. */
enum class PrimitiveKind : uint8_t { Shape = 0, Glyph = 1, Image = 2 };
/** Color textures produce linear-premultiplied samples with the selected reconstruction. */
enum class SamplingFilter : uint8_t { ProviderDefault, LinearClamp, NearestClamp };
/** Required sample interpretation, independent of native allocation kind. */
enum class PacketResourceRole : uint8_t { ColorTexture, GlyphDistanceFieldAtlas };

/** Fractional pixel rectangle, including empty clips. */
struct RenderRect {
	float x = 0.0f;
	float y = 0.0f;
	float width = 0.0f;
	float height = 0.0f;
};

/** Top-left-origin image or glyph coordinates. */
struct UvRect {
	float left = 0.0f;
	float top = 0.0f;
	float right = 1.0f;
	float bottom = 1.0f;
};

/** One fully positioned rectangular visual; native buffer layouts stay provider-private. */
struct RenderPrimitive {
	RenderRect bounds{};
	std::array<float, 4> cornerRadii{};
	std::array<float, 4> borderWidths{};
	UvRect uv{};
	/** Authored straight sRGB bytes; encoders decode and premultiply in floating point. */
	uint32_t colorRgba8 = 0u;
	uint32_t resourceIndex = noPacketResource;
	uint32_t atlasLayer = 0u;
	float distanceRange = 0.0f;
	PrimitiveKind kind = PrimitiveKind::Shape;
	bool border = false;
	bool tintEnabled = false;
	SamplingFilter samplingFilter = SamplingFilter::ProviderDefault;
};

/** Logical publication reference copied into the packet; SDK/native slots stay private. */
struct PacketResource {
	TextureHandle texture{};
	uint32_t logicalLayerCount = 1u;
	PacketResourceRole role = PacketResourceRole::ColorTexture;
};

/** Ordered contiguous coverage under one effective rectangular clip. */
struct ClipInterval {
	RenderRect clip{};
	uint32_t firstPrimitive = 0u;
	uint32_t primitiveCount = 0u;
};

/** Immutable frame-owned views, valid until the enclosing preparation/frame arena retires. */
struct RenderPacket {
	std::span<const RenderPrimitive> primitives{};
	std::span<const ClipInterval> clipIntervals{};
	std::span<const PacketResource> resources{};
	uint64_t domainIdentity = 0u;
	WindowId window = InvalidWindowId;
	uint64_t frameEpoch = 0u;
	uint64_t publicationRevision = 0u;
	PixelExtent targetExtent{};
	uint32_t revision = renderPacketRevision;
};

/** Expected active target captured independently of the semantic descriptor. */
struct PacketTarget {
	uint64_t domainIdentity = 0u;
	WindowId window = InvalidWindowId;
	uint64_t frameEpoch = 0u;
	uint64_t publicationRevision = 0u;
	PixelExtent extent{};
};

class CheckedPacketBuilder;

/** Borrowed checked semantics; backing must stay unchanged through synchronous consumption. */
class FinalizedRenderPacket final {
public:
	/** Observe the copied descriptor without permitting descriptor mutation. */
	[[nodiscard]] const RenderPacket& view() const noexcept { return packet_; }

private:
	explicit FinalizedRenderPacket(RenderPacket packet) noexcept : packet_(packet) {}
	RenderPacket packet_;

	friend class CheckedPacketBuilder;
	friend Result<FinalizedRenderPacket> admitRenderPacket(RenderPacket packet) noexcept;
};

/** Neutral ordered layers sharing one independently checked destination. */
struct RenderInput {
	std::span<const FinalizedRenderPacket> layers{};
};

/** Checked emission authority over preallocated producer-owned backing. */
class CheckedPacketBuilder final {
public:
	/** Start a candidate; invalid target/capacity is reported by the next operation. */
	CheckedPacketBuilder(PacketTarget target, std::span<RenderPrimitive> primitives,
						 std::span<ClipInterval> clipIntervals,
						 std::span<PacketResource> resources) noexcept;
	CheckedPacketBuilder(const CheckedPacketBuilder&) = delete;
	CheckedPacketBuilder& operator=(const CheckedPacketBuilder&) = delete;
	/** Declare a checked logical resource; repeated consistent declarations are retained. */
	[[nodiscard]] Result<uint32_t> appendResource(PacketResource resource) noexcept;
	/** Append checked semantics, joining adjacent primitives with equal effective clips. */
	[[nodiscard]] Status append(RenderPrimitive primitive, RenderRect clip) noexcept;
	/** Close checked construction without rescanning emitted primitives. */
	[[nodiscard]] Result<FinalizedRenderPacket> finish() noexcept;

private:
	std::span<RenderPrimitive> primitives_{};
	std::span<ClipInterval> clipIntervals_{};
	std::span<PacketResource> resources_{};
	PacketTarget target_{};
	size_t primitiveCount_ = 0u;
	size_t clipIntervalCount_ = 0u;
	size_t resourceCount_ = 0u;
	FlowUiError error_{};
	bool finished_ = false;
};

/** Admit arbitrary borrowed records only after complete structural validation. */
[[nodiscard]] Result<FinalizedRenderPacket> admitRenderPacket(RenderPacket packet) noexcept;

#ifndef NDEBUG
/** Observe full structural scans on this thread for debug regression tests. */
[[nodiscard]] uint64_t renderPacketValidationScanCount() noexcept;
#endif

/** Reject a packet from another domain/window/frame/publication before native mutation. */
[[nodiscard]] Status validatePacketTarget(const RenderPacket& packet,
										  const PacketTarget& expected) noexcept;

/** Validate the complete packet before any selected native mutation. */
[[nodiscard]] Status validateRenderPacket(const RenderPacket& packet) noexcept;

} // namespace FlowUi::detail::render
