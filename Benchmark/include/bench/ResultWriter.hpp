#pragma once
#include "bench/Runner.hpp"
#include <atomic>
#include <condition_variable>
#include <future>
#include <optional>
#include <thread>

namespace bench {
/** Bounded per-action evidence for model journeys. */
struct RowAction {
	std::uint64_t modelNs{}, orderDigest{};
	std::uint32_t action{}, offset{}, first{}, declared{}, visible{}, matching{};
};
/** Observations made by the provider for one completed level. */
struct Evidence {
	std::vector<RowAction> journey;
	std::string device;
	std::optional<std::uint64_t> priorSerialReachedNs;
	std::string_view mode;
	std::uint64_t expectedDigest{}, actualDigest{}, generation{}, traces{}, traceBytes{};
	std::uint64_t accepted{}, completed{}, outstanding{}, peakPending{};
	std::uint32_t width{}, height{}, frameSlots{}, vendorId{}, deviceId{}, driverVersion{};
	std::uint32_t declared{}, visible{}, first{};
	std::uint32_t peakBindings{}, uploadedImages{}, pendingImages{}, capacityRejections{};
	std::uint32_t outputSide{}, productions{}, replacements{};
	bool capacityRecovered{};
};

/** Terminal application state. Numeric error fields preserve the original
 * FlowUi event. */
struct Outcome {
	std::string_view status = "missing_evidence", reason = "early_exit";
	std::uint64_t subject{}, auxiliary{}, stopToRetirementNs{};
	std::uint32_t levelsCompleted{}, code{}, site{}, nativeCode{};
	std::uint32_t warnings{}, diagnosticErrors{};
	bool retired = false, validationSkipped = false;
};

/** Publish samples before metadata. Each process must own a fresh directory. */
class ResultWriter {
public:
	explicit ResultWriter(const Plan& plan);
	~ResultWriter();
	/** Create output and start a low-frequency watchdog signal. */
	[[nodiscard]] bool open();
	/** Signal progress without file access on the measuring thread. */
	void progressed() noexcept { progress_.fetch_add(1, std::memory_order_relaxed); }
	/** Hand a completed soak chunk to a single background writer. */
	[[nodiscard]] bool flushChunk(Step& step, std::uint64_t pending);
	/** Persist partial results too, with their actual status. */
	[[nodiscard]] bool seal(const Step& step, const Evidence& evidence);
	[[nodiscard]] bool skipped(const Level& level, std::string_view reason);
	[[nodiscard]] bool finish(const Outcome& outcome);

private:
	[[nodiscard]] std::filesystem::path directory(const Level& level) const;
	const Plan& plan_;
	Recorder spare_;
	std::future<bool> pending_;
	std::uint32_t chunks_ = 0;
	std::atomic_uint64_t progress_{0};
	std::atomic_bool heartbeatFailed_{false};
	std::jthread heartbeat_;
};
} // namespace bench
