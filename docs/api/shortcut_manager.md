# Shortcut Manager API

[Public declarations](include/FlowUi/Public/Core/Service/managers/ShortcutManager.hpp) · [Shortcut values](include/FlowUi/Public/Core/Service/managers/types/ShortcutTypes.hpp)

Shortcuts belong to a window. A `ShortcutChord` stores a [FlowUi key code](include/FlowUi/Public/Contracts/input/Key.hpp), such as `FlowUi::keyCode(FlowUi::Key::S)`. Providers translate foreign key codes into this encoding. Ctrl, Shift, Alt and Super must match exactly. Choose `Press`, `Release` or `Down` as the trigger.

Eligible scopes dispatch in order from `FocusedInput` through `FocusedElement` to `Global`. Within a scope, higher priority wins and registration order breaks ties. A callback returning `true` consumes the match. Registration success only confirms that the shortcut was stored.

`ShortcutContext` borrows the active UI manager and current and previous frame input for dispatch only. A registration retains its callback. Capture owned state by value or keep borrowed targets alive until unregistration and completion of any active dispatch. The save example uses a process-lifetime flag.

## Acquire the manager

Register once per window during setup. Use the checked [AppService accessor](include/FlowUi/Public/Core/Service/AppService.hpp) with the intended window ID.

```cpp
auto access = app.shortcuts(app.mainWindowId());
if (!access) {
    throw FlowUi::FlowUiException(access.error());
}
FlowUi::ShortcutManager& manager = access->get();
```

Inside a builder, use the reference for the current window directly.

```cpp
auto& manager = ui.shortcuts();
```

Both references borrow the window's manager. Guard registration in a recurring builder so that it runs once, for example by checking `findShortcut` first. The examples throw `FlowUiException` on a failed result. Returning the error is also valid. For `Result<bool>` check `if (!result)` before reading the separate outcome `*result`.

## Default shortcuts and undo/redo migration

[ShortcutManagerConfig](include/FlowUi/Public/Core/BootStrap/configuration/ShortcutManagerConfig.hpp) enables `textEditing` by default for focused input fields. Its families cover select-all, copy/cut/paste, word and document navigation and word deletion. `PlatformShortcutStyle::Auto` selects Command on Apple platforms and Control elsewhere. The default priority is zero.

Applications migrating from automatic undo and redo must bind those commands explicitly. For example, register Ctrl+Z for focused input during setup.

```cpp
const FlowUi::ShortcutChord chord{.key = FlowUi::keyCode(FlowUi::Key::Z), .ctrl = true};
auto result = manager.registerShortcut("editor/undo", chord,
    FlowUi::ShortcutScope::FocusedInput, 100,
    [](const FlowUi::ShortcutContext& context) {
        return context.ui.inputFields().enqueueCommand(FlowUi::TextCommand::RequestUndo);
    });
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
```

Bind `RequestRedo` under its own name and chord. The callback consumes the shortcut when the command is queued. Read `FieldCommandRequest` entries in `snapshot.commandRequests` from the [field query](docs/api/input_field_manager.md) and apply your application's undo or redo edits. Copy the text needed for history while the field views are valid.

Native window operations require `window.enabled = true`. Close and minimize then use their platform bindings by default. Enable `toggle_fullscreen` separately. `maximize_restore` requires both enabling the binding and supplying a chord.

## Public API

### **registerShortcut**

#### `[[nodiscard]] Result<ShortcutId> registerShortcut(const ShortcutChord& chord, ShortcutScope scope, int32_t priority, ShortcutCallback callback) noexcept`

