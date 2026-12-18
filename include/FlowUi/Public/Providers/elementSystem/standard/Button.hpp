#pragma once

#include <string_view>

#include "FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp"
#include "FlowUi/Public/Core/Service/graphics/Color.hpp"

namespace FlowUi {

/** @brief Label, styling and press action for the standard FlowUi::Button. */
struct ButtonParameters {
	/** Invoke on primary press when the button is enabled and the action is available. */
	ActionCall onActivate{};
	/** Borrowed UTF-8 label; keep its storage valid through the frame. */
	std::string_view label{};
	/** Clay width and height sizing rules for the root element. */
	Clay_Sizing sizing{
		.width = CLAY_SIZING_FIT(0),
		.height = CLAY_SIZING_FIT(0),
	};
	/** Surface background color in Clay RGBA channels. */
	Clay_Color backgroundColor = Flow_Color("#cfcfcfff");
	/** Surface fill while activation is disabled. */
	Clay_Color disabledBackgroundColor = Flow_Color("#aaaaaaff");
	/** Text color in Clay RGBA channels. */
	Clay_Color textColor = Flow_Color("#000000ff");
	/** Label color while activation is disabled. */
	Clay_Color disabledTextColor = Flow_Color("#666666ff");
	/** Border color in Clay RGBA channels. */
	Clay_Color borderColor = Flow_Color("#8f8d8dff");
	/** Corner radii in layout pixels. */
	Clay_CornerRadius cornerRadius = CLAY_CORNER_RADIUS(6);
	/** Per-edge border widths in layout pixels. */
	Clay_BorderWidth borderWidth{1, 1, 1, 1, 0};
	/** Inset between the root border and its children, in layout pixels. */
	Clay_Padding padding = CLAY_PADDING_ALL(10);
	/** Resolved font face identifier used by Clay text rendering. */
	uint16_t fontId = 0;
	/** Label font size in points. FlowUi applies the configured DPI and font scale. */
	uint16_t fontSize = 16;
	/** Allow interaction; false also selects disabled styling. */
	bool enabled = true;
};

/**
 * @brief Stateless FlowUi::Button that invokes its enabled action on primary press.
 *
 * FlowUi::FSEL::Button has separate timing. It arms on press and invokes
 * on an eligible release.
 */
struct Button {
	/** @brief Per-invocation configuration copied into ElementBuilder. */
	using Parameters = ButtonParameters;
	/** @brief Frame-scoped context supplied to the element build hooks. */
	using BuildContext = ElementBuildContext<Button>;
	/** @brief Frame-scoped context supplied to pointer and logic hooks. */
	using InteractionContext = ElementInteractionContext<Button>;

	/** Stable definition identity used for registration, state and semantic parts. */
	static constexpr FlowDefinitionID definitionId =
		DefinitionID("flowui.standard.button");
	/** Human-readable element name used by development tools. */
	static constexpr std::string_view debugName = "Button";

	/**
	 * @brief Test whether the control is enabled and the action is available.
	 * A failed availability check latches a frame error and returns false.
	 */
	[[nodiscard]] static bool isEnabled(const InteractionContext& context) noexcept {
		if (!context.params.enabled)
			return false;
		const auto availability = context.actionAvailability(context.params.onActivate);
		if (!availability) {
			context.uiManager.recordFrameError(availability.error());
			return false;
		}
		return availability->enabled;
	}

	/**
	 * @brief Request a pointing hand while the button and action are available.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void onHovered(InteractionContext& context) noexcept {
		if (isEnabled(context)) {
			context.uiManager.requestCursor(CursorType::PointingHand);
		}
	}

	/**
	 * @brief Invoke onActivate immediately for an enabled press.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void onPressed(InteractionContext& context) {
		if (isEnabled(context)) {
			(void)context.invoke(context.params.onActivate);
		}
	}

	/**
	 * @brief Draw a centered label using the action's current availability for styling.
	 * @param context Build data borrowed for this callback.
	 * @throws FlowUiException on library failure. Propagate failures to managed dispatch.
	 */
	static void buildElement(BuildContext& context) {
		const auto& actions = context.uiManager.actions();
		const auto rootId = context.clayID();
		const auto label = context.uiManager.toClayString(context.params.label);
		const bool enabled = context.params.enabled &&
			actions.availability(context.params.onActivate).enabled;
		Clay_ElementDeclaration root{};
		root.layout.sizing = context.params.sizing;
		root.layout.padding = context.params.padding;
		root.layout.childAlignment = {
			.x = CLAY_ALIGN_X_CENTER,
			.y = CLAY_ALIGN_Y_CENTER,
		};
		root.backgroundColor = enabled
			? context.params.backgroundColor
			: context.params.disabledBackgroundColor;
		root.cornerRadius = context.params.cornerRadius;
		root.border = {
			.color = context.params.borderColor,
			.width = context.params.borderWidth,
		};

		Clay_TextElementConfig text{};
		text.textColor = enabled
			? context.params.textColor
			: context.params.disabledTextColor;
		text.fontId = context.params.fontId;
		text.fontSize = context.params.fontSize;
		text.wrapMode = CLAY_TEXT_WRAP_NONE;
		text.textAlignment = CLAY_TEXT_ALIGN_CENTER;

		CLAY(rootId, root) {
			CLAY_TEXT(
				label,
				CLAY_TEXT_CONFIG(text));
		}
	}
};

/** @brief Pass this tag to UiManager::createElement() for the standard press-activated button. */
inline constexpr Button kButton{};
static_assert(FlowElement<Button>);

} // namespace FlowUi
