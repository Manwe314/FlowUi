# FlowUi CMake settings

<!-- Generated from cmake/FlowUiFields.cmake with cmake -P cmake/FlowUiSettingsReference.cmake. -->

See the [integration guide](CMakeIntegration.md) for complete projects. Include
[`FlowUi.cmake`](cmake/FlowUi.cmake) and call these optional functions in the
directory that adds FlowUi, before `add_subdirectory`. A normal variable takes priority
over a cache entry, then a function argument, then the default. Each keyword maps to
`FLOWUI_<KEYWORD>`. For example, `-DFLOWUI_FSELI=OFF` overrides `flowui_configure(FSELI ON)`.

Use explicit `ON` or `OFF` for booleans. A `native` default is on outside the browser.
A `standalone-native` default is on only when configuring FlowUi itself for a native build.
Developer mode requires FSELI. Omit a setting to follow its default on each configure.

## `flowui_configure`

| Keyword | Values | Default | Effect |
|---|---|---|---|
| `BROWSER` | BOOL | `OFF` | Use the wasm32 Emscripten browser bundle. |
| `DEV_MODE` | BOOL | `OFF` | Compile developer tools and APIs. |
| `FSELI` | BOOL | `ON` | Expose the standard elements through the authoring header. |
| `ICON_MANAGER` | BOOL | `ON` | Enable the icon API and its rasterizer. |
| `RUNTIME_FONT_BAKING` | BOOL | `OFF` | Allow font atlas generation at runtime. |
| `BAKED_CHANGES` | BOOL | `native` | Compile saved UI edits from the application manifest. |
| `VIEWPORT_INTEROP` | BOOL | `native` | Permit native viewport extensions. |

## `flowui_configure_advanced`

| Keyword | Values | Default | Effect |
|---|---|---|---|
| `INSTALL` | BOOL | `standalone-native` | Generate SDK install and export rules. |
| `BUILD_FONT_BAKER` | BOOL | `standalone-native` | Build the offline font baker. |
| `BUILD_TESTS` | BOOL | `standalone-native` | Build the runtime verification suite. |
| `REQUIRE_VULKAN_TEST_DEVICE` | BOOL | `OFF` | Require a Vulkan device in integration tests. |
| `GLFW_SOURCE` | AUTO, SYSTEM, VENDORED | `AUTO` | Choose how to find GLFW. AUTO prefers populated vendor sources. |
| `AGENTIC_WORKFLOW` | BOOL | `OFF` | Build agentic services and tools. Requires developer mode. |
| `DEV_CAPTURE_CLAY` | BOOL | `DEV_MODE` | Capture Clay layout trees. Requires developer mode. |
| `DEV_TIMING_LEVEL` | 0, 1, 2, 3 | `2` | Maximum compiled developer timing detail. |
| `DEV_MEMORY_LEVEL` | 0, 1, 2, 3, 4 | `2` | Maximum compiled developer memory detail. |
| `DEV_ERROR_LEVEL` | 0, 1, 2, 3, 4 | `2` | Maximum compiled developer error detail. |
| `RESOURCE_SUBDIRECTORY` | DIRECTORY | `flowui` | Relative framework pack name. |
| `INSTALL_RESOURCE_DIRECTORY` | DIRECTORY | `derived` | Install destination. Defaults to the pack under bindir on Windows or datadir elsewhere. |
| `HOST_GLSLC` | PATH | `discovered` | Host glslc for cross builds. |
| `HOST_GLSLANG` | PATH | `discovered` | Host glslangValidator for cross builds. |
| `HOST_DEV_GENERATOR` | PATH | `discovered` | Prebuilt native generator for baked changes. |
| `HOST_CXX_COMPILER` | PATH | `discovered` | Host compiler for building the native generator. |
| `VERIFICATION_OUTPUT_DIRECTORY` | PATH | `suite` | Evidence directory for live agentic verification. |

## `flowui_configure_providers`

Each domain starts a block. Use `FLOWUI_PROVIDER_<DOMAIN>_<FIELD>` to set or
override any field individually. Each replacement needs `HEADER` and `TYPE`.
All domains accept `SOURCES`, `TARGETS` and `PACKAGES`. The table lists further
fields. The browser bundle owns execution, platform and rendering.

