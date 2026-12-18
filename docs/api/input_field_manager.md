# Input Field Manager API

[Public declarations](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp) · [Field values](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldTypes.hpp)

The window-owned manager retains editable text by local, global or part ID, or by a named `ResourceKey` in the `InputField` domain. Request each active field with its configuration and Clay text/content IDs every build. A focused field omitted from the build loses primary focus at finalization.

The first `requestField()` copies `initialText`, even when a previous caret request created state. `maxBytes` limits edits and does not truncate initial text. A newline in initial single-line text selects multiline storage and sets `modeChangeRejected`. Check `snapshot.mode` for the retained mode. Later requests preserve edited text.

Single-line text is contiguous. For multiline text, use `FieldTextView` chunks or `copy()` and submit each emitted visible line with the frame-scoped handle. After synchronizing external text you may request a fresh snapshot in the same build. Copy needed text, visible lines, selections, transactions and command requests before a new request, mutation, removal or frame advancement can invalidate them. Copy reversible transactions into application-owned undo history. `snapshot.commandRequests` reports requests such as undo and redo from [shortcuts](docs/api/shortcut_manager.md#default-shortcuts-and-undoredo-migration).

## Acquire the manager

In the build callback, borrow the current window's manager directly.

```cpp
auto& manager = ui.inputFields();
```

The examples use a `fieldId` matching the type shown for each overload. Named operations infer `ResourceDomain::InputField` and the current window when omitted. A zero key raises `FlowUiException` with `InvalidResourceKey`. A different explicit domain or window also fails validation. Even `ClearAll` and operations on missing fields validate the key first. For runtime text use [ResourceKey::fromName](include/FlowUi/Public/Core/Service/identificationTypes/ResourceKey.hpp) and keep the spelling alive while the developer-build key borrows it.

Field requests and edits return direct values. A `false` answer, empty snapshot or rejected `EditResult` is an ordinary outcome. `frameStatus()` and `FieldTextView::copy()` return checked results. See [result handling](docs/api/result_handling.md) for `ValueOrThrow`.

A throwing field operation latches failure. Library validation and storage failures raise `FlowUiException`. Other exceptions propagate unchanged. Stop building and propagate the exception or return a failed status so managed dispatch can cancel the frame. Catching an exception does not clear a recorded failure. `UiManager::frameStatus()` checks UI, input field and popup errors in that order.

## Value helpers: FieldTextView

### **FieldTextView**

#### `FieldTextView() noexcept = default`

- **Returns:** `FieldTextView (construction)`
- **Arguments:** none.

Construct an empty detached text view. The view has zero bytes and no contiguous storage.

The view owns no text.

**Example:**

```cpp
FlowUi::FieldTextView textView;
const auto isEmpty = textView.empty();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldTypes.hpp).

### **sizeBytes**

#### `[[nodiscard]] size_t sizeBytes() const noexcept`

- **Returns:** `size_t`
- **Arguments:** none.

Read the viewed document's UTF-8 byte count. Returns zero when detached.

Valid only while the underlying field view remains alive and unmodified.

**Example:**

```cpp
const auto byteCount = value.sizeBytes();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldTypes.hpp).

### **empty**

#### `[[nodiscard]] bool empty() const noexcept`

- **Returns:** `bool`
- **Arguments:** none.

Test whether the viewed document has zero bytes. A detached view is empty.

Valid only while the underlying field view remains alive and unmodified.

**Example:**

```cpp
const auto isEmpty = value.empty();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldTypes.hpp).

### **contiguous**

#### `[[nodiscard]] std::optional<std::string_view> contiguous() const noexcept`

- **Returns:** `std::optional<std::string_view>`
- **Arguments:** none.

Borrow contiguous text storage if available. Returns nullopt for detached or noncontiguous text. A present empty string_view is valid empty contiguous storage.

The borrowed bytes are invalidated by field mutation/removal or manager destruction; do not assume multiline text is contiguous.

**Example:**

```cpp
const auto contiguousText = value.contiguous();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldTypes.hpp).

### **copy**

#### `[[nodiscard]] Result<std::string> copy() const noexcept`

- **Returns:** `Result<std::string>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** none.

Copy the document while its view is valid. The returned `std::string` survives field mutations. A detached view copies an empty string. Allocation and storage failures return `FlowUiError`.

**Example:**

```cpp
auto result = value.copy();
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
std::string text = std::move(*result);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldTypes.hpp).

