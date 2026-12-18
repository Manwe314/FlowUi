#include "bench/Plan.hpp"
#include <iostream>

int main(int argc, char** argv) try {
	if (argc == 2 && std::string_view(argv[1]) == "--list") {
		bench::listCapabilities(std::cout);
		return std::cout ? 0 : 4;
	}
	std::vector<std::string_view> arguments;
	arguments.reserve(argc);
	for (int index = 1; index < argc; ++index)
		arguments.emplace_back(argv[index]);
	bench::Plan plan;
	if (!bench::parsePlan(arguments, plan, std::cerr))
		return 2;
	return plan.workload.run(plan);
} catch (const std::exception& error) {
	std::cerr << "Benchmark failed: " << error.what() << '\n';
	return 4;
}
