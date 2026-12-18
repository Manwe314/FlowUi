#pragma once

/** @file
 * @brief Public AgenticInteractionTargets declarations for optional development services.
 */
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"
#include "devSystems/devAgenticWorkflow/AgenticInteraction.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace FlowUi {
class AppService;
struct InteractionSnapshot;
} // namespace FlowUi
namespace FlowUi::devSystems::tooling {
struct DevTreeSnapshot;
}
namespace FlowUi::devSystems::agentic {
/** @brief Application observations for one custom target, independent of Clay ID membership. */
struct AgenticCustomInteractionObservation {
	bool hovered = false, /**< The application observed a hover over this target. */
		pressed = false, /**< The application observed a press on this target. */
		held = false, /**< The application observed a continuing hold on this target. */
		released = false; /**< The application observed a release on this target. */
	/**
	 * @brief Owned application-supplied target result; persistence requires explicit content
	 * permission.
	 */
	Json outcome = Json::make_object();
};
/** @brief Application-published region. Replacing it requires a strictly greater revision. */
struct AgenticCustomInteractionTarget {
	std::string target_id, /**< Application-declared stable custom target identity. */
		label; /**< Owned label subject to the capture content policy. */
	/** @brief Owned clipping rectangles applied to the custom target's bounds. */
	std::vector<AgenticInteractionRegion> clips;
	/**
	 * @brief Optional platform-thread callback returning genuine application-supplied target
	 * facts.
	 */
	std::function<Result<AgenticCustomInteractionObservation>(
		const AgenticResolvedInteractionTarget&)>
		observe;
	/** @brief Resolved or declared target rectangle in layout coordinates. */
	AgenticInteractionRegion bounds;
	std::uint64_t window_id = 0, /**< Stable application window identity. */
		revision = 0, /**< Target revision. Replacements must increase it. */
		app_tick = 0, /**< Application tick at publication. */
		window_frame = 0; /**< Frame number within the publishing window. */
	/**
	 * @brief Last window frame for which this custom target is valid; zero leaves it unbounded.
	 */
	std::uint64_t expires_after_window_frame = 0;
	/** @brief Completed-layout stacking index used to distinguish overlapping targets. */
	std::int32_t z_index = 0;
	/** @brief Completed-layout paint ordering used to distinguish overlapping targets. */
	std::uint32_t paint_order = 0;
	/** @brief Whether the resolved target belongs to a floating layout surface. */
	bool floating = false;
};
/** @brief Platform-thread registry for owned custom regions and raw Clay/Flow resolution. */
class AgenticInteractionTargetRegistry {
public:
	/** @brief Construct an empty custom target registry bounded by maximum_targets. */
	explicit AgenticInteractionTargetRegistry(std::size_t maximum_targets = 1024) noexcept;
	/** @brief Register or replace an owned custom region with increasing revision. */
	[[nodiscard]] Status register_target(AgenticCustomInteractionTarget target) noexcept;
	/** @brief Remove only the expected revision, avoiding accidental deletion of a newer region. */
	[[nodiscard]] Status unregister_target(std::string_view target_id,
										   std::uint64_t revision) noexcept;
	/** @brief Resolve one exact selector against a current application's completed layout. */
	[[nodiscard]] Result<AgenticResolvedInteractionTarget>
	resolve(AppService& application, WindowId window, const AgenticInteractionTarget& selector,
			float layout_to_window_scale = 1.0f) const noexcept;
	/** @brief Pure completed-tree resolver, also supporting explicitly registered custom regions. */
	[[nodiscard]] Result<AgenticResolvedInteractionTarget>
	resolve(const tooling::DevTreeSnapshot& tree, const AgenticInteractionTarget& selector,
			float layout_to_window_scale = 1.0f,
			std::optional<AgenticInteractionRegion> viewport = std::nullopt) const noexcept;
	/** @brief Return bounded current geometry; an empty tree is reported unavailable. */
	[[nodiscard]] Result<Json> discover(AppService& application, WindowId window,
										float layout_to_window_scale,
										std::size_t limit = 100) const noexcept;
	/** @brief Copy actual membership and all other hovered IDs; membership is not exclusive routing proof.
	 */
	[[nodiscard]] Result<Json> observe(const AgenticResolvedInteractionTarget& target,
									   const InteractionSnapshot& interaction,
									   std::size_t maximum_ids = 4096) const noexcept;
	/** @brief Serialize an owned target without retaining live tree references. */
	[[nodiscard]] static Json describe(const AgenticResolvedInteractionTarget& target);

private:
	std::vector<AgenticCustomInteractionTarget> targets_;
	std::size_t maximum_targets_;
};
} // namespace FlowUi::devSystems::agentic
#endif
