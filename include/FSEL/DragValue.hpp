#pragma once

#include "FlowUi/Public/Core/Service/graphics/Color.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>

#include "FSEL/Numeric.hpp"
#include "FSEL/internal/DragValueMath.hpp"
#include "FSEL/internal/NumericControl.hpp"
#include "FSEL/internal/NumericText.hpp"
#include "FSEL/internal/TextFieldCommon.hpp"

namespace FlowUi::FSEL {

/** @addtogroup flowui_fsel
 * @{
 */

/** @brief Gesture state retained by a DragValue instance between frames. */
enum class DragValueInteractionMode : uint8_t {
	/** No active pointer gesture or text edit. */
	Idle = 0,
	/** Press awaiting drag-threshold or short-click classification. */
	Pending,
	/** Pointer motion is scrubbing the native value. */
	Dragging,
	/** The InputFieldManager text editor is active. */
	Editing,
};

/**
 * @brief Configure a DragValue invocation.
 *
 * Keep borrowed models and text alive through the frame. Unset appearance
 * overrides inherit the active FSELTheme.
 */
template<NumericValueType T>
struct DragValueParameters {
	/** Optional begin, change, commit and cancel notifications for native numeric editing. */
	NumericEditActions edit{};
	/** Per-instance caret and text selection overrides. */
	TextFieldCaretOverrides caret{};
	/** Optional notification when the editor receives a submit request. */
	ActionCall onSubmit{};
	/** Optional notification when the editor gains focus. */
	ActionCall onFocus{};
	/** Optional notification when the editor loses focus. */
	ActionCall onBlur{};
	/** Optional notification that the editor requested application undo. */
	ActionCall onUndoRequested{};
	/** Optional notification that the editor requested application redo. */
	ActionCall onRedoRequested{};
	/** Borrowed authoritative native value. Null disables interaction. */
	T* value = nullptr;
	/** UTF-8 byte limit on edits. Initialization does not truncate the starting text. */
	size_t maxBytes = 128;

	/** Appearance when enabled and idle. Empty colors inherit the theme. */
	TextFieldStateOverrides idleOverrides{};
	/** Appearance while hovered. Empty colors inherit the theme. */
	TextFieldStateOverrides hoveredOverrides{};
	/** Appearance while dragging. Empty colors inherit the theme. */
	TextFieldStateOverrides draggingOverrides{};
	/** Appearance while the editor is focused. Empty colors inherit the theme. */
	TextFieldStateOverrides focusedOverrides{};
	/** Appearance while the editor is read-only. Empty colors inherit the theme. */
	TextFieldStateOverrides readOnlyOverrides{};
	/** Appearance for an invalid value. Empty colors inherit the theme. */
	TextFieldStateOverrides invalidOverrides{};
	/** Appearance when interaction is disabled. Empty colors inherit the theme. */
	TextFieldStateOverrides disabledOverrides{};

	/** Clay width and height sizing rules for the root element. Empty inherits the active theme. */
	std::optional<Clay_Sizing> sizing = std::nullopt;
	/** Corner radii in layout pixels. Empty inherits the active theme. */
	std::optional<Clay_CornerRadius> cornerRadius = std::nullopt;
	/** Locale-independent native value formatting and parsing policy. */
	NumericFormatOptions format{};
	/** Lower bound of the native value range. Empty uses the native type limit. */
	std::optional<T> minimum = std::nullopt;
	/** Upper bound of the native value range. Empty uses the native type limit. */
	std::optional<T> maximum = std::nullopt;
	/** Explicit content viewport width in layout pixels; empty uses measured layout. */
	std::optional<float> viewportWidth = std::nullopt;
	/** Explicit content viewport height in layout pixels; empty uses measured layout. */
	std::optional<float> viewportHeight = std::nullopt;

