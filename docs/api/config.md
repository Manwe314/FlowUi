# Configuration API

See the [configuration glossary](docs/api/configuration-glossary.md) for member defaults, units, build conditions, capacity keys, and examples.

Configuration headers live under [FlowUi/Public/Core/BootStrap/configuration](include/FlowUi/Public/Core/BootStrap/configuration/). Include [AppConfig.hpp](include/FlowUi/Public/Core/BootStrap/configuration/AppConfig.hpp) for startup configuration, or the focused owner header for a leaf type. Cursor/frame-input values live in [InputTypes.hpp](include/FlowUi/Public/Core/Runtime/input/InputTypes.hpp); texture references and shared styling live in [TextureRef.hpp](include/FlowUi/Public/Core/Service/graphics/TextureRef.hpp) and [FlowUiTheme.hpp](include/FlowUi/Public/Core/Service/defaults/FlowUiTheme.hpp). Developer configuration stays under [devSystems](include/devSystems/DevConfig.hpp), and agentic configuration under [devAgenticWorkflow](include/devSystems/devAgenticWorkflow/AgenticTypes.hpp), with their existing namespaces and build gates.

## Enums

### **PresentMode**


#### `enum class PresentMode : std::uint8_t`

The renderer interprets `Fifo`, `Mailbox` or `Immediate` as a presentation preference. The Vulkan provider can fall back to FIFO when the requested swapchain mode is unavailable.

### **CursorMode**


#### `enum class CursorMode : uint8_t`

Native cursor visibility and capture mode. It controls whether the cursor is normal, hidden, or disabled/captured.

### **CursorType**


#### `enum class CursorType : uint8_t`

Cursor shape requested by UI code. UiManager cursor requests use these values before forwarding to the window backend.

### **DevShortcutTrigger**


#### `enum class DevShortcutTrigger : uint8_t`

Trigger mode used by the developer panel shortcut. It describes whether the chord fires on press, release, or while held.

### **TextureFitMode**


#### `enum class TextureFitMode : uint8_t`

Texture layout mode inside a target rectangle. It controls stretch, contain, cover, or source-size drawing behavior.

## Public Structs

### **WindowInputConfig**


#### `struct WindowInputConfig`

Configures low-level window input behavior. These settings are forwarded to the window backend during creation and runtime updates.

### **WindowConfig**


#### `struct WindowConfig`

Describes the native window created for the app. It owns initial size, title, resize/fullscreen behavior, high-DPI preference, and input defaults.

### **RendererConfig**


#### `struct RendererConfig`

Configures selected-renderer readiness, presentation, validation and frame scheduling through `AppConfig::renderer`. `ProviderDefault` selects the package's readiness model. A conflicting explicit model or an unsupported frame-slot count causes `RunRejected`. `VulkanConfig` remains a source type alias. These values are consumed during renderer initialization. Rendering uses a fixed sample count of one (x1); MSAA is not configurable.

### **InputManagerConfig**


#### `struct InputManagerConfig`

Configures caret and selection rendering for text input fields. It affects editing visuals, not low-level window input.

### **UiConfig**


#### `struct UiConfig`

Configures layout, text scaling, Clay memory, default font resources, and primitive anti-aliasing. Temporary UI storage is configured through `AppConfig::memoryCapacityProfile.storage.transientBytesPerFramePerWindow`. These values are consumed during app and UI manager initialization.

`primitive_antialiasing` controls the existing linear analytic coverage of solid primitives, borders, and image silhouettes. Defaults preserve the existing appearance. Set a finite positive `coverage_width_scale` to soften or sharpen coverage; setting `enabled = false` produces hard shape edges. The renderer derives the raster fringe from that width in framebuffer pixels. Glyph reconstruction, texture filtering, layout, hit testing, and strict scissor clipping retain their existing behavior.

Set these startup values before `run()`. Existing windows keep their copied settings.

```cpp
FlowUi::AppConfig config{};
config.ui.primitive_antialiasing.coverage_width_scale = 1.5f;
config.ui.primitive_antialiasing.enabled = true;
```

Invalid width values (zero, negative, infinity, or NaN) fail startup with `RendererConfigurationInvalid`, including when primitive AA is disabled.

### **IconManagerConfig**


#### `struct IconManagerConfig`

Configures SVG icon rasterization, atlas storage, and cache behavior. It controls atlas size, page count, raster-size reuse, and padding.

### **DevShortcutChord**


#### `struct DevShortcutChord`

Keyboard chord used by developer tooling. The default chord is intended to toggle the developer panel.

### **DevToolsConfig**


#### `struct DevToolsConfig`

`enabled` activates the developer panel. Configure monitoring levels, tooling capacities and the panel shortcut separately. These settings are used only when `FLOWUI_CONFIG_DEV_MODE` is compiled in. Durable developer changes use `.flowui/changes/active.flowchanges` through the modern bake pipeline.

### **AppConfig**


#### `struct AppConfig`

Top-level configuration for [managed launch](docs/api/app.md). The launch owns a snapshot of startup values, including `execution` and `platform`. The default native driver and GLFW have empty options. With `FLOWUI_BROWSER=ON` the built-in bundle selects browser callbacks, a canvas and deferred WebGL 2 startup. Set [platform.canvasSelector](include/FlowUi/Public/Providers/platform/browser/BrowserPlatformOptions.hpp) to target a different canvas than `#canvas`. Give the focusable canvas CSS dimensions before calling `run`. A custom host can use these fields for scheduling options and stable binding identities. Live targets are resolved when the window binds.

### Execution and platform packages

