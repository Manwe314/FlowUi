# Resources and portable builds

FlowUi uses CMake 3.25+ and C++23. Native builds default to Vulkan and GLFW. For wasm32 Emscripten, see [browser deployment](docs/portability.md#browser-deployment). Use a separate build directory for each compiler, target platform and architecture.

MSVC receives `/Zc:preprocessor`, `/bigobj`, and `/utf-8` through `FlowUi::FlowUi`, including installed consumers. Bundled font libraries follow `CMAKE_MSVC_RUNTIME_LIBRARY` with the dynamic CRT as the default.

## Native development and packaging

FlowUi stages a private pack containing `fonts/Inter.arfont` and the selected renderer's shaders. The default Vulkan renderer contributes six SPIR-V files. Your executable can also name an **application asset directory** for relative font, image and SVG registrations. The two locations have separate lookup rules.

Use [`flowui_package_resources`](cmake/FlowUiResources.cmake) once per executable after linking `FlowUi::FlowUi`. The helper works with `find_package(FlowUi CONFIG REQUIRED)` and `add_subdirectory(external/FlowUi)`. Embedded builds omit SDK install rules by default. To export an SDK too, use `flowui_configure_advanced(INSTALL ON)` before adding the subdirectory.

### Viewer with only the framework pack

```cmake
include(GNUInstallDirs)
find_package(FlowUi CONFIG REQUIRED)
add_executable(viewer main.cpp)
target_link_libraries(viewer PRIVATE FlowUi::FlowUi)
install(TARGETS viewer RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
flowui_package_resources(viewer INSTALL)
```

The application installs its executable. `INSTALL` adds deployment of the framework pack. Omit `INSTALL` for build-only staging. No application root is created in either case. With a custom executable destination, pass the same directory as `RUNTIME_DESTINATION` to the helper.

| Native target | Build-time pack | Default installed pack |
|---|---|---|
| Windows | Beside the executable in `flowui/` | `<runtime>/flowui/` |
| Unix, including macOS command-line apps | `../share/flowui/` from the executable directory | `<datadir>/flowui/` |
| macOS app bundle | `Contents/Resources/flowui/` | Same, inside the installed bundle |

On Windows the helper also copies CMake-known runtime DLL dependencies after linking. Deploy the application's required DLLs, Vulkan runtime and MSVC runtime according to your installer and target system.

### Studio with application assets

Here the source tree contains `external/assets/images/hero.png` and `external/assets/fonts/Body.arfont`. The application's own rule installs the contents of that directory, including only the files it chooses to ship. The trailing slash in `install(DIRECTORY ...)` avoids a second `assets` directory.

```cmake
include(GNUInstallDirs)
find_package(FlowUi CONFIG REQUIRED)
add_executable(studio main.cpp)
target_link_libraries(studio PRIVATE FlowUi::FlowUi)

set(applicationAssets "${CMAKE_CURRENT_SOURCE_DIR}/external/assets")
set(installedAssets "${CMAKE_INSTALL_DATADIR}/studio/assets")
install(TARGETS studio RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(DIRECTORY "${applicationAssets}/" DESTINATION "${installedAssets}"
        PATTERN "*.psd" EXCLUDE)
flowui_package_resources(studio
    ASSETS "${applicationAssets}"
    INSTALL ASSETS_DESTINATION "${installedAssets}"
    RUNTIME_DESTINATION "${CMAKE_INSTALL_BINDIR}")
```

* **Native development** — `ASSETS` must name an existing directory. The built executable reads it in place, so changing a file requires no relink or staging pass. For build-only use, keep just `ASSETS` and its argument.
* **Deployment** — With `INSTALL`, pair `ASSETS` with `ASSETS_DESTINATION`. The helper places the private pack under the installed asset directory and writes a deployment record. Reserve `flowui/` and the adjacent `flowui.flowui-files` and `flowui.flowui-copy.lock` for packaging. Changing `FLOWUI_RESOURCE_SUBDIRECTORY` when configuring FlowUi changes that reserved name.
* **Relocation** — Prefer prefix-relative destinations. Build first, then run `cmake --install build --prefix <prefix>`. A staging `DESTDIR` stays out of the record. An absolute assets destination pins those resources to that location when the executable moves.
* **macOS bundles** — For a `MACOSX_BUNDLE` target, stage your own assets inside `Contents/Resources/assets` using your bundle rules. Pass `INSTALL ASSETS_DESTINATION assets` with `ASSETS` and omit `RUNTIME_DESTINATION`. The helper stages the pack and record inside the bundle during the build. Finish staging before signing and install the whole bundle with `install(TARGETS studio BUNDLE DESTINATION .)`.

### Migrating file registrations

Without `ASSETS` or a manual application root, relative file registrations keep working-directory semantics. Supply renderer files through the `RENDERER` block’s shader fields. Handle bespoke copy destinations with application rules. Use [the CMake migration table](docs/api/cmake-settings.md#migration) to replace retired settings.

After declaring `external/assets`, use `images/hero.png` instead of `external/assets/images/hero.png`. For an existing `assets` directory the same change drops the `assets/` prefix. Register the file during application setup, checking both the manager borrow and the result.

```cpp
#include <FlowUi/Public/Core/Service/AppService.hpp>
#include <FlowUi/Public/Core/Service/managers/ImageManager.hpp>

[[nodiscard]] FlowUi::Result<bool> registerHero(FlowUi::AppService& app) noexcept {
    auto images = app.images();
    if (!images)
        return FlowUi::unexpectedError(images.error());
    return images->get().registerImage(FlowUi::ResourceKey{"hero"}, "images/hero.png");
}
```

Preserve filename case. Absolute filenames go directly to the file APIs. An empty startup face path or the inherited `assets/fonts/Inter.arfont` selects the framework default. Explicit `fonts/Inter.arfont` uses normal application file lookup. Nonempty `baked_data` takes precedence over the path. Missing individual fonts follow the configured default-font failure policy during startup.

## Native discovery and UTF-8

Studio's deployment record is `<actual executable filename>.flowui-roots`, including any configuration postfix and extension before the suffix. Look beside the executable or in `Contents/Resources` for a bundle. With the default Unix directories the installed record contains the following lines.

```text
assets=../share/studio/assets
flowui=../share/studio/assets/flowui
```

The development record points to the source assets and staged framework pack. Distribute the installed record with the executable. A conventional Viewer install needs no record. If the helper cannot rely on standard discovery, it writes a framework-only record.

Records are trusted UTF-8 deployment metadata up to 64 KiB. Each has one `flowui` entry and at most one `assets` entry. Paths are absolute or relative to the record's directory. A malformed record fails startup with `AssetPayloadInvalid`. Missing declared directories give `AssetNotFound`, and inaccessible directories or unreadable records give `AssetOpenFailed`. These errors use `ResourceLocate` with subject 1 for the record, 2 for the framework and 3 for application assets. Check that the installer shipped the record, since its absence enables conventional discovery.

1. Explicit `ResourceConfig::roots` override framework files in order. Relative override directories are resolved at startup.
2. With platform discovery enabled, a present record supplies the last framework directory. It excludes environment, platform and build fallbacks. Explicit `applicationRoot` overrides the record's `assets` entry. Only the winning application directory is checked. Application files never enter automatic framework search.
3. Without a record, platform discovery considers `FLOWUI_RESOURCE_ROOT`, executable and module locations and their ancestors, then system share locations on Unix. The build directory comes last when enabled. Setting `executable_directory` replaces the executable directory for probes and skips module lookup.
4. The running application keeps the prepared roots. A fresh launch discovers them again. A standalone `locate_resource` uses the supplied framework configuration, and an absolute filename bypasses discovery.

A host with its own installation layout can supply both roots before launch. The following function expects absolute native paths.

```cpp
void configureFiles(FlowUi::AppConfig& config, const std::filesystem::path& assets,
                    const std::filesystem::path& framework) {
    config.resources.applicationRoot = assets;
    config.resources.roots = {framework};
    config.resources.use_platform_defaults = false;
    config.resources.use_build_directory = false;
}
```

Use [`app.resources()` and `ResourceRoot`](docs/api/resources.md) for other application files and separate user projects. Store generated files and saves outside the installed package. Use `std::filesystem::path` for native filenames and `FlowUi::path_from_utf8` or `path_to_utf8` at text boundaries. The native image and SVG entry points are `register_image_file` and `register_file`. String-based entry points interpret filenames as UTF-8.

## SDK and renderer packaging

The SDK installs its pack at `FLOWUI_INSTALL_RESOURCE_DIRECTORY`, defaulting to `bin/flowui` on Windows and `share/flowui` elsewhere. Build and imported targets expose `FLOWUI_RESOURCE_DIRECTORY`, `FLOWUI_RESOURCE_SUBDIRECTORY`, the relative file list `FLOWUI_RESOURCE_FILES` and the inventory path `FLOWUI_RESOURCE_INVENTORY`. Evaluate configuration-dependent build paths at generation time. Keep the SDK, inventory and helper scripts together when moving an installation.

The [renderer block](cmake/FlowUi.cmake) accepts `SHADER_DIRECTORY` for source files, preserving nested names under `shaders/`. For generated files also specify an existing `SHADER_TARGET` and its `SHADER_OUTPUTS` under that directory. The producer must declare those files as outputs or byproducts. A renderer with built-in shaders may omit all three options. The pack carries the declared bytes unchanged.

Rebuild consumers against matching headers and libraries after the resource ABI change. For an application rollback restore the executable, library, deployment record, application assets and framework pack from the same release.

The command-line tools convert Windows wide arguments to UTF-8 and open input/output streams with native paths. Their Windows manifest requests UTF-8 for the remaining vendor font-export filename API; this requires Windows 10 version 1903 or newer. See Microsoft's [UTF-8 application code-page documentation](https://learn.microsoft.com/en-us/windows/apps/design/globalizing/use-utf8-code-page).

## Native shared libraries and cross-compilation

`-DBUILD_SHARED_LIBS=ON` builds a DLL/shared library. Windows uses automatic function exports plus explicit imports for Clay's public data. Link the exported CMake target so consumers receive the build definitions. Keep the same compiler ABI, architecture, library configuration, and compatible CRT across the application and FlowUi; this is a C++ API, not a stable cross-compiler binary ABI.

Cross-compilation uses a normal [CMake toolchain file](https://cmake.org/cmake/help/manual/cmake-toolchains.7.html):

```sh
cmake -S . -B build-target -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=/path/to/target-toolchain.cmake \
  -DFLOWUI_BUILD_TESTS=OFF -DFLOWUI_BUILD_FONT_BAKER=OFF
cmake --build build-target --target flowui
```

For the default native providers, supply target Vulkan and GLFW dependencies through the toolchain or sysroot. Shader compilers are discovered on the host, outside the target root; `FLOWUI_HOST_GLSLC` or `FLOWUI_HOST_GLSLANG` can select one explicitly. Baked-change generation builds a separate native host executable with Ninja. Override `FLOWUI_HOST_CXX_COMPILER` when needed, or supply an existing native executable with `FLOWUI_HOST_DEV_GENERATOR`. The generator can also be built independently from `tools/flowui-dev-generate`. Host generators are not installed as target executables. The optional font baker is a target executable; bake fonts in a native build before deploying when cross-compiling.

Windows diagnostic stacks use `CaptureStackBackTrace`. Linux and macOS retain unwind-based capture.

Vulkan checks [presentation support for the surface](src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.cpp) separately from [completion guarantees](include/FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp). An unsupported startup surface can return `WindowPresentationUnsupported`. When available, swapchain maintenance provides exact presentation-fence retirement. Otherwise [device selection](src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.cpp) can enable `PresentWait` if both present IDs and waits are supported. That mode waits on submitted IDs but cannot prove retirement for every rejected presentation. Offscreen rendering does not require window presentation.

## Browser deployment

Configure a fresh wasm32 build using the [browser bundle](cmake/FlowUiBrowser.cmake). It selects a callback driver, DOM canvas and WebGL 2 renderer. SDK installation, native viewport interop and shared libraries must stay off. Tests default to off. To include the smoke consumer, run these commands from the FlowUi repository.

```sh
emcmake cmake -S . -B build-web -G Ninja -DFLOWUI_BROWSER=ON -DFLOWUI_BUILD_TESTS=ON
cmake --build build-web --target flowui_browser_consumer
ctest --test-dir build-web -R '^flowui[.]runtime[.]browser$' --no-tests=error --output-on-failure
```

The [smoke test](tests/RuntimeVerification/BrowserSmoke.py) needs Python at configure time. It skips when Playwright or a Chromium browser is unavailable. Check the CTest result for a skip before relying on it.

For your own application, link `FlowUi::FlowUi` and call `flowui_package_resources(my_app ASSETS external/assets)` with the application asset directory. Emscripten embeds the framework pack at `/flowui` and nonempty application assets at `/assets`. Rebuild after adding, changing or removing assets so the page relinks. By default the helper creates a single HTML file using the [supplied shell](cmake/FlowUiBrowser.html). Setting an explicit target suffix makes the application responsible for its page and loader.

[Browser discovery](include/FlowUi/Private/Providers/resources/browser/BrowserResourceService.hpp) appends `/flowui` after explicit framework roots and adopts `/assets` when present and no application root is configured. Both defaults require `use_platform_defaults`. The browser ignores executable and build directory settings. Set the canvas size and [selector](include/FlowUi/Public/Providers/platform/browser/BrowserPlatformOptions.hpp) before launch. Keep the host dispatching callbacks until retirement.

## Resource provider boundary

Native disk and browser virtual filesystem providers use the same [public lookup calls](docs/api/resources.md). The renderer owns the shader format and the font decoder consumes baked bytes.

For in-tree provider work, see the private [resource contract](include/FlowUi/Private/Contracts/resources/ResourceServiceConcept.hpp) and [selection header](include/FlowUi/Private/Core/BootStrap/providerSelection/resources/ResourceServiceSelection.hpp). A replacement must provide immediate framework lookup, prepare a per-run layout after target binding and release it after the last consumer. The browser bundle and [deferred test service](tests/RuntimeVerification/Recording/CMakeLists.txt) select the service internally before configuration. The generated header shares that choice across translation units.

Immediate preparation returns `Status`. A deferred provider returns `Pending` on successive maintenance turns until it can commit a complete layout or return an error. Publish data before requesting a wake and disconnect publishers on cancellation. The [recording fixture](tests/cases/resources/DeferredService.hpp) exercises this lifecycle. The execution, platform and renderer contracts still determine which hosts can run the application.

## Validation

Build the test targets and run `ctest --test-dir build -R '^flowui[.]resources' --no-tests=error --output-on-failure` for the registered resource checks. The [pack fixtures](tests/RuntimeVerification/Resources/Pack) exercise renderer inventories and the [application packaging fixtures](tests/RuntimeVerification/Resources/Packaging) exercise build and installation layouts. The Python-driven checks require Python 3.

The `flowui_resource_checks` target builds the focused checks. Configure [Recording](tests/RuntimeVerification/Recording) separately with `-DRESOURCE_TEST_DEFER_PREPARATION=ON` to exercise pending operations. For the [Studio and Viewer applications](tests/RuntimeVerification/Resources/Consumer), configure with `-DRESOURCE_TEST_CONSUMPTION=Source` or `-DRESOURCE_TEST_CONSUMPTION=Installed` and point `CMAKE_PREFIX_PATH` at a moved SDK for installed mode. Linux file activity checks require `strace`.

The [verification runner](tests/ci/run.py) checks fresh CTest discovery and execution against the required cases for each configuration. Run these commands from the repository root with `SDK` pointing to a relocated installation.

```sh
python3 -B tests/ci/run.py run --profile recording-deferred-release
python3 -B tests/ci/run.py run --profile recording-font
python3 -B tests/ci/run.py run --profile resources-source
python3 -B tests/ci/run.py run --profile resources-installed --sdk "$SDK"
```

For a deployment test, install into a fresh prefix, move that prefix and launch from an unrelated working directory. The [managed consumer](tests/RuntimeVerification/InstalledConsumer/main.cpp) checks packaged resources and runtime startup. The `installed` and `installed-shared` profiles also exercise a save and restart on an isolated Linux display.
