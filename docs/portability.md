# Resources and portable builds

FlowUi uses CMake 3.25+, C++23, Vulkan and GLFW. MSVC receives `/Zc:preprocessor`, `/bigobj`, and `/utf-8` through `FlowUi::FlowUi`, including installed consumers. Bundled font libraries follow `CMAKE_MSVC_RUNTIME_LIBRARY`; the default is the dynamic CRT. Use a separate build directory for each compiler, target platform and architecture.

## Development and packaging

FlowUi stages a private pack containing `fonts/Inter.arfont` and the selected renderer's shaders. The default Vulkan renderer contributes six SPIR-V files. Your executable can also name an **application asset directory** for relative font, image and SVG registrations. The two locations have separate lookup rules.

Use [`flowui_package_resources`](cmake/FlowUiResources.cmake) once per executable after linking `FlowUi::FlowUi`. The helper works with `find_package(FlowUi CONFIG REQUIRED)` and `add_subdirectory(external/FlowUi)`. For an application-only install from source, set `FLOWUI_INSTALL` to `OFF` before adding the subdirectory to omit the SDK install rules.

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

* **Development** — `ASSETS` must name an existing directory. The built executable reads it in place, so changing a file requires no relink or staging pass. For build-only use, keep just `ASSETS` and its argument.
* **Deployment** — With `INSTALL`, pair `ASSETS` with `ASSETS_DESTINATION`. The helper places the private pack under the installed asset directory and writes a deployment record. Reserve `flowui/` and the adjacent `flowui.flowui-files` and `flowui.flowui-copy.lock` for packaging. Changing `FLOWUI_RESOURCE_SUBDIRECTORY` when configuring FlowUi changes that reserved name.
* **Relocation** — Prefer prefix-relative destinations. Build first, then run `cmake --install build --prefix <prefix>`. A staging `DESTDIR` stays out of the record. An absolute assets destination pins those resources to that location when the executable moves.
* **macOS bundles** — For a `MACOSX_BUNDLE` target, stage your own assets inside `Contents/Resources/assets` using your bundle rules. Pass `INSTALL ASSETS_DESTINATION assets` with `ASSETS` and omit `RUNTIME_DESTINATION`. The helper stages the pack and record inside the bundle during the build. Finish staging before signing and install the whole bundle with `install(TARGETS studio BUNDLE DESTINATION .)`.

### Migrating file registrations

Without `ASSETS` or a manual application root, relative file registrations keep working-directory semantics. The legacy `DESTINATION` and `EXTRA_DIRECTORY` options still stage and optionally merge files over the framework pack on build. They can be used together. They are incompatible with `ASSETS` and install options. A nonstandard legacy destination needs an appropriate runtime search root.

After declaring `external/assets`, use `images/hero.png` instead of `external/assets/images/hero.png`. For an existing `assets` directory the same change drops the `assets/` prefix. Register the file during application setup, checking both the manager borrow and the result.

```cpp
#include <FlowUi/Public/Core/application/AppService.hpp>
#include <FlowUi/Public/Core/managers/ImageManager.hpp>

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

[Renderer registration](cmake/FlowUiRenderer.cmake) accepts `SHADER_DIRECTORY` for source files, preserving nested names under `shaders/`. For generated files also specify an existing `SHADER_TARGET` and its `SHADER_OUTPUTS` under that directory. The producer must declare those files as outputs or byproducts. A renderer with built-in shaders may omit all three options. The pack carries the declared bytes unchanged.

Rebuild consumers against matching headers and libraries after the resource ABI change. For an application rollback restore the executable, library, deployment record, application assets and framework pack from the same release.

The command-line tools convert Windows wide arguments to UTF-8 and open input/output streams with native paths. Their Windows manifest requests UTF-8 for the remaining vendor font-export filename API; this requires Windows 10 version 1903 or newer. See Microsoft's [UTF-8 application code-page documentation](https://learn.microsoft.com/en-us/windows/apps/design/globalizing/use-utf8-code-page).

## Shared libraries and cross-compilation

`-DBUILD_SHARED_LIBS=ON` builds a DLL/shared library. Windows uses automatic function exports plus explicit imports for Clay's public data. Link the exported CMake target so consumers receive the build definitions. Keep the same compiler ABI, architecture, library configuration, and compatible CRT across the application and FlowUi; this is a C++ API, not a stable cross-compiler binary ABI.

Cross-compilation uses a normal [CMake toolchain file](https://cmake.org/cmake/help/manual/cmake-toolchains.7.html):

```sh
cmake -S . -B build-target -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=/path/to/target-toolchain.cmake \
  -DFLOWUI_BUILD_TESTS=OFF -DFLOWUI_BUILD_FONT_BAKER=OFF