### **copy**

#### `[[nodiscard]] Result<std::string> copy(TextRange range) const noexcept`

- **Returns:** `Result<std::string>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `range` half-open UTF-8 byte interval

Copy a half-open range of UTF-8 bytes, clamped to the document, into an owning `std::string`. A detached view copies an empty string. Allocation and storage failures return `FlowUiError`.

**Example:**

```cpp
auto result = value.copy(FlowUi::TextRange{0, value.sizeBytes()});
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
std::string text = std::move(*result);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldTypes.hpp).

### **forEachChunk**

#### `void forEachChunk(TextRange range, const TextChunkVisitor& visitor) const`

- **Returns:** none (`void`)
- **Arguments:** `range` half-open UTF-8 byte interval, `visitor` synchronous observation callback

Synchronously visit text chunks overlapping a byte range. Makes no callbacks for a detached view or empty clamped range.

Bounds are clamped. Chunks are borrowed only during each call; copy to retain them and do not mutate the field while visiting. Visitor exceptions propagate unchanged; earlier visitor side effects remain visible.

**Example:**

```cpp
std::string ownedText;
value.forEachChunk(FlowUi::TextRange{0, value.sizeBytes()}, [&ownedText](std::string_view chunk) { ownedText.append(chunk); });
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldTypes.hpp).

## Value helpers: FieldHandle

### **operator bool**

#### `[[nodiscard]] constexpr explicit operator bool() const noexcept`

- **Returns:** `bool`
- **Arguments:** none.

Test whether the opaque handle contains a field slot. Returns value != 0; it does not validate frameEpoch or current field existence.

Only submitTextSpan() checks whether a handle is acceptable for the current frame.

**Example:**

```cpp
const bool hasSlot = static_cast<bool>(value);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldTypes.hpp).

### **operator==**

#### `friend constexpr bool operator==(FieldHandle, FieldHandle) noexcept = default`

- **Returns:** `bool`
- **Arguments:** Two field handles.

Compare two field tokens by slot identity and frame epoch. Returns true only when both value and frameEpoch match.

Equality does not establish that either token is accepted by the current frame.

**Example:**

```cpp
const auto sameHandle = value == other;
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldTypes.hpp).

## Public API

### **frameStatus**

#### `[[nodiscard]] Status frameStatus() const noexcept`

- **Returns:** `Status`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** none.

Read the latched failure for the current input-field frame. Success means no failure was latched; an error means the surrounding frame must be canceled.

A successful later call does not clear an earlier frame failure. UiManager checks this status when completing the frame.

**Example:**

```cpp
auto result = manager.frameStatus();
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **requestField**

#### `[[nodiscard]] FieldQueryResult requestField(FlowElementID fieldId, const FieldRequest& request)`

- **Returns:** `FieldQueryResult`.
- **Arguments:** `fieldId`, `request` operation configuration

Register or refresh a field by local element ID and borrow its current snapshot. An empty strong ID yields an empty snapshot.

**Example:**

```cpp
FlowUi::FieldRequest request{};
request.initialText = "Search";
request.textElementId = textElementId;
request.contentElementId = contentElementId;
const FlowUi::FieldQueryResult snapshot = manager.requestField(fieldId, request);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **requestField**

#### `[[nodiscard]] FieldQueryResult requestField(GlobalFlowID fieldId, const FieldRequest& request)`

- **Returns:** `FieldQueryResult`.
- **Arguments:** `fieldId`, `request` operation configuration

Register or refresh a field by global ID in this window. An empty strong ID yields an empty snapshot.

**Example:**

```cpp
FlowUi::FieldRequest request{};
request.initialText = "Search";
request.textElementId = textElementId;
request.contentElementId = contentElementId;
const FlowUi::FieldQueryResult snapshot = manager.requestField(fieldId, request);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **requestField**

#### `[[nodiscard]] FieldQueryResult requestField(FlowElementPartID fieldId, const FieldRequest& request)`

- **Returns:** `FieldQueryResult`.
- **Arguments:** `fieldId`, `request` operation configuration

Register or refresh a field by semantic part ID in this window. An empty strong ID yields an empty snapshot.

**Example:**

