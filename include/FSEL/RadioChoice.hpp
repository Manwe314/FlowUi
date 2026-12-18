#pragma once

#include <cstdint>
#include <string_view>

#include "FSEL/internal/SelectableSurfaceBehavior.hpp"

namespace FlowUi::FSEL {

/** @addtogroup flowui_fsel
 * @{
 */

/** @brief Borrow the shared selection through the frame and identify this option by value. */
struct RadioChoiceParameters {
	/** Optional notification invoked after selectedValue is updated. */
	ActionCall onSelected{};
	/** Value written to selectedValue when this choice is selected. */
	uint64_t choiceValue = 0;
	/** Borrowed application-owned selection. Null disables this choice. */
	uint64_t* selectedValue = nullptr;
	/** Shared layout and state appearance overrides for the selectable surface. */
	SelectableSurfaceStyle style{};
	/** Allow interaction; false also selects disabled styling. */
	bool enabled = true;
};

/** @brief Retained interaction state used by this standard element. */
using RadioChoiceState = detail::selectable_surface::State;

/** @brief Construct-only option bound to one value in an exclusive selection. */
struct RadioChoice {
	/** @brief Per-invocation configuration copied into ElementBuilder. */
	using Parameters = RadioChoiceParameters;
	/** @brief Per-instance state owned and retained by ElementManager. */
	using State = RadioChoiceState;
	/** @brief Frame-scoped context supplied to the element build hooks. */
	using BuildContext = ElementBuildContext<RadioChoice>;
	/** @brief Frame-scoped context supplied to pointer and logic hooks. */
	using InteractionContext = ElementInteractionContext<RadioChoice>;

	/** Stable definition identity used for registration, state and semantic parts. */
	static constexpr FlowDefinitionID definitionId =
		DefinitionID("FSEL.radio-choice");
	/** Human-readable element name used by development tools. */
	static constexpr std::string_view debugName = "FSEL RadioChoice";

	/**
	 * @brief Arm an enabled choice if its bound value is not already selected.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void onPressed(InteractionContext& context) {
		detail::selectable_surface::onPressed(context, canSelect(context));
	}

	/**
	 * @brief Write the choice to the bound model and notify onSelected after an eligible release.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void onReleased(InteractionContext& context) {
		if (!detail::selectable_surface::onReleased(
				context,
				canSelect(context))) {
			return;
		}

		*context.params.selectedValue = context.params.choiceValue;
		if (context.params.onSelected) {
			(void)context.invoke(context.params.onSelected);
		}
	}

	/**
	 * @brief Disarm a choice that loses capture or becomes unavailable for selection.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void runLogic(InteractionContext& context) {
		detail::selectable_surface::runLogic(context, canSelect(context));
	}

	/**
	 * @brief Resolve the option's appearance from its bound selection and interaction state.
	 * @param context Build data borrowed for this callback.
	 * @return The root declaration that construct() opens for child composition.
	 */
	static Clay_ElementDeclaration constructElement(BuildContext& context) {
		return detail::selectable_surface::makeDeclaration(
			context,
			isSelected(context.params),
			isEnabled(context.params),
			context.params.style);
	}

private:
	static bool isSelected(const RadioChoiceParameters& parameters) {
		return parameters.selectedValue &&
			*parameters.selectedValue == parameters.choiceValue;
	}

	static bool isEnabled(const RadioChoiceParameters& parameters) {
		return parameters.enabled && parameters.selectedValue;
	}

	static bool canSelect(const InteractionContext& context) {
		return isEnabled(context.params) && !isSelected(context.params);
	}
};

/** @brief Pass this tag to UiManager::createElement() to build a RadioChoice. */
inline constexpr RadioChoice kRadioChoice{};
static_assert(validate_flow_element<RadioChoice>());
static_assert(ConstructibleFlowElement<RadioChoice>);

/** @} */

} // namespace FlowUi::FSEL
