# Managed application API

Use `<FlowUi.hpp>` for launch and service declarations. Include `<FlowUi/Public/Core/BootStrap/Flow.hpp>` to build elements and use managers. [Run.hpp](include/FlowUi/Public/Core/BootStrap/Run.hpp), [RunResult.hpp](include/FlowUi/Public/Core/BootStrap/RunResult.hpp) and [AppService.hpp](include/FlowUi/Public/Core/Service/AppService.hpp) define the public contract.

## Launch once

`FlowUi::run(config, build)` and `FlowUi::run(config, build, setup)` return a `[[nodiscard]] RunResult` and are `noexcept`. Native packages with Vulkan also provide `FlowUi::vulkan::run(config, options, build)` and the variant with setup in [Configuration.hpp](include/FlowUi/Public/Providers/renderer/vulkan/Configuration.hpp). Typed startup options work with viewport interop enabled or disabled.

The builder receives `AppService&` and its window's `UiManager&`. Setup receives `AppService&` once after all startup resources are ready and before the first visible frame. Both can return `void` or `Status`. FlowUi copies eligible lvalues and moves rvalues, including move-only callables. Pass a move-only builder using `std::move`. The library translates exceptions from callback retention, setup and builds into checked errors. Constructing the arguments before the call remains the caller's responsibility.

```cpp
#include <FlowUi/Public/Core/BootStrap/Flow.hpp>
#include <optional>

struct Host {
    std::optional<FlowUi::RunSession> session;
    FlowUi::FlowUiError failure{};

    void launch(const FlowUi::AppConfig& config) {
        const auto result = FlowUi::run(config,
            [](FlowUi::AppService&, FlowUi::UiManager& ui) {
                Clay_ElementDeclaration panel{};
                panel.layout.sizing = {.width = CLAY_SIZING_GROW(0),
                                       .height = CLAY_SIZING_GROW(0)};
                panel.backgroundColor = {17, 26, 42, 255};
                CLAY(ui.toClaySID("main"), panel) {}
            },
            [](FlowUi::AppService& app) {
                return app.setWindowTitle(app.mainWindowId(), "Ready");
            });

        if (const auto* rejected = std::get_if<FlowUi::RunRejected>(&result)) {
            failure = rejected->error;
        } else if (const auto* completed = std::get_if<FlowUi::RunCompleted>(&result)) {
            if (!completed->terminalStatus)
                failure = completed->terminalStatus.error();
        } else {
            session.emplace(std::get<FlowUi::RunAccepted>(result).session);
        }
    }
};
```

| Outcome | Meaning |
| --- | --- |
| `RunRejected{error}` | Validation, ownership, retention or registration failed before acceptance. No setup ran. The failed attempt holds no admission. |
| `RunCompleted{terminalStatus}` | The blocking driver accepted and retired. Check the status even if setup never ran. Startup, setup and later failures can all appear here. |
| `RunAccepted{session}` | A callback host owns the cold runtime. The first turn occurs after return. Acceptance gives no readiness or terminal status. |

The supplied native driver blocks through retirement. The [browser driver](cmake/FlowUiBrowser.cmake) returns after registration and relies on subsequent browser callbacks. A custom execution package can also choose callback delivery. There is one admitted run per library instance, including through capture destruction. A new launch during a run returns a rejection and leaves the active run intact.

## Ownership and shutdown

Program configuration is copied during launch. The snapshot includes baked font bytes, resource paths, Vulkan extension strings and the exact development spelling of the default font key. `AppConfig::execution` and `AppConfig::platform` contain the selected packages' owned options. `RendererInitializationModel::ProviderDefault` chooses the registered model. An incompatible explicit model is rejected before startup.

Captured references, error observer contexts and output streams remain borrowed. Use a retained value or host-owned object for anything a callback, including a secondary builder, can access later. Keep host dispatch, code and storage alive until the host observes its terminal release notification. Without such a facility, retain the external state for the lifetime of the host. An error observer reports occurrences and cannot certify safe release. A returned `RunAccepted` never changes into another alternative.

* Check the `Status` from `app.requestStop()` in setup or a builder. A callback returning `Status` can simply `return app.requestStop();`. Setup can request stop before any visible builder runs. A stop during a frame cancels outstanding frame work at a safe checkpoint.
* Use `session.requestStop()` on the owner thread to request stop by the next turn. It returns `Status`. Repeated requests during the active run succeed. Off-thread calls return `WrongThread`. Calls on a detached generation from the owner return `AppUnavailable`.
* The handle is copyable and grants no service access. Dropping every copy lets the run continue. A session request cannot interrupt a running builder. Continue maintenance delivery through retirement, even for hidden windows. Disconnect outstanding callbacks and handles before unloading the module.

## Borrowing managers

Use `AppService` only during ready callbacks on the owner thread. The runtime keeps the service at a fixed address. Its manager accessors return `Result<std::reference_wrapper<T>>` with corresponding const overloads. Check the result before calling `get()`. The wrapper never extends the manager's lifetime.

