#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace bench {
/** Metadata sampled after each synchronous presentation. */
struct FrameStamp {
	std::uint64_t timeNs;
	std::uint64_t windowFrame;
	std::uint64_t submissionSerial;
	std::uint64_t presentedCount;
	std::uint32_t actionIndex;
	std::uint32_t completedUnits;
};

/** Fixed storage. Appends never grow the backing allocation. */
class Recorder {
public:
	explicit Recorder(std::size_t capacity) : storage_(capacity) {}
	/** Add one observation, refusing overflow. */
	[[nodiscard]] bool append(FrameStamp stamp) noexcept {
		if (used_ == storage_.size())
			return false;
		storage_[used_++] = stamp;
		return true;
	}
	/** Contiguous initialized prefix. */
	[[nodiscard]] std::span<const FrameStamp> stamps() const noexcept {
		return {storage_.data(), used_};
	}
	/** Reset a fresh buffer, repeating the previous boundary stamp. */
	void restart(FrameStamp boundary) noexcept {
		storage_.front() = boundary;
		used_ = 1;
	}

private:
	std::vector<FrameStamp> storage_;
	std::size_t used_ = 0;
};
} // namespace bench
