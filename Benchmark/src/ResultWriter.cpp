#include "bench/ResultWriter.hpp"
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>

namespace bench {
namespace {
namespace fs = std::filesystem;
template <class Write>
[[nodiscard]] bool publish(const fs::path& path, Write write) {
	auto temporary = path;
	temporary += ".tmp";
	std::ofstream output(temporary, std::ios::binary);
	if (!output)
		return false;
	write(output);
	output.close();
	if (!output)
		return false;
	std::error_code error;
	fs::rename(temporary, path, error);
	return !error;
}

void quotedText(std::ostream& out, std::string_view value) {
	out << '"';
	for (unsigned char byte : value) {
		if (byte < 32)
			out << '?';
		else {
			if (byte == '"' || byte == '\\')
				out << '\\';
			out << byte;
		}
	}
	out << '"';
}

[[nodiscard]] bool saveFrames(const fs::path& path, std::span<const FrameStamp> stamps) {
	return publish(path, [&](auto& out) {
		out << "timeNs,windowFrame,submissionSerial,presentedCount,actionIndex,"
			   "completedUnits\n";
		for (const auto& stamp : stamps)
			out << stamp.timeNs << ',' << stamp.windowFrame << ',' << stamp.submissionSerial << ','
				<< stamp.presentedCount << ',' << stamp.actionIndex << ',' << stamp.completedUnits
				<< '\n';
	});
}

void writeIdentity(std::ostream& out, const Plan& plan, const Level& level,
				   std::string_view status) {
	out << R"({"schemaVersion":1,"planHash":")" << plan.hash << R"(","levelIndex":)" << level.index
		<< R"(,"load":)" << level.load << R"(,"phase":")" << level.phase << R"(","status":")"
		<< status << '"';
}

// Read process memory outside the timed interval. A missing platform counter stays null.
void writeResidentBytes(std::ostream& out) {
	std::ifstream status("/proc/self/status");
	std::string line;
	std::uint64_t kilobytes{};
	while (std::getline(status, line)) {
		if (line.starts_with("VmRSS:")) {
			std::istringstream(line.substr(6)) >> kilobytes;
			break;
		}
	}
	if (kilobytes)
		out << kilobytes * 1024;
	else
		out << "null";
}

[[nodiscard]] bool saveChunk(const fs::path& directory, std::uint32_t index,
							 std::span<const FrameStamp> stamps, std::uint64_t pending) {
	const auto suffix = std::to_string(index);
	if (!saveFrames(directory / ("stamps-" + suffix + ".csv"), stamps))
		return false;
	return publish(directory / ("chunk-" + suffix + ".json"), [&](auto& out) {
		out << R"({"schemaVersion":1,"pending":)" << pending << R"(,"residentBytes":)";
		writeResidentBytes(out);
		out << "}\n";
	});
}
} // namespace

ResultWriter::ResultWriter(const Plan& plan)
	: plan_(plan), spare_(plan.levels.front().durationNs ? chunkCapacity + 1 : 0) {}

ResultWriter::~ResultWriter() = default;

bool ResultWriter::open() {
	if (!fs::create_directory(plan_.output))
		return false;
	for (const auto& level : plan_.levels)
		fs::create_directories(directory(level));
	heartbeat_ = std::jthread([this, path = plan_.output / "heartbeat"](std::stop_token stop) {
		std::mutex mutex;
		std::unique_lock lock(mutex);
		std::condition_variable_any wake;
		std::uint64_t last = 0;
		while (!stop.stop_requested()) {
			const auto current = progress_.load(std::memory_order_relaxed);
			if (current != last) {
				std::ofstream signal(path);
				signal << current;
				signal.close();
				if (!signal)
					heartbeatFailed_ = true;
				last = current;
			}
			wake.wait_for(lock, stop, std::chrono::milliseconds(500), [] { return false; });
		}
	});
	return true;
}

fs::path ResultWriter::directory(const Level& level) const {
	return plan_.output / "levels" / std::to_string(level.index);
}

bool ResultWriter::flushChunk(Step& step, std::uint64_t pending) {
	if (pending_.valid() &&
		(pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready ||
		 !pending_.get()))
		return false;
	step.rotate(spare_);
	pending_ = std::async(std::launch::async, saveChunk, directory(step.level()), chunks_++,
						  spare_.stamps(), pending);
	return true;
}

