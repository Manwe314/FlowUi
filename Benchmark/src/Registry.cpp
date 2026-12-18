#include "bench/FlowHost.hpp"
#include <array>
#include <ostream>

namespace bench {
class Tiles;
class Scene;

std::span<const Case> registry() noexcept {
	static constexpr std::array supported{
		Case{"layout.tiles", "tiles", "fixed_frames", BENCH_MANIFEST_HASH, &runApplication<Tiles>,
			 1, 4096, 1280, 840},
#include "BenchScenes.inc"
	};
	return supported;
}

void listCapabilities(std::ostream& output) {
	output << R"({"schemaVersion":1,"host":")" << hostName << R"(","profilesHash":")"
		   << BENCH_PROFILES_HASH << R"(","profiles":[)";
	bool first = true;
	for (const auto& profile : profiles) {
		if (!first)
			output << ',';
		output << '"' << profile.name << '"';
		first = false;
	}
	output << R"(],"cases":[)";
	first = true;
	for (const auto& workload : registry()) {
		if (!first)
			output << ',';
		output << R"({"id":")" << workload.id << R"(","revision":)" << workload.revision
			   << R"(,"axis":")" << workload.axis << R"(","schedule":")" << workload.schedule
			   << R"(","maximum":)" << workload.maximum << R"(,"manifestHash":")"
			   << workload.manifestHash << R"("})";
		first = false;
	}
	output << "]}\n";
}
} // namespace bench
