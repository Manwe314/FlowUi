#pragma once
#include "bench/Plan.hpp"
#include <algorithm>
#include <optional>

namespace bench {
/** An absolute offered-rate clock. Unsent indices remain due, including on slow
 * turns. */
class OfferedRate {
public:
	/** Construct a bounded schedule with an integral nanosecond time base. */
	[[nodiscard]] static std::optional<OfferedRate> create(std::uint32_t rate, std::uint32_t total,
														   std::uint32_t burst) noexcept {
		if (!rate || rate > secondNs || !total || !burst)
			return std::nullopt;
		return OfferedRate(rate, total, burst);
	}
	/** Deadline relative to the start, preserving fractional periods. */
	[[nodiscard]] std::uint64_t deadline(std::uint32_t index) const noexcept {
		return index * secondNs / rate_;
	}
	/** Deliver each due index once. Record intended time, delivery time and
	 * acceptance. */
	template <class Emit>
	void pump(std::uint64_t elapsedNs, Emit&& emit) {
		const auto count = std::min(total_ - sent_, burst_);
		for (std::uint32_t offset = 0; offset < count && deadline(sent_) <= elapsedNs; ++offset) {
			if (!emit(sent_, deadline(sent_), elapsedNs))
				++rejected_;
			++sent_;
		}
	}
	/** Remaining demand including future events. */
	[[nodiscard]] std::uint32_t remaining() const noexcept { return total_ - sent_; }
	/** Number of emissions rejected at ingress. */
	[[nodiscard]] std::uint32_t rejected() const noexcept { return rejected_; }
	/** Lateness of the oldest event still awaiting an offer. */
	[[nodiscard]] std::uint64_t backlogAge(std::uint64_t elapsedNs) const noexcept {
		return remaining() && elapsedNs > deadline(sent_) ? elapsedNs - deadline(sent_) : 0;
	}

private:
	OfferedRate(std::uint32_t rate, std::uint32_t total, std::uint32_t burst) noexcept
		: rate_(rate), total_(total), burst_(burst) {}
	std::uint32_t rate_, total_, burst_, sent_{}, rejected_{};
};

/** Stop at the first incomplete operation, retaining the actual completed
 * count. */
template <class Operation>
[[nodiscard]] std::uint32_t runBatch(std::uint32_t count, Operation&& operation) {
	std::uint32_t completed = 0;
	while (completed < count && operation(completed))
		++completed;
	return completed;
}
} // namespace bench
