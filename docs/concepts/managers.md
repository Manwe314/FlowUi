# Managers

## Introduction

The managed runtime owns FlowUi's managers. During ready setup and window builds, `AppService& app` gives checked access to shared services and to managers tied to a specific window. For UI construction use the `UiManager& ui` supplied to the window builder.

## TL;DR

Include `<FlowUi/Public/Core/BootStrap/Flow.hpp>` for the manager APIs. The following excerpts use `ValueOrThrow` inside setup or a builder so failures reach the managed callback boundary.

```cpp
auto& actions = FlowUi::ValueOrThrow(app.actions()).get();
auto& fonts = FlowUi::ValueOrThrow(app.fonts()).get();
auto& images = FlowUi::ValueOrThrow(app.images()).get();
```

Each getter returns a checked reference wrapper. `ValueOrThrow` checks the result and `get()` borrows the manager. For explicit propagation from a callback returning `Status`, see [result handling](docs/api/result_handling.md).

## Why Managers Exist

Clay handles immediate-mode layout. Each manager coordinates a related set of operations and its associated lifetime rules.

- text needs fonts, glyph metrics, atlas textures, and measurement
- images need file loading, GPU upload, texture slots, and retirement rules
- icons need SVG parsing, rasterization, atlas packing, and per-size caching
- input fields need text state, focus, caret, selection, and edit operations
- shortcuts need keyboard chord registration and dispatch
- popups need stable placement, measurement, stacking, overflow correction, and dismissal
- viewports need offscreen output, dependency scheduling and optional native recording
- UI construction needs frame-local string storage, texture storage, input snapshots, and Clay context ownership

For example, the input-field manager remembers text and selection while the UI builder describes the field again. The font manager supplies metrics to lay out the text, and storage retains its atlas during rendering.

## Ownership Model

The [service contract](include/FlowUi/Public/Core/Service/AppService.hpp) distinguishes three useful scopes. Obtain these references on the owner thread.

| Scope | How to borrow | Lifetime |
| --- | --- | --- |
| Shared application services | `app.actions()`, `app.elements()`, `app.fonts()`, `app.images()`, `app.themes()` and optional `app.icons()` | The managed runtime owns these managers. Use them while the service is ready. |
| Persistent window services | `app.shortcuts(window)` and `app.viewPorts(window)` | A live window is required. References expire on window retirement. |
| Active window build | `ui`, `ui.inputFields()`, `ui.popups()` and `ui.shortcuts()` | Use the supplied UI during its build. Persistent editing and registration state belongs to this window. Frame-local strings and image pointers expire with the frame. |

Use `app.mainWindowId()` for main-window setup and `ui.windowId()` in a builder. A newly requested window ID is a reservation. Wait for `app.hasWindow(id)` before accessing that window's services. A checked accessor can fail even when the ID is valid, for example on the wrong thread.

Pass borrowed managers to synchronous drawing helpers. This helper expects a previously registered logo.

```cpp
void drawLogo(FlowUi::UiManager& ui, FlowUi::ImageManager& images) {
    Clay_ElementDeclaration logo{};
    logo.layout.sizing = {CLAY_SIZING_FIXED(48), CLAY_SIZING_FIXED(48)};
    logo.image.imageData = ui.imageData(FlowUi::ValueOrThrow(images.getTexture("toolbar/logo")));
    CLAY(ui.toClaySID("toolbar/logo"), logo) {}
}
```

## ActionManager

`ActionManager` is shared across windows. Use `app.actions()` during setup or `ui.actions()` in a builder. `appActions()` retains semantic bindings. Keep every pointer or reference-wrapper target alive through unregistration and any active invocation. `uiActions()` creates transient calls from stateless recipes and local lvalues. Use `ui.invoke(call)` or `context.invoke(call)` to preserve dispatch attribution. See the [Action Manager API](docs/api/action_manager.md).

## ElementManager

`app.elements()` supplies the shared manager for typed definitions and their immutable resources. State belongs to a particular window and instance. Use the element context inside a hook. For external queries and state retirement, see the [element system](docs/concepts/element_system.md).

## UiManager

`UiManager` is the main frame-authoring surface. Most user UI code touches it directly or indirectly.