Application targets consume the generated build configuration. The browser bundle fixes execution, platform and renderer selection. To integrate another native driver, include [FlowUi.cmake](cmake/FlowUi.cmake) before adding the library and register exactly one driver with `flowui_configure_providers(EXECUTION ...)`. Supply `SOURCES` and `PUBLIC_HEADERS`. Override `PUBLIC_HEADER_BASE_DIR` if the headers live outside the default include tree. The selected options header belongs in that public set. Use `PRIVATE_INCLUDE_DIRECTORIES` for the manifest and host implementation. Supply existing dependency `TARGETS` and relocatable `PACKAGES` names when needed, including static link dependencies. Keep host SDK and runtime types out of public options.

Set both `FLOWUI_PROVIDER_EXECUTION_HEADER` and `FLOWUI_PROVIDER_EXECUTION_TYPE`, the analogous `FLOWUI_PROVIDER_EXECUTION_OPTIONS_HEADER` and `FLOWUI_PROVIDER_EXECUTION_OPTIONS_TYPE`, `FLOWUI_PROVIDER_EXECUTION_MODE` (`Blocking` or `CallbackDriven`) and a positive `FLOWUI_PROVIDER_EXECUTION_OPTIONS_REVISION`. Leaving all unset selects the included native driver. The [manifest contract](include/FlowUi/Private/Contracts/application/ExecutionManifestConcept.hpp) requires the selected options, exact validation, mode, revision and an owning driver. The host must continue maintenance through retirement, validate dispatch affinity and prevent inline startup during registration. Never pair an owner-loop-dependent blocking operation with a driver occupying that same loop.

For a custom platform, supply its provider and options header/type pairs, plus `FLOWUI_PROVIDER_PLATFORM_OPTIONS_REVISION`. Register the public options header in the `PLATFORM` block of [flowui_configure_providers](cmake/FlowUi.cmake), or with the combined renderer's file set. The platform validates options during cold preparation and owner affinity before any acquisition. A multiple-target platform must resolve each accepted window ID independently.

Each custom renderer, platform and storage system declares `FLOWUI_PROVIDER_<DOMAIN>_REVISION` for provider-specific ABI changes and `FLOWUI_PROVIDER_<DOMAIN>_POLICY` as a decimal policy word. The selectors define the bit assignments for [renderer](include/FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererServiceSelection.hpp), [platform](include/FlowUi/Private/Core/BootStrap/providerSelection/platform/PlatformProviderSelection.hpp) and [storage](include/FlowUi/Private/Core/BootStrap/providerSelection/storage/StorageSystemSelection.hpp). C++ checks the local declarations against each word independently. A true operation fact selects explicit pending or ready success. In a step result, default construction means pending. The renderer's terminal release path also requires a validated, move-only permit.

Configure the entire library and rebuild consumers after changing these settings. The ABI guard covers the execution selection, option identities and revisions, service contracts and policy, development profile and Result backend. Consumer overrides and mismatched launch symbols are rejected.

### **TextureRef**


#### `struct TextureRef`

Texture handle and render options returned by resource managers. Leave the handle, dimensions and UV coordinates intact. Application code can adjust `fitMode` and `tintEnabled`. Filtering comes from the logical texture's sampler.

### **FrameInput**


#### `struct FrameInput`

Normalized per-frame input snapshot consumed by managers and custom elements. It stores timing, pointer, scroll, key, modifier, and text input state.

## Public API

### **Flow_Color**

#### `template <std::size_t Size> [[nodiscard]] consteval Clay_Color Flow_Color(const char (&hexRgba)[Size]) noexcept`

- **Returns:** `Clay_Color` with RGBA components in the 0–255 range.
- **Arguments:** `hexRgba` literal in `#RRGGBB` or `#RRGGBBAA` form.

Decodes the literal during compilation. RGB receives opaque `ff` alpha; invalid literals are rejected during compilation.

**Example:**

```cpp
constexpr Clay_Color panelColor = FlowUi::Flow_Color("#20242cff");
constexpr Clay_Color opaquePanelColor = FlowUi::Flow_Color("#20242c");
```

See: [Owning header](include/FlowUi/Public/Core/Service/graphics/Color.hpp).

### **Flow_Color**

#### `[[nodiscard]] Result<Clay_Color> Flow_Color(std::string_view hexRgba) noexcept`

- **Returns:** Checked RGBA color, or `ColorInvalid` at `ColorParse`.
- **Arguments:** `hexRgba` runtime text in `#RRGGBB` or `#RRGGBBAA` form.

Use the runtime overload for configuration text. RGB receives opaque `ff` alpha, and components use Clay's 0–255 range.

**Example:**

```cpp
std::string_view setting = "#20242cff";
auto result = FlowUi::Flow_Color(setting);
if (!result)
    throw FlowUi::FlowUiException(result.error());
const Clay_Color color = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/graphics/Color.hpp).

## Shared values and configuration helpers

`TextureRef::fromStable()` stores an unresolved numeric selector without loading, validating or owning a texture. Development builds retain the diagnostic spelling at runtime. A constant-evaluated reference keeps the original view. [Values](docs/api/values.md) documents handles, packing, identity helpers and capacity ID functions. [Themes](docs/api/theme_manager.md) documents `FlowUiTheme::dark()` and `light()` and their token fields. This legacy theme uses normalized 0–1 color components, whereas `Flow_Color` and ordinary Clay color inputs use 0–255.

[Resources](docs/api/resources.md) documents all filesystem helpers and `defaults::missing_font`, `text_shortcuts`, `input_field_overlay_style`, `missing_texture`, and standard icon registration, with checked examples for every result. [Input](docs/api/input.md) covers sink initialization/emissions and translator composition. See the [configuration glossary](docs/api/configuration-glossary.md) for every startup/default field and operation setting.
