#pragma once

#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"

namespace FlowUi::test {

/** Payload type shared by registration and authoring translation units. */
struct InstalledCanvasPayload {
	float horizontalOffset = 0;
};

/** Register the typed canvas through installed public headers. */
[[nodiscard]] Status registerInstalledCanvas(ViewPortManager& manager, ViewportImageSource producer,
	const std::array<PositionedGlyph, 2>& placements, uint32_t& preparedCount) noexcept;

} // namespace FlowUi::test