	/** Registered font family used for field or label text. Empty inherits the active theme. */
	std::optional<FontFamilyId> fontFamily = std::nullopt;
	/** Font weight requested for text, such as 400 for normal. Empty inherits the active theme. */
	std::optional<uint32_t> fontWeight = std::nullopt;
	/**
	 * Add or subtract this positive finite amount per horizontal drag step.
	 * Both bounds must be finite and minimum must be at most maximum. Step
	 * offsets from the value at press saturate at the bounds without overflow.
	 */
	T step = T{1};
	/** Positive finite horizontal travel in layout pixels for one step. */
	float pixelsPerStep = 4.0f;
	/** Horizontal travel in pixels needed to classify a press as a drag. */
	float dragThreshold = 4.0f;
	/** When editor text is published to the borrowed application value. */
	NumericTextSyncPolicy syncPolicy = NumericTextSyncPolicy::Live;
	/** Whether out-of-range text remains visible or is clamped immediately. */
	NumericTextBoundsPolicy boundsPolicy = NumericTextBoundsPolicy::SoftClamp;
	/** Amount of edit transaction detail requested from InputFieldManager. */
	TransactionReportDetail transactionDetail = TransactionReportDetail::Summary;
	/** Per-edge border widths in layout pixels. Empty inherits the active theme. */
	std::optional<Clay_BorderWidth> borderWidth = std::nullopt;
	/**
	 * Inset between the root border and its children, in layout pixels. Empty inherits the active
	 * theme.
	 */
	std::optional<Clay_Padding> padding = std::nullopt;
	/** Text font size in points. Empty inherits the active theme. */
	std::optional<uint16_t> fontSize = std::nullopt;
	/** Additional spacing between glyphs in layout pixels. Empty inherits the active theme. */
	std::optional<uint16_t> letterSpacing = std::nullopt;
	/** Font style requested for text. Empty inherits the active theme. */
	std::optional<FontStyle> fontStyle = std::nullopt;
	/** Cursor requested while scrubbing the numeric value. Empty inherits the active theme. */
	std::optional<CursorType> dragCursor = std::nullopt;
	/** Cursor requested when text entry is available. Empty inherits the active theme. */
	std::optional<CursorType> editCursor = std::nullopt;
	/** Priority used to arbitrate this control's cursor request. Empty inherits the active theme. */
	std::optional<uint8_t> cursorPriority = std::nullopt;
	/** Allow a short click to enter the text editor. */
	bool allowTextEntry = true;

	/** Allow interaction; false also selects disabled styling. */
	bool enabled = true;
	/** Allow display and text selection while preventing value edits. */
	bool readOnly = false;
	/** Application validation result used for invalid styling. */
	bool valid = true;
	/** Clear editor focus after submission when true. */
	bool clearFocusOnSubmit = true;
};

/** @brief Per-instance interaction state maintained by the element and retained by ElementManager. */
template<NumericValueType T>
struct DragValueState {
	/** Current gesture classification retained for this element instance. */
	DragValueInteractionMode mode = DragValueInteractionMode::Idle;
	/** Transaction bookkeeping retained for this element instance. */
	NumericEditSession<T> editSession{};
	/** Native value captured when the current pointer gesture began. */
	T valueAtPress{};
	/** Horizontal pointer position captured at press, in layout pixels. */
	float pointerXAtPress = 0.0f;
	/** Classification of the current numeric editor text. */
	NumericTextStatus textStatus = NumericTextStatus::Complete;
	/** Focus observed during the previous invocation. */
	bool wasFocused = false;
	/** Request replacement of editor text from the native value on the next build. */
	bool forceTextSynchronization = false;
};

/**
 * @brief Default stable definition identity for the supported native value types; supply an explicit
 * definition ID for other NumericValueType specializations.
 */
template<NumericValueType T>
struct DefaultDragValueIdentity;

/**
 * @brief Default stable definition identity for the supported native value types; supply an explicit
 * definition ID for other NumericValueType specializations.
 */
template<>
struct DefaultDragValueIdentity<int> {
	/** Stable definition identity assigned to this native type. */
	static constexpr FlowDefinitionID value =
		DefinitionID("FSEL.drag-value.int");
};

/**
 * @brief Default stable definition identity for the supported native value types; supply an explicit
 * definition ID for other NumericValueType specializations.
 */
template<>
struct DefaultDragValueIdentity<unsigned int> {
	/** Stable definition identity assigned to this native type. */
	static constexpr FlowDefinitionID value =
		DefinitionID("FSEL.drag-value.uint");
};

/**
 * @brief Default stable definition identity for the supported native value types; supply an explicit
 * definition ID for other NumericValueType specializations.
 */
template<>
struct DefaultDragValueIdentity<float> {
	/** Stable definition identity assigned to this native type. */
	static constexpr FlowDefinitionID value =
		DefinitionID("FSEL.drag-value.float");
};

/** @brief Build-only native numeric scrub field with click-to-edit text entry. */
template<
	NumericValueType T,
	FlowDefinitionID Definition = DefaultDragValueIdentity<T>::value>
struct DragValue {
	/** @brief Per-invocation configuration copied into ElementBuilder. */
	using Parameters = DragValueParameters<T>;
	/** @brief Per-instance state owned and retained by ElementManager. */
	using State = DragValueState<T>;
	/** @brief Frame-scoped context supplied to the element build hooks. */
	using BuildContext = ElementBuildContext<DragValue>;
	/** @brief Frame-scoped context supplied to pointer and logic hooks. */
	using InteractionContext = ElementInteractionContext<DragValue>;

