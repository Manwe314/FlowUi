#include "bench/Plan.hpp"
#include "Workloads/PixelExtent.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <ranges>

namespace bench {
namespace {
template <class Integer>
[[nodiscard]] bool number(std::string_view value, Integer& out) noexcept {
	if (value.empty())
		return false;
	const auto* end = value.data() + value.size();
	auto result = std::from_chars(value.data(), end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

[[nodiscard]] bool parseLevel(std::string_view line, Level& level) {
	std::array<std::string_view, 7> fields;
	for (auto& field : fields) {
		const auto tab = line.find('\t');
		if ((tab == line.npos) != (&field == &fields.back()))
			return false;
		field = line.substr(0, tab);
		line.remove_prefix(tab == line.npos ? line.size() : tab + 1);
	}
	static constexpr std::array<std::string_view, 5> phases{"ascending", "descending", "isolated",
															"permuted", "recovery"};
	if (std::ranges::find(phases, fields[5]) == phases.end())
		return false;
	level.phase = fields[5];
	return number(fields[0], level.index) && number(fields[1], level.load) &&
		   number(fields[2], level.warmupFrames) && number(fields[3], level.intervals) &&
		   number(fields[4], level.deadlineNs) && number(fields[6], level.durationNs);
}

[[nodiscard]] bool readLevels(const std::filesystem::path& path, Plan& plan) {
	std::error_code error;
	if (std::filesystem::file_size(path, error) > 32768 || error)
		return false;
	std::ifstream input(path);
	std::string line;
	const auto next = [&] {
		if (!std::getline(input, line))
			return false;
		if (line.ends_with('\r'))
			line.pop_back();
		return true;
	};
	if (!next() || line != "levelIndex\tload\twarmupFrames\tintervals\tdeadlineNs"
						   "\tphase\tdurationNs")
		return false;
	plan.levels.reserve(128);
	while (next()) {
		Level level;
		if (plan.levels.size() >= 128 || !parseLevel(line, level) ||
			level.index != plan.levels.size() || (!level.load && plan.workload.maximum) ||
			(plan.workload.id == "list.scroll" && level.load < 320) ||
			level.load > plan.workload.maximum ||
			level.warmupFrames > (plan.workload.id == "list.scroll" ? 600u : 120u) ||
			!level.deadlineNs || level.deadlineNs > 7200 * secondNs ||
			level.durationNs > 3600 * secondNs || level.durationNs >= level.deadlineNs ||
			(level.intervals == 0) != (level.durationNs != 0) || level.intervals > 1200)
			return false;
		if (BENCH_RECORDING && (level.intervals > 32 || level.warmupFrames > 8 || level.durationNs))
			return false;
		if (level.phase == "recovery" &&
			(plan.levels.empty() || level.load != plan.levels.front().load))
			return false;
		if (!plan.levels.empty() &&
			((plan.levels.back().phase == "recovery" &&
			  (level.phase != "ascending" || level.load != plan.levels.front().load)) ||
			 plan.levels.front().durationNs || level.durationNs || BENCH_RECORDING))
			return false;
		plan.levels.emplace_back(std::move(level));
	}
	return input.eof() && !input.bad() && !plan.levels.empty();
}
} // namespace

bool parsePlan(std::span<const std::string_view> args, Plan& plan, std::ostream& errors) {
	static constexpr std::array<std::string_view, 8> keys{
		"--case",	   "--revision",	"--seed",	"--profile",
		"--plan-hash", "--levels-file", "--output", "--variant"};
	std::array<std::string_view, keys.size()> values{};
	const auto reject = [&](std::string_view message) {
		errors << message << '\n';
		return false;
	};
	if (args.size() != keys.size() * 2 && args.size() != (keys.size() - 1) * 2)
		return reject("Expected --case --revision --seed --profile --plan-hash "
					  "--levels-file --output");
	for (std::size_t index = 0; index < args.size(); index += 2) {
		const auto key = std::ranges::find(keys, args[index]);
		if (key == keys.end() || args[index + 1].empty())
			return reject("Invalid option or empty value");
		auto& value = values[key - keys.begin()];
		if (!value.empty())
			return reject("Duplicate option");
		value = args[index + 1];
	}
	const auto cases = registry();
	if (std::ranges::any_of(std::span(values).first(7), [](auto value) { return value.empty(); }))
		return reject("Missing required argument");
	const auto workload = std::ranges::find(cases, values[0], &Case::id);
	const auto profile = std::ranges::find(profiles, values[3], &Profile::name);
	std::uint32_t revision{};
	if (workload == cases.end() || !number(values[1], revision) || revision != workload->revision)
		return reject("Unsupported case or revision");
	if (profile == std::end(profiles))
		return reject("Profile unavailable in this binary");
	Plan candidate;
	candidate.profile = *profile;
	candidate.workload = *workload;
	if (!workload->variants.empty()) {
		auto choices = workload->variants;
		candidate.variant = values[7].empty() ? choices.substr(0, choices.find(',')) : values[7];
		bool found = false;
		while (!choices.empty()) {
			const auto delimiter = choices.find(',');
			if (choices.substr(0, delimiter) == candidate.variant)
				found = true;
			if (delimiter == choices.npos)
				break;
			choices.remove_prefix(delimiter + 1);
		}
		if (!found)
			return reject("Unsupported variant");
	} else if (!values[7].empty())
		return reject("Unexpected variant");
	if (!number(values[2], candidate.seed))
		return reject("Invalid seed");
	if (values[4].size() != 64 || values[4].find_first_not_of("0123456789abcdef") != values[4].npos)
		return reject("Invalid plan hash");
	candidate.hash = values[4];
	candidate.output = values[6];
	if (!readLevels(values[5], candidate))
		return reject("Invalid or unsafe levels file");
	if (candidate.workload.id == "gpu.pixels") {
		if (candidate.levels.size() != 1)
			return reject("one framebuffer size per process required");
		std::tie(candidate.workload.width, candidate.workload.height) =
			pixelExtent(candidate.levels.front().load);
		if (!candidate.workload.width)
			return reject("unsupported framebuffer size");
	}
	if (candidate.workload.id == "image.capacity" &&
		(candidate.levels.size() != 1 || candidate.levels.front().load < 254 ||
		 candidate.levels.front().intervals != 12 || candidate.levels.front().warmupFrames != 4))
		return reject("capacity requires isolated short operations");
	if (candidate.workload.id == "viewport.resize" &&
		(candidate.levels.size() != 1 ||
		 candidate.levels.front().load != candidate.levels.front().intervals))
		return reject("viewport replacements require one isolated complete journey");
	plan = std::move(candidate);
	return true;
}
} // namespace bench