```cpp
FlowUi::FieldRequest request{};
request.initialText = "Search";
request.textElementId = textElementId;
request.contentElementId = contentElementId;
const FlowUi::FieldQueryResult snapshot = manager.requestField(fieldId, request);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **requestField**

#### `[[nodiscard]] FieldQueryResult requestField(ResourceKey key, const FieldRequest& request)`

- **Returns:** `FieldQueryResult`.
- **Arguments:** `key` logical resource identity, `request` operation configuration

Register or refresh a named field and borrow its snapshot. The key must pass domain and window validation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"search"};
FlowUi::FieldRequest request{};
request.initialText = "Search";
request.textElementId = textElementId;
request.contentElementId = contentElementId;
const FlowUi::FieldQueryResult snapshot = manager.requestField(key, request);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **submitTextSpan**

#### `[[nodiscard]] bool submitTextSpan(FieldHandle field, const FieldTextSpanSubmission& span)`

- **Returns:** `bool`.
- **Arguments:** `field` current frame field handle, `span` visible-line text-node submission

Associate a visible multiline Clay text node with its document range. Returns true when accepted; false means an expired handle, unknown field, invalid text ID/range, or range not matching a visible line.

For each emitted `line` in `snapshot.visibleLines`, submit its actual Clay text node ID in the same build. Use `snapshot.field` from the latest `requestField()`. `FieldHandle::operator bool` tests the slot only. Submission validates the epoch.

**Example:**

```cpp
const FlowUi::FieldTextSpanSubmission span{
    .logicalRange = line.logicalRange,
    .textElementId = textElementId,
    .visualLineIndex = line.visualLineIndex,
};
const auto accepted = manager.submitTextSpan(snapshot.field, span);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **requestCaret**

#### `void requestCaret(FlowElementID fieldId, CaretRequestKind kind)`

- **Returns:** `void` (no payload).
- **Arguments:** `fieldId`, `kind` caret operation

`SetPrimary` can create empty state before `requestField()`. `ClearAll` clears every field's focus and ignores the strong ID.

Use `SetPrimary` for click focus and `Add` for an additional caret. Changes take effect immediately.

**Example:**

```cpp
manager.requestCaret(fieldId, FlowUi::CaretRequestKind::SetPrimary);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **requestCaret**

#### `void requestCaret(GlobalFlowID fieldId, CaretRequestKind kind)`

- **Returns:** `void` (no payload).
- **Arguments:** `fieldId`, `kind` caret operation

`SetPrimary` can create empty state before `requestField()`. `ClearAll` clears every field's focus and ignores the strong ID.

Use `SetPrimary` for click focus and `Add` for an additional caret. Changes take effect immediately.

**Example:**

```cpp
manager.requestCaret(fieldId, FlowUi::CaretRequestKind::SetPrimary);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **requestCaret**

#### `void requestCaret(FlowElementPartID fieldId, CaretRequestKind kind)`

- **Returns:** `void` (no payload).
- **Arguments:** `fieldId`, `kind` caret operation

`SetPrimary` can create empty state before `requestField()`. `ClearAll` clears every field's focus and ignores the strong ID.

Use `SetPrimary` for click focus and `Add` for an additional caret. Changes take effect immediately.

**Example:**

```cpp
manager.requestCaret(fieldId, FlowUi::CaretRequestKind::SetPrimary);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **requestCaret**

#### `void requestCaret(ResourceKey key, CaretRequestKind kind)`

- **Returns:** `void` (no payload).
- **Arguments:** `key` logical resource identity, `kind` caret operation

Apply a focus or caret request to a named field. `SetPrimary` may create empty state before `requestField()`. Even `ClearAll` validates the key before clearing all focus.

Use `SetPrimary` for click focus and `Add` for an additional caret. Changes take effect immediately.

**Example:**

```cpp
const FlowUi::ResourceKey key{"search"};
manager.requestCaret(key, FlowUi::CaretRequestKind::SetPrimary);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **removeField**

#### `[[nodiscard]] bool removeField(FlowElementID fieldId)`

- **Returns:** `bool`.
- **Arguments:** `fieldId`

Remove a field's text, configuration, carets, and selection. Returns true if a field was removed or false for an empty strong ID/missing field.

Removing a focused field clears or transfers primary focus. All borrowed field text/views/reports become invalid.

**Example:**