	/** Stable definition identity used for registration, state and semantic parts. */
	static constexpr FlowDefinitionID definitionId = Definition;
	/** Human-readable element name used by development tools. */
	static constexpr std::string_view debugName = "FSEL DragValue";

	/** @brief Definition-time semantic parts used to address child surfaces and interaction targets. */
	struct Parts {
		/** Semantic identity of the content part relative to its owner instance. */
		static constexpr FlowElementPart content = Part("content");
		/** Semantic identity of the text part relative to its owner instance. */
		static constexpr FlowElementPart text = Part("text");
	};

	/**
	 * @brief Request the edit or drag cursor according to the available interaction.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void onHovered(InteractionContext& context) {
		if (!canStartInteraction(context.params)) {
			return;
		}
		const FSELDragValueTheme& theme =
			FlowUi::ValueOrThrow(context.uiManager.template theme<FSELTheme>()).get().dragValueTheme;
		const bool editCursor =
			context.state().mode == DragValueInteractionMode::Editing ||
			!canDrag(context.params);
		context.uiManager.requestCursor(
			editCursor
				? context.params.editCursor.value_or(theme.editCursor)
				: context.params.dragCursor.value_or(theme.dragCursor),
			context.params.cursorPriority.value_or(theme.cursorPriority));
	}

	/**
	 * @brief Capture the horizontal press position and native value for a possible drag.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void onPressed(InteractionContext& context) {
		auto& state = context.state();
		if (state.mode == DragValueInteractionMode::Editing) {
			return;
		}
		if (!canStartInteraction(context.params)) {
			state.mode = DragValueInteractionMode::Idle;
			return;
		}

		state.mode = DragValueInteractionMode::Pending;
		state.pointerXAtPress = detail::pointer::pressPosition(context).x;
		state.valueAtPress = *context.params.value;
	}

	/**
	 * @brief Start text entry on an eligible click below the drag threshold.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void onReleased(InteractionContext& context) {
		auto& state = context.state();
		if (state.mode != DragValueInteractionMode::Pending) {
			return;
		}
		// The last motion and release can share one poll. Let runLogic apply
		// the terminal delta before treating the gesture as a click.
		const auto sample = detail::pointer::dragSample(context);
		if (sample && canDrag(context.params) &&
			detail::drag_value::crossedThreshold(sample->position.x - state.pointerXAtPress,
												 context.params.dragThreshold)) {
			return;
		}
		if (canEditText(context.params)) {
			state.mode = DragValueInteractionMode::Editing;
			state.forceTextSynchronization = true;
			context.uiManager.inputFields().requestCaret(
				context.id,
				CaretRequestKind::SetPrimary);
		} else {
			state.mode = DragValueInteractionMode::Idle;
		}
	}

	/**
	 * @brief Apply the sampled drag offset, commit on release or cancel on lost capture or Escape.
	 * @param context Interaction data borrowed for this callback.
	 */
	static void runLogic(InteractionContext& context) {
		auto& state = context.state();
		if (state.mode == DragValueInteractionMode::Idle ||
			state.mode == DragValueInteractionMode::Editing) {
			return;
		}
		const auto sample = detail::pointer::dragSample(context);
		if (!sample || !hasUsableBinding(context.params) ||
			escapeIsDown(context.uiManager.getPreviousFrameInput())) {
			cancelGesture(context);
			return;
		}

		const float horizontalDelta = sample->position.x - state.pointerXAtPress;
		if (state.mode == DragValueInteractionMode::Pending) {
			if (!canDrag(context.params) ||
				!detail::drag_value::crossedThreshold(
					horizontalDelta,
					context.params.dragThreshold)) {
				if (sample->released)
					state.mode = DragValueInteractionMode::Idle;
				return;
			}
			state.mode = DragValueInteractionMode::Dragging;
		}

		if (!canDrag(context.params)) {
			cancelGesture(context);
			return;
		}

		if (!sample->released) {
			requestDragCursor(context);
		}
		const detail::numeric::Bounds<T> bounds = resolveBounds(context.params);
		const int64_t stepCount = detail::drag_value::stepCountForDelta(
			horizontalDelta,
			context.params.pixelsPerStep);
		const T next = detail::numeric::offsetBySteps(
			state.valueAtPress,
			context.params.step,
			stepCount,
			bounds);
		if (next != *context.params.value) {
			detail::numeric_control::beginEdit<T>(context);
			if (detail::numeric_control::applyValue<T>(context, next)) {
				state.editSession.hasLastValidValue = true;
				state.editSession.lastValidValue = next;
			}
		}
		if (sample->released) {
			detail::numeric_control::commitEdit(context);
			state.mode = DragValueInteractionMode::Idle;
			state.forceTextSynchronization = true;
		}
	}

