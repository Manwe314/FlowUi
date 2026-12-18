#pragma once

#include <cstdint>

namespace FlowUi {
/** @brief Identify a producer generation within its owning window.
 * Reusing an index for another producer does not revive old IDs. Resolve
 * through the owning manager to check whether the producer is still live.
 * @ingroup flowui_viewport_manager */
struct ViewportId {
	/** One-based slot in the window registry. Zero is invalid. */
	uint32_t index = 0;
	/** Nonzero generation distinguishing successive occupants of this slot. */
	uint32_t generation = 0;
	/** @brief True when both parts are nonzero, even for an expired ID. */
	[[nodiscard]] constexpr explicit operator bool() const noexcept {
		return index != 0 && generation != 0;
	}
	/** @brief Pack the generation into the upper 32 bits and the index into the lower 32. */
	[[nodiscard]] constexpr uint64_t packed() const noexcept {
		return (static_cast<uint64_t>(generation) << 32) | index;
	}
	/** Compare index and generation. Window identity is supplied separately. */
	[[nodiscard]] constexpr bool operator==(const ViewportId&) const noexcept = default;
};
} // namespace FlowUi
