#pragma once

#include <cstdint>

namespace FlowUi {

/** Semantic image storage and sampling format, independent of any graphics API. */
enum class PixelFormat : std::uint8_t {
	Undefined = 0,
	R8Unorm,
	Rgba8Unorm,
	Rgba8Srgb,
	Bgra8Unorm,
	Bgra8Srgb,
	Rgba16Float,
	D32Float,
};

/** Integer dimensions of a drawable image, independent of the graphics API. */
struct PixelExtent {
	uint32_t width = 0;
	uint32_t height = 0;

	/** Whether both dimensions can contain pixels. */
	[[nodiscard]] constexpr bool drawable() const noexcept { return width != 0 && height != 0; }

	[[nodiscard]] constexpr bool operator==(const PixelExtent&) const noexcept = default;
};

/** Fractional dimensions in application logical coordinates. */
struct LogicalExtent2D {
	float width = 0.0f;
	float height = 0.0f;

	[[nodiscard]] constexpr bool operator==(const LogicalExtent2D&) const noexcept = default;
};

/** A position in application logical coordinates. */
struct Point2D {
	float x = 0.0f;
	float y = 0.0f;

	[[nodiscard]] constexpr bool operator==(const Point2D&) const noexcept = default;
};

} // namespace FlowUi