```cpp
const auto removed = manager.removeField(fieldId);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **removeField**

#### `[[nodiscard]] bool removeField(GlobalFlowID fieldId)`

- **Returns:** `bool`.
- **Arguments:** `fieldId`

Remove a field's text, configuration, carets, and selection. Returns true if a field was removed or false for an empty strong ID/missing field.

Removing a focused field clears or transfers primary focus. All borrowed field text/views/reports become invalid.

**Example:**

```cpp
const auto removed = manager.removeField(fieldId);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **removeField**

#### `[[nodiscard]] bool removeField(FlowElementPartID fieldId)`

- **Returns:** `bool`.
- **Arguments:** `fieldId`

Remove a field's text, configuration, carets, and selection. Returns true if a field was removed or false for an empty strong ID/missing field.

Removing a focused field clears or transfers primary focus. All borrowed field text/views/reports become invalid.

**Example:**

```cpp
const auto removed = manager.removeField(fieldId);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **removeField**

#### `[[nodiscard]] bool removeField(ResourceKey key)`

- **Returns:** `bool`.
- **Arguments:** `key` logical resource identity

Remove the named field's text, configuration, carets and selection. Returns `true` if removed and `false` for a valid key with no matching field.

Removing a focused field clears or transfers primary focus. All borrowed field text/views/reports become invalid.

**Example:**

```cpp
const FlowUi::ResourceKey key{"search"};
const auto removed = manager.removeField(key);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **replaceText**

#### `[[nodiscard]] bool replaceText(FlowElementID fieldId, std::string_view text, bool preserveCaret = true)`

- **Returns:** `bool`.
- **Arguments:** `fieldId`, `text` UTF-8 text, `preserveCaret` whether to remap existing carets

Replace an existing field's text while retaining its configuration. Returns true if text changed; false for an empty strong ID, missing field, unchanged text, or a rejected edit (invalid UTF-8/range, newline policy, or maxBytes).

preserveCaret defaults to true: carets/selections are remapped through the smallest differing UTF-8 range and clamped. false clears active carets only after an applied replacement. Programmatic replacement bypasses readOnly, while UTF-8/newline/maxBytes validation still applies. Any field text mutation invalidates borrowed field text/views.

**Example:**

```cpp
const auto changed = manager.replaceText(fieldId, "Updated text", true);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **replaceText**

#### `[[nodiscard]] bool replaceText(GlobalFlowID fieldId, std::string_view text, bool preserveCaret = true)`

- **Returns:** `bool`.
- **Arguments:** `fieldId`, `text` UTF-8 text, `preserveCaret` whether to remap existing carets

Replace an existing field's text while retaining its configuration. Returns true if text changed; false for an empty strong ID, missing field, unchanged text, or a rejected edit (invalid UTF-8/range, newline policy, or maxBytes).

preserveCaret defaults to true: carets/selections are remapped through the smallest differing UTF-8 range and clamped. false clears active carets only after an applied replacement. Programmatic replacement bypasses readOnly, while UTF-8/newline/maxBytes validation still applies. Any field text mutation invalidates borrowed field text/views.

**Example:**

```cpp
const auto changed = manager.replaceText(fieldId, "Updated text", true);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **replaceText**

#### `[[nodiscard]] bool replaceText(FlowElementPartID fieldId, std::string_view text, bool preserveCaret = true)`

- **Returns:** `bool`.
- **Arguments:** `fieldId`, `text` UTF-8 text, `preserveCaret` whether to remap existing carets

Replace an existing field's text while retaining its configuration. Returns true if text changed; false for an empty strong ID, missing field, unchanged text, or a rejected edit (invalid UTF-8/range, newline policy, or maxBytes).

preserveCaret defaults to true: carets/selections are remapped through the smallest differing UTF-8 range and clamped. false clears active carets only after an applied replacement. Programmatic replacement bypasses readOnly, while UTF-8/newline/maxBytes validation still applies. Any field text mutation invalidates borrowed field text/views.

**Example:**

