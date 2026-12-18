#pragma once

#include "FlowUi/Public/Core/Service/graphics/Color.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

#include "FSEL/Theme.hpp"
#include "FSEL/internal/PointerInteraction.hpp"
#include "FSEL/internal/SliderMath.hpp"
#include "FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp"

namespace FlowUi::FSEL {

/** @addtogroup flowui_fsel
 * @{
 */

/** @brief Axis along which the slider value changes. */
enum class SliderAxis {
	/** Represent values or resizing along the horizontal axis. */
	Horizontal,
	/** Represent values or resizing along the vertical axis. */
	Vertical,
};

/** @brief How an enabled pointer press starts a slider drag. */
enum class SliderPressBehavior {
	/** Pressing anywhere moves the thumb to the pointer before dragging. */
	JumpToPointer,
	/** Pressing anywhere starts a relative drag from the current value. */
	DragFromCurrent,
};

/** @brief Bitmask of independently visible slider parts; combine values with operator|. */
enum class SliderVisualParts : uint8_t {
	/** Hide track, fill and thumb. */
	None = 0,
	/** Draw the background track. */
	Track = 1u << 0u,
	/** Draw the filled range. */
	Fill = 1u << 1u,
	/** Draw the draggable thumb. */
	Thumb = 1u << 2u,
	/** Draw track, fill and thumb. */
	All = Track | Fill | Thumb,
};

/** @brief Combine visible slider parts into a single mask.
 * @par Example
 * @code{.cpp}
 * constexpr auto parts = FlowUi::FSEL::SliderVisualParts::Track |
 *                        FlowUi::FSEL::SliderVisualParts::Thumb;
 * @endcode
 */
[[nodiscard]] constexpr SliderVisualParts operator|(
	SliderVisualParts left,
	SliderVisualParts right) noexcept {
	return static_cast<SliderVisualParts>(
		static_cast<uint8_t>(left) | static_cast<uint8_t>(right));
}

/** @brief Return the visible slider parts shared by both masks.
 * @par Example
 * @code{.cpp}
 * constexpr auto visible = FlowUi::FSEL::SliderVisualParts::All;
 * constexpr auto track = visible & FlowUi::FSEL::SliderVisualParts::Track;
 * @endcode
 */
[[nodiscard]] constexpr SliderVisualParts operator&(
	SliderVisualParts left,
	SliderVisualParts right) noexcept {
	return static_cast<SliderVisualParts>(
		static_cast<uint8_t>(left) & static_cast<uint8_t>(right));
}

/** @brief Return whether parts contains any bit selected by part; None always returns false.
 * @par Example
 * @code{.cpp}
 * constexpr auto parts = FlowUi::FSEL::SliderVisualParts::All;
 * const bool thumbVisible = FlowUi::FSEL::hasSliderVisualPart(
 *     parts, FlowUi::FSEL::SliderVisualParts::Thumb);
 * @endcode
 */
[[nodiscard]] constexpr bool hasSliderVisualPart(
	SliderVisualParts parts,
	SliderVisualParts part) noexcept {
	return (parts & part) != SliderVisualParts::None;
}

/** @brief Optional appearance overrides for one interaction state; empty values inherit the active theme. */
struct SliderStateOverrides {
	/** Track background color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> trackColor = std::nullopt;
	/** Track border color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> trackBorderColor = std::nullopt;
	/** Filled portion color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> fillColor = std::nullopt;
	/** Filled portion border color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> fillBorderColor = std::nullopt;
	/** Slider thumb color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> thumbColor = std::nullopt;
	/** Slider thumb border color in Clay RGBA channels. Empty inherits the active theme. */
	std::optional<Clay_Color> thumbBorderColor = std::nullopt;
};

/**
 * @brief Configure a slider that borrows a double through the current frame.
 *
 * Bounds are sorted. If either is nonfinite, the range defaults to [0, 1].
 * The control clamps before snapping, preserving both endpoints. A disabled
 * control or a missing drag sample ends the interaction without a commit.
 */
struct SliderParameters {
	/** Notify when an enabled press begins a drag, before any jump to the pointer. */
	ActionCall onBegin{};
	/** Optional notification after the bound value changes. */
	ActionCall onChanged{};
	/**
	 * Notify on a sampled drag release, even outside the slider or with no
	 * value change. Disablement or lost capture ends the drag without notification.
	 */
	ActionCall onCommit{};
	/**
	 * Snap to the nearest interval measured from the lower bound. Omitted,
	 * nonpositive and nonfinite steps allow continuous adjustment.
	 */
	std::optional<double> roundingStep = std::nullopt;

