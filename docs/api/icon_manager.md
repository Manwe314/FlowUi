# Icon Manager API

[Public declarations](include/FlowUi/Public/Core/Service/managers/IconManager.hpp) · [Icon configuration](include/FlowUi/Public/Core/BootStrap/configuration/IconManagerConfig.hpp)

With `FLOWUI_ICON_MANAGER=ON`, registration parses SVG documents and preserves existing keys. The manager rasterizes artwork lazily at the rendered size. With support disabled, `AppService::icons()` is absent. The [compatibility type](include/FlowUi/Public/Core/Service/managers/IconManager.hpp) still declares registration, removal and lookup methods. Those return `UnsupportedBuildFeature`.

## Acquire the manager

Use the `AppService& app` supplied to setup or a builder. Check the `Result<std::reference_wrapper<T>>` before borrowing its target.

**Example:**

```cpp
#if FLOWUI_CONFIG_ICON_MANAGER
auto result = app.icons();
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
FlowUi::IconManager& manager = result->get();
auto found = manager.contains("status/check");
if (!found)
    throw FlowUi::FlowUiException(found.error());
const bool registered = *found;
#endif
```

Keep both acquisition and use inside the feature guard. The examples below assume icon support and use the borrowed `manager` on the owner thread during a ready callback. They throw `FlowUiException` on failure. A callback returning `Status` can instead return `FlowUi::unexpectedError(result.error())`. See [result handling](docs/api/result_handling.md).

Use an application-wide [ResourceKey](docs/api/values.md#resource-keys-and-capacity-target-ids) with domain `Icon` or `Auto` and no explicit window.

For `Result<bool>`, `if (!result)` tests operational failure; `*result` is the separate operation outcome. Never treat a successful `false` as an error.

Literal names convert to `ResourceKey` during compilation. Use `ResourceKey::fromName(runtimeName)` for runtime text. Keep its bytes alive and unchanged through the last use of any key that borrows them in a development build. Domain and window qualifiers do not change its numeric name token. Development builds retain registered spellings and capture the exact requested name on consuming misses.

## Public API

The file examples assume `icons/check.svg` is relative to the [application root](docs/api/resources.md) or, if unset, the working directory. If the root already points to `assets`, omit that prefix. Absolute paths are read directly.

### **registerSvg**

#### `[[nodiscard]] Result<bool> registerSvg(ResourceKey key, std::string_view svgSource) noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity, `svgSource` SVG markup read during this call

Parse and register SVG source for lazy rasterization. Success contains true for insertion or false when the key already exists; a duplicate preserves the original document. Invalid SVG is an error.

Source bytes are consumed/copied during registration; rasterization occurs later at rendered size and cached variants are reused.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"status/check"};
constexpr std::string_view svgSource = R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16"><path d="M2 8l4 4 8-8" fill="none" stroke="#fff"/></svg>)svg";
auto result = manager.registerSvg(key, svgSource);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto inserted = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/IconManager.hpp).

### **registerFromFile**

#### `[[nodiscard]] Result<bool> registerFromFile(ResourceKey key, std::string_view filePath) noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity, `filePath` UTF-8 file path

Read, parse, and register an SVG file from a UTF-8 path. Success contains true for insertion or false for an existing unchanged key. File/path/read/parse failures are errors.

The file path and bytes are consumed synchronously. Registration does not rasterize the SVG.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"status/check"};
auto result = manager.registerFromFile(key, "icons/check.svg");
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto inserted = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/IconManager.hpp).

### **register_file**

#### `[[nodiscard]] Result<bool> register_file(ResourceKey key, const std::filesystem::path& file_path) noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity, `file_path` native filesystem path

Read and register an SVG from a native filesystem path. Success contains true for insertion or false for an existing unchanged key. File/path/read/parse failures are errors.

Use native filesystem paths where platform path encoding matters; rasterization remains lazy.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"status/check"};
const std::filesystem::path assetPath{"icons/check.svg"};
auto result = manager.register_file(key, assetPath);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto inserted = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/IconManager.hpp).

### **remove**

#### `[[nodiscard]] Result<bool> remove(ResourceKey key) noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity

Remove an SVG document and retire its cached raster generations. Success contains true if removed and false if absent.

Previously returned request/cached texture generations are invalid after removal. Reacquire after registration; actual GPU allocations retire when recorded uses finish.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"status/check"};
auto result = manager.remove(key);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto removed = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/IconManager.hpp).

### **contains**

#### `[[nodiscard]] Result<bool> contains(ResourceKey key) const noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity

Test whether an SVG key is registered. Success contains true for a registered document or false for absence.

This does not trigger rasterization.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"status/check"};
auto result = manager.contains(key);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto registered = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/IconManager.hpp).

### **textureRef**

#### `[[nodiscard]] Result<TextureRef> textureRef(ResourceKey key) noexcept`

