#pragma once

#include "FlowUi/Public/Core/graphics/Color.hpp"

#include <algorithm>
#include <optional>
#include <string_view>

#include "FSEL/Theme.hpp"
#include "FSEL/internal/BoundedValueMath.hpp"
#include "FlowUi/Public/Core/elementSystem/ElementBuilder.hpp"

namespace FlowUi::FSEL {

/** Axis along which progress is displayed. */
enum class ProgressBarAxis {
	/** Represent values or resizing along the horizontal axis. */
	Horizontal,
	/** Represent values or resizing along the vertical axis. */
	Vertical,
};

/**
 * Per-invocation ProgressBar configuration. Borrowed models and text must remain valid through
 * the frame; empty visual overrides inherit the active FSELTheme.
 */
struct ProgressBarParameters {
	/** Axis along which the control represents its value or extent. */
	ProgressBarAxis axis = ProgressBarAxis::Horizontal;
	/** Reverse the normal direction in which the displayed value increases. */
	bool inverted = false;

	/** Current read-only value snapshot supplied by the caller for this frame. */
	double value = 0.0;
	/** Lower bound of the native value range. */
	double minimum = 0.0;
	/** Upper bound of the native value range. */
	double maximum = 1.0;

	/** Empty uses the theme's fixed length and thickness for the selected axis. */
	std::optional<Clay_Sizing> sizing = std::nullopt;

	// Optional theme overrides
	/** Unfilled progress background color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> baseColor = std::nullopt;
	/** Border color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> borderColor = std::nullopt;
	/** Filled portion color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> fillColor = std::nullopt;
	/** Per-edge border widths in layout pixels. Empty inherits the active theme. */
	std::optional<Clay_BorderWidth> borderWidth = std::nullopt;
	/** Corner radii in layout pixels. Empty inherits the active theme. */
	std::optional<Clay_CornerRadius> cornerRadius = std::nullopt;
};

/** Stateless, build-only display of a caller-owned bounded value snapshot. */
struct ProgressBar {
	/** Per-invocation configuration copied into ElementBuilder. */
	using Parameters = ProgressBarParameters;
	/** Frame-scoped context supplied to the element build hooks. */
	using BuildContext = ElementBuildContext<ProgressBar>;

	/** Stable definition identity used for registration, state and semantic parts. */
	static constexpr FlowDefinitionID definitionId =
		DefinitionID("FSEL.progress-bar");
	/** Human-readable element name used by development tools. */
	static constexpr std::string_view debugName = "FSEL ProgressBar";

	/**
	 * ElementBuilder draw hook; emits this control and its children for the active frame. @param
	 * context Borrowed context valid for this callback only.
	 */
	static void buildElement(BuildContext& context) {
		const FSELProgressBarTheme& theme =
			FlowUi::ValueOrThrow(context.uiManager.theme<FSELTheme>()).get().progressBarTheme;
		const detail::bounded_value::Bounds bounds =
			detail::bounded_value::normalizeBounds(
				context.params.minimum,
				context.params.maximum);
		const float ratio = static_cast<float>(
			detail::bounded_value::normalizedRatio(
				context.params.value,
				bounds));
		const Clay_BorderWidth borderWidth =
			context.params.borderWidth.value_or(theme.borderWidth);
		const Clay_CornerRadius cornerRadius =
			context.params.cornerRadius.value_or(theme.cornerRadius);

		Clay_ElementDeclaration root{};
		root.layout.sizing = context.params.sizing.value_or(
			defaultSizing(context.params.axis, theme));
		root.layout.padding = {
			.left = borderWidth.left,
			.right = borderWidth.right,
			.top = borderWidth.top,
			.bottom = borderWidth.bottom,
		};
		root.layout.childAlignment = childAlignment(
			context.params.axis,
			context.params.inverted);
		root.layout.layoutDirection =
			context.params.axis == ProgressBarAxis::Horizontal
				? CLAY_LEFT_TO_RIGHT
				: CLAY_TOP_TO_BOTTOM;
		root.backgroundColor = context.params.baseColor.value_or(
			theme.baseColor);
		root.cornerRadius = cornerRadius;
		root.clip = {
			.horizontal = true,
			.vertical = true,
		};
		root.border = {
			.color = context.params.borderColor.value_or(theme.borderColor),
			.width = borderWidth,
		};

		Clay_ElementDeclaration fill{};
		fill.layout.sizing = fillSizing(context.params.axis, ratio);
		fill.backgroundColor = context.params.fillColor.value_or(
			theme.fillColor);
		fill.cornerRadius = cornerRadius;

		CLAY(context.clayID(), root) {
			if (ratio > 0.0f) {
				CLAY(FlowUi::ValueOrThrow(context.clayID("fill")), fill);
			}
		}
	}

private:
	static Clay_Sizing defaultSizing(
		ProgressBarAxis axis,
		const FSELProgressBarTheme& theme) {
		const float length = std::max(theme.length, 1.0f);
		const float thickness = std::max(theme.thickness, 1.0f);
		return {
			.width = axis == ProgressBarAxis::Horizontal
				? CLAY_SIZING_FIXED(length)
				: CLAY_SIZING_FIXED(thickness),
			.height = axis == ProgressBarAxis::Vertical
				? CLAY_SIZING_FIXED(length)
				: CLAY_SIZING_FIXED(thickness),
		};
	}

	static Clay_ChildAlignment childAlignment(
		ProgressBarAxis axis,
		bool inverted) {
		if (axis == ProgressBarAxis::Horizontal) {
			return {
				.x = inverted ? CLAY_ALIGN_X_RIGHT : CLAY_ALIGN_X_LEFT,
				.y = CLAY_ALIGN_Y_CENTER,
			};
		}
		return {
			.x = CLAY_ALIGN_X_CENTER,
			.y = inverted ? CLAY_ALIGN_Y_TOP : CLAY_ALIGN_Y_BOTTOM,
		};
	}

	static Clay_Sizing fillSizing(ProgressBarAxis axis, float ratio) {
		if (axis == ProgressBarAxis::Horizontal) {
			return {
				.width = CLAY_SIZING_PERCENT(ratio),
				.height = CLAY_SIZING_GROW(0),
			};
		}
		return {
			.width = CLAY_SIZING_GROW(0),
			.height = CLAY_SIZING_PERCENT(ratio),
		};
	}
};

/**
 * Reusable empty definition tag passed to UiManager::createElement(); no per-instance state is
 * stored in this object.
 */
inline constexpr ProgressBar kProgressBar{};
static_assert(validate_flow_element<ProgressBar>());
static_assert(DrawableFlowElement<ProgressBar>);

} // namespace FlowUi::FSEL