It owns the Clay context, frame-local string arenas, frame-local texture reference storage, current and previous frame input snapshots, previous/current interaction snapshots, cursor requests, clipboard accessors, and the input-field, shortcut, and popup managers. It also bridges font resolution by forwarding requests to the connected `FlowUi::FontManager`.

For example, a window builder can call `drawLogo(ui, images)` and emit a frame-local label using a `std::string_view dynamicLabel`.

```cpp
drawLogo(ui, images);
Clay_TextElementConfig text{};
text.fontSize = 16;
text.textColor = {255, 255, 255, 255};
CLAY_TEXT(ui.toClayString(dynamicLabel), CLAY_TEXT_CONFIG(text));
```

`toClayString()` and `imageData(TextureRef)` use frame-local storage and can throw. The typed viewport overloads of `imageData` return `Result<TextureRef*>`. In each case keep staged data within this frame. Storage independently retains resolved graphics resources for accepted work.

## FlowUi::FontManager

`FlowUi::FontManager` owns faces, families, font resolution and the provider-independent atlas publication. Supply the family key separately from its face list. The file examples on this page assume an [application root](docs/api/resources.md) containing `fonts/`, `images/` and `icons/`.

Register a family once in setup. Baked `.arfont` files use their authored metrics. Direct registration consumes borrowed `baked_data` during the call, while `run()` snapshots startup face bytes before returning.

```cpp
FlowUi::FontFamilyId body = FlowUi::ValueOrThrow(fonts.createFamily("Body", {
    .faces = {{.path = "fonts/Inter.arfont", .weight = 400}}
}));

FlowUi::FontId bodyFont = FlowUi::ValueOrThrow(fonts.resolveFont(body, 400, FlowUi::FontStyle::Normal));
```

Users generally think in terms of families, weights, and styles. The renderer needs a concrete `FontId`. `FlowUi::FontManager` bridges that gap and keeps the loaded font data and atlas resources alive.

To add a heavier face, register it under the same key.

```cpp
const auto bold = FlowUi::ValueOrThrow(
    fonts.addFamilyFace("Body", {.path = "fonts/Inter-Bold.arfont", .weight = 700}));
```

During a build, `ui.resolveFont("Body", 700, FlowUi::FontStyle::Normal)` returns the concrete ID directly. Reacquire atlas bindings when their revision changes. See the [font manager](docs/api/font_manager.md).

## ImageManager

`ImageManager` loads image files and exposes them as `TextureRef` values for UI drawing.

Register the asset once, then look up its current publication when needed.

```cpp
(void)FlowUi::ValueOrThrow(images.registerImage("profile/avatar", "images/avatar.png"));
FlowUi::TextureRef avatar = FlowUi::ValueOrThrow(images.getTexture("profile/avatar"));
```

Lookup alone does not establish upload completion. `getTexture()` can also succeed with an unavailable reference for a missing key. The configured missing-image policy determines fallback or skipping. A required viewport image has stricter [preparation rules](docs/api/viewport_manager.md).

Removal invalidates future lookup without prematurely reclaiming resources held by accepted work.

```cpp
(void)FlowUi::ValueOrThrow(images.removeImage("profile/avatar"));
```

A successful `removeImage()` returns false for an absent image. Check the result before inspecting that boolean.

## IconManager

`IconManager` is the SVG icon subsystem. It is available when FlowUi is built with icon manager support enabled.

Guard the accessor itself because packages without icon support omit it.

```cpp
#if FLOWUI_CONFIG_ICON_MANAGER
auto& icons = FlowUi::ValueOrThrow(app.icons()).get();
(void)FlowUi::ValueOrThrow(icons.registerFromFile("toolbar/save", "icons/save.svg"));
FlowUi::TextureRef saveIcon = FlowUi::ValueOrThrow(icons.textureRef("toolbar/save"));
#endif
```

SVG icons are different from normal images because the useful raster size depends on where the icon is drawn. FlowUi stores the SVG document under a key, then during frame preparation it rasterizes and caches atlas variants sized for the rendered UI area.

This means app code can work with stable icon keys and texture refs while the manager handles parsing, rasterization, atlas allocation, cache reuse, and texture remapping.

## InputFieldManager

`InputFieldManager` keeps editable field state for one window. Borrow it directly during the build.

```cpp
FlowUi::InputFieldManager& inputFields = ui.inputFields();
```