- **Returns:** `Result<TextureRef>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity

Resolve an SVG key to a request TextureRef for UI rendering. Missing keys return IconNotFound under IconGenerationFailurePolicy::FailRequest. Other policies successfully return an unavailable reference requesting a fallback or omission, with a once-per-key diagnostic.

This query can publish a request texture. Frame preparation rasterizes it for the rendered size. `sourceKey` carries the numeric selector and, when available, retained development spelling. Adjust `fitMode` and `tintEnabled` for presentation. Leave the handle and UVs intact and reacquire after removal.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"status/check"};
auto result = manager.textureRef(key);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto texture = *result;
```

## Checked development inspection examples

With `FLOWUI_CONFIG_DEV_MODE` enabled, use [devRevision(), devIconCount() and devAtlasCount()](include/FlowUi/Public/Core/Service/managers/IconManager.hpp) to track catalogue changes and size. Visitors receive borrowed views. Return `true` to continue or `false` to stop. Check the result before inspecting its completion flag.

### **visitDevIcons**

#### `Result<bool> visitDevIcons(void* userData, DevIconVisitor visitor) const noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.

Observe development catalogue entries without invoking application operations. Success contains true after visiting the whole catalogue (including an empty catalogue), or false when a visitor stops or for a detached manager or null visitor. A failed Result is an operational/callback error, not an incomplete-visit bool.

Development-only synchronous observation under FLOWUI_CONFIG_DEV_MODE. The example counts materialized raster rows (unrasterized SVG rows are excluded); completed is the separate successful bool payload. Views and their text/pointers/handles are borrowed; copy needed values during the callback, do not mutate the catalogue while visiting, and do not retain callback arguments. Visitor exceptions are converted to FlowUiError. Earlier callback effects, including the counter, are not rolled back on failure. With icon support disabled, this hook succeeds with true and makes no callbacks.

**Example:**

```cpp
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_ICON_MANAGER
std::size_t count = 0;
auto result = manager.visitDevIcons(&count,
    [](void* target, const FlowUi::IconManager::DevIconView& icon) {
        auto& observedCount = *static_cast<std::size_t*>(target);
        if (static_cast<bool>(icon.texture)) {
            ++observedCount;
        }
        return true;
    });
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const bool completed = *result;
#endif
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/IconManager.hpp).

### **visitDevAtlases**

#### `Result<bool> visitDevAtlases(void* userData, DevAtlasVisitor visitor) const noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.

Observe development catalogue entries without invoking application operations. Success contains true after visiting the whole catalogue (including an empty catalogue), or false when a visitor stops or for a detached manager or null visitor. A failed Result is an operational/callback error, not an incomplete-visit bool.

Development-only synchronous observation under FLOWUI_CONFIG_DEV_MODE. The example counts allocated nonempty atlas pages; completed is the separate successful bool payload. Views and their text/pointers/handles are borrowed; copy needed values during the callback, do not mutate the catalogue while visiting, and do not retain callback arguments. Visitor exceptions are converted to FlowUiError. Earlier callback effects, including the counter, are not rolled back on failure. With icon support disabled, this hook succeeds with true and makes no callbacks.

**Example:**

```cpp
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_ICON_MANAGER
std::size_t count = 0;
auto result = manager.visitDevAtlases(&count,
    [](void* target, const FlowUi::IconManager::DevAtlasView& page) {
        auto& observedCount = *static_cast<std::size_t*>(target);
        if (page.width != 0 && page.height != 0) {
            ++observedCount;
        }
        return true;
    });
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const bool completed = *result;
#endif
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/IconManager.hpp).

### **devRasterize**

#### `[[nodiscard]] Result<DevIconView> devRasterize(ResourceKey key, uint32_t width, uint32_t height) noexcept`

- **Returns:** `Result<DevIconView>`; check success before accessing the value; use `.error()` on failure.

Materialize or reuse one exact development SVG raster. A checked raster view, or initialization, IconRasterInvalid, IconNotFound, publication, allocation, or storage failure.

The key must name a registered SVG; width and height must be in [1, 512]. The example expects status/check to be registered. The returned DevIconView and texture identity are borrowed and invalidated by raster/document removal or manager destruction. newlyRasterized distinguishes a new cached raster from a reused one. No exception escapes. With icon support disabled, return UnsupportedBuildFeature.

**Example:**

```cpp
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_ICON_MANAGER
auto result = manager.devRasterize("status/check", 32, 32);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const bool newlyRasterized = result->newlyRasterized;
const auto retained = result->texture;
#endif
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/IconManager.hpp).

### **devRemoveRaster**

#### `[[nodiscard]] Result<bool> devRemoveRaster(TextureHandle texture) noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.

Retire only the exact development raster texture generation. Success contains true when a cached raster was removed or false when the texture did not match any cached raster; initialization/storage/allocation failures are errors.

The SVG registration remains. A removed raster can be regenerated by later UI usage or devRasterize(). Its previous borrowed texture identity must be discarded; backing allocations retire after their recorded uses. No exception escapes. With icon support disabled, return UnsupportedBuildFeature.

**Example:**

```cpp
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_ICON_MANAGER
auto result = manager.devRemoveRaster(raster);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto removed = *result;
#endif
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/IconManager.hpp).