cmake --build build-target --target flowui
```

Provide target Vulkan/GLFW dependencies through the toolchain/sysroot. Shader compilers are discovered on the host, outside the target root; `FLOWUI_HOST_GLSLC` or `FLOWUI_HOST_GLSLANG` can select one explicitly. Baked-change generation builds a separate native host executable with Ninja. Override `FLOWUI_HOST_CXX_COMPILER` when needed, or supply an existing native executable with `FLOWUI_HOST_DEV_GENERATOR`. The generator can also be built independently from `tools/flowui-dev-generate`. Host generators are not installed as target executables. The optional font baker is a target executable; bake fonts in a native build before deploying when cross-compiling.

Windows diagnostic stacks use `CaptureStackBackTrace`; Linux/macOS retain unwind-based capture. Vulkan window rendering requires the [swapchain-maintenance extensions](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_swapchain_maintenance1.html) and device feature for exact presentation-fence retirement, including rejected presentation requests. Devices with only present-ID waits return `WindowPresentationUnsupported`; headless/offscreen rendering remains independent. Window cleanup retains the element registry until its mutex guard is released, fixing the MSVC shutdown assertion caused by unlocking a destroyed mutex.

## Resource provider boundary

The shipped runtime supplies native discovery. A future host can expose packaged files through a mounted filesystem and keep the public calls unchanged. Prepare the mount before pre-run lookups. The renderer owns the shader format and the font decoder consumes baked bytes. The library currently ships no browser loader, filesystem provider or WebGPU renderer.

For in-tree provider work, see the private [resource contract](include/FlowUi/Private/Contracts/resources/ResourceServiceConcept.hpp) and [selection header](include/FlowUi/Private/Core/providerSelection/resources/ResourceServiceSelection.hpp). A replacement must provide immediate framework lookup, prepare a per-run layout after target binding and release it after the last consumer. Set the private `FLOWUI_RESOURCE_SERVICE_HEADER` and `FLOWUI_RESOURCE_SERVICE_TYPE` definitions consistently across translation units that see runtime state. Select the corresponding implementation sources for the target. These definitions are internal build inputs.

Immediate preparation returns `Status`. A deferred provider returns `Pending` on successive maintenance turns until it can commit a complete layout or return an error. Publish data before requesting a wake and disconnect publishers on cancellation. The [recording fixture](tests/RuntimeVerification/Resources/DeferredService.hpp) exercises this lifecycle. The execution, platform and renderer contracts still determine which hosts can run the application.

## Validation

Build the test targets and run `ctest --test-dir build -R '^flowui[.]resources' --output-on-failure` for the registered resource checks. The [pack fixtures](tests/RuntimeVerification/Resources/Pack) exercise renderer inventories and the [application packaging fixtures](tests/RuntimeVerification/Resources/Packaging) exercise build and installation layouts. The Python-driven checks require Python 3.

The `flowui_resource_checks` target builds the focused checks. Configure [Recording](tests/RuntimeVerification/Recording) separately with `-DRESOURCE_TEST_DEFER_PREPARATION=ON` to exercise pending operations. For the [Studio and Viewer applications](tests/RuntimeVerification/Resources/Consumer), configure with `-DRESOURCE_TEST_CONSUMPTION=Source` or `-DRESOURCE_TEST_CONSUMPTION=Installed` and point `CMAKE_PREFIX_PATH` at a moved SDK for installed mode. Linux file activity checks require `strace`.

After a full build, check the registered test names against a fresh CTest export. The [inventory check](tests/RuntimeVerification/Resources/Inventory.py) accepts `desktop`, `dev`, `record`, `wait`, `consumer` and `installed` profiles. For example, on a desktop build use the following commands.

```sh
evidence="$PWD/.flowui/agentic/verification/resource-manager/desktop"
mkdir -p "$evidence"
ctest --test-dir build --output-on-failure --no-tests=error --output-junit "$evidence/results.xml"
python3 tests/RuntimeVerification/Resources/Inventory.py desktop build "$evidence/results.xml"
```

For a deployment test, install into a fresh prefix, move that prefix, hide the source and build trees, then launch from an unrelated working directory. Confirm a known application asset, default Inter and the selected shaders all load. Exercise a missing file and a damaged deployment record separately. For a Vulkan smoke test, [PackageConsumer](tests/PackageConsumer) supports `--render` against an installed SDK. To test runtime font baking, build with that feature enabled, supply `fonts/runtime.ttf` in the consumer's pack and add `--runtime-font`.
