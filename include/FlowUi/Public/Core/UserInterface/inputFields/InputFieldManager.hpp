#pragma once

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <clay.h>

#include "FlowUi/Public/Core/BootStrap/configuration/InputConfig.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ElementID.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ResourceKey.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"
#include "FlowUi/Public/Core/UserInterface/inputFields/InputFieldTypes.hpp"
#include "FlowUi/Public/Core/Runtime/input/InputTypes.hpp"

namespace FlowUi {

class UiManager;
struct InteractionSnapshot;
namespace detail { struct InputFieldFrameOverrides; }
namespace detail::platform {
class WindowPlatformServices;
}
namespace detail::input_field { struct InputFieldKey; }
namespace detail::text { class TextLayoutService; }
namespace detail::storage {
class StorageBinding;
}
namespace devSystems { class MemorySampleSink; }
namespace detail::manager_storage {
struct InputCaretState;
struct InputFieldState;
struct InputSelectionRange;
struct InputKeyRepeatState;
struct InputPointerDragState;
struct InputFieldManagerState;
struct FontFrameView;
}

/** @addtogroup flowui_input_field_manager
 * @{
 */

/**
 * @brief Manage text, focus, carets and edit transactions for one window.
 *
 * In the build callback use @c ui.inputFields() directly. The manager owns
 * the returned text and reports. Copy any views you need before mutating
 * the field or leaving the frame.
 *
 * A false result, empty snapshot or rejected edit is an ordinary outcome.
 * Throwing operations latch failures for frameStatus(). Library validation
 * and storage failures raise FlowUiException. Other exceptions propagate
 * unchanged. Stop building and propagate the failure to the managed callback
 * boundary so the runtime can cancel the frame.
 *
 * Named operations infer ResourceDomain::InputField and the current window
 * when omitted. A zero ResourceKey raises InvalidResourceKey. A different
 * explicit domain or window also fails validation. These errors latch the
 * frame failure even when an empty strong ID would be a harmless input.
 *
 * @code{.cpp}
 * auto& fields = ui.inputFields();
 * const bool editing = fields.hasPrimaryFieldFocus();
 * @endcode
 */
class InputFieldManager {
public:
	/**
	 * @brief Read the first failure latched by this window's field manager this frame.
	 *
	 * A later success leaves the error intact. UiManager::frameStatus() checks
	 * the UI error first, then input fields, then popups.
	 *
	 * @return Success if no field operation latched a failure.
	 *
	 * @code{.cpp}
	 * auto result = manager.frameStatus();
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * @endcode
	 */
	[[nodiscard]] Status frameStatus() const noexcept {
		return frameError_ ? Status{unexpectedError(frameError_)} : Status{};
	}
	/**
	 * @brief Register or refresh a field and borrow its current snapshot.
	 *
	 * Submit the configuration and Clay node IDs each active build. A focused
	 * field omitted from the build loses primary focus at finalization. You can
	 * query again after synchronizing external text in the same build. Use the
	 * new snapshot because earlier lines, transactions and text can be invalidated.
	 *
	 * The first request copies initialText without applying FieldConfig::maxBytes.
	 * If single-line initial text contains a newline, the field retains the text
	 * in multiline storage and reports modeChangeRejected. Later requests preserve
	 * edited text. Copy borrowed data before the next request, edit, removal or frame.
	 *
	 * @return The current FieldQueryResult, or an empty snapshot for a zero strong ID.
	 *
	 * @code{.cpp}
	 * FlowUi::FieldRequest request{};
	 * request.initialText = "Search";
	 * request.textElementId = textElementId;
	 * request.contentElementId = contentElementId;
	 * const FlowUi::FieldQueryResult snapshot = manager.requestField(fieldId, request);
	 * @endcode
	 */
	[[nodiscard]] FieldQueryResult requestField(FlowElementID fieldId, const FieldRequest& request);
	/**
	 * @brief Request a field by global element ID in this window.
	 * @copydetails InputFieldManager::requestField(FlowElementID, const FieldRequest&)
	 */
	[[nodiscard]] FieldQueryResult requestField(GlobalFlowID fieldId, const FieldRequest& request);
	/**
	 * @brief Request a field by semantic part ID in this window.
	 * @copydetails InputFieldManager::requestField(FlowElementID, const FieldRequest&)
	 */
	[[nodiscard]] FieldQueryResult requestField(FlowElementPartID fieldId,
												const FieldRequest& request);
	/**
	 * @brief Register or refresh a named field in this window.
	 *
	 * The initialization and borrowed snapshot rules of requestField() apply.
	 * The first request copies initialText even if it exceeds the edit limit.
	 *
	 * @throws FlowUiException for a zero key (InvalidResourceKey), mismatched
	 * domain or wrong window. Validation failures latch a frame error.
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey key{"search"};
	 * FlowUi::FieldRequest request{};
	 * request.initialText = "Search";
	 * request.textElementId = textElementId;
	 * request.contentElementId = contentElementId;
	 * const FlowUi::FieldQueryResult snapshot = manager.requestField(key, request);
	 * @endcode
	 */
	[[nodiscard]] FieldQueryResult requestField(ResourceKey key, const FieldRequest& request);