	/**
	 * @brief Synchronize the numeric editor and draw the formatted value or editable text.
	 * @param context Build data borrowed for this callback.
	 */
	static void buildElement(BuildContext& context) {
		const FSELDragValueTheme& dragTheme =
			FlowUi::ValueOrThrow(context.uiManager.template theme<FSELTheme>()).get().dragValueTheme;
		const FSELTextFieldTheme& theme = dragTheme.field;
		auto& state = context.state();
		auto& manager = context.uiManager.inputFields();
		const detail::numeric::Bounds<T> bounds = resolveBounds(context.params);
		const bool fieldEnabled = isBoundAndEnabled(context.params) && bounds.valid;
		const bool textEditable = fieldEnabled && canEditText(context.params);
		if (!canStartInteraction(context.params))
			context.uiManager.setPointerPolicy(context.id, detail::pointer::blocked);

		if (state.mode == DragValueInteractionMode::Editing && !textEditable) {
			const bool hadFocus = state.wasFocused;
			detail::numeric_control::cancelEdit<T>(context);
			manager.requestCaret(context.id, CaretRequestKind::ClearAll);
			state.mode = DragValueInteractionMode::Idle;
			state.wasFocused = false;
			if (hadFocus) {
				detail::numeric_control::invoke(context, context.params.onBlur);
			}
		}
		const bool editing = state.mode == DragValueInteractionMode::Editing;

		const Clay_ElementId contentId = context.uiManager.toClayEID(
			FlowUi::ValueOrThrow(context.part(Parts::content)));
		const Clay_ElementId textId = context.uiManager.toClayEID(
			FlowUi::ValueOrThrow(context.part(Parts::text)));
		const Clay_Padding padding = context.params.padding.value_or(theme.padding);
		const Clay_Dimensions viewport = detail::text_field::resolveViewport(
			contentId,
			theme,
			padding,
			context.params.viewportWidth,
			context.params.viewportHeight);

		Clay_TextElementConfig textConfig{};
		textConfig.fontId = context.uiManager.resolveFont(
			context.params.fontFamily.value_or(theme.fontFamily),
			context.params.fontWeight.value_or(theme.fontWeight),
			context.params.fontStyle.value_or(theme.fontStyle));
		textConfig.fontSize = context.params.fontSize.value_or(theme.fontSize);
		textConfig.letterSpacing = context.params.letterSpacing.value_or(
			theme.letterSpacing);
		textConfig.wrapMode = CLAY_TEXT_WRAP_NONE;
		textConfig.textAlignment = CLAY_TEXT_ALIGN_LEFT;

		const T currentValue = context.params.value ? *context.params.value : T{};
		const detail::numeric_text::FormattedValue formattedValue =
			detail::numeric_text::format(currentValue, context.params.format);
		FieldRequest request{
			.initialText = formattedValue.view(),
			.config = FieldConfig{
				.maxBytes = context.params.maxBytes,
				.mode = TextFieldMode::SingleLine,
				.transactionDetail = context.params.transactionDetail,
				.readOnly = !textEditable,
				.softWrap = false,
				.allowArrowNavigation = true,
			},
			.layout = TextLayoutDescriptor{
				.fontId = textConfig.fontId,
				.fontSize = textConfig.fontSize,
				.letterSpacing = textConfig.letterSpacing,
				.viewportWidth = viewport.width,
				.viewportHeight = viewport.height,
				.tabWidth = theme.tabWidth,
			},
			.overlayStyle = detail::text_field::resolveOverlayStyle(
				theme,
				context.params.caret),
			.textElementId = editing && fieldEnabled ? textId : Clay_ElementId{},
			.contentElementId = editing && fieldEnabled
				? contentId
				: Clay_ElementId{},
		};
		FieldQueryResult field = manager.requestField(context.id, request);

		const bool userTextChanged = editing && std::ranges::any_of(
			field.transactions,
			[](const FieldEditTransaction& transaction) {
				return transaction.origin != EditOrigin::Programmatic;
			});
		if (textEditable && userTextChanged) {
			const std::string fieldText = FlowUi::ValueOrThrow(field.text.copy());
			const std::string sanitized = detail::numeric_text::sanitize<T>(
				fieldText,
				context.params.format.allowScientificInput);
			if (sanitized != fieldText) {
				(void)manager.replaceText(context.id, sanitized, true);
				field = manager.requestField(context.id, request);
			}
		}

		bool focused = editing && fieldEnabled && field.hasPrimaryCaret;
		if (state.forceTextSynchronization ||
			(!editing && !userTextChanged && !state.editSession.active &&
			 !detail::text_field::textEquals(
				 field.text,
				 formattedValue.view()))) {
			(void)manager.replaceText(
				context.id,
				formattedValue.view(),
				focused);
			field = manager.requestField(context.id, request);
			focused = editing && fieldEnabled && field.hasPrimaryCaret;
			state.forceTextSynchronization = false;
		}

		const detail::numeric_text::ClassifiedValue<T> classified =
			detail::numeric_text::classify(
				detail::numeric_text::parse<T>(FlowUi::ValueOrThrow(field.text.copy())),
				bounds);
		const std::optional<T> candidate = classified.candidate;
		state.textStatus = classified.status;
		if (!bounds.valid || !detail::numeric::isFinite(currentValue)) {
			state.textStatus = NumericTextStatus::ConfigurationError;
		}

		if (userTextChanged && textEditable) {
			detail::numeric_control::beginEdit<T>(context);
			if (candidate.has_value()) {
				state.editSession.hasLastValidValue = true;
				state.editSession.lastValidValue = *candidate;
				if (context.params.syncPolicy == NumericTextSyncPolicy::Live) {
					(void)detail::numeric_control::applyValue<T>(
						context,
						*candidate);
				}
			}
		}

		const bool cancelled = editing && detail::text_field::hasCommand(
			field,
			FieldCommandRequest::Cancel);
		const bool submitted = editing && detail::text_field::hasCommand(
			field,
			FieldCommandRequest::Submit);
		const bool blurred = editing && state.wasFocused && !focused;
		if (editing && !state.wasFocused && focused) {
			detail::numeric_control::invoke(context, context.params.onFocus);
		}

		if (cancelled) {
			detail::numeric_control::cancelEdit<T>(context);
			const detail::numeric_text::FormattedValue restored =
				detail::numeric_text::format(
					context.params.value ? *context.params.value : T{},
					context.params.format);
			(void)manager.replaceText(context.id, restored.view(), true);
			manager.requestCaret(context.id, CaretRequestKind::ClearAll);
			field = manager.requestField(context.id, request);
			focused = false;
			state.mode = DragValueInteractionMode::Idle;
		} else if (submitted || blurred) {
			detail::numeric_control::commitTextEdit<T>(
				context,
				candidate,
				context.params.syncPolicy);
			const detail::numeric_text::FormattedValue committed =
				detail::numeric_text::format(
					context.params.value ? *context.params.value : T{},
					context.params.format);
			(void)manager.replaceText(context.id, committed.view(), focused);
			field = manager.requestField(context.id, request);
			if (submitted) {
				detail::numeric_control::invoke(context, context.params.onSubmit);
			}
			if (blurred || context.params.clearFocusOnSubmit) {
				manager.requestCaret(context.id, CaretRequestKind::ClearAll);
				focused = false;
				state.mode = DragValueInteractionMode::Idle;
			}
		}

		if ((submitted && context.params.clearFocusOnSubmit) ||
			blurred || cancelled) {
			// Hand the next press back to the scrub control as soon as editing ends.
			request.contentElementId = {};
			request.textElementId = {};
			field = manager.requestField(context.id, request);
			detail::numeric_control::invoke(context, context.params.onBlur);
		}
		if (editing && detail::text_field::hasCommand(
			field,
			FieldCommandRequest::Undo)) {
			detail::numeric_control::invoke(
				context,
				context.params.onUndoRequested);
		}
		if (editing && detail::text_field::hasCommand(
			field,
			FieldCommandRequest::Redo)) {
			detail::numeric_control::invoke(
				context,
				context.params.onRedoRequested);
		}

		if (state.mode == DragValueInteractionMode::Editing &&
			context.params.boundsPolicy ==
				NumericTextBoundsPolicy::ClampTextImmediately &&
			candidate.has_value() &&
			state.textStatus != NumericTextStatus::Complete) {
			const detail::numeric_text::FormattedValue clamped =
				detail::numeric_text::format(
					*candidate,
					context.params.format);
			(void)manager.replaceText(context.id, clamped.view(), focused);
			field = manager.requestField(context.id, request);
			state.textStatus = NumericTextStatus::Complete;
		}

		const detail::numeric_text::FormattedValue displayValue =
			detail::numeric_text::format(
				context.params.value ? *context.params.value : T{},
				context.params.format);
		if (state.mode != DragValueInteractionMode::Editing) {
			state.textStatus = detail::numeric_text::classify(
				detail::numeric_text::parse<T>(displayValue.view()),
				bounds).status;
			if (!bounds.valid || (context.params.value &&
				!detail::numeric::isFinite(*context.params.value))) {
				state.textStatus = NumericTextStatus::ConfigurationError;
			}
		}

		state.wasFocused = focused;
		drawField(
			context,
			field,
			displayValue.view(),
			textConfig,
			padding,
			contentId,
			textId,
			isBoundAndEnabled(context.params),
			focused,
			dragTheme);
	}

private:
	static detail::numeric::Bounds<T> resolveBounds(const Parameters& params) {
		return detail::numeric::resolveBounds(params.minimum, params.maximum);
	}

