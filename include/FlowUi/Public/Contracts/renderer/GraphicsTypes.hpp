#pragma once

#include <cstdint>

namespace FlowUi {

/** @brief Semantic image storage and sampling format, independent of any graphics API. */
enum class PixelFormat : std::uint8_t {
	Undefined = 0, /**< No format selected or available. */
	R8Unorm, /**< One normalized unsigned 8-bit red channel. */
	Rgba8Unorm, /**< Linear RGBA, four normalized unsigned bytes. */
	Rgba8Srgb, /**< RGBA bytes with sRGB-encoded color and linear alpha. */
	Bgra8Unorm, /**< Linear BGRA, four normalized unsigned bytes. */
	Bgra8Srgb, /**< BGRA bytes with sRGB-encoded color and linear alpha. */
	Rgba16Float, /**< Linear RGBA with a 16-bit floating-point value per channel. */
	D32Float, /**< Single 32-bit floating-point depth channel. */
};

/** @brief Integer dimensions of a drawable image, independent of the graphics API. */
struct PixelExtent {
	uint32_t width = 0; /**< Pixel columns, zero for an empty width. */
	uint32_t height = 0; /**< Pixel rows, zero for an empty height. */

	/** @brief Whether both dimensions can contain pixels. */
	[[nodiscard]] constexpr bool drawable() const noexcept { return width != 0 && height != 0; }

	/** @brief Compare both pixel counts. */
	[[nodiscard]] constexpr bool operator==(const PixelExtent&) const noexcept = default;
};

/** @brief Fractional dimensions in application logical coordinates. */
struct LogicalExtent2D {
	float width = 0.0f; /**< Horizontal span before drawable scaling. */
	float height = 0.0f; /**< Vertical span before drawable scaling. */

	/** @brief Compare both logical dimensions exactly. */
	[[nodiscard]] constexpr bool operator==(const LogicalExtent2D&) const noexcept = default;
};

/** @brief A position in the coordinate space specified by the enclosing operation. */
struct Point2D {
	float x = 0.0f; /**< Horizontal coordinate, increasing to the right. */
	float y = 0.0f; /**< Vertical coordinate, increasing down in surface space. */

	/** @brief Compare both coordinates exactly. */
	[[nodiscard]] constexpr bool operator==(const Point2D&) const noexcept = default;
};

} // namespace FlowUi