	/** Borrowed authoritative value. Null disables interaction. */
	double* value = nullptr;
	/** First range endpoint. Either ordering is accepted. */
	double minimum = 0.0;
	/** Second range endpoint. Equal endpoints hold the value fixed. */
	double maximum = 1.0;
	/** Appearance when enabled and idle. Empty colors inherit the theme. */
	SliderStateOverrides idleOverrides{};
	/** Appearance while hovered. Empty colors inherit the theme. */
	SliderStateOverrides hoveredOverrides{};
	/** Appearance while dragging. Empty colors inherit the theme. */
	SliderStateOverrides draggingOverrides{};
	/** Appearance when interaction is disabled. Empty colors inherit the theme. */
	SliderStateOverrides disabledOverrides{};

	// Optional theme overrides
	/** Control length along its main axis, in layout pixels. Empty inherits the active theme. */
	std::optional<float> length = std::nullopt;
	/**
	 * Interactive thickness perpendicular to the main axis, in layout pixels. Empty inherits the
	 * active theme.
	 */
	std::optional<float> hitThickness = std::nullopt;
	/** Visible track thickness in layout pixels. Empty inherits the active theme. */
	std::optional<float> trackThickness = std::nullopt;
	/** Thumb length along the value axis, in layout pixels. Empty inherits the active theme. */
	std::optional<float> thumbLength = std::nullopt;
	/** Thumb size perpendicular to the value axis, in layout pixels. Empty inherits the active theme. */
	std::optional<float> thumbThickness = std::nullopt;
	/** Track roundness factor; 0 is square and 1 is fully rounded. Empty inherits the active theme. */
	std::optional<float> trackRoundness = std::nullopt;
	/** Thumb roundness factor; 0 is square and 1 is fully rounded. Empty inherits the active theme. */
	std::optional<float> thumbRoundness = std::nullopt;
	/** Axis along which the control represents its value or extent. */
	SliderAxis axis = SliderAxis::Horizontal;
	/** How the first pointer press establishes the slider drag value. */
	SliderPressBehavior pressBehavior = SliderPressBehavior::JumpToPointer;

	/** Visible slider parts; hiding parts preserves the interaction surface. */
	SliderVisualParts visualParts = SliderVisualParts::All;
	/** Per-edge track border widths in layout pixels. Empty inherits the active theme. */
	std::optional<Clay_BorderWidth> trackBorderWidth = std::nullopt;
	/** Per-edge fill border widths in layout pixels. Empty inherits the active theme. */
	std::optional<Clay_BorderWidth> fillBorderWidth = std::nullopt;
	/** Per-edge thumb border widths in layout pixels. Empty inherits the active theme. */
	std::optional<Clay_BorderWidth> thumbBorderWidth = std::nullopt;
	/** Cursor requested while this enabled control is hovered. Empty inherits the active theme. */
	std::optional<CursorType> cursor = std::nullopt;
	/** Cursor requested while dragging the slider. Empty inherits the active theme. */
	std::optional<CursorType> draggingCursor = std::nullopt;
	/** Priority used to arbitrate this control's cursor request. Empty inherits the active theme. */
	std::optional<uint8_t> cursorPriority = std::nullopt;
	/** Reverse the normal increase direction: rightward horizontally and upward vertically. */
	bool inverted = false;
	/** Allow interaction; false also selects disabled styling. */
	bool enabled = true;
};

/** @brief Per-instance interaction state maintained by the element and retained by ElementManager. */
struct SliderState {
	/** Whether a pointer drag is currently active. */
	bool isDragging = false;
	/** Pointer position along the active axis at press, in layout pixels. */
	float pointerAtPress = 0.0f;
	/** Native value captured when the current pointer gesture began. */
	double valueAtPress = 0.0;
};

/** @brief Build-only controlled slider with independently optional track, fill, and thumb. */
struct Slider {
	/** @brief Per-invocation configuration copied into ElementBuilder. */
	using Parameters = SliderParameters;
	/** @brief Per-instance state owned and retained by ElementManager. */
	using State = SliderState;
	/** @brief Frame-scoped context supplied to the element build hooks. */
	using BuildContext = ElementBuildContext<Slider>;
	/** @brief Frame-scoped context supplied to pointer and logic hooks. */
	using InteractionContext = ElementInteractionContext<Slider>;

