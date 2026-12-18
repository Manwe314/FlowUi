#include "Protocols/Schedules.hpp"
#include "bench/Runner.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>

namespace {
using namespace bench;

#define CHECK(expression)                                                         \
	do {                                                                          \
		if (!(expression)) {                                                      \
			std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
			std::exit(1);                                                         \
		}                                                                         \
	} while (false)

[[nodiscard]] FrameStamp nextStamp(const Step& step, std::uint64_t timeNs) {
	const auto frame = step.draws() + 1;
	return {timeNs, frame, frame + 1, frame, step.action(), step.level().load};
}

void draw(Step& step, std::uint64_t timeNs) {
	CHECK(step.begin(timeNs - 1));
	CHECK(step.layout());
	CHECK(step.present(nextStamp(step, timeNs)));
}

void testStep() {
	const Level level{.phase = "ascending",
					  .deadlineNs = 100 * secondNs,
					  .load = 64,
					  .warmupFrames = 2,
					  .intervals = 2};
	Step step(level);
	step.start(10);
	draw(step, 20);
	draw(step, 30);
	CHECK(step.phase() == Phase::warm && step.transition() == 20);
	draw(step, 40);
	draw(step, 50);
	CHECK(step.phase() == Phase::mark && step.recorder().stamps().empty());
	draw(step, 60);
	draw(step, 60 + 16'666'666);
	CHECK(step.firstLate() == 0 && step.phase() == Phase::sample);
	draw(step, 60 + 33'333'333);
	const auto rows = step.recorder().stamps();
	CHECK(step.phase() == Phase::finished && step.status() == "complete");
	CHECK(step.elapsed() == 33'333'333 && step.firstLate() == 2);
	CHECK(rows.size() == 3 && rows.front().actionIndex == 0 && rows.back().actionIndex == 2);

	Step skipped(level);
	CHECK(skipped.begin(5));
	CHECK(!skipped.begin(15) && skipped.status() == "invalid_work");
	CHECK(!skipped.fail("timeout", "later") && skipped.reason() == "unmatched_build");
	Step timeout(level);
	CHECK(!timeout.begin(30 * secondNs) && timeout.status() == "timeout");
	Step missing(level);
	draw(missing, 30);
	CHECK(missing.begin(50) && missing.layout());
	auto stamp = nextStamp(missing, 60);
	++stamp.windowFrame;
	CHECK(!missing.present(stamp) && missing.status() == "missing_evidence");
	Step wrong(level);
	CHECK(wrong.begin(100) && wrong.layout());
	auto reduced = nextStamp(wrong, 105);
	--reduced.completedUnits;
	CHECK(!wrong.present(reduced) && wrong.status() == "invalid_work");

	Recorder recorder(1);
	CHECK(recorder.append(rows.front()));
	CHECK(!recorder.append(rows.back()) && recorder.stamps().front().timeNs == 60);
}

void testSoak() {
	const Level level{
		.phase = "isolated", .deadlineNs = 60 * secondNs, .durationNs = 11 * secondNs, .load = 128};
	Step step(level);
	draw(step, 10);
	draw(step, 20);
	draw(step, 30);
	draw(step, 30 + chunkNs);
	CHECK(step.fullChunk());
	Recorder spare(3);
	step.rotate(spare);
	CHECK(!step.fullChunk() && spare.stamps().size() == 2 &&
		  step.recorder().stamps().front().actionIndex == spare.stamps().back().actionIndex);
	draw(step, 30 + 11 * secondNs);
	CHECK(step.phase() == Phase::finished && step.intervals() == 2 &&
		  step.elapsed() == 11 * secondNs);
}

void testGuard() {
	const Level level{.phase = "ascending", .deadlineNs = secondNs, .load = 256, .intervals = 1};
	SlowGuard guard;
	for (const auto gap : {100'000'000, 10'000'000, 100'000'000, 100'000'000}) {
		CHECK(!guard.stopped());
		Step step(level);
		draw(step, 10);
		draw(step, 20);
		draw(step, 30);
		draw(step, 30 + gap);
		guard.observe(step);
	}
	CHECK(guard.stopped());
}

void testSchedules() {
	CHECK(!OfferedRate::create(0, 20, 1));
	auto schedule = OfferedRate::create(60, 7, 3);
	CHECK(schedule);
	std::uint32_t count = 0;
	auto emit = [&](std::uint32_t index, std::uint64_t due, std::uint64_t now) {
		CHECK(count++ == index && due == index * secondNs / 60 && due <= now);
		return index != 1;
	};
	schedule->pump(0, emit);
	schedule->pump(100'000'000, emit);
	CHECK(schedule->remaining() == 3 && schedule->backlogAge(100'000'000) == 33'333'334);
	schedule->pump(100'000'000, emit);
	CHECK(!schedule->remaining() && schedule->rejected() == 1 && count == 7);
	CHECK(runBatch(6, [](auto index) { return index != 3; }) == 3);
	CHECK(runBatch(3, [](auto index) { return index < 3; }) == 3);
}
} // namespace
int main() {
	testStep();
	testGuard();
	testSoak();
	testSchedules();
}
