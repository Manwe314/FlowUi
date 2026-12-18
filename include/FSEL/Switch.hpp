#pragma once

#include "FlowUi/Public/Core/Service/graphics/Color.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>

#include "FSEL/Theme.hpp"
#include "FSEL/internal/BooleanControlInteraction.hpp"

namespace FlowUi::FSEL {

/** @addtogroup flowui_fsel
 * @{
 */

/** @brief Optional appearance overrides for one interaction state; empty values inherit the active theme. */
struct SwitchStateOverrides {
	/** Track background color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> trackColor = std::nullopt;
	/** Track border color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> trackBorderColor = std::nullopt;
	/** Switch knob color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> knobColor = std::nullopt;
	/** Switch knob border color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> knobBorderColor = std::nullopt;
};

/** @brief Per-interaction-state overrides for one boolean value. */
struct SwitchValueOverrides {
	/** Appearance when enabled and idle. */
	SwitchStateOverrides idle{};
	/** Appearance while hovered. */
	SwitchStateOverrides hovered{};
	/** Appearance during an armed pointer press. */
	SwitchStateOverrides pressed{};
	/** Appearance when interaction is disabled. */
	SwitchStateOverrides disabled{};
};

/** @brief Supply the displayed value, toggle action and optional switch appearance. */
struct SwitchParameters {
	/** Application-provided switch value; onToggle does not mutate it. */
	bool isOn = false;
	/** Allow interaction; false also selects disabled styling. */
	bool enabled = true;
	/** Action invoked on a completed click; the application updates the boolean value. */
	ActionCall onToggle{};

	// Optional theme overrides
	/** Switch track width in layout pixels. Empty inherits the active theme. */
	std::optional<float> trackWidth = std::nullopt;
	/** Switch track height in layout pixels. Empty inherits the active theme. */
	std::optional<float> trackHeight = std::nullopt;
	/** Space between the track edge and knob, in layout pixels. Empty inherits the active theme. */
	std::optional<uint16_t> knobInset = std::nullopt;
	/** Switch roundness factor; 0 is square and 1 is fully rounded. Empty inherits the active theme. */
	std::optional<float> roundness = std::nullopt;
	/** Per-edge track border widths in layout pixels. Empty inherits the active theme. */
	std::optional<Clay_BorderWidth> trackBorderWidth = std::nullopt;
	/** Per-edge knob border widths in layout pixels. Empty inherits the active theme. */
	std::optional<Clay_BorderWidth> knobBorderWidth = std::nullopt;
	/** Appearance for the off value. Empty colors inherit the theme. */
	SwitchValueOverrides offOverrides{};
	/** Appearance for the on value. Empty colors inherit the theme. */
	SwitchValueOverrides onOverrides{};
	/** Cursor requested while this enabled control is hovered. Empty inherits the active theme. */
	std::optional<CursorType> cursor = std::nullopt;
	/** Priority used to arbitrate this control's cursor request. Empty inherits the active theme. */
	std::optional<uint8_t> cursorPriority = std::nullopt;
};

/** @brief Retained interaction state used by this standard element. */
using SwitchState = detail::boolean_control::State;

/** @brief Build-only boolean switch rendered as a track and movable knob. */
struct Switch {
	/** @brief Per-invocation configuration copied into ElementBuilder. */
	using Parameters = SwitchParameters;
	/** @brief Per-instance state owned and retained by ElementManager. */
	using State = SwitchState;
	/** @brief Frame-scoped context supplied to the element build hooks. */
	using BuildContext = ElementBuildContext<Switch>;
	/** @brief Frame-scoped context supplied to pointer and logic hooks. */
	using InteractionContext = ElementInteractionContext<Switch>;

	/** Stable definition identity used for registration, state and semantic parts. */
	static constexpr FlowDefinitionID definitionId = DefinitionID("FSEL.switch");
	/** Human-readable element name used by development tools. */
	static constexpr std::string_view debugName = "FSEL Switch";

