#include "bench/Runner.hpp"
#include <utility>
namespace bench {
Step::Step(const Level& level)
	: recorder_((level.durationNs ? chunkCapacity : level.intervals) + 1), level_(level) {}

bool Step::fail(std::string_view status, std::string_view reason) noexcept {
	if (phase_ != Phase::failed) {
		status_ = status;
		reason_ = reason;
		phase_ = Phase::failed;
	}
	return false;
}

bool Step::withinDeadline(std::uint64_t timeNs) noexcept {
	if (timeNs < startNs_)
		return fail("invalid_work", "clock_regression");
	if (timeNs - startNs_ >= level_.deadlineNs ||
		(phase_ == Phase::stabilize && timeNs - startNs_ >= 30 * secondNs))
		return fail("timeout", "level_deadline");
	return true;
}

bool Step::begin(std::uint64_t timeNs) noexcept {
	if (phase_ == Phase::finished || phase_ == Phase::failed || builds_ != draws_)
		return fail("invalid_work", "unmatched_build");
	if (!withinDeadline(timeNs))
		return false;
	++builds_;
	return true;
}

bool Step::layout() noexcept {
	if (layouts_ + 1 != builds_ || layouts_ != draws_)
		return fail("invalid_work", "unmatched_layout");
	++layouts_;
	return true;
}

std::uint32_t Step::action() const noexcept {
	if (phase_ == Phase::warm)
		return draws_ - 2;
	if (phase_ == Phase::sample)
		return intervals_ + 1;
	return 0;
}

bool Step::present(FrameStamp stamp) noexcept {
	if (!withinDeadline(stamp.timeNs))
		return false;
	if (builds_ != layouts_ || layouts_ != draws_ + 1 || stamp.completedUnits != level_.load ||
		stamp.actionIndex != action())
		return fail("invalid_work", "wrong_work");
	if (draws_ && (stamp.timeNs <= last_.timeNs || stamp.windowFrame != last_.windowFrame + 1 ||
				   stamp.submissionSerial <= last_.submissionSerial ||
				   stamp.presentedCount != last_.presentedCount + 1))
		return fail("missing_evidence", "discontinuous_frame");
	++draws_;
	if (phase_ == Phase::stabilize) {
		if (draws_ == 2) {
			transitionNs_ = stamp.timeNs - startNs_;
			phase_ = level_.warmupFrames ? Phase::warm : Phase::mark;
		}
	} else if (phase_ == Phase::warm) {
		if (draws_ == 2 + level_.warmupFrames)
			phase_ = Phase::mark;
	} else {
		if (!recorder_.append(stamp))
			return fail("safety_stop", "stamp_overflow");
		if (phase_ == Phase::mark) {
			phase_ = Phase::sample;
		} else {
			const auto gap = stamp.timeNs - last_.timeNs;
			elapsedNs_ += gap;
			++intervals_;
			if (!firstLate_ && gap * 60 > secondNs)
				firstLate_ = intervals_;
			if (level_.durationNs ? elapsedNs_ >= level_.durationNs
								  : intervals_ == level_.intervals) {
				phase_ = Phase::finished;
				status_ = "complete";
			}
		}
	}
	last_ = stamp;
	return true;
}

bool Step::fullChunk() const noexcept {
	return level_.durationNs && phase_ == Phase::sample &&
		   last_.timeNs - recorder_.stamps().front().timeNs >= chunkNs;
}

void Step::rotate(Recorder& spare) noexcept {
	std::swap(spare, recorder_);
	recorder_.restart(last_);
}

void SlowGuard::observe(const Step& step) noexcept {
	if (stopped() || step.phase() != Phase::finished || step.level().phase != "ascending")
		return;
	slow_ = step.intervals() * secondNs < 15 * step.elapsed() ? slow_ + 1 : 0;
}
} // namespace bench