| Domain | Native | Browser | Also required | Also accepted |
|---|---|---|---|---|
| `ICON_RASTER` | PlutoSVG | PlutoSVG | — | — |
| `FONT_MSDF` | Artery | Artery | — | — |
| `TEXT_LAYOUT` | Basic | Basic | — | — |
| `TRANSLATORS` | none | none | — | — |
| `STORAGE` | FlowStorageSystem | FlowStorageSystem (deferred) | `REVISION`, `POLICY` | — |
| `EXECUTION` | Native blocking | Browser callbacks | `OPTIONS_HEADER`, `OPTIONS_TYPE`, `OPTIONS_REVISION`, `MODE`, `SOURCES`, `PUBLIC_HEADERS` | `PUBLIC_HEADER_BASE_DIR`, `PRIVATE_INCLUDE_DIRECTORIES` |
| `PLATFORM` | GLFW | DOM canvas | `OPTIONS_HEADER`, `OPTIONS_TYPE`, `OPTIONS_REVISION`, `REVISION`, `POLICY` | `PUBLIC_HEADERS`, `PUBLIC_HEADER_BASE_DIR` |
| `RENDERER` | Vulkan | WebGL 2 | `REVISION`, `POLICY`, `SERVICE_HEADER`, `RESOURCE_OPS_HEADER`, `FORWARD_HEADER`, `PLATFORM_BRIDGE_HEADER` | `PUBLIC_HEADERS`, `PUBLIC_HEADER_BASE_DIR`, `SHADER_DIRECTORY`, `SHADER_TARGET`, `SHADER_OUTPUTS` |

Register the public options header for both execution and platform. A shared
renderer file set may supply the platform options header. Generated shaders need
all three shader fields. Relative source and public paths use the directory
adding FlowUi, or the FlowUi root for a standalone build. A list override
replaces the full field. Quote semicolon-separated lists on the command line.

| Field | Values | Meaning |
|---|---|---|
| `HEADER` | HEADER | Provider or manifest include token. |
| `TYPE` | TYPE | Qualified C++ provider or manifest name. |
| `SOURCES` | PATHS | Implementation files compiled by FlowUi. |
| `TARGETS` | TARGETS | Existing CMake dependency targets. |
| `PACKAGES` | PACKAGES | Relocatable package names for installed dependencies. |
| `REVISION` | REVISION | Positive provider ABI revision. |
| `POLICY` | POLICY | Unsigned 32-bit operation mask. |
| `OPTIONS_HEADER` | HEADER | Public options include token. |
| `OPTIONS_TYPE` | TYPE | Qualified C++ options name. |
| `OPTIONS_REVISION` | REVISION | Positive options ABI revision. |
| `PUBLIC_HEADERS` | PATHS | Files to ship in the SDK, including selected public options headers. |
| `PUBLIC_HEADER_BASE_DIR` | PATH | Root of the public include tree. Defaults to the caller's include directory. |
| `MODE` | Blocking, CallbackDriven | Execution driver mode. |
| `PRIVATE_INCLUDE_DIRECTORIES` | PATHS | Private host include directories. |
| `SERVICE_HEADER` | HEADER | Renderer service include token. |
| `RESOURCE_OPS_HEADER` | HEADER | Renderer resource operations include token. |
| `FORWARD_HEADER` | HEADER | Renderer forward declarations include token. |
| `PLATFORM_BRIDGE_HEADER` | HEADER | Renderer platform bridge include token. |
| `SHADER_DIRECTORY` | PATH | Directory of renderer shader files. |
| `SHADER_TARGET` | TARGET | Existing producer target for generated shaders. |
| `SHADER_OUTPUTS` | OUTPUTS | Generated shader paths relative to SHADER_DIRECTORY or absolute. |

## Migration

Use a fresh build directory. Replace old cache entries and normal variables
with the following inputs. FlowUi ignores a parent's generic `AGENTIC_WORKFLOW`
and warns about the new name.