	/**
	 * @brief Associate an emitted multiline Clay text node with its visible document range.
	 *
	 * Pass the handle from this frame's requestField() for each emitted line.
	 * FieldHandle::operator bool checks the slot alone. Submission checks the
	 * frame epoch, field, node ID, UTF-8 byte boundaries and visible line match.
	 *
	 * @return true on acceptance or false if any of these checks fails.
	 *
	 * @code{.cpp}
	 * const FlowUi::FieldTextSpanSubmission span{
	 *     .logicalRange = line.logicalRange,
	 *     .textElementId = textElementId,
	 *     .visualLineIndex = line.visualLineIndex,
	 * };
	 * const auto accepted = manager.submitTextSpan(snapshot.field, span);
	 * @endcode
	 */
	[[nodiscard]] bool submitTextSpan(FieldHandle field, const FieldTextSpanSubmission& span);

	/**
	 * @brief Apply a focus or caret change immediately.
	 *
	 * SetPrimary focuses the field and can create state before requestField().
	 * Add requests another caret. ClearAll clears focus and carets across all
	 * fields regardless of the strong ID. Other operations ignore an empty ID.
	 *
	 * @code{.cpp}
	 * manager.requestCaret(fieldId, FlowUi::CaretRequestKind::SetPrimary);
	 * @endcode
	 */
	void requestCaret(FlowElementID fieldId, CaretRequestKind kind);
	/**
	 * @brief Apply a caret change by global element ID in this window.
	 * @copydetails InputFieldManager::requestCaret(FlowElementID, CaretRequestKind)
	 */
	void requestCaret(GlobalFlowID fieldId, CaretRequestKind kind);
	/**
	 * @brief Apply a caret change by semantic part ID in this window.
	 * @copydetails InputFieldManager::requestCaret(FlowElementID, CaretRequestKind)
	 */
	void requestCaret(FlowElementPartID fieldId, CaretRequestKind kind);
	/**
	 * @brief Apply a caret change by name, validating the key even for ClearAll.
	 *
	 * @throws FlowUiException for a zero key (InvalidResourceKey), mismatched
	 * domain or wrong window. The failure is visible through frameStatus().
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey key{"search"};
	 * manager.requestCaret(key, FlowUi::CaretRequestKind::SetPrimary);
	 * @endcode
	 */
	void requestCaret(ResourceKey key, CaretRequestKind kind);

	/**
	 * @brief Remove the field's text, configuration, carets and selection.
	 *
	 * Removal invalidates borrowed views and reports for this field and clears
	 * or transfers primary focus when necessary.
	 *
	 * @return true on removal or false for an empty strong ID or missing field.
	 *
	 * @code{.cpp}
	 * const auto removed = manager.removeField(fieldId);
	 * @endcode
	 */
	[[nodiscard]] bool removeField(FlowElementID fieldId);
	/**
	 * @brief Remove a field by global element ID in this window.
	 * @copydetails InputFieldManager::removeField(FlowElementID)
	 */
	[[nodiscard]] bool removeField(GlobalFlowID fieldId);
	/**
	 * @brief Remove a field by semantic part ID in this window.
	 * @copydetails InputFieldManager::removeField(FlowElementID)
	 */
	[[nodiscard]] bool removeField(FlowElementPartID fieldId);
	/**
	 * @brief Remove a named field, invalidating its views and updating focus.
	 *
	 * @return true on removal or false if the valid key names no field.
	 * @throws FlowUiException for a zero key (InvalidResourceKey), mismatched
	 * domain or wrong window. The failure is visible through frameStatus().
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey key{"search"};
	 * const auto removed = manager.removeField(key);
	 * @endcode
	 */
	[[nodiscard]] bool removeField(ResourceKey key);

