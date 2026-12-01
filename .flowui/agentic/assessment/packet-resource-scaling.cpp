#include "FlowUi/Private/renderer/RenderPacket.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <vector>

int main() {
    using namespace FlowUi::detail::render;
    std::puts("resourceCount,medianMicroseconds");
    for (const size_t resourceCount : {1000u, 2000u, 4000u, 8000u, 16000u}) {
        std::vector<PacketResource> resources(resourceCount);
        std::array<double, 9u> timings{};
        for (double& elapsed : timings) {
            CheckedPacketBuilder builder({1u, FlowUi::WindowId{1u}, 1u, 1u, {64u,64u}}, {}, {}, resources);
            const auto start = std::chrono::steady_clock::now();
            for (size_t resourceIndex = 0u; resourceIndex < resourceCount; ++resourceIndex) {
                const auto appended = builder.appendResource({.texture = {1u,1u}});
                if (!appended) return 1;
            }
            const auto packet = builder.finish();
            const auto end = std::chrono::steady_clock::now();
            if (!packet || packet->view().resources.size() != resourceCount) return 2;
            elapsed = std::chrono::duration<double, std::micro>(end-start).count();
        }
        std::sort(timings.begin(),timings.end());
        std::printf("%zu,%.3f\n",resourceCount,timings[4]);
    }
}