- **Returns:** `Result<ShortcutId>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `chord` key, modifiers and transition, `scope` shortcut eligibility scope, `priority` higher values dispatch first, `callback` retained callable

Register a keyboard chord and return its window-local registration ID. Success contains a nonzero ShortcutId; invalid manager/chord/callback/action or allocation failures are errors.

Matching uses exact modifier requirements and the trigger transition. FocusedInput precedes FocusedElement, then Global; higher priority first, then registration order. Callbacks are owned by the registration, so captured references must outlive it. A callback returning true consumes the chord; false allows subsequent matches. Callback exceptions follow the dispatch/frame boundary policy, not the registration call.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ShortcutChord chord{.key = FlowUi::keyCode(FlowUi::Key::S), .ctrl = true};
static bool saveRequested = false;
FlowUi::ShortcutCallback callback = [](const FlowUi::ShortcutContext&) {
    saveRequested = true;
    return true;
};
auto result = manager.registerShortcut(chord, FlowUi::ShortcutScope::Global, 100, std::move(callback));
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto shortcutId = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ShortcutManager.hpp).

### **registerShortcut**

#### `[[nodiscard]] Result<ShortcutId> registerShortcut(const ShortcutChord& chord, ShortcutScope scope, int32_t priority, AppActionCall action, ShortcutHandling handling = ShortcutHandling::Consume) noexcept`

- **Returns:** `Result<ShortcutId>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `chord` key, modifiers and transition, `scope` shortcut eligibility scope, `priority` higher values dispatch first, `action` retained application action, `handling` consume or pass through

Register a retained semantic app action for a keyboard chord. Success contains a nonzero ShortcutId; invalid manager/chord/callback/action or allocation failures are errors.

Dispatch resolves `action` and skips unbound or disabled actions. `handling` defaults to `Consume`. `PassThrough` allows later matching shortcuts. Referenced resources follow [AppActions::bind](docs/api/action_manager.md) lifetime rules. Scope, priority and chord matching follow the callback rules.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ShortcutChord chord{.key = FlowUi::keyCode(FlowUi::Key::S), .ctrl = true};
auto result = manager.registerShortcut(chord, FlowUi::ShortcutScope::Global, 100, action, FlowUi::ShortcutHandling::Consume);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto shortcutId = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ShortcutManager.hpp).

### **unregisterShortcut**

#### `[[nodiscard]] Result<bool> unregisterShortcut(ShortcutId id) noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `id` window-scoped identity

Remove a shortcut registration. Success contains true if removed or false for zero/unknown IDs.

It is valid to unregister from inside a shortcut callback. Callback-owned captures are released when their retained registration is no longer needed by dispatch.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
auto result = manager.unregisterShortcut(shortcutId);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto removed = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ShortcutManager.hpp).

### **registerShortcut**

#### `[[nodiscard]] Result<ShortcutId> registerShortcut(ResourceKey key, const ShortcutChord& chord, ShortcutScope scope, int32_t priority, ShortcutCallback callback) noexcept`

#### `[[nodiscard]] Result<ShortcutId> registerShortcut(ResourceKey key, const ShortcutChord& chord, ShortcutScope scope, int32_t priority, AppActionCall action, ShortcutHandling handling = ShortcutHandling::Consume) noexcept`