	/** Stable definition identity used for registration, state and semantic parts. */
	static constexpr FlowDefinitionID definitionId = DefinitionID("FSEL.slider");
	/** Human-readable element name used by development tools. */
	static constexpr std::string_view debugName = "FSEL Slider";

	/**
	 * @brief Request the hover cursor when the slider is bound and enabled.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void onHovered(InteractionContext& context) {
		if (isEnabled(context.params)) {
			requestCursor(context, false);
		}
	}

	/**
	 * @brief Capture the initial value and pointer, notify onBegin and optionally jump to the press.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void onPressed(InteractionContext& context) {
		auto& state = context.state();
		if (!isEnabled(context.params)) {
			state.isDragging = false;
			return;
		}

		const detail::slider::Bounds bounds = resolveBounds(context.params);
		state.isDragging = true;
		state.pointerAtPress =
			pointerPosition(context.params.axis, detail::pointer::pressPosition(context));
		state.valueAtPress = detail::slider::snapValue(
			*context.params.value,
			bounds,
			context.params.roundingStep);

		invokeIfBound(context, context.params.onBegin);
		if (context.params.pressBehavior == SliderPressBehavior::JumpToPointer) {
			updateFromPointer(context, bounds, state.pointerAtPress);
		}
	}

	/**
	 * @brief Update the borrowed value from the drag sample and commit a sampled release.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void runLogic(InteractionContext& context) {
		auto& state = context.state();
		if (!state.isDragging) {
			return;
		}
		if (!isEnabled(context.params)) {
			state.isDragging = false;
			return;
		}

		const auto sample = detail::pointer::dragSample(context);
		if (!sample) {
			state.isDragging = false;
			return;
		}
		updateFromPointer(context, resolveBounds(context.params),
						  pointerPosition(context.params.axis, sample->position));
		if (sample->released) {
			state.isDragging = false;
			invokeIfBound(context, context.params.onCommit);
			return;
		}

		requestCursor(context, true);
	}

	/**
	 * @brief Draw the requested track, fill and thumb using the clamped value ratio.
	 * @param context Build data borrowed for this callback.
	 */
	static void buildElement(BuildContext& context) {
		if (!isEnabled(context.params))
			context.uiManager.setPointerPolicy(context.id, detail::pointer::blocked);
		const auto& theme = FlowUi::ValueOrThrow(context.uiManager.theme<FSELTheme>()).get().sliderTheme;
		const Geometry geometry = resolveGeometry(context.params, theme);
		const FSELSliderStateTheme appearance = resolveAppearance(context, theme);
		const detail::slider::Bounds bounds = resolveBounds(context.params);
		const double ratio = context.params.value
			? detail::slider::normalizedRatio(*context.params.value, bounds)
			: 0.0;
		const bool minimumAtLeading = valueDirection(context.params) > 0.0;
		const float leadingRatio = minimumAtLeading
			? static_cast<float>(ratio)
			: 1.0f - static_cast<float>(ratio);
		const float travel = geometry.length - geometry.thumbLength;
		const float thumbLeadingOffset = geometry.thumbLength * 0.5f +
			leadingRatio * travel;
		const float fillLength = static_cast<float>(ratio) * travel;

		Clay_ElementDeclaration root{};
		root.layout.sizing = {
			.width = context.params.axis == SliderAxis::Horizontal
				? CLAY_SIZING_FIXED(geometry.length)
				: CLAY_SIZING_FIXED(geometry.crossSize),
			.height = context.params.axis == SliderAxis::Vertical
				? CLAY_SIZING_FIXED(geometry.length)
				: CLAY_SIZING_FIXED(geometry.crossSize),
		};

		CLAY(context.clayID(), root) {
			if (hasSliderVisualPart(
				context.params.visualParts,
				SliderVisualParts::Track)) {
				emitTrack(context, geometry, appearance, theme);
			}
			if (fillLength > 0.0f && hasSliderVisualPart(
				context.params.visualParts,
				SliderVisualParts::Fill)) {
				emitFill(
					context,
					geometry,
					appearance,
					theme,
					fillLength,
					minimumAtLeading);
			}
			if (hasSliderVisualPart(
				context.params.visualParts,
				SliderVisualParts::Thumb)) {
				emitThumb(
					context,
					geometry,
					appearance,
					theme,
					thumbLeadingOffset);
			}
		}
	}

private:
	struct Geometry {
		float length = 1.0f;
		float crossSize = 1.0f;
		float trackThickness = 1.0f;
		float thumbLength = 1.0f;
		float thumbThickness = 1.0f;
		float trackRoundness = 0.0f;
		float thumbRoundness = 0.0f;
	};

