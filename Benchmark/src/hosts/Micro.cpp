#include "Workloads/Operations.hpp"
#include <atomic>
#include <charconv>
#include <chrono>
#include <iostream>
#include <string>

namespace {
using namespace std::literals;
using Clock = std::chrono::steady_clock;
constexpr unsigned ceiling = 1u << 22;
constexpr std::int64_t targetNs = 20'000'000;
struct Experiment {
	std::string_view name, axis;
	std::span<const unsigned> loads;
	std::span<const std::string_view> variants;
};
constexpr std::array wrapLoads{16u, 64u, 256u, 1024u, 4096u}, keyLoads{1u, 16u, 256u, 1024u, 4096u};
constexpr std::array eventLoads{1u, 8u, 32u, 128u, 512u, 1000u, 2048u};
constexpr std::array hitLoads{1u, 16u, 100u, 256u, 512u, 1000u};
constexpr std::array patterns{"ascii"sv, "multibyte"sv};
constexpr std::array keys{"shared"sv, "local"sv, "mismatch"sv};
constexpr std::array wrap{"clusters"sv}, motion{"moves"sv}, ends{"ends"sv};
constexpr Experiment experiments[]{{"micro.utf8", "bytes", bench::utf8::loads, patterns},
								   {"micro.wrap", "clusters", wrapLoads, wrap},
								   {"micro.keys", "keys", keyLoads, keys},
								   {"micro.enqueue", "events", eventLoads, motion},
								   {"micro.hits", "regions", hitLoads, ends}};

template <class Operation>
[[nodiscard]] bool measure(const Experiment& experiment, unsigned load, std::string_view variant,
						   bool quick) {
	Operation operation;
	if (!operation.prepare(load, variant))
		return false;
	std::array<std::uint64_t, bench::utf8::phases> expected{};
	for (unsigned phase = 0; phase < expected.size(); ++phase)
		expected[phase] = operation.reference(phase);
	std::vector<std::uint64_t> observed;
	unsigned count = 1;
	auto sample = [&](unsigned batch, bool control) {
		observed.resize(count);
		const auto start = Clock::now();
		for (unsigned index = 0; index < count; ++index) {
			std::atomic_signal_fence(std::memory_order_seq_cst);
			observed[index] = control ? index + batch : operation(index + batch);
		}
		const auto elapsed =
			std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
		for (unsigned index = 0; index < count; ++index)
			if (observed[index] !=
				(control ? index + batch : expected[(index + batch) % expected.size()]))
				return std::int64_t{-1};
		return std::int64_t{elapsed};
	};
	std::int64_t calibration = 0;
	for (;;) {
		calibration = sample(0, false);
		if (calibration < 0)
			return false;
		if (quick || calibration >= targetNs || count >= ceiling)
			break;
		count *= 2;
	}
	for (unsigned batch = 1; batch <= (quick ? 1u : 15u); ++batch) {
		const auto elapsed = sample(batch, false);
		const auto control = sample(batch, true);
		if (elapsed <= 0 || control < 0)
			return false;
		std::cout << R"({"schemaVersion":1,"case":")" << experiment.name
				  << R"(","revision":1,"variant":")" << variant << R"(","batch":)" << batch
				  << R"(,"load":)" << load << R"(,"completedOps":)" << count << R"(,"elapsedNs":)"
				  << elapsed << R"(,"calibrationNs":)" << calibration << R"(,"controlNs":)"
				  << control << R"(,"resolved":)" << (calibration >= targetNs ? "true" : "false")
				  << R"(,"nsPerOp":)" << static_cast<double>(elapsed) / count;
		if (experiment.name == "micro.utf8" || experiment.name == "micro.wrap")
			std::cout << R"(,"bytesPerOp":)" << load << R"(,"bytesProcessed":)"
					  << std::uint64_t{count} * load;
		std::cout << "}\n";
	}
	return std::cout.good();
}

void list() {
	std::cout << R"({"schemaVersion":1,"host":"micro","profiles":["micro"],"cases":[)";
	for (const auto& item : experiments) {
		if (&item != experiments)
			std::cout << ',';
		std::cout << R"({"id":")" << item.name
				  << R"(","revision":1,"schedule":"operation","axis":")" << item.axis
				  << R"(","variants":[)";
		for (const auto variant : item.variants)
			std::cout << (variant == item.variants.front() ? "" : ",") << '"' << variant << '"';
		std::cout << R"(],"levels":[)";
		for (const auto load : item.loads)
			std::cout << (load == item.loads.front() ? "" : ",") << load;
		std::cout << "]}";
	}
	std::cout << "]}\n";
}
} // namespace

int main(int argc, char** argv) try {
	if (argc == 2 && std::string_view(argv[1]) == "--list") {
		list();
		return std::cout ? 0 : 4;
	}
	std::string_view selected, requested;
	unsigned load = 0;
	bool quick = false;
	for (int index = 1; index < argc; ++index) {
		const std::string_view arg = argv[index];
		if (arg == "--smoke" && !quick) {
			quick = true;
			continue;
		}
		if (++index >= argc)
			return 2;
		const std::string_view value = argv[index];
		if (value.empty())
			return 2;
		if (arg == "--case" && selected.empty())
			selected = value;
		else if (arg == "--variant" && requested.empty())
			requested = value;
		else if (arg == "--load" && !load) {
			const auto result = std::from_chars(value.data(), value.data() + value.size(), load);
			if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || !load)
				return 2;
		} else
			return 2;
	}
	using Measure = bool (*)(const Experiment&, unsigned, std::string_view, bool);
	constexpr Measure methods[]{measure<bench::Decode>, measure<bench::Wrap>, measure<bench::Keys>,
								measure<bench::Enqueue>, measure<bench::Hits>};
	static_assert(std::size(methods) == std::size(experiments));
	bool ran = false;
	for (const auto& experiment : experiments) {
		if (!selected.empty() && experiment.name != selected)
			continue;
		for (auto variant : experiment.variants) {
			if (!requested.empty() && variant != requested)
				continue;
			for (unsigned level : experiment.loads) {
				if (load && level != load)
					continue;
				ran = true;
				if (!methods[&experiment - experiments](experiment, level, variant, quick)) {
					std::cerr << "Invalid work for " << experiment.name << " " << variant << " at "
							  << level << '\n';
					return 4;
				}
			}
		}
	}
	return ran ? 0 : 2;
} catch (const std::exception& error) {
	std::cerr << "micro failed: " << error.what() << '\n';
	return 4;
}
