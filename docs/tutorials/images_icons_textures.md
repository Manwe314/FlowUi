# Images, Icons, and Texture References

Draw a thumbnail, a tinted status badge and a toolbar icon using Clay. Copy the C++ blocks in order into a single C++23 source file. Each helper is complete. The last chapter connects the setup and builder callbacks.

## Contents

- [Chapter 1: The Example App](#images-chapter-1-the-example-app)
  - [What We Are Building](#images-what-we-are-building)
  - [Asset Discovery](#images-asset-discovery)
  - [TextureRef Model](#images-textureref-model)
- [Chapter 2: Configure Icon Caching](#images-chapter-2-configure-icon-caching)
  - [Atlas Pages](#images-atlas-pages)
  - [Size Reuse Tolerance](#images-size-reuse-tolerance)
  - [Atlas Padding](#images-atlas-padding)
- [Chapter 3: Register Images](#images-chapter-3-register-images)
  - [Register Static Image Files](#images-register-static-image-files)
  - [Check Existing Images](#images-check-existing-images)
  - [Replace and Remove Images](#images-replace-and-remove-images)
  - [Get Image Texture References](#images-get-image-texture-references)
- [Chapter 4: Register Icons](#images-chapter-4-register-icons)
  - [Register SVG Files](#images-register-svg-files)
  - [Register SVG Source Text](#images-register-svg-source-text)
  - [Check and Remove Icons](#images-check-and-remove-icons)
  - [Get Icon Texture Requests](#images-get-icon-texture-requests)
- [Chapter 5: Draw Textures in UI](#images-chapter-5-draw-textures-in-ui)
  - [Store Texture References for Clay](#images-store-texture-references-for-clay)
  - [Draw Image Cards](#images-draw-image-cards)
  - [Draw Toolbar Icons](#images-draw-toolbar-icons)
- [Chapter 6: How the Icon Cache Works](#images-chapter-6-how-the-icon-cache-works)
  - [Registration Is Not Rasterization](#images-registration-is-not-rasterization)
  - [Frame Preparation Resolves Requests](#images-frame-preparation-resolves-requests)
  - [Cache Lookup and Rasterization](#images-cache-lookup-and-rasterization)
  - [Atlas Allocation and Eviction](#images-atlas-allocation-and-eviction)
- [Final Shape](#images-final-shape)

<a id="images-chapter-1-the-example-app"></a>

## Chapter 1: The Example App

<a id="images-what-we-are-building"></a>

### What We Are Building

Assume the app is a small asset browser. It has a toolbar, a project thumbnail grid, user avatars, and status badges.

```text
[open] [save] [sync]       Asset Browser

+----------------+  +----------------+
| thumbnail      |  | thumbnail      |
| avatar  name   |  | avatar  name   |
| check status   |  | warning status |
+----------------+  +----------------+
```

- Large thumbnails and avatars are normal image files handled by `ImageManager`.
- Toolbar/status symbols are SVG icons handled by `IconManager`.
- UI drawing receives `TextureRef` values from those managers.
- `UiManager::imageData()` copies each `TextureRef` into frame-local storage for Clay image commands.

<a id="images-asset-discovery"></a>

### Asset Discovery

Supply `assets/images/tree.png` and, for the toolbar, `assets/icons/open.svg`. Use the [Quick Start](docs/tutorials/quick_start.md) target with `flowui_package_resources(rainbow_app ASSETS "${CMAKE_CURRENT_SOURCE_DIR}/assets")`. Development builds read project files in place. The paths below start inside that root. The optional update helpers show how to handle other files as the project grows.

To include SVGs, configure with `-DFLOWUI_ICON_MANAGER=ON`. The generated `FLOWUI_CONFIG_ICON_MANAGER` controls access to `app.icons()`. With icons disabled, this program draws only the thumbnail.

```cpp
#include <FlowUi/Public/Core/BootStrap/Flow.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <variant>

struct ProjectAsset {
    std::string key;
    std::filesystem::path path;
};
```

Construct a `FlowUi::ResourceKey` from each discovered string with `FlowUi::ResourceKey::fromName(asset.key)`. Keep the spelling alive during use of the key, including development builds that borrow the name. Literal keys convert directly. Pass the native path through to each manager to preserve its encoding.

<a id="images-textureref-model"></a>

### TextureRef Model

Images, icons and viewports all supply a logical `FlowUi::TextureRef`. Leave the generation-checked handle, UVs and source dimensions to the manager. A reference does not own the texture. Filtering comes from the associated sampler.

Adjust `fitMode` to `Stretch`, `Contain`, `Cover` or `None`. A thumbnail can fill its box with `Cover`. A logo usually needs `Contain` to keep the whole shape visible. Set `tintEnabled` for a monochrome SVG and supply a visible color on the Clay image node.

<a id="images-chapter-2-configure-icon-caching"></a>

## Chapter 2: Configure Icon Caching

<a id="images-atlas-pages"></a>

### Atlas Pages

FlowUi rasterizes SVGs on demand and stores the results in atlas pages. Define this configuration helper before launch. The example uses up to six square pages, each 2048 pixels wide.

```cpp
void configureIcons(FlowUi::AppConfig& config) {
    config.iconManager.atlasSize = 2048;
    config.iconManager.maxAtlasPages = 6;
    config.iconManager.sizeBucketStep = 8;
    config.iconManager.atlasPadding = 1;
}
```

<a id="images-size-reuse-tolerance"></a>

### Size Reuse Tolerance

`sizeBucketStep` controls how aggressively icon variants are reused across close sizes.

If an icon was cached at `32x32` and later requested at `34x34`, a tolerance of `8` lets FlowUi reuse the existing cached raster. This avoids creating a new atlas entry for every tiny layout change.

The cache prefers an exact match first. If there is no exact match, it looks for a close-enough larger variant before a close-enough smaller variant, because using a slightly larger raster usually preserves quality better.

<a id="images-atlas-padding"></a>

### Atlas Padding

`atlasPadding` reserves empty pixels around each cached icon variant.

Padding helps avoid filtering bleed between neighboring icons in the same atlas page.

<a id="images-chapter-3-register-images"></a>

## Chapter 3: Register Images

<a id="images-register-static-image-files"></a>

### Register Static Image Files

In setup, check `app.images()` and borrow the shared manager. File registration decodes the image synchronously and queues an upload. Success indicates insertion (`true`) or replacement (`false`). The upload can still be in flight.

```cpp
void registerImageFile(FlowUi::ImageManager& images, const ProjectAsset& asset) {
    const auto key = FlowUi::ResourceKey::fromName(asset.key);
    const auto registered = images.register_image_file(key, asset.path);
    if (!registered) throw FlowUi::FlowUiException(registered.error());
}
```

<a id="images-check-existing-images"></a>

### Check Existing Images

`contains()` checks the registration table. A failed result and a successful lookup with value `false` need separate branches. Here only an absent avatar triggers file access.

```cpp
void ensureAvatar(FlowUi::ImageManager& images) {
    const auto present = images.contains("avatar/lee");
    if (!present) throw FlowUi::FlowUiException(present.error());
    if (!*present) {
        const auto added = images.register_image_file("avatar/lee", "images/avatars/lee.png");
        if (!added) throw FlowUi::FlowUiException(added.error());
    }
}
```

<a id="images-replace-and-remove-images"></a>

### Replace and Remove Images

A project update can replace the tree thumbnail and remove a different image. Call this helper only when the replacement file is available.

```cpp
void updateThumbnails(FlowUi::ImageManager& images) {
    const auto updated = images.register_image_file("thumbnail/tree", "images/tree_updated.png");
    if (!updated) throw FlowUi::FlowUiException(updated.error());

    const auto removed = images.removeImage("thumbnail/house");
    if (!removed) throw FlowUi::FlowUiException(removed.error());
}
```

Removal returns `false` on success when the key was already absent. Discard old references on replacement or removal and acquire fresh ones after registration. FlowUi retires the old backing when recorded uses finish.

<a id="images-get-image-texture-references"></a>

### Get Image Texture References

In the builder, unwrap `getTexture()` before setting presentation options.

```cpp
[[nodiscard]] FlowUi::TextureRef treeThumbnail(FlowUi::ImageManager& images) {
    auto texture = FlowUi::ValueOrThrow(images.getTexture("thumbnail/tree"));
    texture.fitMode = FlowUi::TextureFitMode::Cover;
    texture.tintEnabled = false;
    return texture;
}
```

A missing key can return success with an invalid handle and a once-per-key diagnostic. `ErrorPolicy::missingImage` selects the fallback texture or omission of the visual.

<a id="images-chapter-4-register-icons"></a>

## Chapter 4: Register Icons

<a id="images-register-svg-files"></a>

### Register SVG Files

Borrow the shared icon manager once in setup. SVG registration parses the document immediately and defers rasterization. A successful `false` leaves an existing registration unchanged.

```cpp
#if FLOWUI_CONFIG_ICON_MANAGER
void registerIconFile(FlowUi::IconManager& icons, const ProjectAsset& asset) {
    const auto key = FlowUi::ResourceKey::fromName(asset.key);
    const auto registered = icons.register_file(key, asset.path);
    if (!registered) throw FlowUi::FlowUiException(registered.error());
}
#endif
```

<a id="images-register-svg-source-text"></a>

### Register SVG Source Text

For the status badge, embed a white checkmark so the Clay tint supplies its color.

```cpp
#if FLOWUI_CONFIG_ICON_MANAGER
void registerCheckmark(FlowUi::IconManager& icons) {
    constexpr std::string_view checkSvg = R"(
<svg viewBox="0 0 16 16" xmlns="http://www.w3.org/2000/svg">
    <path fill="white" d="M6.2 11.3 2.9 8l1.2-1.2 2.1 2.1 5.7-5.7L13.1 4z"/>
</svg>
)";
    const auto registered = icons.registerSvg("status/check", checkSvg);
    if (!registered) throw FlowUi::FlowUiException(registered.error());
}
#endif
```

<a id="images-check-and-remove-icons"></a>

### Check and Remove Icons

An optional toolbar update can add a save icon if missing and retire an obsolete warning. Discard previous references to the removed document.

```cpp
#if FLOWUI_CONFIG_ICON_MANAGER
void updateIcons(FlowUi::IconManager& icons) {
    const auto present = icons.contains("toolbar/save");
    if (!present) throw FlowUi::FlowUiException(present.error());
    if (!*present) {
        registerIconFile(icons, {"toolbar/save", "icons/save.svg"});
    }
    const auto removed = icons.remove("status/warning");
    if (!removed) throw FlowUi::FlowUiException(removed.error());
}
#endif
```

<a id="images-get-icon-texture-requests"></a>

### Get Icon Texture Requests

The checked `textureRef()` call yields a logical request. FlowUi selects a raster once the layout determines the icon’s size.

```cpp
#if FLOWUI_CONFIG_ICON_MANAGER
[[nodiscard]] FlowUi::TextureRef tintedIcon(FlowUi::IconManager& icons, FlowUi::ResourceKey key) {
    auto texture = FlowUi::ValueOrThrow(icons.textureRef(key));
    texture.fitMode = FlowUi::TextureFitMode::Contain;
    texture.tintEnabled = true;
    return texture;
}
#endif
```

<a id="images-chapter-5-draw-textures-in-ui"></a>

## Chapter 5: Draw Textures in UI

<a id="images-store-texture-references-for-clay"></a>

### Store Texture References for Clay

Set `declaration.image.imageData = ui.imageData(texture)` before opening a node. `imageData()` copies the reference into the current frame’s storage. Use the returned pointer only in this frame. A pointer to a local texture variable can dangle before rendering.

<a id="images-draw-image-cards"></a>

### Draw Image Cards

The thumbnail and status badge are separate children of one card. The badge uses a visible green tint.

```cpp
void drawCard(FlowUi::AppService& app, FlowUi::UiManager& ui) {
    auto& images = FlowUi::ValueOrThrow(app.images()).get();
    Clay_ElementDeclaration card{};
    card.layout.sizing = {.width = CLAY_SIZING_FIXED(220), .height = CLAY_SIZING_FIT(0)};
    card.layout.padding = CLAY_PADDING_ALL(10);
    card.layout.childGap = 8;
    card.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
    card.backgroundColor = FlowUi::Flow_Color("#151922ff");
    card.cornerRadius = CLAY_CORNER_RADIUS(8);

    Clay_ElementDeclaration thumbnail{};
    thumbnail.layout.sizing = {.width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(130)};
    thumbnail.image.imageData = ui.imageData(treeThumbnail(images));

    CLAY(ui.toClaySID("asset-card/tree"), card) {
        CLAY(ui.toClaySID("asset-card/tree/thumbnail"), thumbnail) {}
#if FLOWUI_CONFIG_ICON_MANAGER
        auto& icons = FlowUi::ValueOrThrow(app.icons()).get();
        Clay_ElementDeclaration badge{};
        badge.layout.sizing = {.width = CLAY_SIZING_FIXED(18), .height = CLAY_SIZING_FIXED(18)};
        badge.image.imageData = ui.imageData(tintedIcon(icons, "status/check"));
        badge.backgroundColor = FlowUi::Flow_Color("#58dc9aff");
        CLAY(ui.toClaySID("asset-card/tree/status"), badge) {}
#endif
    }
}
```

<a id="images-draw-toolbar-icons"></a>

### Draw Toolbar Icons

A 32-unit button with 6 units of padding leaves a 20-unit square for the icon. Use a white source SVG if the glyph should take the tint color.

```cpp
#if FLOWUI_CONFIG_ICON_MANAGER
void drawToolbar(FlowUi::IconManager& icons, FlowUi::UiManager& ui) {
    Clay_ElementDeclaration button{};
    button.layout.sizing = {.width = CLAY_SIZING_FIXED(32), .height = CLAY_SIZING_FIXED(32)};
    button.layout.padding = CLAY_PADDING_ALL(6);
    button.backgroundColor = FlowUi::Flow_Color("#202633ff");
    button.cornerRadius = CLAY_CORNER_RADIUS(6);

    Clay_ElementDeclaration glyph{};
    glyph.layout.sizing = {.width = CLAY_SIZING_FIXED(20), .height = CLAY_SIZING_FIXED(20)};
    glyph.image.imageData = ui.imageData(tintedIcon(icons, "toolbar/open"));
    glyph.backgroundColor = FlowUi::Flow_Color("#e0eaffff");

    CLAY(ui.toClaySID("toolbar/open"), button) {
        CLAY(ui.toClaySID("toolbar/open/glyph"), glyph) {}
    }
}
#endif
```

<a id="images-chapter-6-how-the-icon-cache-works"></a>

## Chapter 6: How the Icon Cache Works

<a id="images-registration-is-not-rasterization"></a>

### Registration Is Not Rasterization

`registerSvg()`, `register_file()` and `registerFromFile()` parse and store SVG documents. They do not allocate atlas space and do not produce a raster image yet.

That is important because SVG icons are size-dependent. A save icon drawn at `16x16`, `24x24`, and `48x48` may need different raster variants for good quality.

<a id="images-frame-preparation-resolves-requests"></a>

### Frame Preparation Resolves Requests

The runtime finishes layout and scans the image commands. For each icon request it converts the final UI box into framebuffer pixels, rounds up the raster dimensions and resolves the cached image and UVs for rendering. The same 20-unit glyph can require different rasters on displays with different scales.

<a id="images-cache-lookup-and-rasterization"></a>

### Cache Lookup and Rasterization

For each icon key and requested size, the manager looks for a cached variant.

1. Exact size match.
2. Close-enough larger variant within `IconManagerConfig::sizeBucketStep`.
3. Close-enough smaller variant within `IconManagerConfig::sizeBucketStep`.
4. No reusable variant, so rasterize the SVG at the requested size.

Larger close variants are preferred before smaller close variants because downsampling is usually better than stretching a smaller raster.

When a cached variant is used, FlowUi marks it as used for the current frame. When a new variant is needed, FlowUi rasterizes the SVG, allocates an atlas rectangle, uploads pixels into that atlas page, and records the variant and UV coordinates.

<a id="images-atlas-allocation-and-eviction"></a>

### Atlas Allocation and Eviction

Atlas pages are allocated up to `maxAtlasPages`. Each page has a free-rectangle allocator and uses `atlasPadding` around content.

FlowUi tries free rectangles in existing pages, then opens another page if allowed. When the atlas is full, `ErrorPolicy::descriptorCapacity` defaults to `CacheCapacityPolicy::RejectOperation`. Only `EvictAndRetry` permits eviction of an eligible least-recently-used variant. Variants used this frame are protected. Removed or evicted regions retire before reuse, so a retry may still fail.

`ErrorPolicy::iconGeneration` determines how a generation failure affects drawing. It can select `UseFallbackTexture`, `SkipVisual` or `FailRequest`. See the [policy declarations](include/FlowUi/Public/Core/Service/errorManagement/ErrorPolicy.hpp).

<a id="images-final-shape"></a>

## Final Shape

Append this entry point to the helpers above. Setup registers the project image and optional SVGs once. The builder only looks up resources and draws them. FlowUi owns polling, layout and frame submission.

```cpp
void loadAssets(FlowUi::AppService& app) {
    auto& images = FlowUi::ValueOrThrow(app.images()).get();
    registerImageFile(images, {"thumbnail/tree", "images/tree.png"});
#if FLOWUI_CONFIG_ICON_MANAGER
    auto& icons = FlowUi::ValueOrThrow(app.icons()).get();
    registerIconFile(icons, {"toolbar/open", "icons/open.svg"});
    registerCheckmark(icons);
#endif
}

void drawBrowser(FlowUi::AppService& app, FlowUi::UiManager& ui) {
#if FLOWUI_CONFIG_ICON_MANAGER
    drawToolbar(FlowUi::ValueOrThrow(app.icons()).get(), ui);
#endif
    drawCard(app, ui);
}

int main() {
    FlowUi::AppConfig config{};
    config.window.title = "Asset Browser";
#if FLOWUI_CONFIG_ICON_MANAGER
    configureIcons(config);
#endif
    const auto outcome = FlowUi::run(config, drawBrowser, loadAssets);
    if (std::holds_alternative<FlowUi::RunRejected>(outcome)) return 1;
    if (const auto* completed = std::get_if<FlowUi::RunCompleted>(&outcome)) {
        return completed->terminalStatus ? 0 : 1;
    }
    return 0;
}
```

Close the window to finish or check `app.requestStop()` to request a stop from code. On a callback-driven host, `RunAccepted` means dispatch must continue. Keep borrowed state alive through retirement. Successful acceptance does not guarantee successful startup or completion.
