#pragma once

#include "FlowUi/Public/Core/Service/graphics/Color.hpp"

#include <string_view>


#include "FSEL/internal/SelectableSurfaceBehavior.hpp"


namespace FlowUi::FSEL {

/** @addtogroup flowui_fsel
 * @{
 */

/** @brief Set the selection state, action and optional styles for a selectable container. */
struct SelectableSurfaceParameters {
	/** Invoked only for a completed click while selected is false. */
	ActionCall onSelected{};
	/** Shared layout and state appearance overrides for the selectable surface. */
	SelectableSurfaceStyle style{};
	/** Current application-owned selection state. */
	bool selected = false;
	/** Allow interaction; false also selects disabled styling. */
	bool enabled = true;
};

/** @brief Retained interaction state used by this standard element. */
using SelectableSurfaceState = detail::selectable_surface::State;

/**
 * @brief Construct-only selection target. The caller owns its selected value and
 * authors presentational children inside the returned surface.
 */
struct SelectableSurface {
	/** @brief Per-invocation configuration copied into ElementBuilder. */
	using Parameters = SelectableSurfaceParameters;
	/** @brief Per-instance state owned and retained by ElementManager. */
	using State = SelectableSurfaceState;
	/** @brief Frame-scoped context supplied to the element build hooks. */
	using BuildContext = ElementBuildContext<SelectableSurface>;
	/** @brief Frame-scoped context supplied to pointer and logic hooks. */
	using InteractionContext = ElementInteractionContext<SelectableSurface>;

	/** Stable definition identity used for registration, state and semantic parts. */
	static constexpr FlowDefinitionID definitionId =
		DefinitionID("FSEL.selectable-surface");
	/** Human-readable element name used by development tools. */
	static constexpr std::string_view debugName = "FSEL SelectableSurface";

	/**
	 * @brief Arm a selectable, currently unselected surface.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void onPressed(InteractionContext& context) {
		detail::selectable_surface::onPressed(context, canSelect(context));
	}

	/**
	 * @brief Invoke onSelected for an armed release while the surface remains selectable.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void onReleased(InteractionContext& context) {
		if (detail::selectable_surface::onReleased(
				context,
				canSelect(context))) {
			(void)context.invoke(context.params.onSelected);
		}
	}

	/**
	 * @brief Disarm a surface that loses capture or becomes unavailable for selection.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void runLogic(InteractionContext& context) {
		detail::selectable_surface::runLogic(context, canSelect(context));
	}

	/**
	 * @brief Resolve the selection and interaction styles for caller-provided children.
	 * @param context Build data borrowed for this callback.
	 * @return The root declaration that construct() opens for child composition.
	 */
	static Clay_ElementDeclaration constructElement(BuildContext& context) {
		return detail::selectable_surface::makeDeclaration(
			context,
			context.params.selected,
			isEnabled(context),
			context.params.style);
	}

private:
	static bool isEnabled(const InteractionContext& context) {
		return context.params.enabled &&
			FlowUi::ValueOrThrow(context.actionAvailability(context.params.onSelected)).enabled;
	}

	static bool isEnabled(const BuildContext& context) {
		return context.params.enabled &&
			context.uiManager.actions()
				.availability(context.params.onSelected).enabled;
	}

	static bool canSelect(const InteractionContext& context) {
		return !context.params.selected && isEnabled(context);
	}
};

/** @brief Pass this tag to UiManager::createElement() to build a SelectableSurface. */
inline constexpr SelectableSurface kSelectableSurface{};
static_assert(validate_flow_element<SelectableSurface>());
static_assert(ConstructibleFlowElement<SelectableSurface>);

/** @} */

} // namespace FlowUi::FSEL