	static bool isBoundAndEnabled(const Parameters& params) {
		return params.enabled && params.value != nullptr;
	}

	static bool hasUsableBinding(const Parameters& params) {
		return isBoundAndEnabled(params) && !params.readOnly &&
			resolveBounds(params).valid;
	}

	static bool canEditText(const Parameters& params) {
		return hasUsableBinding(params) && params.allowTextEntry;
	}

	static bool canDrag(const Parameters& params) {
		return hasUsableBinding(params) &&
			detail::numeric::validStep(params.step) &&
			detail::drag_value::validPixelsPerStep(params.pixelsPerStep) &&
			std::isfinite(params.dragThreshold) &&
			detail::numeric::isFinite(*params.value);
	}

	static bool canStartInteraction(const Parameters& params) {
		return canDrag(params) || canEditText(params);
	}

	static bool escapeIsDown(const FrameInput& input) {
		// FrameInput uses GLFW-compatible key slots with the default backend.
		constexpr size_t kEscapeKey = 256u;
		return kEscapeKey < input.keyDown.size() && input.keyDown[kEscapeKey];
	}

	static void cancelGesture(InteractionContext& context) {
		if (context.params.value != nullptr) {
			detail::numeric_control::cancelEdit<T>(context);
		} else {
			detail::numeric::resetSession(context.state().editSession);
		}
		context.state().mode = DragValueInteractionMode::Idle;
		context.state().forceTextSynchronization = true;
	}

