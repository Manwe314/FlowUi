# Font Manager API

[Public declarations](include/FlowUi/Public/Core/Service/managers/FontManager.hpp) · [Font values](include/FlowUi/Public/Core/Service/managers/types/FontTypes.hpp)

All windows in a run share fonts. Register families/faces during setup, then resolve `FontId` values for Clay text. The startup family is configured by `UiConfig::defaultFontFamily` and named by `UiConfig::defaultFontFamilyKey`. Additional source fonts require the configured runtime-baking build support; baked `.arfont` assets work without runtime baking. Family names and face IDs are separate identities.

## Acquire the manager

Use the `AppService& app` supplied to setup or a builder. Check the `Result<std::reference_wrapper<T>>` before borrowing its target.

**Example:**

```cpp
auto result = app.fonts();
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
FlowUi::FontManager& manager = result->get();
```

The examples use the borrowed `manager` on the owner thread during a ready callback. They throw `FlowUiException` on failure. A callback returning `Status` can instead return `FlowUi::unexpectedError(result.error())`. See [result handling](docs/api/result_handling.md).

Use an application-wide [ResourceKey](docs/api/values.md#resource-keys-and-capacity-target-ids) with domain `Font` or `Auto` and no explicit window.

For `Result<bool>`, `if (!result)` tests operational failure; `*result` is the separate operation outcome. Never treat a successful `false` as an error.

Literal names convert to `ResourceKey` during compilation. Use `ResourceKey::fromName(runtimeName)` for runtime text. Keep its bytes alive and unchanged through the last use of any key that borrows them in a development build. Domain and window qualifiers do not change its numeric name token. Development builds retain registered spellings and capture the exact requested name on consuming misses.

## Value helpers: FontVariantData

### **kerningKey**

#### `[[nodiscard]] static constexpr uint64_t kerningKey(uint32_t leftCodepoint, uint32_t rightCodepoint) noexcept`

- **Returns:** `uint64_t`
- **Arguments:** `leftCodepoint` left Unicode codepoint, `rightCodepoint` right Unicode codepoint

Pack two codepoints into the kerning-table key. The left codepoint occupies the high 32 bits and the right occupies the low 32 bits.

This constexpr/noexcept helper does not validate Unicode scalar values.

**Example:**

```cpp
const auto kerningKey = FlowUi::Font::FontVariantData::kerningKey(static_cast<uint32_t>(U'A'), static_cast<uint32_t>(U'V'));
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/FontTypes.hpp).

### **kerningAdvance**

#### `[[nodiscard]] float kerningAdvance(uint32_t leftCodepoint, uint32_t rightCodepoint) const noexcept`

- **Returns:** `float`
- **Arguments:** `leftCodepoint` left Unicode codepoint, `rightCodepoint` right Unicode codepoint

Read the stored horizontal kerning adjustment. Returns zero when the codepoint pair is absent.

The adjustment is in this variant's metric units; this lookup neither scales nor synthesizes kerning.

**Example:**

```cpp
const auto advance = value.kerningAdvance(static_cast<uint32_t>(U'A'), static_cast<uint32_t>(U'V'));
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/FontTypes.hpp).

## Value helpers: FontFaceData

### **defaultVariant**

#### `[[nodiscard]] const FontVariantData* defaultVariant() const noexcept`

- **Returns:** `const FontVariantData*`
- **Arguments:** none.

Borrow the selected variant of a font face. Returns nullptr when the variant list is empty or defaultVariantIndex is out of bounds.

The pointer is invalidated by mutation/destruction of the variants or by invalidation of the containing borrowed face.

**Example:**

```cpp
const auto variant = value.defaultVariant();
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/FontTypes.hpp).

## Public API

The file examples assume `fonts/Inter.arfont` is available under the [application root](docs/api/resources.md) or, if unset, the working directory. Supply the file there for direct registration. Startup can load the framework fallback independently.

### **createFamily**

#### `[[nodiscard]] Result<FontFamilyId> createFamily(ResourceKey key, const FontFamilyCreateInfo& createInfo) noexcept`

- **Returns:** `Result<FontFamilyId>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity, `createInfo` family or target configuration

Create a font family and synchronously load its initial faces. The value is the stable family ID. Duplicate names are FontFamilyAlreadyExists errors. A failed family registration rolls back the candidate family and faces.

Faces accept baked .arfont assets or borrowed baked_data; source-font baking depends on FLOWUI_RUNTIME_FONT_BAKING. Borrowed bytes are consumed during this call. Family and face IDs remain valid for this manager's lifetime.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"Body"};
FlowUi::FontFamilyCreateInfo createInfo{
    .faces = {FlowUi::FontFaceCreateInfo{.path = "fonts/Inter.arfont"}}
};
auto result = manager.createFamily(key, createInfo);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto familyId = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/FontManager.hpp).

### **getFamilyId**

#### `[[nodiscard]] Result<FontFamilyId> getFamilyId(ResourceKey key) const noexcept`