bool ResultWriter::seal(const Step& step, const Evidence& evidence) {
	const auto& level = step.level();
	const auto dir = directory(level);
	if (pending_.valid() && !pending_.get())
		return false;
	const auto stamps = step.recorder().stamps();
	if (level.durationNs) {
		if (!saveChunk(dir, chunks_++, stamps, evidence.outstanding))
			return false;
	} else if (!saveFrames(dir / "stamps.csv", stamps))
		return false;
	if (heartbeatFailed_)
		return false;
	if (!evidence.journey.empty() && !publish(dir / "actions.csv", [&](auto& out) {
			out << "actionIndex,offsetPx,firstVisible,declaredRows,visibleRows,matches,modelNs,"
				   "orderDigest\n";
			for (const auto& row : evidence.journey)
				out << row.action << ',' << row.offset << ',' << row.first << ',' << row.declared
					<< ',' << row.visible << ',' << row.matching << ',' << row.modelNs << ','
					<< row.orderDigest << '\n';
		}))
		return false;
	const bool saved = publish(dir / "level.json", [&](auto& out) {
		writeIdentity(out, plan_, level, step.status());
		out << R"(,"residentBytes":)";
		writeResidentBytes(out);
		out << R"(,"priorSerialReachedNs":)";
		if (evidence.priorSerialReachedNs)
			out << *evidence.priorSerialReachedNs;
		else
			out << "null";
		out << R"(,"reason":)";
		quotedText(out, step.reason());
		out << R"(,"intervals":)" << step.intervals() << R"(,"elapsedNs":)" << step.elapsed()
			<< R"(,"transitionNs":)" << step.transition() << R"(,"firstLateInterval":)"
			<< step.firstLate() << R"(,"builds":)" << step.builds() << R"(,"layouts":)"
			<< step.layouts() << R"(,"draws":)" << step.draws() << R"(,"chunks":)" << chunks_
			<< R"(,"warmupFrames":)" << level.warmupFrames << R"(,"metric":")"
			<< (BENCH_RECORDING ? "managed_turn" : "post_draw") << '"' << R"(,"mode":")"
			<< evidence.mode << R"(","targetGeneration":)" << evidence.generation << R"(,"width":)"
			<< evidence.width << R"(,"height":)" << evidence.height << R"(,"frameSlots":)"
			<< evidence.frameSlots << R"(,"device":)";
		quotedText(out, evidence.device);
		out << R"(,"vendorId":)" << evidence.vendorId << R"(,"deviceId":)" << evidence.deviceId
			<< R"(,"driverVersion":)" << evidence.driverVersion << R"(,"expectedDigest":")"
			<< evidence.expectedDigest << R"(","actualDigest":)";
		if (BENCH_RECORDING)
			out << '"' << evidence.actualDigest << '"';
		else
			out << "null";
		out << R"(,"declaredUnits":)" << evidence.declared << R"(,"visibleUnits":)"
			<< evidence.visible << R"(,"firstVisible":)" << evidence.first;
		out << R"(,"peakBindings":)" << evidence.peakBindings << R"(,"uploadedImages":)"
			<< evidence.uploadedImages << R"(,"pendingImages":)" << evidence.pendingImages;
		out << R"(,"capacityRejections":)" << evidence.capacityRejections
			<< R"(,"capacityRecovered":)" << std::boolalpha << evidence.capacityRecovered;
		out << R"(,"outputSide":)" << evidence.outputSide << R"(,"productions":)"
			<< evidence.productions << R"(,"replacements":)" << evidence.replacements;
		out << R"(,"traceCount":)" << evidence.traces << R"(,"traceBytes":)" << evidence.traceBytes
			<< R"(,"accepted":)" << evidence.accepted << R"(,"completed":)" << evidence.completed
			<< R"(,"pending":)" << evidence.outstanding << R"(,"peakPending":)"
			<< evidence.peakPending << "}\n";
	});
	if (saved)
		std::cout << "level " << level.index << " load " << level.load << ' ' << step.status()
				  << " intervals " << step.intervals() << std::endl;
	return saved;
}

bool ResultWriter::skipped(const Level& level, std::string_view reason) {
	return publish(directory(level) / "level.json", [&](auto& out) {
		writeIdentity(out, plan_, level, "not_run");
		out << R"(,"reason":)";
		quotedText(out, reason);
		out << "}\n";
	});
}

bool ResultWriter::finish(const Outcome& outcome) {
	heartbeat_.request_stop();
	heartbeat_.join();
	return publish(plan_.output / "result.json",
				   [&](auto& out) {
					   out << R"({"schemaVersion":1,"planHash":")" << plan_.hash
						   << R"(","profile":")" << plan_.profile.name << R"(","case":")"
						   << plan_.workload.id << R"(","revision":)" << plan_.workload.revision
						   << R"(,"variant":")" << plan_.variant << '"' << R"(,"seed":)"
						   << plan_.seed << R"(,"status":")" << outcome.status << R"(","reason":)";
					   quotedText(out, outcome.reason);
					   out << R"(,"levelsCompleted":)" << outcome.levelsCompleted
						   << R"(,"retired":)" << std::boolalpha << outcome.retired
						   << R"(,"stopToRetirementNs":)" << outcome.stopToRetirementNs
						   << R"(,"validationSkipped":)" << outcome.validationSkipped
						   << R"(,"diagnosticWarnings":)" << outcome.warnings
						   << R"(,"diagnosticErrors":)" << outcome.diagnosticErrors
						   << R"(,"error":{"code":)" << outcome.code << R"(,"site":)"
						   << outcome.site << R"(,"subject":)" << outcome.subject
						   << R"(,"auxiliary":)" << outcome.auxiliary << R"(,"nativeCode":)"
						   << outcome.nativeCode << "}}\n";
				   }) &&
		   !heartbeatFailed_;
}
} // namespace bench