The two named overloads share one namespace per window. Use a nonzero [ResourceKey](docs/api/values.md#resource-keys-and-capacity-target-ids) with domain `Auto` or `Shortcut` and either omit the window or specify the manager's window. Duplicate names fail with `ShortcutInvalid`. The anonymous overloads above have the same dispatch rules and return the same kind of nonzero ID.

Here `action` is an [AppActionCall](docs/api/action_manager.md). The dispatch uses the binding current at that time, including a replacement installed with `rebind`.

```cpp
const FlowUi::ShortcutChord chord{.key = FlowUi::keyCode(FlowUi::Key::S), .ctrl = true};
auto result = manager.registerShortcut("editor/save", chord,
    FlowUi::ShortcutScope::Global, 100, action);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
```

### **findShortcut**

#### `[[nodiscard]] Result<ShortcutId> findShortcut(ResourceKey key) const noexcept`

A valid name that has no registration returns a successful zero ID. An invalid key, wrong scope or manager failure returns an error.

```cpp
auto found = manager.findShortcut("editor/save");
if (!found) {
    throw FlowUi::FlowUiException(found.error());
}
const bool registered = *found != 0;
```

### **unregisterShortcut**

#### `[[nodiscard]] Result<bool> unregisterShortcut(ResourceKey key) noexcept`

Removal returns `true` when it removed the named registration and `false` when the valid name was absent. An active callback may still finish.

```cpp
auto result = manager.unregisterShortcut("editor/save");
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const bool removed = *result;
```

### **clear**

#### `[[nodiscard]] Status clear() noexcept`

- **Returns:** `Status`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** none.

Remove every shortcut and clear the focused-element marker. Success means the reset completed.

Stored callbacks/actions are released and the registration epoch advances; the monotonic ID counter is not reset. Discard IDs for cleared registrations.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
auto result = manager.clear();
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ShortcutManager.hpp).

### **setFocusedElement**

#### `[[nodiscard]] Status setFocusedElement(Clay_ElementId elementId) noexcept`

- **Returns:** `Status`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `elementId` Clay focus marker

Set the lightweight Clay focus marker used by FocusedElement shortcuts. Success means the marker was stored; a zero element ID represents no focused element.

This does not assign input-field focus or decide when your application considers an element focused.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
auto result = manager.setFocusedElement(elementId);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ShortcutManager.hpp).

### **clearFocusedElement**

#### `[[nodiscard]] Status clearFocusedElement() noexcept`

- **Returns:** `Status`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** none.

Clear the Clay focus marker. Success means FocusedElement registrations are ineligible until a nonzero marker is set.

Input-field focus is independent.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
auto result = manager.clearFocusedElement();
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ShortcutManager.hpp).

### **focusedElement**

#### `[[nodiscard]] Result<Clay_ElementId> focusedElement() const noexcept`

- **Returns:** `Result<Clay_ElementId>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** none.

Read the current lightweight Clay focus marker. Success contains the tracked Clay_ElementId; id == 0 means no marker, not an error.

The returned ID is a value, not a borrowed element pointer.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
auto result = manager.focusedElement();
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto focusedElement = *result;
```

## Build-gated development hooks

With `FLOWUI_CONFIG_DEV_MODE` enabled, `devMatches` checks a copied entry against a chord and focus conditions. `devPrecedes` compares dispatch order using copied registration metadata. Neither runs a callback. Memory accounting with `appendDevMemorySamples` also requires `FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2`.

## Checked development inspection examples

These hooks require `FLOWUI_CONFIG_DEV_MODE`. A visitor returns `true` to continue. A successful `false` result reports an incomplete visit. Callback arguments and their resource views are borrowed. Use the manager for the window being inspected.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ShortcutManager.hpp).

### **visitDevShortcuts**

#### `[[nodiscard]] Result<bool> visitDevShortcuts(void* target, DevShortcutVisitor visitor) const noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.

Observe development catalogue entries without invoking application operations. Success contains true after visiting the whole catalogue (including an empty catalogue), or false when a visitor stops or for a detached manager or null visitor. A failed Result is an operational/callback error, not an incomplete-visit bool.

The example counts live registrations. Copy needed values during the synchronous callback and keep the catalogue unchanged while visiting. Visitor exceptions become `FlowUiError` values. Earlier effects, including counter updates, survive a failure.

**Example:**

```cpp
#if FLOWUI_CONFIG_DEV_MODE
std::size_t count = 0;
auto result = manager.visitDevShortcuts(&count,
    [](void* target, const FlowUi::ShortcutManager::DevShortcutView& shortcut) {
        auto& observedCount = *static_cast<std::size_t*>(target);
        if (shortcut.id != 0) {
            ++observedCount;
        }
        return true;
    });
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const bool completed = *result;
#endif
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ShortcutManager.hpp).
