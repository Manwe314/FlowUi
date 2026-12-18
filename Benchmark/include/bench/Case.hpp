#pragma once
#include <cstdint>
#include <string_view>

namespace bench {
struct Plan;
/** The compiled workload contract shared by the parser, driver and discovery
 * command. */
struct Case {
	std::string_view id;
	std::string_view axis;
	std::string_view schedule;
	std::string_view manifestHash;
	int (*run)(const Plan&);
	std::uint32_t revision;
	std::uint32_t maximum;
	std::uint32_t width;
	std::uint32_t height;
	std::string_view variants{};
};
} // namespace bench