```cpp
const auto changed = manager.replaceText(fieldId, "Updated text", true);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **replaceText**

#### `[[nodiscard]] bool replaceText(ResourceKey key, std::string_view text, bool preserveCaret = true)`

- **Returns:** `bool`.
- **Arguments:** `key` logical resource identity, `text` UTF-8 text, `preserveCaret` whether to remap existing carets

Replace an existing named field's text and retain its configuration. Returns `true` for changed text. A valid but missing field, unchanged text or rejected edit returns `false`.

preserveCaret defaults to true: carets/selections are remapped through the smallest differing UTF-8 range and clamped. false clears active carets only after an applied replacement. Programmatic replacement bypasses readOnly, while UTF-8/newline/maxBytes validation still applies. Any field text mutation invalidates borrowed field text/views.

**Example:**

```cpp
const FlowUi::ResourceKey key{"search"};
const auto changed = manager.replaceText(key, "Updated text", true);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **clear**

#### `void clear()`

- **Returns:** `void` (no payload).
- **Arguments:** none.

Clear every field and reset focus, repeat, drag, and frame overrides. Success means the reset completed.

All previously borrowed field views, spans, text, and handles must be discarded.

**Example:**

```cpp
manager.clear();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **hasPrimaryFieldFocus**

#### `[[nodiscard]] bool hasPrimaryFieldFocus() const noexcept`

- **Returns:** `bool`
- **Arguments:** none.

Test whether a primary field has at least one caret. Returns false if detached, no primary field exists, or its caret list is empty.

This is a direct noexcept query; it does not report initialization errors.

**Example:**

```cpp
const auto hasFocus = manager.hasPrimaryFieldFocus();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **canEditPrimaryField**

#### `[[nodiscard]] bool canEditPrimaryField() const noexcept`

- **Returns:** `bool`
- **Arguments:** none.

Test whether the primary field exists, has a caret, and is writable. Returns false for detached, unfocused, missing, caret-free, or read-only fields.

This is a direct noexcept query.

**Example:**

```cpp
const auto editable = manager.canEditPrimaryField();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **getSelectedText**

#### `[[nodiscard]] std::string_view getSelectedText() const`

- **Returns:** `std::string_view`.
- **Arguments:** none.

Borrow the earliest selected range in the primary field. Returns an empty view if there is no primary field or active selection. Detached state and copy/allocation failures throw.

Single-line selections borrow field storage; chunked selections borrow scratch storage reused by a later getSelectedText() call. Copy to std::string immediately to retain it across another query, text mutation, removal, or frame/lifetime change.

**Example:**

```cpp
auto result = manager.getSelectedText();
const std::string selectedText{result};
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **insertTextAtPrimaryCaret**

#### `[[nodiscard]] bool insertTextAtPrimaryCaret(std::string_view utf8Text)`

- **Returns:** `bool`.
- **Arguments:** `utf8Text`

Insert UTF-8 text at every caret in the primary field, replacing selections. Returns true when text/caret state changed; false for empty text, absent focus/carets, read-only fields, unchanged text/carets, or rejected UTF-8/newline/size policies.

The input is consumed synchronously. FieldConfig readOnly/maxBytes rules apply; normal keyboard text already comes through the frame pipeline.

**Example:**

```cpp
const auto changed = manager.insertTextAtPrimaryCaret("Pasted text");
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **enqueueCommand**

#### `[[nodiscard]] bool enqueueCommand(TextCommand command)`

- **Returns:** `true` when queued or `false` if no primary field owns focus.
- **Arguments:** `command` selects a semantic text operation.

Both overloads capture the focused field and selection-extension state at submission. Commands execute during field processing. Acceptance does not guarantee an edit.

```cpp
const FlowUi::TextCommand command = FlowUi::TextCommand::SelectAll;
const auto queued = manager.enqueueCommand(command);
```

With no payload, `Paste` can read the clipboard during processing if the target is writable and the platform supports immediate access.

```cpp
const bool queued = manager.enqueueCommand(FlowUi::TextCommand::Paste);
```

### **enqueueCommand**

#### `[[nodiscard]] bool enqueueCommand(TextCommand command, std::string_view payload)`

- **Returns:** `true` on queue acceptance or `false` if no primary field owns focus.
- **Arguments:** `command` and the text `payload` to copy into the queue.

`Paste` uses only the supplied text. An explicit empty payload skips the clipboard and preserves both the existing text and selection.

```cpp
const bool queued = manager.enqueueCommand(FlowUi::TextCommand::Paste, {});
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **applyEdits**

#### `[[nodiscard]] EditResult applyEdits( FlowElementID fieldId, std::span<const TextReplacement> edits, EditOrigin origin = EditOrigin::Programmatic)`