- **Returns:** `Result<FontFamilyId>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity

Look up a family ID without loading a font. A missing family is a successful std::numeric_limits<FontFamilyId>::max() value, not an error.

Numeric family lookup validates the resource domain and app scope.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"Body"};
auto result = manager.getFamilyId(key);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto familyId = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/FontManager.hpp).

### **addFamilyFace**

#### `[[nodiscard]] Result<FontId> addFamilyFace(FontFamilyId familyId, const FontFaceCreateInfo& createInfo) noexcept`

- **Returns:** `Result<FontId>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `familyId` registered font-family identity, `createInfo` family or target configuration

Synchronously load and append a face to an existing family. The value is a concrete FontId; a missing family is FontFamilyNotFound.

The manager owns loaded bytes. FontFaceCreateInfo::baked_data is borrowed only for this call; adding faces can invalidate previously borrowed FontFaceData pointers.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
FlowUi::FontFaceCreateInfo face{};
face.path = "fonts/Inter.arfont";
auto result = manager.addFamilyFace(familyId, face);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto fontId = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/FontManager.hpp).

### **addFamilyFace**

#### `[[nodiscard]] Result<FontId> addFamilyFace(ResourceKey key, const FontFaceCreateInfo& createInfo) noexcept`

- **Returns:** `Result<FontId>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity, `createInfo` family or target configuration

Synchronously load and append a face to an existing family. The value is a concrete FontId; a missing family is FontFamilyNotFound.

The manager owns loaded bytes. FontFaceCreateInfo::baked_data is borrowed only for this call; adding faces can invalidate previously borrowed FontFaceData pointers.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"Body"};
FlowUi::FontFaceCreateInfo face{};
face.path = "fonts/Inter.arfont";
auto result = manager.addFamilyFace(key, face);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto fontId = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/FontManager.hpp).

### **resolveFont**

#### `[[nodiscard]] Result<FontId> resolveFont(FontFamilyId familyId, uint32_t weight = 400, FontStyle style = FontStyle::Normal) const noexcept`

- **Returns:** `Result<FontId>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `familyId` registered font-family identity, `weight` requested font weight, `style` requested face style

Select a registered face for a family, weight, and style. Success contains the nearest weight within the requested style (first registered face wins ties); if that style is absent, the first family face is used. A missing or empty family successfully resolves to fallback FontId 0.

Defaults are weight 400 and FontStyle::Normal. This query does not load or bake fonts.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
auto result = manager.resolveFont(familyId, 400, FlowUi::FontStyle::Normal);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto fontId = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/FontManager.hpp).

### **resolveFont**

#### `[[nodiscard]] Result<FontId> resolveFont(ResourceKey key, uint32_t weight = 400, FontStyle style = FontStyle::Normal) const noexcept`

- **Returns:** `Result<FontId>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `key` logical resource identity, `weight` requested font weight, `style` requested face style

Select a registered face for a family, weight, and style. Success contains the nearest weight within the requested style (first registered face wins ties); if that style is absent, the first family face is used. A missing or empty family successfully resolves to fallback FontId 0.

Defaults are weight 400 and FontStyle::Normal. This query does not load or bake fonts.

Recoverable initialization, validation, allocation, and storage failures are returned as FlowUiError; no exception escapes this noexcept operation.

**Example:**

```cpp
const FlowUi::ResourceKey key{"Body"};
auto result = manager.resolveFont(key, 400, FlowUi::FontStyle::Normal);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto fontId = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/FontManager.hpp).

### **getFontById**

#### `[[nodiscard]] const FlowUi::Font::FontFaceData* getFontById(FontId fontId) const noexcept`

- **Returns:** `const FlowUi::Font::FontFaceData*`
- **Arguments:** `fontId` registered font-face identity

Borrow a loaded face and its metrics. Returns nullptr when the concrete ID is unknown, including on a detached manager.

Additional font registrations can reallocate face storage and invalidate the pointer. Reacquire it after loading fonts; do not retain it beyond the manager.

**Example:**

```cpp
const auto face = manager.getFontById(fontId);
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/FontManager.hpp).

### **glyphCatalogue and managedGlyph**

#### `[[nodiscard]] Result<std::vector<ManagedGlyphMetrics>> glyphCatalogue(FontId fontId) const noexcept`

#### `[[nodiscard]] Result<ManagedGlyphMetrics> managedGlyph(FontId fontId, uint32_t catalogueIndex) const noexcept`

`glyphCatalogue` copies the default variant's metrics into an owned vector, which can be empty. `managedGlyph` copies one entry by its zero-based position in that catalogue. Use the returned `reference.face` and `reference.catalogueIndex` together. Unicode codepoints and the original font's glyph numbers have different meanings. Keeping the measurements does not keep a face or its atlas alive. Reacquire the reference after face generation or metrics revision changes.

Both calls report `ObjectNotInitialized` for a detached manager, `ResourceNotFound` for an absent face and `ResourceHandleInvalid` for an invalid default variant. `managedGlyph` also reports `ResourceHandleInvalid` for an out-of-range index. Allocating the catalogue can fail. The fallback face has ID zero.

```cpp
auto glyphs = manager.glyphCatalogue(FlowUi::FontId{0});
if (!glyphs)
    throw FlowUi::FlowUiException(glyphs.error());
