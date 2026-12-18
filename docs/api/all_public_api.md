# Public API index

These references describe the current application-facing API, including overloads, constness, build gates, error contracts and lifetimes. The linked guides show how to check results and handle failures in context. Start with [result handling](docs/api/result_handling.md) for extracting `Result<std::reference_wrapper<T>>` into `T&` or `const T&`.

| Surface | Reference | Owning public header |
| --- | --- | --- |
| App ownership, windows, frames, manager access and service lifetimes | [App](docs/api/app.md) | [Run.hpp](include/FlowUi/Public/Core/BootStrap/Run.hpp), [AppService.hpp](include/FlowUi/Public/Core/Service/AppService.hpp), [element windows](include/FlowUi/Public/Core/Service/windows/ManagedElementWindows.hpp) |
| Compiled capabilities and observed renderer behavior | [Renderer diagnostics](docs/api/app.md#renderer-and-developer-access) | [RendererBuildInfo.hpp](include/FlowUi/Public/Core/BootStrap/RendererBuildInfo.hpp), [RendererDiagnostics.hpp](include/FlowUi/Public/Core/Service/RendererDiagnostics.hpp) |
| Native viewport ownership, dependencies and GPU retirement | [Viewports](docs/api/viewport_manager.md) | [NativeViewportResources.hpp](include/FlowUi/Public/Contracts/renderer/NativeViewportResources.hpp), [Vulkan NativeUse.hpp](include/FlowUi/Public/Providers/renderer/vulkan/NativeUse.hpp) |
| Developer services and snapshots | [Developer mode](docs/tutorials/developer_mode.md) | [DevApplication.hpp](include/devSystems/DevApplication.hpp) |
| Startup and operation configuration, capacities and build settings | [Configuration](docs/api/config.md), [field glossary](docs/api/configuration-glossary.md) | [configuration](include/FlowUi/Public/Core/BootStrap/configuration/) |
| Results, errors, identities, hashing and texture references | [Values and errors](docs/api/values.md), [handling results](docs/api/result_handling.md) | [errorManagement](include/FlowUi/Public/Core/Service/errorManagement/), [identificationTypes](include/FlowUi/Public/Core/Service/identificationTypes/), [TextureRef.hpp](include/FlowUi/Public/Core/Service/graphics/TextureRef.hpp) |
| Filesystem resources and default helpers | [Resources](docs/api/resources.md) | [Resources.hpp](include/FlowUi/Public/Core/Service/resources/Resources.hpp), [defaults](include/FlowUi/Public/Core/Service/defaults/) |
| Color parsing, ValueOrThrow and shared configuration values | [Configuration](docs/api/config.md), [result propagation](docs/api/result_handling.md#propagate-a-checked-result-with-valueorthrow) | [Color.hpp](include/FlowUi/Public/Core/Service/graphics/Color.hpp), [FlowUiTheme.hpp](include/FlowUi/Public/Core/Service/defaults/FlowUiTheme.hpp) |
| InputSink, translators, semantic events and key conversions | [Input translation](docs/api/input.md) | [InputTranslation.hpp](include/FlowUi/Public/Core/Runtime/input/InputTranslation.hpp) |
| Clay data, IDs, frame data and interaction snapshots | [UI manager](docs/api/ui_manager.md) | [UiManager.hpp](include/FlowUi/Public/Core/UserInterface/UiManager.hpp) |
| ElementManager, typed definitions, builders, contexts, state/resources and semantic parts | [Elements](docs/api/elements.md) | [ElementManager.hpp](include/FlowUi/Public/Core/Service/managers/ElementManager.hpp), [element contracts](include/FlowUi/Public/Contracts/elementSystem/), [builders](include/FlowUi/Public/Core/UserInterface/elementSystem/) |
| Actions, bindings, UI recipes, invocation, availability and typed results | [Actions](docs/api/action_manager.md) | [ActionManager.hpp](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp), [ActionTypes.hpp](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp) |
| Theme registration, variants, staged changes and FlowUiTheme factories | [Themes](docs/api/theme_manager.md) | [ThemeManager.hpp](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp) |
| Standard element resource constructors and slider visibility helpers | [Standard elements](docs/api/standard_elements.md) | [FSEL.hpp](include/FSEL.hpp) |
| Fonts, glyph metrics, atlas publication and Vulkan bindings | [Fonts](docs/api/font_manager.md) | [FontManager.hpp](include/FlowUi/Public/Core/Service/managers/FontManager.hpp) |
| Images and texture lookup | [Images](docs/api/image_manager.md) | [ImageManager.hpp](include/FlowUi/Public/Core/Service/managers/ImageManager.hpp) |
| SVG resources and icon atlas variants | [Icons](docs/api/icon_manager.md) | [IconManager.hpp](include/FlowUi/Public/Core/Service/managers/IconManager.hpp) |
| Text fields, transactions, views, focus, carets and selection | [Input fields](docs/api/input_field_manager.md) | [InputFieldManager.hpp](include/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp) |
| Shortcuts, scopes, dispatch and retained app actions | [Shortcuts](docs/api/shortcut_manager.md) | [ShortcutManager.hpp](include/FlowUi/Public/Core/Service/managers/ShortcutManager.hpp) |
| Popup measurement, placement, dismissal and stacking | [Popups](docs/api/popup_manager.md) | [PopupManager.hpp](include/FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp) |
| Offscreen targets, Vulkan callbacks and capture/target values | [Viewports](docs/api/viewport_manager.md) | [ViewPortManager.hpp](include/FlowUi/Public/Core/Service/managers/ViewPortManager.hpp) |

## Borrowing and frame boundaries

`AppService` manager getters return checked results and borrowed references. `UiManager::actions()` and `elements()` are direct borrowed references. Builders and fluent methods are direct authoring operations and can throw. Build elements inside the callback retained by [managed launch](docs/api/app.md). Managed dispatch cancels failed frames. Each manager retains its first error. `UiManager::frameStatus()` checks UI, input fields and popups in that order.

`UiManager::toClayString()` and `imageData(TextureRef)` return direct frame data and throw on operational failure. Typed viewport overloads of `imageData` are `noexcept`. Check the returned `Result<TextureRef*>` before using its frame-owned pointer. Root context `clayID()` is direct; named identity helpers remain checked. Use public `FlowUi::ValueOrThrow` for retained Results when the enclosing operation deliberately propagates failure. `FieldTextView` borrows field storage and is invalidated by mutation: `copy()` creates owned text, `contiguous()` can return no contiguous view, and `forEachChunk()` propagates visitor exceptions. Copying a texture reference or UI action never acquires its GPU resource or borrowed application data.

## Optional developer access

The [developer functions](include/devSystems/DevApplication.hpp) borrow the ready `AppService` and require `FLOWUI_CONFIG_DEV_MODE`. The run owns the services. `AppConfig::dev.enabled` controls the panel. Monitoring settings select capture detail within compiled limits. Agentic support additionally requires `FLOWUI_AGENTIC_WORKFLOW` at build time and explicit runtime opt-in. Internal storage, platform providers and backend helpers are implementation APIs.

See [developer workflow](docs/tutorials/developer_mode.md), [agentic workflow](docs/agentic-workflow.md), [frame lifecycle](docs/concepts/frame_lifecycle.md) and [manager ownership](docs/concepts/managers.md) for broader workflows.