Clay can lay out text and boxes, but editable input needs persistent text, focus, carets, selections, pointer hit testing, keyboard edits, key repeat, copy/paste support, and caret/selection rendering. `InputFieldManager` owns that behavior so custom input elements can be written as reusable visual wrappers instead of full text editor implementations.

In a custom editor with `params.initialText`, resolve the IDs for its text and content nodes before requesting the field. Emit the corresponding Clay nodes with these same IDs.

```cpp
const auto textId = FlowUi::ValueOrThrow(context.clayID("text"));
const auto contentId = FlowUi::ValueOrThrow(context.clayID("content"));
FlowUi::FieldQueryResult field = context.uiManager.inputFields().requestField(context.id, {
    .initialText = context.params.initialText,
    .textElementId = textId,
    .contentElementId = contentId,
});
```

The press hook can request focus.

```cpp
context.uiManager.inputFields().requestCaret(context.id, FlowUi::CaretRequestKind::SetPrimary);
```

The manager applies `initialText` on creation. Later builds see the edited value. Copy any text that must outlive the borrowed field snapshot.

## ShortcutManager

During a build, read the current window's shortcut registrations directly.

```cpp
FlowUi::ShortcutManager& shortcuts = ui.shortcuts();
```

Register once during setup, using a FlowUi key code. The example assumes `saveDocument()` is a free function that can run throughout the registration. Any captured references must stay live until removal and the end of active invocations.

```cpp
auto& shortcuts = FlowUi::ValueOrThrow(app.shortcuts(app.mainWindowId())).get();
FlowUi::ShortcutId saveShortcut = FlowUi::ValueOrThrow(shortcuts.registerShortcut(
    "editor/save", {.key = FlowUi::keyCode(FlowUi::Key::S), .ctrl = true},
    FlowUi::ShortcutScope::Global,
    100,
    [](FlowUi::ShortcutContext&) {
        saveDocument();
        return true;
    }));
```

Each frame, the shortcut manager compares current and previous `FrameInput`, detects press/release/down transitions, checks scope, orders callbacks by priority, and stops dispatch when a callback returns `true`.

`FocusedInput` runs first, followed by `FocusedElement` and `Global`. Names are unique within the window. `findShortcut("editor/save")` returns a checked ID, with zero meaning absence. See the [Shortcut Manager API](docs/api/shortcut_manager.md).

## PopupManager

Use the builder's UI to reach the popup manager for its window.

```cpp
FlowUi::PopupManager& popups = ui.popups();
```

Submit a stable popup identity and `PopupRequest` each visible frame. The manager supports parent, element, pointer, position and viewport anchors. It maps nine-point attachment to Clay, corrects overflow once size is known, assigns layers and reports outside-press or Escape dismissal. A policy can ignore outside presses, suppress just the anchor, or consume the entire gesture.

Application code supplies appearance, children, open state and any focus trapping or backdrop. With standard elements enabled, `FlowUi::FSEL::kPopupSurface` is a convenience wrapper. See the [Popup Manager API](docs/api/popup_manager.md).

## ViewPortManager

`ViewPortManager` owns window-local offscreen producers and their managed texture outputs. Common callbacks are available for every selected renderer, including builds with native interop disabled.

For a preview with rounded corners, fix both logical and pixel dimensions so the callback has uniform scale. Include `<array>` and register once during setup.

```cpp
auto& viewports = FlowUi::ValueOrThrow(app.viewPorts(app.mainWindowId())).get();
const auto created = viewports.create(
    "preview", FlowUi::ViewPortCreateInfo{
        .logicalExtent = {256, 192},
        .pixelExtent = {256, 192},
        .sizingPolicy = FlowUi::ViewportSizingPolicy::FixedPixels},
    [](FlowUi::CommonViewportContext& context) noexcept -> FlowUi::Status {
        const std::array<FlowUi::ViewportCommand, 1> commands{
            FlowUi::ViewportRectangle{.bounds = {16, 16, 160, 96},
                                      .cornerRadii = {12, 12, 12, 12},
                                      .colorRgba8 = 0xff806040u}};
        return context.draw(commands);
    });
if (!created) {
    throw FlowUi::FlowUiException(created.error());
}
```

In the corresponding builder, reacquire the output and stage it with `UiManager::imageData()`.

