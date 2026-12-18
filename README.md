# FlowUi

FlowUi is a C++23 Vulkan-first UI runtime built around:

- [Clay](https://github.com/nicbarker/clay) for layout and command generation
- Build-selected rendering with a default Vulkan provider
- A typed element system for reusable UI components

[Public headers](include/FlowUi/Public/) expose the API. [Private headers](include/FlowUi/Private/) hold implementation details and template support. Both trees separate `Core`, `Contracts` and `Providers`. Under `Core`, look in `BootStrap` for launch and configuration, `Runtime` for frame execution, `Service` for managers and [IDs](include/FlowUi/Public/Core/Service/identificationTypes/), and `UserInterface` for layout and elements. See the [repository layout](docs/internals/architecture.md#repository-layout) for the corresponding sources.

Include `<FlowUi.hpp>` for the application surface or `<FlowUi/Public/Core/BootStrap/Flow.hpp>` for complete authoring support.

## Overview

### What is FlowUi?

FlowUi is a runtime library for cross-platform desktop applications. At its core, FlowUi acts as a C++ wrapper around [Clay](https://github.com/nicbarker/clay), paired with a renderer selected for the whole library; [Vulkan](https://www.vulkan.org/) is the included default provider.

FlowUi also offers more than that minimal layer. With multiple managers, a custom element system, and developer tooling built around those systems, FlowUi aims to make low-level desktop application development faster to start and easier to iterate on.

### Why Use FlowUi?

For application runtimes, there are more mature, pluggable C++ libraries such as [Dear ImGui](https://github.com/ocornut/imgui).

There are also higher-abstraction libraries and tools for building desktop applications with less systems knowledge.

FlowUi is for the niche case where you want to grab a library, build and link it into an application, and immediately start writing app code while keeping low-level access, *crucially* with an [immediate-mode UI](https://en.wikipedia.org/wiki/Immediate_mode_(computer_graphics)).

But The biggest reason to use FlowUi is if you already want Clay as your layout library. Thinking about UI the way Clay encourages can be a powerful way to approach interface work. FlowUi is trying to support that workflow, not change it.

### Overview of FlowUi's functionality

- Custom element system built around Clay elements for fast, reusable functional blocks.
- Font manager for font registration and usage, with tooling to generate `.arfont` files.
- [Resource roots](docs/api/resources.md) for packaged application assets and independent project directories.
- Icon manager for dynamically sized SVG icons throughout an app.
- Image manager for loading and reusing `png` images.
- Input field manager for user text input, caret placement, and text state.
- Shortcut manager for setting up key chords for app-specific functionality.
- ViewPort manager for custom rendering tasks, such as rendering a 3D scene.
- UI manager for Clay/FlowUi integration and general UI needs.
- Dev and release modes. Dev mode includes tooling that makes design iteration simpler, while release mode stays minimal.

### External tools used by FlowUi

FlowUi uses:

- [msdf-atlas-gen](https://github.com/Chlumsky/msdf-atlas-gen) to make font atlases and then render text.
- [plutoSVG](https://github.com/sammycage/plutosvg) to manage SVG data and create textures.
- [stb_image.h](https://github.com/nothings/stb) for loading `png` files.
- [VMA](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) for Vulkan memory allocation.
- And, of course, [Clay](https://github.com/nicbarker/clay) for UI layout.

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

### Build a one-file application

With `main.cpp` beside your `CMakeLists.txt` and a recursive checkout in `external/FlowUi`, use the following project.

```cmake
cmake_minimum_required(VERSION 3.25)
project(Hello LANGUAGES CXX)

add_subdirectory(external/FlowUi)
add_executable(hello main.cpp)
target_link_libraries(hello PRIVATE FlowUi::FlowUi)
flowui_package_resources(hello)
```

For an installed native SDK, replace the `add_subdirectory` line with `find_package(FlowUi CONFIG REQUIRED)`. The target supplies the C++23 requirement, headers and link dependencies.

For a browser build from source, activate Emscripten and run `emcmake cmake -S . -B build-web -G Ninja -DFLOWUI_BROWSER=ON`, then `cmake --build build-web --target hello`. Open `build-web/hello.html` in a WebGL 2 browser. See [CMake integration and provider selection](CMakeIntegration.md) for the browser defaults and custom SVG example.

### Package native resources

After linking your executable to `FlowUi::FlowUi`, use `flowui_package_resources(my_app)` to stage the selected renderer's files and default Inter font. To use your own assets during development, use this form instead.

```cmake
flowui_package_resources(my_app ASSETS "${CMAKE_CURRENT_SOURCE_DIR}/assets")
```

Register `assets/images/hero.png` as `images/hero.png`. Relative image, SVG and explicit font paths now start at the declared directory. Without an application root, they keep their working-directory behavior. Your project installs its executable and assets. See [native packaging](docs/portability.md) for the corresponding `INSTALL` options and relocation examples.

### Start Using FlowUi

Start from a tagged release of FlowUi rather than an arbitrary commit:

- [Grab the latest release](https://github.com/manwe314/FlowUi/releases)
- Check the [changelog](CHANGELOG.md) for notes about the release you are using.
- Read the generated [Doxygen documentation](https://manwe314.github.io/FlowUi/).
- Use the [docs README](docs/README.md) as the main documentation jumping point. It is also the Doxygen main page and the index for the markdown docs in the [`docs/`](docs/) folder.

### Build Options

A native application needs no settings. To enable developer tools, put these lines before `add_subdirectory(external/FlowUi)` or configure with `-DFLOWUI_DEV_MODE=ON`.

```cmake
include(external/FlowUi/cmake/FlowUi.cmake)
flowui_configure(DEV_MODE ON)
```

The standard elements (`FLOWUI_FSELI`), icon manager, baked UI changes and native viewport interop are enabled by default on desktop. Runtime font baking is opt-in. Tests, the offline font baker and SDK installation default to on only for native standalone builds. `FLOWUI_GLFW_SOURCE=AUTO` prefers a populated GLFW submodule and otherwise looks for a system package.

See [all settings and defaults](docs/api/cmake-settings.md) and [CMake integration](CMakeIntegration.md) for provider selection, installed SDKs, browser builds and migration from earlier caches.
