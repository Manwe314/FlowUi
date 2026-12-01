#pragma once

#include <cstdint>

namespace FlowUi {
/** Window-local, generation-checked producer identity independent of any frame-slot image. */
struct ViewportId {
	uint32_t index = 0;
	uint32_t generation = 0;
	[[nodiscard]] constexpr explicit operator bool() const noexcept {
		return index != 0 && generation != 0;
	}
	[[nodiscard]] constexpr uint64_t packed() const noexcept {
		return (static_cast<uint64_t>(generation) << 32) | index;
	}
	[[nodiscard]] constexpr bool operator==(const ViewportId&) const noexcept = default;
};
} // namespace FlowUi