	static bool isEnabled(const SliderParameters& params) {
		return params.enabled && params.value != nullptr;
	}

	static detail::slider::Bounds resolveBounds(const SliderParameters& params) {
		return detail::slider::normalizeBounds(params.minimum, params.maximum);
	}

	static Geometry resolveGeometry(
		const SliderParameters& params,
		const FSELSliderTheme& theme) {
		Geometry geometry{};
		geometry.trackThickness = std::max(
			params.trackThickness.value_or(theme.trackThickness),
			1.0f);
		geometry.thumbLength = std::max(
			params.thumbLength.value_or(theme.thumbLength),
			1.0f);
		geometry.thumbThickness = std::max(
			params.thumbThickness.value_or(theme.thumbThickness),
			1.0f);
		geometry.length = std::max(
			params.length.value_or(theme.length),
			geometry.thumbLength + 1.0f);
		geometry.crossSize = std::max({
			params.hitThickness.value_or(theme.hitThickness),
			geometry.trackThickness,
			geometry.thumbThickness,
			1.0f,
		});
		geometry.trackRoundness = detail::slider::clampRoundness(
			params.trackRoundness.value_or(theme.trackRoundness));
		geometry.thumbRoundness = detail::slider::clampRoundness(
			params.thumbRoundness.value_or(theme.thumbRoundness));
		return geometry;
	}

	static double valueDirection(const SliderParameters& params) {
		double direction = params.axis == SliderAxis::Horizontal ? 1.0 : -1.0;
		return params.inverted ? -direction : direction;
	}

	[[nodiscard]] static float pointerPosition(SliderAxis axis, Clay_Vector2 position) noexcept {
		return axis == SliderAxis::Horizontal ? position.x : position.y;
	}

	static double pointerRatio(
		InteractionContext& context,
		const Geometry& geometry,
		float pointer) {
		const Clay_ElementData rootData = Clay_GetElementData(context.clayID());
		if (!rootData.found) {
			return detail::slider::normalizedRatio(
				*context.params.value,
				resolveBounds(context.params));
		}

		const bool horizontal = context.params.axis == SliderAxis::Horizontal;
		const float origin = horizontal
			? rootData.boundingBox.x
			: rootData.boundingBox.y;
		const float actualLength = horizontal
			? rootData.boundingBox.width
			: rootData.boundingBox.height;
		const float thumbLength = std::min(geometry.thumbLength, actualLength);
		const float travel = std::max(actualLength - thumbLength, 1.0f);
		return std::clamp(
			static_cast<double>((pointer - origin - thumbLength * 0.5f) / travel),
			0.0,
			1.0);
	}

	static void updateFromPointer(
		InteractionContext& context,
		detail::slider::Bounds bounds,
		float pointer) {
		const auto& theme = FlowUi::ValueOrThrow(context.uiManager.theme<FSELTheme>()).get().sliderTheme;
		const Geometry geometry = resolveGeometry(context.params, theme);
		double ratio = 0.0;
		if (context.params.pressBehavior == SliderPressBehavior::JumpToPointer) {
			ratio = pointerRatio(context, geometry, pointer);
			if (valueDirection(context.params) < 0.0) {
				ratio = 1.0 - ratio;
			}
		} else {
			const Clay_ElementData rootData = Clay_GetElementData(context.clayID());
			const bool horizontal = context.params.axis == SliderAxis::Horizontal;
			const float actualLength = rootData.found
				? (horizontal
					? rootData.boundingBox.width
					: rootData.boundingBox.height)
				: geometry.length;
			const double travel = std::max(
				static_cast<double>(actualLength - geometry.thumbLength),
				1.0);
			const double deltaRatio =
				static_cast<double>(pointer - context.state().pointerAtPress) /
				travel * valueDirection(context.params);
			ratio = detail::slider::normalizedRatio(
				context.state().valueAtPress,
				bounds) + deltaRatio;
		}

		const double nextValue = detail::slider::snapValue(
			detail::slider::valueFromRatio(ratio, bounds),
			bounds,
			context.params.roundingStep);
		if (nextValue == *context.params.value) {
			return;
		}
		*context.params.value = nextValue;
		invokeIfBound(context, context.params.onChanged);
	}