- **Returns:** `EditResult`.
- **Arguments:** `fieldId`, `edits` replacement batch in original-document byte coordinates, `origin` edit attribution

Apply a batch atomically. Returns `EditResult::Applied`, `NoChange` or a rejection. A missing field or empty strong ID returns `RejectedNoField`.

Ranges use original-document UTF-8 byte coordinates, must be in bounds, nonoverlapping, and on codepoint boundaries. Rejections leave text unchanged. No primary focus is needed; readOnly, newline policy, valid UTF-8, and maxBytes are enforced. Input spans/strings are consumed synchronously. origin defaults to Programmatic.

**Example:**

```cpp
const std::array edits{FlowUi::TextReplacement{
    .oldRange = {0, 0},
    .insertedText = "Hello",
}};
const auto edit = manager.applyEdits(fieldId, edits, FlowUi::EditOrigin::Programmatic);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **applyEdits**

#### `[[nodiscard]] EditResult applyEdits( GlobalFlowID fieldId, std::span<const TextReplacement> edits, EditOrigin origin = EditOrigin::Programmatic)`

- **Returns:** `EditResult`.
- **Arguments:** `fieldId`, `edits` replacement batch in original-document byte coordinates, `origin` edit attribution

Apply a batch atomically. Returns `EditResult::Applied`, `NoChange` or a rejection. A missing field or empty strong ID returns `RejectedNoField`.

Ranges use original-document UTF-8 byte coordinates, must be in bounds, nonoverlapping, and on codepoint boundaries. Rejections leave text unchanged. No primary focus is needed; readOnly, newline policy, valid UTF-8, and maxBytes are enforced. Input spans/strings are consumed synchronously. origin defaults to Programmatic.

**Example:**

```cpp
const std::array edits{FlowUi::TextReplacement{
    .oldRange = {0, 0},
    .insertedText = "Hello",
}};
const auto edit = manager.applyEdits(fieldId, edits, FlowUi::EditOrigin::Programmatic);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **applyEdits**

#### `[[nodiscard]] EditResult applyEdits( FlowElementPartID fieldId, std::span<const TextReplacement> edits, EditOrigin origin = EditOrigin::Programmatic)`

- **Returns:** `EditResult`.
- **Arguments:** `fieldId`, `edits` replacement batch in original-document byte coordinates, `origin` edit attribution

Apply a batch atomically. Returns `EditResult::Applied`, `NoChange` or a rejection. A missing field or empty strong ID returns `RejectedNoField`.

Ranges use original-document UTF-8 byte coordinates, must be in bounds, nonoverlapping, and on codepoint boundaries. Rejections leave text unchanged. No primary focus is needed; readOnly, newline policy, valid UTF-8, and maxBytes are enforced. Input spans/strings are consumed synchronously. origin defaults to Programmatic.

**Example:**

```cpp
const std::array edits{FlowUi::TextReplacement{
    .oldRange = {0, 0},
    .insertedText = "Hello",
}};
const auto edit = manager.applyEdits(fieldId, edits, FlowUi::EditOrigin::Programmatic);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).

### **applyEdits**

#### `[[nodiscard]] EditResult applyEdits( ResourceKey key, std::span<const TextReplacement> edits, EditOrigin origin = EditOrigin::Programmatic)`

- **Returns:** `EditResult`.
- **Arguments:** `key` logical resource identity, `edits` replacement batch in original-document byte coordinates, `origin` edit attribution

Apply a batch atomically to a named field. A valid key with no matching field returns `EditResult::RejectedNoField`. A failed key validation throws.

Ranges use original-document UTF-8 byte coordinates, must be in bounds, nonoverlapping, and on codepoint boundaries. Rejections leave text unchanged. No primary focus is needed; readOnly, newline policy, valid UTF-8, and maxBytes are enforced. Input spans/strings are consumed synchronously. origin defaults to Programmatic.

**Example:**

```cpp
const FlowUi::ResourceKey key{"search"};
const std::array edits{FlowUi::TextReplacement{
    .oldRange = {0, 0},
    .insertedText = "Hello",
}};
const auto edit = manager.applyEdits(key, edits, FlowUi::EditOrigin::Programmatic);
```

## Build-gated development hooks

Memory accounting through `appendDevMemorySamples` requires `FLOWUI_CONFIG_DEV_MODE` and `FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2`.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp).
