#pragma once

#include "FlowUi/Public/Contracts/renderer/GraphicsTypes.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/TextureHandle.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

namespace FlowUi::detail::render {

inline constexpr uint32_t renderPacketRevision = 4u;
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
	/** Rounded destination in pixel coordinates for images with explicit coverage. */
	RenderRect imageMaskBounds{};
	/** Authored straight sRGB bytes; encoders decode and premultiply in floating point. */
	uint32_t colorRgba8 = 0u;
	uint32_t resourceIndex = noPacketResource;
	uint32_t atlasLayer = 0u;
	float distanceRange = 0.0f;
	PrimitiveKind kind = PrimitiveKind::Shape;
	bool border = false;
	bool tintEnabled = false;
	SamplingFilter samplingFilter = SamplingFilter::ProviderDefault;
	/** Use the typed common radius/border rules, with a separate image destination mask. */
	bool explicitCoverage = false;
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
	friend Result<FinalizedRenderPacket>
	admitRenderPacket(RenderPacket packet, std::span<uint32_t> canonicalIndices) noexcept;
};

/** Neutral ordered layers sharing one independently checked destination. */
struct RenderInput {
	std::span<const FinalizedRenderPacket> layers{};
};

/** Checked bucket sizing for an exact resource index at maximum one-half occupancy. */
[[nodiscard]] Result<size_t> packetResourceBucketCount(size_t capacity) noexcept;

/** Construction facts independent of optional Dev monitoring and native providers. */
struct PacketResourceStats {
	uint64_t requests = 0u, inserts = 0u, reuseHits = 0u;
	uint64_t probes = 0u, maxProbeLength = 0u, bucketCount = 0u;
};

/** Exclusive construction authority shared by layers with identical target/capture facts. */
class CheckedPacketResources final {
public:
	/** Start an indexed context; initialize caller-owned scratch once for all its layers. */
	CheckedPacketResources(PacketTarget target, std::span<PacketResource> resources,
						   std::span<uint32_t> canonicalIndices) noexcept;
	CheckedPacketResources(const CheckedPacketResources&) = delete;
	CheckedPacketResources& operator=(const CheckedPacketResources&) = delete;
	/** Preserve a legal occurrence, checking the canonical facts. */
	[[nodiscard]] Result<uint32_t> appendResource(PacketResource resource) noexcept;
	/** Reuse the first compatible declaration index, inserting only on a miss. */
	[[nodiscard]] Result<uint32_t> internResource(PacketResource resource) noexcept;
	/** Stop resource mutation before finishing any borrowing layer. */
	[[nodiscard]] Status seal() noexcept;
	/** Observe any latched construction failure. */
	[[nodiscard]] Status status() const noexcept;
	/** Observe the emitted prefix; immutable after successful sealing. */
	[[nodiscard]] std::span<const PacketResource> resources() const noexcept {
		return resources_.first(resourceCount_);
	}
	/** Observe the emitted declaration count, including generic append occurrences. */
	[[nodiscard]] size_t resourceCount() const noexcept { return resourceCount_; }
	/** Observe the common capture and destination facts of all borrowing layers. */
	[[nodiscard]] const PacketTarget& target() const noexcept { return target_; }
	/** Observe exact construction work without requiring developer instrumentation. */
	[[nodiscard]] const PacketResourceStats& stats() const noexcept { return stats_; }
	/** Observe whether resource mutation has ended. */
	[[nodiscard]] bool sealed() const noexcept { return sealed_; }

private:
	[[nodiscard]] Result<uint32_t> declare(PacketResource resource, bool reuse) noexcept;
	std::span<PacketResource> resources_{};
	std::span<uint32_t> canonicalIndices_{};
	PacketTarget target_{};
	PacketResourceStats stats_{};
	size_t resourceCount_ = 0u;
	FlowUiError error_{};
	bool sealed_ = false;
};

/** Checked emission authority over preallocated producer-owned backing. */
class CheckedPacketBuilder final {
public:
	/** Standalone indexed construction; finish seals its private context automatically. */
	CheckedPacketBuilder(PacketTarget target, std::span<RenderPrimitive> primitives,
						 std::span<ClipInterval> clipIntervals, std::span<PacketResource> resources,
						 std::span<uint32_t> canonicalIndices) noexcept;
	/** Emit a layer borrowing shared resources; finish requires resources to be sealed. */
	CheckedPacketBuilder(CheckedPacketResources& resources, std::span<RenderPrimitive> primitives,
						 std::span<ClipInterval> clipIntervals) noexcept;
	CheckedPacketBuilder(const CheckedPacketBuilder&) = delete;
	CheckedPacketBuilder& operator=(const CheckedPacketBuilder&) = delete;
	/** Declare a checked logical resource; repeated consistent declarations are retained. */
	[[nodiscard]] Result<uint32_t> appendResource(PacketResource resource) noexcept;
	/** Reuse the first compatible logical resource. */
	[[nodiscard]] Result<uint32_t> internResource(PacketResource resource) noexcept;
	/** Observe the declaration count shared by this layer's construction context. */
	[[nodiscard]] size_t resourceCount() const noexcept { return resources_->resourceCount(); }
	/** Observe this layer's fixed target and capture facts. */
	[[nodiscard]] const PacketTarget& target() const noexcept { return resources_->target(); }
	/** Append checked semantics, joining adjacent primitives with equal effective clips. */
	[[nodiscard]] Status append(RenderPrimitive primitive, RenderRect clip) noexcept;
	/** Close checked construction without rescanning emitted primitives. */
	[[nodiscard]] Result<FinalizedRenderPacket> finish() noexcept;

private:
	void validateCapacity() noexcept;
	std::optional<CheckedPacketResources> ownedResources_{};
	std::span<RenderPrimitive> primitives_{};
	std::span<ClipInterval> clipIntervals_{};
	CheckedPacketResources* resources_ = nullptr;
	size_t primitiveCount_ = 0u;
	size_t clipIntervalCount_ = 0u;
	FlowUiError error_{};
	bool finished_ = false;
};

/** Full raw admission with caller-owned exact consistency scratch. */
[[nodiscard]] Result<FinalizedRenderPacket>
admitRenderPacket(RenderPacket packet, std::span<uint32_t> canonicalIndices) noexcept;

#ifndef NDEBUG
/** Observe full structural scans on this thread for debug regression tests. */
[[nodiscard]] uint64_t renderPacketValidationScanCount() noexcept;
#endif

/** Reject a packet from another domain/window/frame/publication before native mutation. */
[[nodiscard]] Status validatePacketTarget(const RenderPacket& packet,
										  const PacketTarget& expected) noexcept;

/** Complete validation using an exact declaration index; legal duplicates remain legal. */
[[nodiscard]] Status validateRenderPacket(const RenderPacket& packet,
										  std::span<uint32_t> canonicalIndices) noexcept;

} // namespace FlowUi::detail::render