if (!glyphs->empty()) {
    const auto first = glyphs->front().reference;
    auto current = manager.managedGlyph(first.face, first.catalogueIndex);
    if (!current)
        throw FlowUi::FlowUiException(current.error());
}
```

### **getAtlasResource**

#### `[[nodiscard]] Result<Font::AtlasPublication> getAtlasResource() const noexcept`

Read an [atlas publication](include/FlowUi/Public/Core/Service/managers/types/FontTypes.hpp) by value on any renderer. A detached manager returns `ObjectNotInitialized`. The snapshot reports `width` and `height` in pixels, `layersUsed`, `layersCapacity` and `bindingRevision`. It contains no native handles.

```cpp
auto result = manager.getAtlasResource();
if (!result)
    throw FlowUi::FlowUiException(result.error());
const FlowUi::Font::AtlasPublication snapshot = *result;
```

## Font resource values

`FontFaceCreateInfo` owns its path and name. Nonempty `baked_data` takes precedence over the path. Direct registration borrows those bytes until the call returns. For `UiConfig::defaultFontFamily`, `run()` snapshots the bytes before returning, even when the host starts the application later. Defaults are 18 px, weight 400 and normal style. `FontFamilyCreateInfo` defaults to one `assets/fonts/Inter.arfont` face. Pass the family key separately to `createFamily(key, descriptor)`. `UiConfig::defaultFontFamilyKey` defaults to `"Default"`.

`Font::FontFaceData` contains face metadata, variants and atlas placement. `Font::FontVariantData` holds metrics, glyphs, Unicode lookup and kerning. `Font::GlyphData` stores codepoint, plane and image bounds, source image index and advances. Access through `getFontById` is read-only and borrowed.

## Vulkan atlas bindings

Include [FontAtlas.hpp](include/FlowUi/Public/Providers/renderer/vulkan/FontAtlas.hpp) at file scope after the FlowUi build configuration. The header requires the Vulkan renderer. In a ready callback, pass the borrowed `FontManager` to `FlowUi::vulkan::fontAtlasResource`. A detached manager fails. Before publication even a successful result can contain null handles.

```cpp
#if FLOWUI_CONFIG_RENDERER_VULKAN
#include <FlowUi/Public/Providers/renderer/vulkan/FontAtlas.hpp>
#endif
```

```cpp
#if FLOWUI_CONFIG_RENDERER_VULKAN
auto result = FlowUi::vulkan::fontAtlasResource(manager);
if (!result)
    throw FlowUi::FlowUiException(result.error());
const FlowUi::Font::AtlasArrayResource atlas = *result;
if (atlas.view != VK_NULL_HANDLE && atlas.sampler != VK_NULL_HANDLE) {
    VkDescriptorImageInfo descriptor{};
    descriptor.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    descriptor.imageView = atlas.view;
    descriptor.sampler = atlas.sampler;
}
#endif
```

The bundle adds a borrowed `image`, `view` and `sampler` to the publication facts. The reserved `allocation` field stays null. FlowUi owns these resources. Reacquire the bundle and refresh descriptors when `bindingRevision` changes. Finish using the handles before the service retires.

## Checked development inspection examples

With `FLOWUI_CONFIG_DEV_MODE` enabled, [FontManager](include/FlowUi/Public/Core/Service/managers/FontManager.hpp) exposes `devRevision()` and `devFontCount()` for tracking catalogue changes. `devAtlas()` returns dimensions, layer counts and a borrowed first-layer preview. `dev_atlas_layers()` borrows the contiguous layer previews. Reacquire previews after publication changes.

### **visitDevFonts**

#### `Result<bool> visitDevFonts(void* userData, DevFontVisitor visitor) const noexcept`

- **Returns:** `Result<bool>`; check success before accessing the value; use `.error()` on failure.

Observe development catalogue entries without invoking application operations. Success contains true after visiting the whole catalogue (including an empty catalogue), or false when a visitor stops or for a detached manager or null visitor. A failed Result is an operational/callback error, not an incomplete-visit bool.

Development-only synchronous observation under FLOWUI_CONFIG_DEV_MODE. The example counts loaded face rows; completed is the separate successful bool payload. Views and their text/pointers/handles are borrowed; copy needed values during the callback, do not mutate the catalogue while visiting, and do not retain callback arguments. Visitor exceptions are converted to FlowUiError. Earlier callback effects, including the counter, are not rolled back on failure.

**Example:**

```cpp
#if FLOWUI_CONFIG_DEV_MODE
std::size_t count = 0;
auto result = manager.visitDevFonts(&count,
    [](void* target, const FlowUi::FontManager::DevFontView& face) {
        auto& observedCount = *static_cast<std::size_t*>(target);
        if (face.face != nullptr) {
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

See: [Owning header](include/FlowUi/Public/Core/Service/managers/FontManager.hpp).
