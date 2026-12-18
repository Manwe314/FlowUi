#pragma once
#include "BenchProfiles.hpp"
#include "bench/Case.hpp"

#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace bench {
inline constexpr std::string_view hostName = BENCH_RECORDING ? "recording"
											 : BENCH_BROWSER ? "browser"
											 : BENCH_MICRO	 ? "micro"
											 : BENCH_PROFILE ? "profile"
															 : "native";
inline constexpr std::uint64_t secondNs = 1'000'000'000;
inline constexpr std::uint32_t chunkCapacity = 32'768;
inline constexpr std::uint64_t chunkNs = 10 * secondNs;

/** One level from the orchestrator. Duration replaces the fixed interval count
 * for soak. */
struct Level {
	std::string phase;
	std::uint64_t deadlineNs{};
	std::uint64_t durationNs{};
	std::uint32_t index{};
	std::uint32_t load{};
	std::uint32_t warmupFrames{};
	std::uint32_t intervals{};
};

/** Own the fully checked run definition through retirement. */
struct Plan {
	std::filesystem::path output;
	std::vector<Level> levels;
	std::string hash;
	std::string variant;
	Profile profile{};
	Case workload{};
	std::uint32_t seed{};
};

/** Return all cases executable by this host. */
[[nodiscard]] std::span<const Case> registry() noexcept;
/** Write discovery JSON without starting FlowUi. */
void listCapabilities(std::ostream& output);
/** Validate the complete command and TSV before allocating or opening a window.
 */
[[nodiscard]] bool parsePlan(std::span<const std::string_view> args, Plan& plan,
							 std::ostream& errors);
} // namespace bench
