#pragma once
#include "BenchProfiles.hpp"
#include "FlowUi/Public/Core/BootStrap/Run.hpp"
#include <algorithm>
#include <optional>

namespace bench {
/** Resolve an operation only against the profiles compiled into its executable. */
[[nodiscard]] inline std::optional<Profile> operationProfile(std::string_view name) noexcept {
	const auto selected = std::ranges::find(profiles, name, &Profile::name);
	if (selected == std::end(profiles))
		return std::nullopt;
	return *selected;
}

/** Preserve consumer defaults unless the experiment specifies renderer settings. */
inline void applyRenderer(FlowUi::AppConfig& config, const Profile& profile) noexcept {
	if (profile.presentMode == "default")
		return;
	config.renderer.enableDebugUtils = profile.debugUtilities;
	config.renderer.enableValidation = profile.validation;
	config.renderer.framesInFlight = profile.frameSlots;
	config.renderer.presentMode =
		profile.presentMode == "fifo" ? FlowUi::PresentMode::Fifo : FlowUi::PresentMode::Immediate;
}

/** Reject fallback when the operation requests a particular presentation path. */
[[nodiscard]] inline bool matchesRenderer(const Profile& profile, FlowUi::PresentMode mode,
										  unsigned slots) noexcept {
	return profile.presentMode == "default" ||
		   (slots == profile.frameSlots &&
			mode == (profile.presentMode == "fifo" ? FlowUi::PresentMode::Fifo
												   : FlowUi::PresentMode::Immediate));
}
} // namespace bench