| Retired input | Replacement |
|---|---|
| `FLOW_UI_DEV_MODE` | `FLOWUI_DEV_MODE` |
| `COMPILE_FSELI` | `FLOWUI_FSELI` |
| `FLOWUI_INCLUDE_ICON_MANAGER` | `FLOWUI_ICON_MANAGER` |
| `FLOWUI_ENABLE_RUNTIME_FONT_BAKING` | `FLOWUI_RUNTIME_FONT_BAKING` |
| `FLOW_UI_ENABLE_BAKED_CHANGES` | `FLOWUI_BAKED_CHANGES` |
| `FLOWUI_PUBLIC_VULKAN_INTEROP` | `FLOWUI_VIEWPORT_INTEROP` |
| `FLOWUI_GLFW_PROVIDER` | `FLOWUI_GLFW_SOURCE` |
| `AGENTIC_WORKFLOW` | `FLOWUI_AGENTIC_WORKFLOW` |
| `FLOW_UI_DEV_CAPTURE_CLAY` | `FLOWUI_DEV_CAPTURE_CLAY` |
| `FLOWUI_ICON_RASTER_PROVIDER_HEADER` | `FLOWUI_PROVIDER_ICON_RASTER_HEADER` |
| `FLOWUI_ICON_RASTER_PROVIDER_TYPE` | `FLOWUI_PROVIDER_ICON_RASTER_TYPE` |
| `FLOWUI_FONT_MSDF_PROVIDER_HEADER` | `FLOWUI_PROVIDER_FONT_MSDF_HEADER` |
| `FLOWUI_FONT_MSDF_PROVIDER_TYPE` | `FLOWUI_PROVIDER_FONT_MSDF_TYPE` |
| `FLOWUI_TEXT_LAYOUT_PROVIDER_HEADER` | `FLOWUI_PROVIDER_TEXT_LAYOUT_HEADER` |
| `FLOWUI_TEXT_LAYOUT_PROVIDER_TYPE` | `FLOWUI_PROVIDER_TEXT_LAYOUT_TYPE` |
| `FLOWUI_ADDITIONAL_TRANSLATORS_HEADER` | `FLOWUI_PROVIDER_TRANSLATORS_HEADER` |
| `FLOWUI_ADDITIONAL_TRANSLATORS_TYPE` | `FLOWUI_PROVIDER_TRANSLATORS_TYPE` |
| `FLOWUI_STORAGE_SYSTEM_HEADER` | `FLOWUI_PROVIDER_STORAGE_HEADER` |
| `FLOWUI_STORAGE_SYSTEM_TYPE` | `FLOWUI_PROVIDER_STORAGE_TYPE` |
| `FLOWUI_STORAGE_REVISION` | `FLOWUI_PROVIDER_STORAGE_REVISION` |
| `FLOWUI_STORAGE_POLICY` | `FLOWUI_PROVIDER_STORAGE_POLICY` |
| `FLOWUI_EXECUTION_MANIFEST_HEADER` | `FLOWUI_PROVIDER_EXECUTION_HEADER` |
| `FLOWUI_EXECUTION_MANIFEST_TYPE` | `FLOWUI_PROVIDER_EXECUTION_TYPE` |
| `FLOWUI_EXECUTION_OPTIONS_HEADER` | `FLOWUI_PROVIDER_EXECUTION_OPTIONS_HEADER` |
| `FLOWUI_EXECUTION_OPTIONS_TYPE` | `FLOWUI_PROVIDER_EXECUTION_OPTIONS_TYPE` |
| `FLOWUI_EXECUTION_OPTIONS_REVISION` | `FLOWUI_PROVIDER_EXECUTION_OPTIONS_REVISION` |
| `FLOWUI_EXECUTION_MODE` | `FLOWUI_PROVIDER_EXECUTION_MODE` |
| `FLOWUI_PLATFORM_PROVIDER_HEADER` | `FLOWUI_PROVIDER_PLATFORM_HEADER` |
| `FLOWUI_PLATFORM_PROVIDER_TYPE` | `FLOWUI_PROVIDER_PLATFORM_TYPE` |
| `FLOWUI_PLATFORM_OPTIONS_HEADER` | `FLOWUI_PROVIDER_PLATFORM_OPTIONS_HEADER` |
| `FLOWUI_PLATFORM_OPTIONS_TYPE` | `FLOWUI_PROVIDER_PLATFORM_OPTIONS_TYPE` |
| `FLOWUI_PLATFORM_OPTIONS_REVISION` | `FLOWUI_PROVIDER_PLATFORM_OPTIONS_REVISION` |
| `FLOWUI_PLATFORM_REVISION` | `FLOWUI_PROVIDER_PLATFORM_REVISION` |
| `FLOWUI_PLATFORM_POLICY` | `FLOWUI_PROVIDER_PLATFORM_POLICY` |
| `FLOWUI_RENDERER_MANIFEST_HEADER` | `FLOWUI_PROVIDER_RENDERER_HEADER` |
| `FLOWUI_RENDERER_MANIFEST_TYPE` | `FLOWUI_PROVIDER_RENDERER_TYPE` |
| `FLOWUI_RENDERER_REVISION` | `FLOWUI_PROVIDER_RENDERER_REVISION` |
| `FLOWUI_RENDERER_POLICY` | `FLOWUI_PROVIDER_RENDERER_POLICY` |
| `FLOWUI_RENDERER_SERVICE_HEADER` | `FLOWUI_PROVIDER_RENDERER_SERVICE_HEADER` |
| `FLOWUI_RENDERER_RESOURCE_OPS_HEADER` | `FLOWUI_PROVIDER_RENDERER_RESOURCE_OPS_HEADER` |
| `FLOWUI_RENDERER_FORWARD_HEADER` | `FLOWUI_PROVIDER_RENDERER_FORWARD_HEADER` |
| `FLOWUI_RENDERER_PLATFORM_BRIDGE_HEADER` | `FLOWUI_PROVIDER_RENDERER_PLATFORM_BRIDGE_HEADER` |