	static void invokeIfBound(InteractionContext& context, ActionCall action) {
		if (action) {
			(void)context.invoke(action);
		}
	}

	static void requestCursor(InteractionContext& context, bool dragging) {
		const auto& theme = FlowUi::ValueOrThrow(context.uiManager.theme<FSELTheme>()).get().sliderTheme;
		const CursorType cursor = dragging
			? context.params.draggingCursor.value_or(theme.draggingCursor)
			: context.params.cursor.value_or(theme.cursor);
		context.uiManager.requestCursor(
			cursor,
			context.params.cursorPriority.value_or(theme.cursorPriority));
	}

	static FSELSliderStateTheme applyOverrides(
		FSELSliderStateTheme appearance,
		const SliderStateOverrides& overrides) {
		appearance.trackColor = overrides.trackColor.value_or(
			appearance.trackColor);
		appearance.trackBorderColor = overrides.trackBorderColor.value_or(
			appearance.trackBorderColor);
		appearance.fillColor = overrides.fillColor.value_or(
			appearance.fillColor);
		appearance.fillBorderColor = overrides.fillBorderColor.value_or(
			appearance.fillBorderColor);
		appearance.thumbColor = overrides.thumbColor.value_or(
			appearance.thumbColor);
		appearance.thumbBorderColor = overrides.thumbBorderColor.value_or(
			appearance.thumbBorderColor);
		return appearance;
	}

	static FSELSliderStateTheme resolveAppearance(
		BuildContext& context,
		const FSELSliderTheme& theme) {
		if (!isEnabled(context.params)) {
			return applyOverrides(theme.disabled, context.params.disabledOverrides);
		}
		if (context.state().isDragging) {
			return applyOverrides(theme.dragging, context.params.draggingOverrides);
		}
		if (context.uiManager.getPreviousFramesInteraction().isHovered(
			context.clayID())) {
			return applyOverrides(theme.hovered, context.params.hoveredOverrides);
		}
		return applyOverrides(theme.idle, context.params.idleOverrides);
	}

	static Clay_FloatingElementConfig centeredFloating() {
		return {
			.zIndex = 0,
			.attachPoints = {
				.element = CLAY_ATTACH_POINT_CENTER_CENTER,
				.parent = CLAY_ATTACH_POINT_CENTER_CENTER,
			},
			.pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH,
			.attachTo = CLAY_ATTACH_TO_PARENT,
			.clipTo = CLAY_CLIP_TO_ATTACHED_PARENT,
		};
	}

	static void emitTrack(
		BuildContext& context,
		const Geometry& geometry,
		const FSELSliderStateTheme& appearance,
		const FSELSliderTheme& theme) {
		const float travel = geometry.length - geometry.thumbLength;
		Clay_ElementDeclaration track{};
		track.layout.sizing = {
			.width = context.params.axis == SliderAxis::Horizontal
				? CLAY_SIZING_FIXED(travel)
				: CLAY_SIZING_FIXED(geometry.trackThickness),
			.height = context.params.axis == SliderAxis::Vertical
				? CLAY_SIZING_FIXED(travel)
				: CLAY_SIZING_FIXED(geometry.trackThickness),
		};
		track.backgroundColor = appearance.trackColor;
		track.cornerRadius = CLAY_CORNER_RADIUS(
			geometry.trackThickness * 0.5f * geometry.trackRoundness);
		track.border = {
			.color = appearance.trackBorderColor,
			.width = context.params.trackBorderWidth.value_or(
				theme.trackBorderWidth),
		};
		track.floating = centeredFloating();
		CLAY(FlowUi::ValueOrThrow(context.clayID("track")), track);
	}

