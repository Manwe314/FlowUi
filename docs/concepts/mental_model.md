# Core Mental Model

## Introduction

FlowUi combines [Clay](https://github.com/nicbarker/clay) layout with a managed C++23 runtime, typed elements and a build-selected renderer. The native defaults are GLFW and Vulkan. The built-in browser profile uses a browser host and WebGL. In both profiles you describe the visible UI on each admitted frame.

## TL;DR

Call `FlowUi::run` with a window builder and, optionally, a setup callback. Setup registers persistent resources once. Each builder describes one window through the supplied `UiManager&`. The runtime handles input, layout finalization, rendering and shutdown. Stable identities let state survive across builds.

## Core Lifecycle

The [launch API](docs/api/app.md) allows one active run. The owner thread lends `AppService&` to setup after startup resources are ready and to the window builder on each admitted frame. Use checked manager access in either callback. Only the builder receives a UI that is ready to author.

This example registers a preview once and uses Ctrl+P to toggle it. It expects `fonts/Inter.arfont` and, when icon support is enabled, `icons/preview.svg` under the [application asset root](docs/api/resources.md). The runtime owns the callbacks. The host owns `Studio` and keeps it at a stable address through retirement.

```cpp
#include <FlowUi/Public/Core/BootStrap/Flow.hpp>
#include <array>

struct Studio {
    bool showPreview = true;

    void setup(FlowUi::AppService& app) {
        const auto window = app.mainWindowId();
        auto& fonts = FlowUi::ValueOrThrow(app.fonts()).get();
        (void)FlowUi::ValueOrThrow(fonts.createFamily("Body", {
            .faces = {{.path = "fonts/Inter.arfont", .weight = 400}}
        }));
#if FLOWUI_CONFIG_ICON_MANAGER
        auto& icons = FlowUi::ValueOrThrow(app.icons()).get();
        (void)FlowUi::ValueOrThrow(icons.registerFromFile("preview/icon", "icons/preview.svg"));
#endif
        auto& viewports = FlowUi::ValueOrThrow(app.viewPorts(window)).get();
        (void)FlowUi::ValueOrThrow(viewports.create("preview", {},
            [](FlowUi::CommonViewportContext& context) noexcept -> FlowUi::Status {
                const std::array<FlowUi::ViewportCommand, 1> commands{
                    FlowUi::ViewportRectangle{
                        .bounds = {20, 20, 160, 80}, .colorRgba8 = 0xff806040u}};
                return context.draw(commands);
            }));

        auto& shortcuts = FlowUi::ValueOrThrow(app.shortcuts(window)).get();
        (void)FlowUi::ValueOrThrow(shortcuts.registerShortcut(
            "preview/toggle", {.key = FlowUi::keyCode(FlowUi::Key::P), .ctrl = true},
            FlowUi::ShortcutScope::Global, 100,
            [this](FlowUi::ShortcutContext&) {
                showPreview = !showPreview;
                return true;
            }));
    }

    void build(FlowUi::AppService& app, FlowUi::UiManager& ui) const {
        Clay_TextElementConfig label{};
        label.fontId = ui.resolveFont("Body", 400, FlowUi::FontStyle::Normal);
        label.fontSize = 18;
        label.textColor = {255, 255, 255, 255};
        CLAY_TEXT(CLAY_STRING("Ctrl+P toggles the preview"), CLAY_TEXT_CONFIG(label));
        if (!showPreview)
            return;

#if FLOWUI_CONFIG_ICON_MANAGER
        auto& icons = FlowUi::ValueOrThrow(app.icons()).get();
        Clay_ElementDeclaration icon{};
        icon.layout.sizing = {CLAY_SIZING_FIXED(24), CLAY_SIZING_FIXED(24)};
        icon.image.imageData = ui.imageData(FlowUi::ValueOrThrow(icons.textureRef("preview/icon")));
        CLAY(ui.toClaySID("preview/badge"), icon) {}
#endif
        auto& viewports = FlowUi::ValueOrThrow(app.viewPorts(ui.windowId())).get();
        Clay_ElementDeclaration panel{};
        panel.layout.sizing = {CLAY_SIZING_FIXED(200), CLAY_SIZING_FIXED(120)};
        panel.image.imageData = ui.imageData(FlowUi::ValueOrThrow(viewports.getTexture("preview")));
        CLAY(ui.toClaySID("preview/panel"), panel) {}
    }

    [[nodiscard]] FlowUi::RunResult launch(FlowUi::AppConfig config) {
        config.window.title = "Studio";
        return FlowUi::run(config,
            [this](FlowUi::AppService& app, FlowUi::UiManager& ui) { build(app, ui); },
            [this](FlowUi::AppService& app) { setup(app); });
    }
};
```

Inspect the [launch result](include/FlowUi/Public/Core/BootStrap/RunResult.hpp) before deciding when to release the host state.

| Outcome | What the host does |
| --- | --- |
| `RunRejected` | Inspect `error`. This attempt retained no active run. |
| `RunCompleted` | Check `terminalStatus` for startup or execution failure. The blocking driver has destroyed the runtime. |
| `RunAccepted` | Keep servicing the callback host, including after a checked `session.requestStop()`. Startup may still fail. Keep borrowed data alive until terminal notification, or for the host lifetime if there is no notification. |

Inside setup or a builder, use `app.requestStop()` and check its `Status` to request shutdown. A stop request alone does not establish retirement.

During a frame, FlowUi normalizes input, processes shortcuts and fields, then invokes the builder. The shortcut above updates `showPreview` before the builder reads it. `ValueOrThrow` lets a checked failure leave setup or the builder. The managed boundary handles failure and cancels any unsubmitted frame. Inside the nonthrowing viewport callback, return `Status` directly instead.

When the builder returns, FlowUi finalizes Clay layout, resolves pointer routing, prepares assets and sizes any demanded viewports. Core compiles rendering packets for the selected provider. The provider handles submission and presentation. Exact completion evidence governs resource retirement independently of the next UI build.

## IDs and Reusable UI Blocks

A Flow element packages a Clay subtree, interaction and optional state behind a tag satisfying `FlowElement`. The tag has a strong `definitionId`, optional `Parameters`, `State` and `Resources` aliases, and static callbacks. `UiManager::createElement()` returns an `ElementBuilder<Element>` for one invocation.

Parameters describe this invocation. The builder resolves identity, applies baked defaults and live overrides, runs interaction hooks against the previous completed snapshot, runs optional logic and finally emits the element. Hooks see the effective parameters. `context.state()` resolves per-window instance data through the shared element manager. `context.resources()` accesses immutable resources shared across instances of the definition.

A `buildElement` callback emits a complete Clay subtree. A `constructElement` callback returns only a root declaration. The caller emits children and closes the root with `UiManager::drawConstructed()`.

For example, the [disclosure element](docs/concepts/element_system.md) has a title and remembers whether it is expanded.

```cpp
ui.createElement(kDisclosure, "sidebar/details")
    .setParameters({.title = "Details"})
    .draw();
```

Inside its build callback, `context.clayID()` returns the root ID directly. Check a named child before passing its value to Clay. This fragment assumes the root, content and text declarations are configured.

```cpp
const auto contentId = FlowUi::ValueOrThrow(context.clayID("content"));
CLAY(context.clayID(), root) {
    CLAY(contentId, content) {
        CLAY_TEXT(context.uiManager.toClayString(context.params.title), CLAY_TEXT_CONFIG(textConfig));
    }
}
```

Names resolve within the parent instance and definition. `Indexed` follows a position and `Keyed` follows stable data. `Global` creates a reproducible definition-scoped address. Use a semantic `Part` for a meaningful sub-element.

## Managers and Subsystems

Choose the access path by the lifetime of the data. See the [manager guide](docs/concepts/managers.md) for registration and lookup examples.

| Scope | Responsibilities | Access |
| --- | --- | --- |
| Managed run | Actions, element definitions and resources, themes, fonts, images and optional icons | Checked `AppService` getters such as `app.fonts()` and `app.elements()` |
| Live window | Shortcut registrations, viewport producers, field editing and popup sessions | Checked `app.shortcuts(window)` and `app.viewPorts(window)`, or `ui.shortcuts()`, `ui.inputFields()` and `ui.popups()` in the builder |
| Current build | Clay layout, cursor requests, input snapshots, string and texture staging | The supplied `UiManager&`. Its arena-backed data expires with the frame. |

The font manager groups faces into families and resolves weight and style to a `FontId`. Its [atlas publication](include/FlowUi/Public/Core/Service/managers/types/FontTypes.hpp) describes dimensions, layers and binding revision without exposing a native device. Images, rasterized SVG icons and viewport outputs share `TextureRef`. The renderer resolves these logical references and storage retains the resources needed by accepted work.

## Developer Mode and Dev Tooling

Enable developer support with the CMake option `FLOWUI_DEV_MODE`. `AppConfig::dev.enabled` controls the developer panel. Monitoring levels and agentic evidence collection have separate settings.

Typed parameters let the inspector associate an editable value with a definition, instance and source location. Tree capture connects each invocation to its Clay output. For example, changing a button's radius in the inspector changes the parameter draft seen by subsequent hooks and drawing.

In a developer build, use the [checked developer extension](include/devSystems/DevApplication.hpp) from a ready callback.

```cpp
#if FLOWUI_CONFIG_DEV_MODE
auto& tooling = FlowUi::ValueOrThrow(FlowUi::devSystems::devTooling(app)).get();
auto& schemas = tooling.schemas();
#endif
```

Review and save changes to `.flowui/changes/active.flowchanges`. When baking is enabled, the generator validates the manifest and emits typed overlays for the next build, including builds without developer support. See [Developer Systems](docs/tutorials/developer_mode.md).

## What to Read Next

- [Frame Lifecycle](docs/concepts/frame_lifecycle.md)
- [Element System](docs/concepts/element_system.md)
- [Managers](docs/concepts/managers.md)
- [Quick Start](docs/tutorials/quick_start.md)
