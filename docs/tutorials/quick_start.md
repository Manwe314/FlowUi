# FlowUi Quick Start

Create a C++23 application with a custom, stateful Flow element and a Vulkan-backed window. This example draws a rectangle that cycles through a palette when pressed. FlowUi supplies the startup font and shaders.

## Requirements and project layout

Use CMake 3.25 or newer, Ninja, a C++23 compiler, Vulkan development libraries, a supported window system, and a shader compiler (`glslc` or `glslangValidator`). FlowUi uses its vendored GLFW submodule when present; otherwise install a system `glfw3` package. See [portability](docs/portability.md) for supported dependency configurations.

```text
RainbowApp/
├── CMakeLists.txt
├── external/FlowUi/
├── include/application.hpp
└── src/main.cpp
```

From `RainbowApp`, clone FlowUi with its submodules and pin the revision you intend to build.

```sh
git clone --recurse-submodules https://github.com/Manwe314/FlowUi.git external/FlowUi
```

For an existing clone, update its submodules.

```sh
git -C external/FlowUi submodule update --init --recursive
```

## CMake configuration

Create `CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.25)
project(RainbowApp LANGUAGES CXX)

# Optional developer tools for inspection and editing.
include(external/FlowUi/cmake/FlowUi.cmake)
flowui_configure(DEV_MODE ON)
add_subdirectory(external/FlowUi)

add_executable(rainbow_app src/main.cpp)
target_include_directories(rainbow_app PRIVATE include)
target_link_libraries(rainbow_app PRIVATE FlowUi::FlowUi)
flowui_package_resources(rainbow_app)
```

The two lines for developer tools are optional. A local `-DFLOWUI_DEV_MODE=OFF` overrides the preference. See [portable builds](docs/portability.md) for SDKs, browser deployment and packaging.

The last line stages the framework files for the built executable. You can launch it from another working directory. To add your own assets, create `RainbowApp/assets` and replace that line with the following call.

```cmake
flowui_package_resources(rainbow_app ASSETS "${CMAKE_CURRENT_SOURCE_DIR}/assets")
```

Now give image, SVG and font registrations names relative to that directory, such as `images/hero.png` for `assets/images/hero.png`. The development build reads those files in place. To ship your application, follow the [installation examples](docs/portability.md) for a minimal application or an application with assets.

## Define a reusable element

Create `include/application.hpp`:

```cpp
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <FlowUi/Public/Core/BootStrap/Flow.hpp>
#include <devSystems/devTooling/schema/DevSchemaDescriptor.hpp>

namespace rainbow {

struct ButtonParameters {
    Clay_Sizing sizing{
        .width = CLAY_SIZING_FIXED(240.0f),
        .height = CLAY_SIZING_FIXED(120.0f),
    };
    float corner_radius = 12.0f;
};

struct ButtonState {
    std::uint8_t color_index = 0;
};

struct ButtonResources {
    std::array<Clay_Color, 7> colors{
        FlowUi::Flow_Color("#ff3b30ff"),
        FlowUi::Flow_Color("#ff9500ff"),
        FlowUi::Flow_Color("#ffcc00ff"),
        FlowUi::Flow_Color("#34c759ff"),
        FlowUi::Flow_Color("#007affff"),
        FlowUi::Flow_Color("#5856d6ff"),
        FlowUi::Flow_Color("#af52deff"),
    };
};

struct RainbowButton {
    using Parameters = ButtonParameters;
    using State = ButtonState;
    using Resources = ButtonResources;
    using BuildContext = FlowUi::ElementBuildContext<RainbowButton>;
    using InteractionContext = FlowUi::ElementInteractionContext<RainbowButton>;

    static constexpr auto definitionId = FlowUi::DefinitionID("rainbow.button");
    static constexpr std::string_view debugName = "Rainbow Button";

    static void onHovered(InteractionContext& context) {
        context.uiManager.requestCursor(FlowUi::CursorType::PointingHand);
    }

    static void onPressed(InteractionContext& context) {
        auto& state = context.state();
        state.color_index = static_cast<std::uint8_t>((state.color_index + 1u) % 7u);
    }

    static void buildElement(BuildContext& context) {
        const auto& resources = context.resources();
        const auto& state = context.state();
        const auto rootId = context.clayID();
        const auto& colors = resources.colors;
        Clay_ElementDeclaration root{};
        root.layout.sizing = context.params.sizing;
        root.backgroundColor = colors[state.color_index % colors.size()];
        root.cornerRadius = CLAY_CORNER_RADIUS(context.params.corner_radius);
        CLAY(rootId, root) {}
    }
};

inline constexpr RainbowButton kRainbowButton{};
static_assert(FlowUi::FlowElement<RainbowButton>);

FLOWUI_DEV_SCHEMA(
    ButtonParameters,
    FLOWUI_DEV_FIELD(ButtonParameters, sizing),
    FLOWUI_DEV_FIELD(ButtonParameters, corner_radius))

FLOWUI_DEV_SCHEMA(ButtonState, FLOWUI_DEV_FIELD(ButtonState, color_index))
FLOWUI_DEV_SCHEMA(ButtonResources, FLOWUI_DEV_FIELD(ButtonResources, colors))

} // namespace rainbow
```

