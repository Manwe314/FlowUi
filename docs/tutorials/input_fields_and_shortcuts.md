# Input Fields and Shortcuts

Use application-owned values with FSEL text controls, and use `InputFieldManager` directly when authoring a custom editor. `ShortcutManager` dispatches commands by focus scope and priority. Each window has its own field and shortcut managers. Use the [Quick Start project](docs/tutorials/quick_start.md) with `FLOWUI_FSELI=ON`. Copy the node, board, shortcut and launch blocks into one source file. The custom editor fragments are an optional alternative to the built-in text field.

## Application values and editable elements

A node's title belongs to the document model. `FSEL::TextInput` borrows it and synchronizes the manager's editable state without a separate static element-state pool.

```cpp
#include <FlowUi/Public/Core/BootStrap/Flow.hpp>
#include <FSEL/TextInput.hpp>
#include <FlowUi/Public/Contracts/input/Key.hpp>

#include <array>
#include <variant>

#include <cstdint>
#include <string>

struct BoardNode {
    std::uint64_t key = 0;
    std::string title = "Node";
    Clay_Color color = FlowUi::Flow_Color("#202633ff");
};

struct EditableNodeParameters {
    BoardNode* node = nullptr;
};

struct EditableNode {
    using Parameters = EditableNodeParameters;
    using BuildContext = FlowUi::ElementBuildContext<EditableNode>;
    using InteractionContext = FlowUi::ElementInteractionContext<EditableNode>;
    static constexpr auto definitionId = FlowUi::DefinitionID("tutorial.editable-node");
    static constexpr std::string_view debugName = "Editable Node";

    static void onPressed(InteractionContext& context) {
        FlowUi::ValueOrThrow(context.uiManager.shortcuts().setFocusedElement(context.clayID()));
    }

    static void buildElement(BuildContext& context) {
        Clay_ElementDeclaration root{};
        root.layout.sizing = {
            .width = CLAY_SIZING_FIXED(280.0f),
            .height = CLAY_SIZING_FIXED(160.0f),
        };
        root.layout.padding = CLAY_PADDING_ALL(12);
        root.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
        root.backgroundColor = context.params.node != nullptr
            ? context.params.node->color : FlowUi::Flow_Color("#303030ff");
        root.cornerRadius = CLAY_CORNER_RADIUS(8);

        CLAY(context.clayID(), root) {
            if (context.params.node != nullptr) {
                context.uiManager.createElement(FlowUi::FSEL::kTextInput, "title")
                    .setParameters({
                        .placeholder = "Node title",
                        .value = &context.params.node->title,
                        .maxBytes = 128,
                    })
                    .draw();
            }
        }
    }
};

inline constexpr EditableNode kEditableNode{};
static_assert(FlowUi::FlowElement<EditableNode>);
```

The startup font supplies the default face. To use another family, register it in setup and configure the FSEL theme before building. Keep nodes and their strings stable through the frame. Use a data key so focus and edit state follow a node when its position changes.

```cpp
struct Board {
    std::array<BoardNode, 2> nodes{{{1, "First"}, {2, "Second"}}};
    std::array<std::string, 2> savedTitles{};
};

void drawBoard(Board& board, FlowUi::UiManager& ui) {
    for (auto& node : board.nodes) {
        ui.createElement(kEditableNode, FlowUi::Keyed("node", node.key))
            .setParameters({.node = &node})
            .draw();
    }
}
```

Primary text focus and focused-element shortcut state are separate. A title field may own the primary caret while the node card remains the shortcut-focused element. Scope ordering lets text copy take precedence over a whole-node copy command.

## Custom input fields

Inside the editor’s build hook, request the same typed field every visible frame. The root `context.clayID()` is direct. Named children and Clay parts return checked results. Unwrap those before passing them to a manager.

```cpp
const auto fieldId = FlowUi::ValueOrThrow(context.childID("title-field"));
const auto field = context.uiManager.inputFields().requestField(fieldId, {
    .initialText = "Untitled",
    .config = {
        .maxBytes = 128,
        .mode = FlowUi::TextFieldMode::SingleLine,
    },
    .textElementId = FlowUi::ValueOrThrow(context.clayID("title-text")),
    .contentElementId = FlowUi::ValueOrThrow(context.clayID("title-content")),
});
const std::string ownedText = FlowUi::ValueOrThrow(field.text.copy());
```

`initialText` seeds a new field. Later requests preserve its edited text. Use `TextFieldMode::MultiLine` when line breaks are supported. Mode governs normalization, editing, and keyboard input.

`FieldTextView` borrows manager text and can span several chunks. Use `.contiguous()` only when the view is contiguous, `.copy()` for a checked result containing an owned string, or `.forEachChunk()` for traversal. Mutating the field invalidates its borrowed text view. There is no implicit string-view conversion.

Custom input elements must supply layout and editable text rendering as required by their field mode. FSEL `TextInput`, `TextArea`, and numeric editors already implement these contracts, including synchronization, focus, and caret/selection presentation.

On a focus request, use the same ID. Calling this unconditionally on every frame can steal focus from other editors.

```cpp
context.uiManager.inputFields().requestCaret(fieldId, FlowUi::CaretRequestKind::SetPrimary);
```

To clear caret focus in a separate builder action, use the builder’s `ui`. The strong-ID overload ignores its identity for `ClearAll`.

```cpp
ui.inputFields().requestCaret(FlowUi::FlowElementID{}, FlowUi::CaretRequestKind::ClearAll);
```

