#pragma once

#include <cstdint>

namespace FlowUi::detail {

/**
 * Copyable wake hint with no reference to the runtime. Publish owned data before signaling.
 * The dispatcher must be thread-safe and discard stale generations on its owner thread.
 * Providers seal ingress and join publishers before releasing their queues.
 */
struct RuntimeNotifier final {
	std::uint64_t generation = 0;
	void (*dispatch)(std::uint64_t) noexcept = nullptr;

	/** Signal a possibly coalesced maintenance opportunity after publication. */
	void requestMaintenance() const noexcept {
		if (generation && dispatch)
			dispatch(generation);
	}
};

} // namespace FlowUi::detail