	static void requestDragCursor(InteractionContext& context) {
		const FSELDragValueTheme& theme =
			FlowUi::ValueOrThrow(context.uiManager.template theme<FSELTheme>()).get().dragValueTheme;
		context.uiManager.requestCursor(
			context.params.dragCursor.value_or(theme.dragCursor),
			context.params.cursorPriority.value_or(theme.cursorPriority));
	}

	static FSELTextFieldStateTheme resolveAppearance(
		BuildContext& context,
		const FSELDragValueTheme& theme,
		bool enabled,
		bool focused) {
		if (!enabled) {
			return detail::text_field::applyOverrides(
				theme.field.disabled,
				context.params.disabledOverrides);
		}
		const bool dragConfigurationValid =
			detail::numeric::validStep(context.params.step) &&
			detail::drag_value::validPixelsPerStep(
				context.params.pixelsPerStep) &&
			std::isfinite(context.params.dragThreshold);
		if (!context.params.valid || !resolveBounds(context.params).valid ||
			!dragConfigurationValid ||
			context.state().textStatus != NumericTextStatus::Complete) {
			return detail::text_field::applyOverrides(
				theme.field.invalid,
				context.params.invalidOverrides);
		}
		if (context.state().mode == DragValueInteractionMode::Dragging) {
			return detail::text_field::applyOverrides(
				theme.dragging,
				context.params.draggingOverrides);
		}
		if (focused) {
			return detail::text_field::applyOverrides(
				theme.field.focused,
				context.params.focusedOverrides);
		}
		if (context.params.readOnly) {
			return detail::text_field::applyOverrides(
				theme.field.readOnly,
				context.params.readOnlyOverrides);
		}
		if (context.uiManager.getPreviousFramesInteraction().isHovered(
			context.clayID())) {
			return detail::text_field::applyOverrides(
				theme.field.hovered,
				context.params.hoveredOverrides);
		}
		return detail::text_field::applyOverrides(
			theme.field.idle,
			context.params.idleOverrides);
	}

