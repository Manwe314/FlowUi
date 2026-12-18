#pragma once
#include "bench/Plan.hpp"
#include "bench/Recorder.hpp"

namespace bench {
enum class Phase { stabilize, warm, mark, sample, finished, failed };

/** Renderer-independent state of one level. A new level always starts with
 * fresh counters. */
class Step {
public:
	explicit Step(const Level& level);
	/** Start the transition clock after allocating the observation array. */
	void start(std::uint64_t timeNs) noexcept { startNs_ = timeNs; }
	/** Require exactly one build and layout per observed draw. */
	[[nodiscard]] bool begin(std::uint64_t timeNs) noexcept;
	/** A layout must be associated with the active build. */
	[[nodiscard]] bool layout() noexcept;
	/** Consume one verified observation. Only mark and sample contribute
	 * timestamps. */
	[[nodiscard]] bool present(FrameStamp stamp) noexcept;
	/** First failure wins. Reasons are static strings. */
	bool fail(std::string_view status, std::string_view reason) noexcept;
	/** Start a new bounded chunk using the last observed stamp. */
	void rotate(Recorder& spare) noexcept;
	/** Whether the current soak sample needs a chunk boundary. */
	[[nodiscard]] bool fullChunk() const noexcept;
	[[nodiscard]] const Recorder& recorder() const noexcept { return recorder_; }
	[[nodiscard]] Phase phase() const noexcept { return phase_; }
	[[nodiscard]] std::uint32_t action() const noexcept;
	[[nodiscard]] std::uint32_t builds() const noexcept { return builds_; }
	[[nodiscard]] std::uint32_t layouts() const noexcept { return layouts_; }
	[[nodiscard]] std::uint32_t draws() const noexcept { return draws_; }
	[[nodiscard]] std::uint32_t intervals() const noexcept { return intervals_; }
	[[nodiscard]] std::uint32_t firstLate() const noexcept { return firstLate_; }
	[[nodiscard]] std::uint64_t elapsed() const noexcept { return elapsedNs_; }
	[[nodiscard]] std::uint64_t transition() const noexcept { return transitionNs_; }
	[[nodiscard]] std::string_view status() const noexcept { return status_; }
	[[nodiscard]] std::string_view reason() const noexcept { return reason_; }
	[[nodiscard]] const Level& level() const noexcept { return level_; }

private:
	[[nodiscard]] bool withinDeadline(std::uint64_t timeNs) noexcept;
	FrameStamp last_{};
	Recorder recorder_;
	std::string_view status_ = "incomplete", reason_;
	const Level& level_;
	std::uint64_t startNs_{}, transitionNs_{}, elapsedNs_{};
	std::uint32_t builds_{}, layouts_{}, draws_{}, intervals_{}, firstLate_{};
	Phase phase_ = Phase::stabilize;
};

/** Stop escalation after two consecutive slow complete levels, permitting only
 * recovery. */
class SlowGuard {
public:
	void observe(const Step& step) noexcept;
	[[nodiscard]] bool stopped() const noexcept { return slow_ >= 2; }

private:
	unsigned slow_ = 0;
};
} // namespace bench