	/**
	 * @brief Request the hover cursor when the toggle action is available.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void onHovered(InteractionContext& context) {
		if (!detail::boolean_control::isEnabled(
				context,
				context.params.onToggle)) {
			return;
		}

		const auto& theme = FlowUi::ValueOrThrow(context.uiManager.theme<FSELTheme>()).get().switchTheme;
		context.uiManager.requestCursor(
			context.params.cursor.value_or(theme.cursor),
			context.params.cursorPriority.value_or(theme.cursorPriority));
	}

	/**
	 * @brief Arm the enabled control for a subsequent toggle.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void onPressed(InteractionContext& context) {
		detail::boolean_control::onPressed(context, context.params.onToggle);
	}

	/**
	 * @brief Invoke onToggle on an armed release while the control is still enabled.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void onReleased(InteractionContext& context) {
		detail::boolean_control::onReleased(context, context.params.onToggle);
	}

	/**
	 * @brief Disarm the control if it loses the gesture or its action becomes unavailable.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void runLogic(InteractionContext& context) {
		detail::boolean_control::runLogic(context, context.params.onToggle);
	}

	/**
	 * @brief Draw the switch track and thumb for the supplied value and interaction state.
	 * @param context Build data borrowed for this callback.
	 */
	static void buildElement(BuildContext& context) {
		const auto& theme = FlowUi::ValueOrThrow(context.uiManager.theme<FSELTheme>()).get().switchTheme;
		const FSELSwitchStateTheme appearance = resolveAppearance(context, theme);
		const float trackWidth = std::max(
			context.params.trackWidth.value_or(theme.trackWidth),
			1.0f);
		const float trackHeight = std::max(
			context.params.trackHeight.value_or(theme.trackHeight),
			1.0f);
		const float maximumInset = std::max(
			(std::min(trackWidth, trackHeight) - 1.0f) * 0.5f,
			0.0f);
		const uint16_t knobInset = static_cast<uint16_t>(std::min(
			static_cast<float>(context.params.knobInset.value_or(theme.knobInset)),
			maximumInset));
		const float knobSize = std::max(
			std::min(trackWidth, trackHeight) - 2.0f * knobInset,
			1.0f);
		const float roundness = detail::boolean_control::clampRoundness(
			context.params.roundness.value_or(theme.roundness));

		Clay_ElementDeclaration track{};
		track.layout.sizing = {
			.width = CLAY_SIZING_FIXED(trackWidth),
			.height = CLAY_SIZING_FIXED(trackHeight),
		};
		track.layout.padding = {
			.left = knobInset,
			.right = knobInset,
			.top = knobInset,
			.bottom = knobInset,
		};
		track.layout.childAlignment = {
			.x = context.params.isOn ? CLAY_ALIGN_X_RIGHT : CLAY_ALIGN_X_LEFT,
			.y = CLAY_ALIGN_Y_CENTER,
		};
		track.backgroundColor = appearance.trackColor;
		track.cornerRadius = CLAY_CORNER_RADIUS(
			std::min(trackWidth, trackHeight) * 0.5f * roundness);
		track.border = {
			.color = appearance.trackBorderColor,
			.width = context.params.trackBorderWidth.value_or(
				theme.trackBorderWidth),
		};

		Clay_ElementDeclaration knob{};
		knob.layout.sizing = {
			.width = CLAY_SIZING_FIXED(knobSize),
			.height = CLAY_SIZING_FIXED(knobSize),
		};
		knob.backgroundColor = appearance.knobColor;
		knob.cornerRadius = CLAY_CORNER_RADIUS(
			knobSize * 0.5f * roundness);
		knob.border = {
			.color = appearance.knobBorderColor,
			.width = context.params.knobBorderWidth.value_or(
				theme.knobBorderWidth),
		};

		CLAY(context.clayID(), track) {
			CLAY(FlowUi::ValueOrThrow(context.clayID("knob")), knob);
		}
	}

private:
	static FSELSwitchStateTheme applyOverrides(
		FSELSwitchStateTheme appearance,
		const SwitchStateOverrides& overrides) {
		appearance.trackColor = overrides.trackColor.value_or(
			appearance.trackColor);
		appearance.trackBorderColor = overrides.trackBorderColor.value_or(
			appearance.trackBorderColor);
		appearance.knobColor = overrides.knobColor.value_or(
			appearance.knobColor);
		appearance.knobBorderColor = overrides.knobBorderColor.value_or(
			appearance.knobBorderColor);
		return appearance;
	}

	static FSELSwitchStateTheme resolveAppearance(
		BuildContext& context,
		const FSELSwitchTheme& theme) {
		const FSELSwitchValueTheme& valueTheme = context.params.isOn
			? theme.on
			: theme.off;
		const SwitchValueOverrides& overrides = context.params.isOn
			? context.params.onOverrides
			: context.params.offOverrides;

		switch (detail::boolean_control::resolveVisualState(
			context,
			context.params.onToggle)) {
		case detail::boolean_control::VisualState::Idle:
			return applyOverrides(valueTheme.idle, overrides.idle);
		case detail::boolean_control::VisualState::Hovered:
			return applyOverrides(valueTheme.hovered, overrides.hovered);
		case detail::boolean_control::VisualState::Pressed:
			return applyOverrides(valueTheme.pressed, overrides.pressed);
		case detail::boolean_control::VisualState::Disabled:
			return applyOverrides(valueTheme.disabled, overrides.disabled);
		}
		return applyOverrides(valueTheme.idle, overrides.idle);
	}
};

/** @brief Pass this tag to UiManager::createElement() to build a Switch. */
inline constexpr Switch kSwitch{};
static_assert(validate_flow_element<Switch>());
static_assert(DrawableFlowElement<Switch>);

/** @} */

} // namespace FlowUi::FSEL
