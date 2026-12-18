#pragma once
#include <array>
#include <cstdint>
#include <utility>
namespace bench {
/** Approved sizes for the isolated framebuffer experiment. */
[[nodiscard]] constexpr std::pair<std::uint32_t, std::uint32_t>
pixelExtent(std::uint32_t pixels) noexcept {
	constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 5> extents{
		{{640, 420}, {1280, 840}, {1920, 1080}, {2560, 1440}, {3840, 2160}}};
	for (const auto& [width, height] : extents)
		if (width * height == pixels)
			return {width, height};
	return {0, 0};
}
} // namespace bench