A Flow element is an empty tag struct with a strong `definitionId` and static callbacks. Declare only the capabilities it needs. Parameters belong to one invocation, state belongs to the resolved window/instance, and resources are initialized lazily once per definition and application. `context.state()` and `context.resources()` access the app-owned runtime data. The tag itself stores neither state nor resources.

The builder invokes event callbacks using the previous completed interaction snapshot, then logic and drawing. `context.clayID()` bridges the instance's strong Flow identity to its Clay root. The root must use that identity for normal element interaction.

The schema macros describe values for the modern developer systems. They expand away when developer support is disabled; normal element behavior has no dependency on mutable registration or a separate developer runtime. See [Developer Systems](docs/tutorials/developer_mode.md) for constraints, explicit catalogues, overrides, and baking.

## Run the application

Create `src/main.cpp`:

```cpp
#include "application.hpp"

int main() {
    FlowUi::AppConfig configuration{};
    configuration.window.title = "RainbowApp";
    configuration.window.width = 800;
    configuration.window.height = 600;
#if FLOWUI_CONFIG_DEV_MODE
    configuration.dev.enabled = true;
#endif
    const auto outcome = FlowUi::run(configuration,
        [](FlowUi::AppService&, FlowUi::UiManager& ui) {
            ui.createElement(rainbow::kRainbowButton, "main/rainbow")
                .setParameters({.corner_radius = 18.0f})
                .draw();
        });
    if (std::holds_alternative<FlowUi::RunRejected>(outcome))
        return 1;
    if (const auto* completed = std::get_if<FlowUi::RunCompleted>(&outcome))
        return completed->terminalStatus ? 0 : 1;
    return 0;
}
```

The included native driver blocks until all windows and resources have retired. A rejection happens before startup. Check `RunCompleted::terminalStatus` for failures during startup, setup, building or cleanup. The browser driver or a custom callback host can return `RunAccepted` before the first turn and must keep dispatch and borrowed state alive through retirement. See [managed application API](docs/api/app.md) for shutdown and lifetime details.

## Handle public API results

Operations with a local recovery decision return `Result<T>` or `Status`. Check those results before dereferencing them. Builder operations, invocation-local state/resources, and ordinary action invocation propagate exceptions to the enclosing build/frame or caller boundary; they do not manufacture successful-looking empty values. Hybrid operations retain documented returned errors while allowing application or preparation exceptions to propagate. Existing `FlowUiError` values retain their code, detecting site, subject, auxiliary value, and native status. Allocation failures become `AllocationFailed`; otherwise unclassified callback or third-party exceptions become `ForeignExceptionObserved`.

| Operation | Checked result |
| --- | --- |
| `run(config, build[, setup])` | `RunResult` with a rejection, a completed status or an accepted session. |
| `app.fonts()` and other manager accessors | `Result<std::reference_wrapper<T>>`. Use `result->get()` after checking success. |
| `app.requestWindow(overrides, build)` | `Result<WindowId>` with the reserved identity. Wait for `app.hasWindow(id)` before querying live state. |
| `app.windowSize(id)` | Check success before inspecting the returned dimensions. |
| `app.setWindowTitle(id, title)` | `Status` for command acceptance. |
| `ui.createElement(...)` | `ElementBuilder<...>`. Construction and identity failures propagate to the enclosing frame. |
| `builder.draw()` | `void`. Failures propagate and mark the frame failed. |

Setup and builders receive a borrowed `AppService&` and can return `void` or `Status`. In a callback returning `Status`, access managers through their checked references.

```cpp
auto manager = app.fonts();
if (!manager)
    return FlowUi::unexpectedError(manager.error());
FlowUi::FontManager& fonts = manager->get();
```

A frame failure cancels the attempt. The runtime preserves the first UI helper error, including when a callback throws later.

## Configure, build and run

From the project directory, build and run the native example. Close the window to finish or check `app.requestStop()` to request a stop from code.

```sh
cmake -G Ninja -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --target rainbow_app -j
./build/rainbow_app
```

Press **Ctrl+Shift+D** to toggle the developer window when developer mode is enabled. To build the same element without developer support, use a separate build directory.

```sh
cmake -G Ninja -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DFLOWUI_DEV_MODE=OFF
cmake --build build-release --target rainbow_app -j
./build-release/rainbow_app
```

On Windows the executable is `rainbow_app.exe`.

Continue with [custom elements](docs/tutorials/custom_elements.md), [element identity and lifetime](docs/concepts/element_system.md), or [input fields and shortcuts](docs/tutorials/input_fields_and_shortcuts.md).