`replaceText(fieldId, text, preserveCaret)` updates managed text and `removeField(fieldId)` removes one field. Both accept supported strong IDs or a `ResourceKey`. The zero-argument `ui.inputFields().clear()` removes all managed field state. Configure default caret and selection appearance through `AppConfig::ui.inputManager` before launch or use field-local overlay styles.

## Register text shortcuts

Built-in text shortcuts already cover clipboard operations when enabled. These examples add higher-priority Ctrl+C and Ctrl+V handlers for the main window. The platform maps native keys to [FlowUi key codes](include/FlowUi/Public/Contracts/input/Key.hpp). Register once in ready setup. Each registration returns a checked `Result<ShortcutId>`.

```cpp
void registerTextShortcuts(FlowUi::AppService& app) {
    auto& shortcuts = FlowUi::ValueOrThrow(app.shortcuts(app.mainWindowId())).get();
    const auto copy = shortcuts.registerShortcut(
        "editor/copy", {.key = FlowUi::keyCode(FlowUi::Key::C), .ctrl = true},
        FlowUi::ShortcutScope::FocusedInput, 100,
        [](FlowUi::ShortcutContext& context) {
            const std::string selected{context.ui.inputFields().getSelectedText()};
            if (selected.empty())
                return false;
            FlowUi::ValueOrThrow(context.ui.setClipboardText(selected));
            return true;
        });
    if (!copy)
        throw FlowUi::FlowUiException(copy.error());

    const auto paste = shortcuts.registerShortcut(
        "editor/paste", {.key = FlowUi::keyCode(FlowUi::Key::V), .ctrl = true},
        FlowUi::ShortcutScope::FocusedInput, 100,
        [](FlowUi::ShortcutContext& context) {
            const auto text = FlowUi::ValueOrThrow(context.ui.clipboardText());
            return context.ui.inputFields().insertTextAtPrimaryCaret(text);
        });
    if (!paste)
        throw FlowUi::FlowUiException(paste.error());
}
```

A callback returns `true` only when it handled the chord. Returning `false` allows the next eligible handler to run. Text insertion respects read-only fields, byte limits, and selections.

## Register app commands

An application action can be shared by a button and a shortcut. Bind it through the shared action manager, then register its call on the target window. This save command copies the current titles into an in-memory snapshot.

```cpp
void registerSave(FlowUi::AppService& app, Board& board) {
    auto& actions = FlowUi::ValueOrThrow(app.actions()).get().appActions();
    const auto save = FlowUi::ValueOrThrow(actions.bind(
        "editor/save", [](Board* model) {
            for (std::size_t index = 0; index < model->nodes.size(); ++index)
                model->savedTitles[index] = model->nodes[index].title;
        }, &board));
    auto& shortcuts = FlowUi::ValueOrThrow(app.shortcuts(app.mainWindowId())).get();
    const auto registered = shortcuts.registerShortcut(
        "editor/save", {.key = FlowUi::keyCode(FlowUi::Key::S), .ctrl = true},
        FlowUi::ShortcutScope::Global, 0, save, FlowUi::ShortcutHandling::Consume);
    if (!registered)
        throw FlowUi::FlowUiException(registered.error());
}
```

The binding borrows the board. Here the board has process lifetime, so a callback-driven host can continue using it after launch returns. For a shorter-lived board, retire the binding and finish active invocations before destroying the board. Keep local `UiActionCall` recipes for immediate UI behavior. See [Actions](docs/api/action_manager.md).

```cpp
int main() {
    static Board board;
    FlowUi::AppConfig config{};
    const auto outcome = FlowUi::run(config,
        [](FlowUi::AppService&, FlowUi::UiManager& ui) { drawBoard(board, ui); },
        [](FlowUi::AppService& app) {
            registerTextShortcuts(app);
            registerSave(app, board);
        });
    if (std::holds_alternative<FlowUi::RunRejected>(outcome))
        return 1;
    if (const auto* completed = std::get_if<FlowUi::RunCompleted>(&outcome))
        return completed->terminalStatus ? 0 : 1;
    return 0;
}
```

The native driver returns after retirement. For `RunAccepted` keep host callbacks running through shutdown. The builder can also use `ui.shortcuts()` for this window. Repeating registration every frame would conflict with the window-local names above.

Whole-node copy, paste, and delete remain application model operations. Register them in `FocusedElement` scope, use `ShortcutContext::focusedElementId` to find the model target, and return `false` when no suitable target exists. Stage mutations that would invalidate node references until the current UI invocation has completed.

## Dispatch and lifetime

Dispatch evaluates matching chords in this order:

1. `FocusedInput`, when primary text focus exists.
2. `FocusedElement`, when an application-defined Clay focus marker exists.
3. `Global`, independent of focus.

Within a scope, higher priorities run first, then registration order. Callbacks stop dispatch by returning `true`. App-action registrations use the explicit `ShortcutHandling` policy: `Consume` stops after a successful invocation, and `PassThrough` continues. Disabled and unbound actions fall through.

`ShortcutTrigger::Press` fires on a press edge, `Release` on release, and `Down` every frame while held. Modifiers must match the registered chord. Frame dispatch uses current/previous input; focus assigned during UI construction affects subsequent dispatch.

Registrations belong to the window's `ShortcutManager`. Keep captures/resources alive for their full registration lifetime. Check the result of `unregisterShortcut("editor/copy")` or `unregisterShortcut(id)`. A successful `false` means the registration was absent. `clear()` removes all registrations. `clearFocusedElement()` clears only element shortcut focus; input caret focus is managed separately.

See [InputFieldManager API](docs/api/input_field_manager.md), [ShortcutManager API](docs/api/shortcut_manager.md), and [custom elements](docs/tutorials/custom_elements.md).