	/**
	 * @brief Replace the text in an existing field without changing its configuration.
	 *
	 * By default, carets and selections are remapped across the smallest differing
	 * UTF-8 range and clamped. Passing false clears carets only after a change.
	 * Programmatic replacement bypasses readOnly. UTF-8, newline and maxBytes
	 * checks still apply. A change invalidates borrowed field text and views.
	 *
	 * @return true if text changed. An empty strong ID, missing field, unchanged
	 * text or rejected edit returns false.
	 *
	 * @code{.cpp}
	 * const auto changed = manager.replaceText(fieldId, "Updated text", true);
	 * @endcode
	 */
	[[nodiscard]] bool replaceText(FlowElementID fieldId, std::string_view text, bool preserveCaret = true);
	/**
	 * @brief Replace text by global element ID in this window.
	 * @copydetails InputFieldManager::replaceText(FlowElementID, std::string_view, bool)
	 */
	[[nodiscard]] bool replaceText(GlobalFlowID fieldId, std::string_view text, bool preserveCaret = true);
	/**
	 * @brief Replace text by semantic part ID in this window.
	 * @copydetails InputFieldManager::replaceText(FlowElementID, std::string_view, bool)
	 */
	[[nodiscard]] bool replaceText(FlowElementPartID fieldId, std::string_view text, bool preserveCaret = true);
	/**
	 * @brief Replace a named field's text and invalidate its borrowed views on change.
	 *
	 * The same caret mapping, readOnly bypass and edit limits as replaceText()
	 * apply. Passing false clears carets only after a change.
	 *
	 * @return true if text changed or false for missing, unchanged or rejected text.
	 * @throws FlowUiException for a zero key (InvalidResourceKey), mismatched
	 * domain or wrong window. The failure is visible through frameStatus().
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey key{"search"};
	 * const auto changed = manager.replaceText(key, "Updated text", true);
	 * @endcode
	 */
	[[nodiscard]] bool replaceText(ResourceKey key, std::string_view text, bool preserveCaret = true);

	/**
	 * @brief Remove every field and reset focus, repeat, drag and frame overrides.
	 *
	 * Discard all previously borrowed views, spans, text and handles.
	 *
	 * @code{.cpp}
	 * manager.clear();
	 * @endcode
	 */
	void clear();

	/**
	 * @brief Test whether a primary field has at least one caret.
	 *
	 * This is a direct noexcept query; it does not report initialization errors.
	 *
	 * @return false if detached, no primary field exists, or its caret list is empty.
	 */
	[[nodiscard]] bool hasPrimaryFieldFocus() const noexcept;
	/**
	 * @brief Test whether the primary field exists, has a caret, and is writable.
	 *
	 * This is a direct noexcept query.
	 *
	 * @return false for detached, unfocused, missing, caret-free, or read-only fields.
	 */
	[[nodiscard]] bool canEditPrimaryField() const noexcept;

	/**
	 * @brief Borrow the earliest selected range in the primary field.
	 *
	 * A single-line selection borrows field storage. A chunked selection borrows
	 * scratch space reused by the next query. Copy before another query, mutation,
	 * removal or frame change.
	 *
	 * @return An empty view when the primary field or selection is absent.
	 * @throws FlowUiException when detached. Allocation and copy failures propagate.
	 *
	 * @code{.cpp}
	 * const std::string selectedText{manager.getSelectedText()};
	 * @endcode
	 */
	[[nodiscard]] std::string_view getSelectedText() const;

	/**
	 * @brief Insert UTF-8 text synchronously at each primary-field caret, replacing selections.
	 *
	 * Normal keyboard text already arrives through frame input. This operation
	 * consumes the string during the call and honors readOnly and maxBytes.
	 *
	 * @return true if text or carets changed. Empty input, missing focus or carets,
	 * a read-only field, rejected text or an unchanged result returns false.
	 *
	 * @code{.cpp}
	 * const auto changed = manager.insertTextAtPrimaryCaret("Pasted text");
	 * @endcode
	 */
	[[nodiscard]] bool insertTextAtPrimaryCaret(std::string_view utf8Text);