| Accessor | Borrowed manager |
| --- | --- |
| `app.fonts()` | `FontManager` |
| `app.images()` | `ImageManager` |
| `app.themes()` | `ThemeManager` |
| `app.elements()` | `ElementManager` |
| `app.actions()` | `ActionManager` |
| `app.icons()` | `IconManager` only under `#if FLOWUI_CONFIG_ICON_MANAGER` |
| `app.shortcuts(window)` | Window-local `ShortcutManager` |
| `app.viewPorts(window)` | Window-local `ViewPortManager` |

```cpp
auto result = app.fonts();
if (!result)
    return FlowUi::unexpectedError(result.error());
FlowUi::FontManager& fonts = result->get();
```

For [application assets](docs/api/resources.md), `app.resources()` returns a checked borrow of the `const ResourceRoot`. Handle `ResourceNotFound` if the run has no application root.

Window-local managers expire with the window. Build UI only with the `UiManager&` supplied to that window's builder. Its temporary strings, image data and Clay state cannot cross a frame boundary. See [frame lifecycle](docs/concepts/frame_lifecycle.md).

## Window requests

`app.mainWindowId()` returns the main identity or `InvalidWindowId` after retirement. Check `app.supportsMultipleWindows()` before offering additional windows. Use `requestWindow(config, builder)` with a complete `WindowConfig` or a `WindowConfigOverrides` that inherits the main settings. The result is a reserved `WindowId`. `hasWindow(id)` becomes true only after successful publication. Setup can request a window, and the request queue processes it at a later maintenance point.

```cpp
const auto requested = app.requestWindow(
    FlowUi::WindowConfigOverrides{.title = "Details"},
    [](FlowUi::AppService&, FlowUi::UiManager& ui) {
        Clay_ElementDeclaration region{};
        region.backgroundColor = {48, 68, 100, 255};
        CLAY(ui.toClaySID("details"), region) {}
    });
if (!requested)
    return FlowUi::unexpectedError(requested.error());
```

The [managed element overloads](include/FlowUi/Public/Core/Service/windows/ManagedElementWindows.hpp) accept an element with default parameters, copied parameters, shared parameters or a retained configurator taking `ElementBuilder<Element>&` and `WindowId`. Keep borrowed configurator data alive through its final callback.

`requestWindowClose(id)` can cancel a reserved or partially built window. For a live window it requests orderly retirement. Interrupted construction keeps its resources until provider cancellation and rollback are safe. Closing the main window stops the application by default. Set `AppConfig::stopOnMainWindowClose` to false for independent main retirement.

## Window state and commands

Window queries return checked values. Test the result before using its payload, including when that payload is `bool`. Commands return `Status` for acceptance. A command accepted during a frame may take effect on a later poll. Observe the actual host state before deciding whether another change is needed.

| Call | Purpose |
| --- | --- |
| `windowOperationCapabilities(id)` | Query close, minimize, maximize/restore and fullscreen support. |
| `minimizeWindow(id)`, `toggleWindowMaximized(id)`, `toggleWindowFullscreen(id)` | Request a supported native operation once. |
| `setWindowTitle(id, title)` | Set a title. Deferred commands keep a copy. |
| `windowSize(id)`, `framebufferSize(id)` | Read width and height in screen coordinates or pixels. |
| `windowInputConfig(id)`, `setWindowInputConfig(id, config)` | Read or change that window's input settings. |
| `supportsRawMouseMotion(id)` | Query current device support. |
| `clipboardText(id)`, `setClipboardText(id, text)` | Synchronously read owned text or attempt a write. Handle denial before applying a cut. |

```cpp
auto capabilities = app.windowOperationCapabilities(window);
if (!capabilities)
    return FlowUi::unexpectedError(capabilities.error());
if (capabilities->maximize_restore)
    return app.toggleWindowMaximized(window);
return FlowUi::Status{};
```

## Renderer and developer access

Call [rendererBuildInformation()](include/FlowUi/Public/Core/BootStrap/RendererBuildInfo.hpp) before launch to inspect the linked provider and compiled capabilities. During a ready callback, check `app.rendererDiagnostics()` for a [snapshot of observed outcomes](include/FlowUi/Public/Core/Service/RendererDiagnostics.hpp). The snapshot combines reports across windows. Reads never reset the counters. A maximum submission serial cannot establish completion for a particular resource. Check the live window’s capabilities before requesting a window or viewport operation.

With `FLOWUI_CONFIG_DEV_MODE`, pass `app` to the [developer functions](include/devSystems/DevApplication.hpp) such as `FlowUi::devSystems::devMonitoring` and `FlowUi::devSystems::devTooling`. Check the returned results before borrowing the services. `agentic_workflow` also requires `FLOWUI_CONFIG_AGENTIC_WORKFLOW`.

`app.reportError(error)` routes an application occurrence to configured destinations. Reporting alone never stops a run. See [result handling](docs/api/result_handling.md), [the multi-window example](example/main.cpp) and [the quick start](docs/tutorials/quick_start.md).
