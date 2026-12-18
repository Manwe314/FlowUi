# Image Manager API

[Public declarations](include/FlowUi/Public/Core/Service/managers/ImageManager.hpp) · [TextureRef](include/FlowUi/Public/Core/Service/graphics/TextureRef.hpp)

All windows in a run share registered images. Registration decodes supported `stb_image` formats to straight RGBA8 sRGB and normalizes pixels for linear, premultiplied sampling. Registration queues an upload. Neither registration nor lookup waits for GPU completion. Built-in storage can bind the fallback texture while a generation is unavailable.

## Acquire the manager

Use the `AppService& app` supplied to setup or a builder. Check the `Result<std::reference_wrapper<T>>` before borrowing its target.

**Example:**

```cpp
auto result = app.images();
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
FlowUi::ImageManager& manager = result->get();
```

The examples use the borrowed `manager` on the owner thread during a ready callback. They throw `FlowUiException` on failure. A callback returning `Status` can instead return `FlowUi::unexpectedError(result.error())`. See [result handling](docs/api/result_handling.md).

Use an application-wide [ResourceKey](docs/api/values.md#resource-keys-and-capacity-target-ids) with domain `Image` or `Auto` and no explicit window.

For `Result<bool>`, `if (!result)` tests operational failure; `*result` is the separate operation outcome. Never treat a successful `false` as an error.

## Public API

The file examples assume `logo.png` is relative to the [application root](docs/api/resources.md) or, if unset, the working directory. If the root already points to `assets`, omit that prefix. Absolute paths are read directly.

### **registerImage**

#### `[[nodiscard]] Result<bool> registerImage(ResourceKey key, std::string_view filePath) noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity, `filePath` UTF-8 file path

Load an encoded image and publish its sampled texture. Success contains true for a new key or false when an existing image was replaced; false is a completed replacement, not an error.

The UTF-8 file path is consumed synchronously. Supported stb_image formats are decoded as RGBA8 sRGB. The replacement is prepared before publication; replaced generations retire after their recorded GPU uses.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"brand/logo"};
auto result = manager.registerImage(key, "logo.png");
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto inserted = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ImageManager.hpp).

### **register_image_file**

#### `[[nodiscard]] Result<bool> register_image_file(ResourceKey key, const std::filesystem::path& file_path) noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity, `file_path` native filesystem path

Load an encoded image from a native filesystem path. Success contains true for insertion or false for a completed replacement; inspect the Result separately from that bool.

Use this overload for native platform paths. Decoding/publication and lifetime rules match registerImage().

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"brand/logo"};
const std::filesystem::path assetPath{"logo.png"};
auto result = manager.register_image_file(key, assetPath);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto inserted = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ImageManager.hpp).

### **removeImage**

#### `[[nodiscard]] Result<bool> removeImage(ResourceKey key) noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity

Unregister an image and retire its texture generation. Success contains true if removed and false if no image was registered.

Previously acquired texture handles no longer identify a published generation; reacquire a texture after registering the key again. GPU resources retire after recorded uses finish.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"brand/logo"};
auto result = manager.removeImage(key);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto removed = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ImageManager.hpp).

### **contains**

#### `[[nodiscard]] Result<bool> contains(ResourceKey key) const noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity

Test whether an image key is registered. Success contains true when registered or false when absent; an invalid key or detached manager is an error.

No file loading, GPU work, or name interning is performed.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"brand/logo"};
auto result = manager.contains(key);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto registered = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ImageManager.hpp).

### **getTexture**

#### `[[nodiscard]] Result<TextureRef> getTexture(ResourceKey key) const noexcept`

- **Returns:** `Result<TextureRef>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity

Resolve an image key to a TextureRef value. A missing key is a successful unavailable reference with an invalid handle. MissingVisualPolicy::SkipVisual requests omission; the fallback policy requests the renderer fallback, and the missing-key diagnostic is reported once.

`TextureRef::sourceKey` stores a numeric selector. Development builds borrow the input spelling during lookup and retain a stable copy when available. The returned handle identifies a generation without owning its GPU resources. Reacquire the reference after replacement or removal. Adjust `fitMode` and `tintEnabled` for presentation and leave the handle, UVs and dimensions intact.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"brand/logo"};
auto result = manager.getTexture(key);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto texture = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ImageManager.hpp).

## Development inspection

Under `FLOWUI_CONFIG_DEV_MODE`, `devRevision()` tracks changes and `devImageCount()` returns the current registration count.

### **visitDevImages**

#### `Result<bool> visitDevImages(void* userData, DevImageVisitor visitor) const noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.

Observe development catalogue entries without invoking application operations. Success contains true after visiting the whole catalogue (including an empty catalogue), or false when a visitor stops or for a null visitor. A failed Result is an operational/callback error, not an incomplete-visit bool.

Development-only synchronous observation under FLOWUI_CONFIG_DEV_MODE. The example counts registrations with a readable diagnostic spelling. `completed` records whether the visit finished. Views and their text/pointers/handles are borrowed; copy needed values during the callback, do not mutate the catalogue while visiting, and do not retain callback arguments. Visitor exceptions are converted to FlowUiError. Earlier callback effects, including the counter, are not rolled back on failure.

**Example:**

```cpp
#if FLOWUI_CONFIG_DEV_MODE
std::size_t count = 0;
auto result = manager.visitDevImages(&count,
    [](void* target, const FlowUi::ImageManager::DevImageView& image) {
        auto& observedCount = *static_cast<std::size_t*>(target);
        if (!image.key.debugName.empty()) {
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

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ImageManager.hpp).