	/**
	 * @brief Queue a command for the field focused now.
	 *
	 * The queue captures field identity and selection-extension state. Paste can
	 * read the clipboard during field processing if the target is writable and
	 * the platform supports immediate access. Queue acceptance does not guarantee
	 * a change to the text.
	 *
	 * @return true when queued or false if no primary field owns focus.
	 *
	 * @code{.cpp}
	 * const bool queued = manager.enqueueCommand(FlowUi::TextCommand::Paste);
	 * @endcode
	 */
	[[nodiscard]] bool enqueueCommand(TextCommand command);
	/**
	 * @brief Queue a command for the focused field with a copy of the supplied text.
	 *
	 * Paste uses this payload exclusively. An explicit empty payload preserves
	 * both text and selection and skips the clipboard.
	 *
	 * @return true on queue acceptance, before editing, or false if no field owns focus.
	 *
	 * @code{.cpp}
	 * const bool queued = manager.enqueueCommand(FlowUi::TextCommand::Paste, {});
	 * @endcode
	 */
	[[nodiscard]] bool enqueueCommand(TextCommand command, std::string_view payload);

	/**
	 * @brief Apply a batch of replacements atomically to an existing field.
	 *
	 * Use nonoverlapping, in-bounds UTF-8 byte ranges on code point boundaries
	 * in the original document. The call consumes all spans and strings immediately.
	 * No focus is required. The field's readOnly, newline and maxBytes rules apply.
	 * The origin defaults to Programmatic.
	 *
	 * @return Applied, NoChange or a rejection that leaves text unchanged. An empty
	 * strong ID or missing field returns EditResult::RejectedNoField.
	 *
	 * @code{.cpp}
	 * const std::array edits{FlowUi::TextReplacement{
	 *     .oldRange = {0, 0},
	 *     .insertedText = "Hello",
	 * }};
	 * const auto edit = manager.applyEdits(fieldId, edits, FlowUi::EditOrigin::Programmatic);
	 * @endcode
	 */
	[[nodiscard]] EditResult applyEdits(
		FlowElementID fieldId,
		std::span<const TextReplacement> edits,
		EditOrigin origin = EditOrigin::Programmatic);
	/**
	 * @brief Apply edits by global element ID in this window.
	 * @copydetails InputFieldManager::applyEdits(FlowElementID, std::span<const TextReplacement>, EditOrigin)
	 */
	[[nodiscard]] EditResult applyEdits(
		GlobalFlowID fieldId,
		std::span<const TextReplacement> edits,
		EditOrigin origin = EditOrigin::Programmatic);
	/**
	 * @brief Apply edits by semantic part ID in this window.
	 * @copydetails InputFieldManager::applyEdits(FlowElementID, std::span<const TextReplacement>, EditOrigin)
	 */
	[[nodiscard]] EditResult applyEdits(
		FlowElementPartID fieldId,
		std::span<const TextReplacement> edits,
		EditOrigin origin = EditOrigin::Programmatic);
	/**
	 * @brief Apply an atomic batch to a named field using original-document UTF-8 byte ranges.
	 *
	 * The validation, borrowing and edit rules of applyEdits() apply.
	 * A valid key with no matching field returns EditResult::RejectedNoField.
	 *
	 * @throws FlowUiException for a zero key (InvalidResourceKey), mismatched
	 * domain or wrong window. The failure is visible through frameStatus().
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey key{"search"};
	 * const std::array edits{FlowUi::TextReplacement{
	 *     .oldRange = {0, 0},
	 *     .insertedText = "Hello",
	 * }};
	 * const auto edit = manager.applyEdits(key, edits, FlowUi::EditOrigin::Programmatic);
	 * @endcode
	 */
	[[nodiscard]] EditResult applyEdits(
		ResourceKey key,
		std::span<const TextReplacement> edits,
		EditOrigin origin = EditOrigin::Programmatic);

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** @brief Append observation-only development memory accounting to the borrowed sink. */
	void appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept;
#endif
private:
	mutable FlowUiError frameError_{};
	friend class UiManager;

	using CaretState = detail::manager_storage::InputCaretState;
	using FieldState = detail::manager_storage::InputFieldState;
	using SelectionRange = detail::manager_storage::InputSelectionRange;
	using KeyRepeatState = detail::manager_storage::InputKeyRepeatState;
	using PointerDragState = detail::manager_storage::InputPointerDragState;