	static void drawField(
		BuildContext& context,
		const FieldQueryResult& field,
		std::string_view displayText,
		Clay_TextElementConfig textConfig,
		Clay_Padding padding,
		Clay_ElementId contentId,
		Clay_ElementId textId,
		bool enabled,
		bool focused,
		const FSELDragValueTheme& dragTheme) {
		const FSELTextFieldTheme& theme = dragTheme.field;
		const FSELTextFieldStateTheme appearance = resolveAppearance(
			context,
			dragTheme,
			enabled,
			focused);
		textConfig.textColor = appearance.textColor;

		Clay_ElementDeclaration root{};
		root.layout.sizing = context.params.sizing.value_or(Clay_Sizing{
			.width = CLAY_SIZING_FIXED(std::max(theme.width, 1.0f)),
			.height = CLAY_SIZING_FIXED(std::max(theme.height, 1.0f)),
		});
		// Keep the content box itself inset. Editing lines are floating children
		// of that box, so padding the content element would only affect the
		// normal-flow display text and make it jump when editing begins.
		root.layout.padding = padding;
		root.layout.childAlignment = {
			.x = CLAY_ALIGN_X_LEFT,
			.y = CLAY_ALIGN_Y_TOP,
		};
		root.backgroundColor = appearance.backgroundColor;
		root.cornerRadius = context.params.cornerRadius.value_or(
			theme.cornerRadius);
		root.clip = {.horizontal = true, .vertical = true};
		root.border = {
			.color = appearance.borderColor,
			.width = context.params.borderWidth.value_or(theme.borderWidth),
		};

		const Clay_ElementDeclaration content =
			detail::text_field::makeContentDeclaration();
		const bool editing =
			context.state().mode == DragValueInteractionMode::Editing;
		CLAY(context.clayID(), root) {
			CLAY(contentId, content) {
				if (editing && !field.visibleLines.empty()) {
					const VisibleTextLine& line = field.visibleLines.front();
					CLAY(textId, line.declaration) {
						CLAY_TEXT(
							context.uiManager.toClayString(line.text),
							CLAY_TEXT_CONFIG(textConfig));
					}
				} else if (!editing) {
					CLAY(textId, {}) {
						CLAY_TEXT(
							context.uiManager.toClayString(displayText),
							CLAY_TEXT_CONFIG(textConfig));
					}
				}
			}
		}

		if (editing && !field.visibleLines.empty()) {
			const VisibleTextLine& line = field.visibleLines.front();
			(void)context.uiManager.inputFields().submitTextSpan(
				field.field,
				FieldTextSpanSubmission{
					.logicalRange = line.logicalRange,
					.textElementId = textId,
					.visualLineIndex = line.visualLineIndex,
				});
		}
	}
};

/** @brief Pass this tag to UiManager::createElement() to build a DragValue<int>. */
inline constexpr DragValue<int> kDragValueInt{};
/** @brief Pass this tag to UiManager::createElement() to build a DragValue<unsigned int>. */
inline constexpr DragValue<unsigned int> kDragValueUInt{};
/** @brief Pass this tag to UiManager::createElement() to build a DragValue<float>. */
inline constexpr DragValue<float> kDragValueFloat{};

static_assert(validate_flow_element<DragValue<int>>());
static_assert(DrawableFlowElement<DragValue<int>>);
static_assert(!ConstructibleFlowElement<DragValue<int>>);
static_assert(validate_flow_element<DragValue<unsigned int>>());
static_assert(validate_flow_element<DragValue<float>>());

/** @} */

} // namespace FlowUi::FSEL
