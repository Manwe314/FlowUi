#pragma once

#include "FlowUi/Public/Contracts/renderer/GraphicsTypes.hpp"
#include "FlowUi/Public/Core/identificationTypes/WindowId.hpp"
#include <cstdint>

namespace FlowUi::detail::platform {
/** Revision of the graphics-neutral host and presentation-target contract. */
inline constexpr std::uint32_t platformContractRevision = 2u;
/** Runtime initialization settings; native window settings are supplied per window. */
struct PlatformConfig {};

/** Identity of a live host target; replacement invalidates previous borrowed targets. */
struct PresentationTargetIdentity {
	std::uint64_t runtime = 0;
	std::uint64_t runtimeEpoch = 0;
	std::uint64_t generation = 0;
	WindowId window = InvalidWindowId;

	[[nodiscard]] constexpr bool
	operator==(const PresentationTargetIdentity&) const noexcept = default;
};

/** Host observations keep measured dimensions separate from a DPI sizing recommendation. */
struct HostTargetSnapshot {
	PresentationTargetIdentity identity{};
	LogicalExtent2D logicalExtent{};
	PixelExtent drawableExtent{};
	Point2D contentScale{1.0f, 1.0f};
	bool available = false;
};
} // namespace FlowUi::detail::platform
