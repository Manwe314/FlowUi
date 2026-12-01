#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace FlowUi::detail {

/** Convert straight sRGB RGBA8 into sRGB-encoded premultiplied-linear RGBA8 in place.
 * Sampling the resulting sRGB texture decodes RGB before filtering; alpha remains linear.
 * Opaque texels retain their exact bytes and transparent texels receive zero RGB.
 * Invalid byte counts return false without modifying the input.
 */
[[nodiscard]] inline bool premultiplySrgbRgba8(std::span<std::byte> pixels) noexcept {
	if (pixels.size() % 4u != 0u)
		return false;
	static const auto encodedPremultipliedChannels = []() noexcept {
		std::array<std::array<std::byte, 256>, 256> channels{};
		std::array<float, 256> linearComponents{};
		for (size_t component = 0; component < linearComponents.size(); ++component) {
			const float encoded = static_cast<float>(component) / 255.0f;
			linearComponents[component] = encoded <= 0.04045f
											  ? encoded / 12.92f
											  : std::pow((encoded + 0.055f) / 1.055f, 2.4f);
		}
		for (size_t alpha = 1; alpha < 255; ++alpha) {
			const float opacity = static_cast<float>(alpha) / 255.0f;
			for (size_t component = 0; component < linearComponents.size(); ++component) {
				const float linear = linearComponents[component] * opacity;
				const float encoded = linear <= 0.0031308f
										  ? linear * 12.92f
										  : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
				channels[alpha][component] = std::byte{
					static_cast<uint8_t>(std::clamp(std::lround(encoded * 255.0f), 0l, 255l))};
			}
		}
		for (size_t component = 0; component < linearComponents.size(); ++component)
			channels[255][component] = std::byte{static_cast<uint8_t>(component)};
		return channels;
	}();
	for (size_t pixelOffset = 0; pixelOffset < pixels.size(); pixelOffset += 4u) {
		const auto& channels =
			encodedPremultipliedChannels[std::to_integer<uint8_t>(pixels[pixelOffset + 3u])];
		for (size_t component = 0; component < 3u; ++component)
			pixels[pixelOffset + component] =
				channels[std::to_integer<uint8_t>(pixels[pixelOffset + component])];
	}
	return true;
}

} // namespace FlowUi::detail
