# FlowUi {#mainpage}

FlowUi is a C++23 UI runtime with three main parts.

- [Clay](https://github.com/nicbarker/clay) for layout and command generation
- Build-selected rendering with a default Vulkan provider
- A typed element system for reusable UI components

[Public headers](include/FlowUi/Public/) expose the API. [Private headers](include/FlowUi/Private/) hold implementation details and template support. Both trees separate `Core`, `Contracts` and `Providers`. Under `Core`, look in `BootStrap` for launch and configuration, `Runtime` for frame execution, `Service` for managers and [IDs](include/FlowUi/Public/Core/Service/identificationTypes/), and `UserInterface` for layout and elements. See the [repository layout](docs/internals/architecture.md#repository-layout) for the corresponding sources.

## What is FlowUi?

FlowUi pairs [Clay](https://github.com/nicbarker/clay) with a renderer selected for the whole library. The default native build uses GLFW and [Vulkan](https://www.vulkan.org/). The [browser build](docs/portability.md) uses Emscripten, a DOM canvas and WebGL 2.

Describe each window in a build callback. FlowUi handles event delivery, frame scheduling and presentation. Share fonts, textures and action bindings across windows while keeping input and element state local to each window.

## How to Start Using FlowUi

For a guided setup, start with the [Quick Start tutorial](docs/tutorials/quick_start.md). A single-file application needs only the following layout.

```text
MyApp/
├── CMakeLists.txt
├── external/
│   └── FlowUi/
└── main.cpp
```

Clone FlowUi into `external/FlowUi` with its submodules.

```bash
git clone --recursive https://github.com/Manwe314/FlowUi.git external/FlowUi
```

Add FlowUi to your root `CMakeLists.txt`, link the app target and stage its resources.

```cmake
cmake_minimum_required(VERSION 3.25)
project(MyApp LANGUAGES CXX)

add_subdirectory(external/FlowUi)
add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE FlowUi::FlowUi)
flowui_package_resources(my_app)
```

Configure and build from the application root.

```bash
cmake -G Ninja -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
```

The [managed application example](docs/README.md#minimal-managed-application) below shows the entry point. The [quick start tutorial](docs/tutorials/quick_start.md) adds a stateful custom element.

## Build Options

The default native configuration works without extra FlowUi options. To enable developer tools, put these lines before `add_subdirectory(external/FlowUi)` or configure with `-DFLOWUI_DEV_MODE=ON`.

```cmake
include(external/FlowUi/cmake/FlowUi.cmake)
flowui_configure(DEV_MODE ON)
```

The standard elements (`FLOWUI_FSELI`), icon manager, baked UI changes and native viewport interop are enabled by default on desktop. Runtime font baking is opt-in. Tests, the offline font baker and SDK installation default to on only for native standalone builds. `FLOWUI_GLFW_SOURCE=AUTO` prefers a populated GLFW submodule and otherwise looks for a system package.

See [CMake settings](docs/api/cmake-settings.md) for provider selection and migration from earlier caches, and [portability](docs/portability.md) for installed SDKs and browser builds.

The default Vulkan renderer discovers Vulkan and looks for `glslc`, with `glslangValidator` as its shader-compiler fallback. The selected renderer and platform determine which dependencies are required.

## Minimal managed application

The native package owns the loop. Supply the builder once and inspect the [launch outcome](docs/api/app.md) after retirement.

```cpp
#include <FlowUi/Public/Core/BootStrap/Flow.hpp>

int main() {
    FlowUi::AppConfig config{};
    const auto result = FlowUi::run(config, [](FlowUi::AppService&, FlowUi::UiManager& ui) {
        Clay_ElementDeclaration panel{};
        panel.layout.sizing = {.width = CLAY_SIZING_GROW(0),
                               .height = CLAY_SIZING_GROW(0)};
        panel.backgroundColor = {9, 241, 222, 255};
        CLAY(ui.toClaySID("background"), panel) {}
    });
    if (std::holds_alternative<FlowUi::RunRejected>(result))
        return 1;
    if (const auto* completed = std::get_if<FlowUi::RunCompleted>(&result))
        return completed->terminalStatus ? 0 : 1;
    return 0; // A callback host continues dispatch after this entry point returns.
}
```

See the [multi-window example](example/main.cpp) for retained state and window requests. The native driver blocks until cleanup completes. With a callback driver, keep the host and borrowed application state alive through retirement.

## Core FlowUi Concepts

FlowUi manages event polling, frame admission, presentation and shutdown.

- **Clay owns layout.** FlowUi builds on Clay's immediate-mode layout model and compiles its output into semantic render packets for the selected renderer.
- **Launch once.** `FlowUi::run` retains configuration and callbacks for the selected driver. Setup and builders borrow `AppService` on the owner thread.
- **Each builder runs inside a frame.** Use its `UiManager&` to describe the UI. Core finishes or cancels the frame before another window can build.
- **Elements are typed.** Reusable UI uses empty tag structs satisfying `FlowElement`, with optional `Parameters`, `State`, and `Resources` aliases, a strong `definitionId`, and static callbacks.
- **Managers own specialized systems.** Fonts, images, icons, input fields, shortcuts, popups, viewports, and UI rendering have dedicated managers instead of one large global API.
- **Actions wire behavior once.** App actions select semantic app operations, while inline UI actions connect local element state without polling or callback modes.
- **Developer mode is opt-in.** `FLOWUI_DEV_MODE` compiles `devSystems`. Set `AppConfig::dev.enabled` to enable the panel. Monitoring levels and agentic capture have separate controls.
- **Viewports support common and native authoring.** Common commands are available for every renderer. `FLOWUI_VIEWPORT_INTEROP` permits a provider to expose its native extension. [Vulkan clients](docs/tutorials/viewports_vulkan_interop.md) link `FlowUi::VulkanInterop` and include its interop header.

## Documentation Map

### Tutorials

- [Quick Start](docs/tutorials/quick_start.md)
- [Custom Elements](docs/tutorials/custom_elements.md)
- [Fonts and Text](docs/tutorials/fonts_and_text.md)
- [Images, Icons, and Texture References](docs/tutorials/images_icons_textures.md)
- [Input Fields and Shortcuts](docs/tutorials/input_fields_and_shortcuts.md)
- [Viewports and Vulkan Interop](docs/tutorials/viewports_vulkan_interop.md)
- [Developer Mode](docs/tutorials/developer_mode.md)

### Concepts

- [Core Mental Model](docs/concepts/mental_model.md)
- [Frame Lifecycle](docs/concepts/frame_lifecycle.md)
- [Element System](docs/concepts/element_system.md)
- [Managers](docs/concepts/managers.md)

### API Markdown Index

- [All Public API](docs/api/all_public_api.md)
- [App API](docs/api/app.md)
- [Configuration API](docs/api/config.md)
- [Configuration glossary](docs/api/configuration-glossary.md)
- [CMake settings](docs/api/cmake-settings.md)
- [Identities, errors and results](docs/api/values.md)
- [Result handling](docs/api/result_handling.md)
- [Resources and defaults](docs/api/resources.md)
- [Input translation](docs/api/input.md)
- [Standard elements](docs/api/standard_elements.md)
- [Element API](docs/api/elements.md)
- [UI Manager API](docs/api/ui_manager.md)
- [Theme Manager API](docs/api/theme_manager.md)
- [Font Manager API](docs/api/font_manager.md)
- [Image Manager API](docs/api/image_manager.md)
- [Icon Manager API](docs/api/icon_manager.md)
- [Input Field Manager API](docs/api/input_field_manager.md)
- [Shortcut Manager API](docs/api/shortcut_manager.md)
- [Popup Manager API](docs/api/popup_manager.md)
- [Action Manager API](docs/api/action_manager.md)
- [Viewport Manager API](docs/api/viewport_manager.md)

### Public API

- @ref flowui_app "App and lifecycle"
- @ref flowui_config "Configuration structs and public value types"
- @ref flowui_element_system "Typed element system"
- @ref flowui_fsel "Standard elements"
- @ref flowui_action_manager "Action manager"
- @ref flowui_ui_manager "UI manager"
- @ref flowui_theme_manager "Theme manager"
- @ref flowui_font_manager "Font manager"
- @ref flowui_image_manager "Image manager"
- @ref flowui_icon_manager "Icon manager"
- @ref flowui_input_field_manager "Input field manager"
- @ref flowui_shortcut_manager "Shortcut manager"
- @ref flowui_popup_manager "Popup manager"
- @ref flowui_viewport_manager "Viewport manager"

### Internal and Backend Notes

- [Architecture](docs/internals/architecture.md)
- [Renderer provider contract](docs/internals/renderer_provider_contract.md)
- [UI Renderer](docs/internals/ui_renderer.md)
- [Developer Systems](docs/internals/dev_runtime.md)

### Deployment and verification

- [Resources and portability](docs/portability.md)
- [Agentic workflow](docs/agentic-workflow.md)
- [Verification suites](docs/agentic-verification.md)

## Documentation and generated evidence

Keep authored Markdown documentation and generated Doxygen output in `docs/`.
Store agentic screenshots, capture files, logs, coverage data and verification
matrices (including Markdown results) in `.flowui/agentic/`. See the
[verification guide](docs/agentic-verification.md) for collection and reproduction.