	static void emitFill(
		BuildContext& context,
		const Geometry& geometry,
		const FSELSliderStateTheme& appearance,
		const FSELSliderTheme& theme,
		float fillLength,
		bool minimumAtLeading) {
		Clay_ElementDeclaration fill{};
		fill.layout.sizing = {
			.width = context.params.axis == SliderAxis::Horizontal
				? CLAY_SIZING_FIXED(fillLength)
				: CLAY_SIZING_FIXED(geometry.trackThickness),
			.height = context.params.axis == SliderAxis::Vertical
				? CLAY_SIZING_FIXED(fillLength)
				: CLAY_SIZING_FIXED(geometry.trackThickness),
		};
		fill.backgroundColor = appearance.fillColor;
		fill.cornerRadius = CLAY_CORNER_RADIUS(
			geometry.trackThickness * 0.5f * geometry.trackRoundness);
		fill.border = {
			.color = appearance.fillBorderColor,
			.width = context.params.fillBorderWidth.value_or(
				theme.fillBorderWidth),
		};
		fill.floating.pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH;
		fill.floating.attachTo = CLAY_ATTACH_TO_PARENT;
		fill.floating.clipTo = CLAY_CLIP_TO_ATTACHED_PARENT;

		const float endpointOffset = geometry.thumbLength * 0.5f;
		if (context.params.axis == SliderAxis::Horizontal) {
			fill.floating.offset.x = minimumAtLeading
				? endpointOffset
				: -endpointOffset;
			fill.floating.attachPoints = minimumAtLeading
				? Clay_FloatingAttachPoints{
					.element = CLAY_ATTACH_POINT_LEFT_CENTER,
					.parent = CLAY_ATTACH_POINT_LEFT_CENTER,
				}
				: Clay_FloatingAttachPoints{
					.element = CLAY_ATTACH_POINT_RIGHT_CENTER,
					.parent = CLAY_ATTACH_POINT_RIGHT_CENTER,
				};
		} else {
			fill.floating.offset.y = minimumAtLeading
				? endpointOffset
				: -endpointOffset;
			fill.floating.attachPoints = minimumAtLeading
				? Clay_FloatingAttachPoints{
					.element = CLAY_ATTACH_POINT_CENTER_TOP,
					.parent = CLAY_ATTACH_POINT_CENTER_TOP,
				}
				: Clay_FloatingAttachPoints{
					.element = CLAY_ATTACH_POINT_CENTER_BOTTOM,
					.parent = CLAY_ATTACH_POINT_CENTER_BOTTOM,
				};
		}
		CLAY(FlowUi::ValueOrThrow(context.clayID("fill")), fill);
	}

	static void emitThumb(
		BuildContext& context,
		const Geometry& geometry,
		const FSELSliderStateTheme& appearance,
		const FSELSliderTheme& theme,
		float leadingOffset) {
		Clay_ElementDeclaration thumb{};
		thumb.layout.sizing = {
			.width = context.params.axis == SliderAxis::Horizontal
				? CLAY_SIZING_FIXED(geometry.thumbLength)
				: CLAY_SIZING_FIXED(geometry.thumbThickness),
			.height = context.params.axis == SliderAxis::Vertical
				? CLAY_SIZING_FIXED(geometry.thumbLength)
				: CLAY_SIZING_FIXED(geometry.thumbThickness),
		};
		thumb.backgroundColor = appearance.thumbColor;
		thumb.cornerRadius = CLAY_CORNER_RADIUS(
			std::min(geometry.thumbLength, geometry.thumbThickness) *
			0.5f * geometry.thumbRoundness);
		thumb.border = {
			.color = appearance.thumbBorderColor,
			.width = context.params.thumbBorderWidth.value_or(
				theme.thumbBorderWidth),
		};
		thumb.floating.pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH;
		thumb.floating.attachTo = CLAY_ATTACH_TO_PARENT;
		thumb.floating.clipTo = CLAY_CLIP_TO_ATTACHED_PARENT;
		if (context.params.axis == SliderAxis::Horizontal) {
			thumb.floating.offset.x = leadingOffset;
			thumb.floating.attachPoints = {
				.element = CLAY_ATTACH_POINT_CENTER_CENTER,
				.parent = CLAY_ATTACH_POINT_LEFT_CENTER,
			};
		} else {
			thumb.floating.offset.y = leadingOffset;
			thumb.floating.attachPoints = {
				.element = CLAY_ATTACH_POINT_CENTER_CENTER,
				.parent = CLAY_ATTACH_POINT_CENTER_TOP,
			};
		}
		CLAY(FlowUi::ValueOrThrow(context.clayID("thumb")), thumb);
	}
};

/** @brief Pass this tag to UiManager::createElement() to build a Slider. */
inline constexpr Slider kSlider{};
static_assert(validate_flow_element<Slider>());
static_assert(DrawableFlowElement<Slider>);

/** @} */

} // namespace FlowUi::FSEL
