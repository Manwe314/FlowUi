#pragma once

#include "FlowUi/Public/Core/Service/graphics/Color.hpp"

#include <optional>
#include <string_view>

#include "FSEL/Theme.hpp"
#include "FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp"

namespace FlowUi::FSEL {

/** @addtogroup flowui_fsel
 * @{
 */

/** @brief Configure container layout and clipping. Omitted colors and borders inherit the theme. */
struct BoxParameters {
	/** Clay width and height sizing rules for the root element. */
	Clay_Sizing sizing = {
		.width = CLAY_SIZING_GROW(0),
		.height = CLAY_SIZING_GROW(0)
	};
	/** Inset between the root border and its children, in layout pixels. */
	Clay_Padding padding = {0, 0, 0, 0};
	/** Space between consecutive children, in layout pixels. */
	uint16_t childGap = 0;
	/** Alignment of children inside the available content area. */
	Clay_ChildAlignment childAlignment = {
		.x = CLAY_ALIGN_X_LEFT,
		.y = CLAY_ALIGN_Y_CENTER
	};
	/** Axis and order used to arrange children. */
	Clay_LayoutDirection layoutDirection = CLAY_LEFT_TO_RIGHT;
	/** Clay clipping and scroll offset configuration for the surface. */
	Clay_ClipElementConfig clipConfig{};

	// Optional theme overrides
	/** Surface background color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> backgroundColor = std::nullopt;
	/** Border color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> borderColor = std::nullopt;
	/** Corner radii in layout pixels. Empty inherits the active theme. */
	std::optional<Clay_CornerRadius> cornerRadius = std::nullopt;
	/** Per-edge border widths in layout pixels. Empty inherits the active theme. */
	std::optional<Clay_BorderWidth> borderWidth = std::nullopt;
};

/** @brief Construct-only themed container for caller-authored child elements. */
struct Box {
	/** @brief Per-invocation configuration copied into ElementBuilder. */
	using Parameters = BoxParameters;
	/** @brief Frame-scoped context supplied to the element build hooks. */
	using BuildContext = ElementBuildContext<Box>;

	/** Stable definition identity used for registration, state and semantic parts. */
	static constexpr FlowDefinitionID definitionId = DefinitionID("FSEL.box");
	/** Human-readable element name used by development tools. */
	static constexpr std::string_view debugName = "FSEL Box";

	/**
	 * @brief Apply the box theme, sizing, padding and clipping to a container for child elements.
	 * @param context Build data borrowed for this callback.
	 * @return The root declaration that construct() opens for child composition.
	 */
	static Clay_ElementDeclaration constructElement(BuildContext& context) {
		Clay_ElementDeclaration declaration{};
		const auto& theme = FlowUi::ValueOrThrow(context.uiManager.theme<FSELTheme>()).get();
		Clay_LayoutConfig layout = {
			.sizing = context.params.sizing,
			.padding = context.params.padding,
			.childGap = context.params.childGap,
			.childAlignment = context.params.childAlignment,
			.layoutDirection = context.params.layoutDirection
		};
		declaration.layout = layout;
		declaration.backgroundColor = context.params.backgroundColor.value_or(
			theme.boxTheme.backgroundColor);
		declaration.cornerRadius = context.params.cornerRadius.value_or(
			theme.boxTheme.cornerRadius);
		declaration.clip = context.params.clipConfig;
		declaration.border = {
			.color = context.params.borderColor.value_or(
				theme.boxTheme.borderColor),
			.width = context.params.borderWidth.value_or(
				theme.boxTheme.borderWidth)
		};
		return declaration;
	}
};

/** @brief Pass this tag to UiManager::createElement() to build a Box. */
inline constexpr Box kBox{};
static_assert(validate_flow_element<Box>());

/** @} */

} // namespace FlowUi::FSEL