```cpp
auto& viewports = FlowUi::ValueOrThrow(app.viewPorts(ui.windowId())).get();
Clay_ElementDeclaration preview{};
preview.layout.sizing = {CLAY_SIZING_FIXED(256), CLAY_SIZING_FIXED(192)};
preview.image.imageData = ui.imageData(FlowUi::ValueOrThrow(viewports.getTexture("preview")));
CLAY(ui.toClaySID("preview/image"), preview) {}
```

The viewport manager plans demand and dependencies, freezes camera and output metrics, copies commands and retains required resources. A failed callback cancels unsubmitted work and rolls back staged target replacements. Explicit production tickets can schedule hidden jobs. Observation alone schedules nothing.

Vulkan adds `InPass` and `SeparatePass` recording scopes. FlowUi owns submission and tracks registered assets. Application-owned objects must stay alive through retirement. See the [viewport API](docs/api/viewport_manager.md) and [renderer provider contract](docs/internals/renderer_provider_contract.md).

## FlowUi::ThemeManager

Register variants of an application-defined theme once in setup. This example uses a shared `AppTheme` type with a `Clay_Color brandAccent` field, plus two instances named `darkTheme` and `lightTheme`.

```cpp
auto& themes = FlowUi::ValueOrThrow(app.themes()).get();
FlowUi::ValueOrThrow(themes.registerTheme<AppTheme>("dark", darkTheme, true));
FlowUi::ValueOrThrow(themes.registerTheme<AppTheme>("light", lightTheme, false));
```

A builder can borrow the active value with `FlowUi::ValueOrThrow(ui.theme<AppTheme>()).get()`. Reacquire it after a registry mutation or variant replacement. The borrow ends at manager teardown. Use theme access on the owner thread.

Stage a mutation on the checked manager when the application requests a change.

```cpp
FlowUi::ValueOrThrow(themes.updateActiveTheme<AppTheme>([](AppTheme& theme) {
    theme.brandAccent = FlowUi::Flow_Color("#ff0055ff");
}));
```

[Runtime maintenance](src/FlowUi/Private/Core/Runtime/AppRuntime.cpp) publishes staged changes outside active layout construction. A successful staging call can precede the first build that sees the new value. See the [theme manager](docs/api/theme_manager.md) for mutation and failure rules.

## Logical Textures and Renderer-Side Management

Image, icon, and viewport managers all return the same logical `TextureRef` type.

A `TextureRef` carries a logical identity, source dimensions, UV coordinates, fit and tint settings. It owns no GPU memory. The selected renderer resolves the current bindings during preparation.

Three managers use this path.

- `ImageManager` registers standalone image textures.
- `IconManager` registers atlas-backed SVG raster variants.
- `ViewPortManager` registers per-frame viewport images.

Stage the current reference with the window's `UiManager` each frame.

## How Managers Work Together During a Frame

The following phases are internal. See [Frame Lifecycle](docs/concepts/frame_lifecycle.md) for admission, cancellation and retirement.

1. **Admission and input.** The renderer chooses the resource slot. The runtime resets frame arenas, starts viewport tracking, updates window input, processes popup suppression, shortcuts and field edits, and starts Clay layout.
2. **Construction.** The builder emits Flow elements and Clay nodes. It borrows frame strings and image pointers, and requests persistent state by identity.
3. **Preparation.** Clay finalizes layout. Fields produce caret and selection overrides. Icons resolve raster sizes, viewport producers follow dependency order, and Core compiles semantic packets.
4. **Submission and retirement.** The renderer prepares bindings, records offscreen work and UI, and submits the frame. Storage retains resources until exact completion or authorized terminal release. Seeing a frame slot again is insufficient proof of completion.

## What to Read Next

- [Core Mental Model](docs/concepts/mental_model.md)
- [Frame Lifecycle](docs/concepts/frame_lifecycle.md)
- [Element System](docs/concepts/element_system.md)
- [API: UI Manager](docs/api/ui_manager.md)
- [API: Font Manager](docs/api/font_manager.md)
- [API: Image Manager](docs/api/image_manager.md)
- [API: Icon Manager](docs/api/icon_manager.md)
- [API: Input Field Manager](docs/api/input_field_manager.md)
- [API: Shortcut Manager](docs/api/shortcut_manager.md)
- [API: Viewport Manager](docs/api/viewport_manager.md)