	void init(detail::storage::StorageBinding& storage, WindowId window,
			  const InputManagerConfig& config, float pointsToPixelsScale,
			  detail::text::TextLayoutService& textLayoutService);
	void destroy() noexcept;
	void setConfig(const InputManagerConfig& config);
	void setFontFrameView(
		const detail::manager_storage::FontFrameView& fontView,
		float pointsToPixelsScale);
	void beginFrame(
		const FrameInput& currentInput,
		const FrameInput& previousInput,
		uint32_t suppressedPrimaryPressClayId = 0);
	/** Bind the borrowed per-window clipboard bridge while manager storage exists. */
	void setPlatformServices(detail::platform::WindowPlatformServices* services) noexcept;
	Clay_RenderCommandArray endFrame(const Clay_RenderCommandArray& renderCommands,
									 const InteractionSnapshot& interaction, bool pressBlocked);
	void suspendInteraction() noexcept;
	const detail::InputFieldFrameOverrides& frameOverrides() const;
	[[nodiscard]] detail::input_field::InputFieldKey normalizeFieldKey(ResourceKey key) const;
	FieldQueryResult requestFieldByKey(
		detail::input_field::InputFieldKey fieldId,
		const FieldRequest& request);
	void requestCaretByKey(
		detail::input_field::InputFieldKey fieldId,
		CaretRequestKind kind);
	bool removeFieldByKey(detail::input_field::InputFieldKey fieldId);
	bool replaceTextByKey(
		detail::input_field::InputFieldKey fieldId,
		std::string_view text,
		bool preserveCaret);

	void applyCapturedEdits(detail::input_field::InputFieldKey fieldId, FieldState& field);
	[[nodiscard]] bool enqueueCommandImpl(TextCommand command, std::string_view payload,
										  bool hasPayload);
	void applyPendingCommands(detail::input_field::InputFieldKey fieldId, FieldState& field);
	EditResult applyEditsByKey(
		detail::input_field::InputFieldKey fieldId,
		std::span<const TextReplacement> edits,
		EditOrigin origin,
		bool requireFocus,
		bool enforceReadOnly);
	EditResult commitEdits(
		FieldState& field,
		std::span<const TextReplacement> edits,
		EditOrigin origin,
		bool enforceReadOnly);
	void refreshTransactionViews(FieldState& field);
	void moveCaretsByWord(FieldState& field, int direction, bool selecting);
	void applyWordDelete(FieldState& field, bool backspace);
	void markCaretBlinkReset();
	void updateCaretBlinkVisibility(
		bool hasAnyActiveCaret,
		const InputFieldOverlayStyle* style = nullptr);
	bool shouldTriggerActionWithRepeat(int key, KeyRepeatState& state);
	void applyTextInsertion(FieldState& field, std::string_view utf8Text, EditOrigin origin = EditOrigin::TypedInput);
	void applyDelete(FieldState& field, bool backspace, EditOrigin origin = EditOrigin::Delete);
	void moveCaretsHorizontal(FieldState& field, int direction, bool selecting);
	void moveCaretsVertical(FieldState& field, int direction, bool selecting);
	void moveCaretsToLineBoundary(FieldState& field, bool toEnd, bool selecting);
	void clampCaretsToText(FieldState& field) const;
	void revealPrimaryCaret(FieldState& field);
	void materializeVisibleLines(FieldState& field);
	float fieldLineHeight(const FieldState& field) const;
	std::vector<TextRange> visualRangesForHardLine(FieldState& field, size_t hardLineIndex);
	float caretXInRange(const FieldState& field, TextRange range, size_t byteOffset) const;

	static size_t clampUtf8Boundary(std::string_view text, size_t offset);
	static size_t nextUtf8Codepoint(std::string_view text, size_t offset);
	static size_t prevUtf8Codepoint(std::string_view text, size_t offset);
	static bool isUtf8ContinuationByte(char c);
	static bool keyPressedThisFrame(const FrameInput& currentInput, const FrameInput& previousInput, int key);
	static bool keyDown(const FrameInput& input, int key);
	static bool caretHasSelection(const CaretState& caret);
	static size_t caretSelectionStart(const CaretState& caret);
	static size_t caretSelectionEnd(const CaretState& caret);
	static std::string encodeTextInput(const FrameInput& input, TextFieldMode mode);
	static bool elementIdIsValid(const Clay_ElementId& id);

	float measureTextSlice(const Clay_StringSlice& text, const Clay_TextRenderData& textData) const;
	static Clay_StringSlice subSlice(const Clay_StringSlice& source, int start, int length);
	static bool findSliceOffsetFromCursor(
		std::string_view fullText,
		std::string_view needle,
		size_t cursor,
		size_t& outOffset);
	std::vector<SelectionRange> mergedSelectionRanges(const FieldState& field) const;

private:
	detail::storage::StorageBinding* storage_ = nullptr;
	WindowId window_ = InvalidWindowId;
	uint64_t stateHandle_ = 0;
	detail::manager_storage::InputFieldManagerState* state_ = nullptr;
	detail::text::TextLayoutService* textLayoutService_ = nullptr;
};

/** @} */

} // namespace FlowUi
