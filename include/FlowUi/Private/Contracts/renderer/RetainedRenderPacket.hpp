#pragma once

#include "FlowUi/Private/Contracts/renderer/RenderPacket.hpp"

#include <memory>
#include <optional>
#include <vector>

namespace FlowUi::detail::render {

/** Private typed lifetime hook for registered publications retained by a CPU snapshot. */
class RetainedPacketResources {
public:
	virtual ~RetainedPacketResources() = default;
};

/** Owned semantic snapshot. Its logical resources retain exact immutable registered backing. */
struct RetainedRenderPacket {
	RenderPacket packet{};
	std::optional<FinalizedRenderPacket> finalized{};
	std::vector<RenderPrimitive> primitives{};
	std::vector<ClipInterval> clipIntervals{};
	std::vector<PacketResource> resources{};
	std::unique_ptr<RetainedPacketResources> retainedResources{};

	/** Rebind immutable views after constructing the snapshot's final backing arrays. */
	void refreshViews() noexcept {
		finalized.reset();
		packet.primitives = primitives;
		packet.clipIntervals = clipIntervals;
		packet.resources = resources;
	}
	/** Admit remapped owned backing using separately provisioned consistency scratch. */
	[[nodiscard]] Status finalize(std::span<uint32_t> canonicalIndices) noexcept {
		refreshViews();
		auto admitted = admitRenderPacket(packet, canonicalIndices);
		if (!admitted)
			return unexpectedError(admitted.error());
		finalized.emplace(*admitted);
		return {};
	}
};

} // namespace FlowUi::detail::render
