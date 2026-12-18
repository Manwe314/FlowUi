# Fonts and Text

Build a text panel with interface and monospace fonts. The first three chapters walk through fragments of the setup and builder callbacks. Chapter 4 covers diagnostics. The [complete program](#fonts-final-shape) uses only baked assets.

## Contents

- [Chapter 1: The Example App](#fonts-chapter-1-the-example-app)
  - [Starting With the Default Family](#fonts-starting-with-the-default-family)
  - [Discovered Font Files](#fonts-discovered-font-files)
  - [The Loading Plan](#fonts-the-loading-plan)
- [Chapter 2: Create Families and Add Faces](#fonts-chapter-2-create-families-and-add-faces)
  - [Create Empty Families](#fonts-create-empty-families)
  - [Add Faces by Family Id](#fonts-add-faces-by-family-id)
  - [Add Faces by Family Name](#fonts-add-faces-by-family-name)
  - [Look Up Family Ids Later](#fonts-look-up-family-ids-later)
- [Chapter 3: Resolve Fonts for Text](#fonts-chapter-3-resolve-fonts-for-text)
  - [Resolve Existing Variants](#fonts-resolve-existing-variants)
  - [Resolve Missing Weights](#fonts-resolve-missing-weights)
  - [Resolve Missing Styles](#fonts-resolve-missing-styles)
  - [Use the Resolved FontIds](#fonts-use-the-resolved-fontids)
- [Chapter 4: Inspect Font Resources](#fonts-chapter-4-inspect-font-resources)
  - [Get Font Data by Id](#fonts-get-font-data-by-id)
  - [Get the Atlas Resource](#fonts-get-the-atlas-resource)
- [Final Shape](#fonts-final-shape)

<a id="fonts-chapter-1-the-example-app"></a>

## Chapter 1: The Example App

<a id="fonts-starting-with-the-default-family"></a>

### Starting With the Default Family

Before calling `FlowUi::run`, choose a key for the startup family. The default face uses `assets/fonts/Inter.arfont` in the startup configuration. The framework pack supplies it as `fonts/Inter.arfont`. FlowUi loads it before setup.

```cpp
FlowUi::AppConfig config{};
config.window.title = "Font Tutorial";
config.ui.defaultFontFamilyKey = "Default";
```

Keep this family available as the fallback when a theme omits a custom font. The setup callback receives `FlowUi::AppService& app` once. The frame builder receives `app` and the current `FlowUi::UiManager& ui` on each admitted frame.

<a id="fonts-discovered-font-files"></a>

### Discovered Font Files

For the additional families, supply your own baked files under `assets/fonts/`. Declare the project asset directory as shown in [Quick Start](docs/tutorials/quick_start.md). Development builds read it in place. With `flowui_package_resources(rainbow_app ASSETS "${CMAKE_CURRENT_SOURCE_DIR}/assets")`, each project path starts at `fonts/`.

A project font scanner can use the following record.

```cpp
struct DiscoveredFontFace {
    std::filesystem::path path;
    std::string family;
    uint32_t weight = 400;
    FlowUi::FontStyle style = FlowUi::FontStyle::Normal;
    float pixelSize = 18.0f;
    std::string name;
};
```

For this tutorial, assume it returned three variants for `"Interface"` and two variants for `"Mono"`.

```cpp
std::vector<DiscoveredFontFace> discovered = {
    {"fonts/Inter-Regular.arfont", "Interface", 400, FlowUi::FontStyle::Normal, 18.0f, "Interface Regular"},
    {"fonts/Inter-SemiBold.arfont", "Interface", 600, FlowUi::FontStyle::Normal, 18.0f, "Interface Semibold"},
    {"fonts/Inter-Italic.arfont", "Interface", 400, FlowUi::FontStyle::Italic, 18.0f, "Interface Italic"},
    {"fonts/JetBrainsMono-Regular.arfont", "Mono", 400, FlowUi::FontStyle::Normal, 16.0f, "Mono Regular"},
    {"fonts/JetBrainsMono-Bold.arfont", "Mono", 700, FlowUi::FontStyle::Normal, 16.0f, "Mono Bold"},
};
```

Baked `.arfont` files retain their authored metrics. To load source files such as `.ttf` instead, configure FlowUi with `-DFLOWUI_RUNTIME_FONT_BAKING=ON`. Runtime baking defaults off.

<a id="fonts-the-loading-plan"></a>

### The Loading Plan

- Keep `"Default"` from config as the basic fallback family.
- Create `"Interface"` and `"Mono"` as extra families.
- For `"Interface"`, add faces using the `FontFamilyId` overload.
- For `"Mono"`, add faces using a literal `ResourceKey` family selector.
- Resolve fonts into `Clay_TextElementConfig` values for actual text.
- Briefly inspect `getFontById()` and `getAtlasResource()`.

<a id="fonts-chapter-2-create-families-and-add-faces"></a>

## Chapter 2: Create Families and Add Faces

<a id="fonts-create-empty-families"></a>

### Create Empty Families

In setup, unwrap the app-owned `FlowUi::FontManager`. Borrow it again from `app.fonts()` when resolving faces in the frame builder.

```cpp
FlowUi::FontManager& fonts = FlowUi::ValueOrThrow(app.fonts()).get();
```

The default family already exists because it came from `AppConfig`. The two project families are new, so create them with `createFamily()`.

```cpp
FlowUi::FontFamilyId interfaceFamily = FlowUi::ValueOrThrow(fonts.createFamily("Interface", {
    .faces = {},
}));

FlowUi::FontFamilyId monoFamily = FlowUi::ValueOrThrow(fonts.createFamily("Mono", {
    .faces = {},
}));
```

`createFamily()` can also load initial faces through `.faces`, but creating the family first makes it easier to demonstrate both `addFamilyFace()` overloads.

<a id="fonts-add-faces-by-family-id"></a>

### Add Faces by Family Id

For `"Interface"`, use the id returned by `createFamily()`.

```cpp
for (const DiscoveredFontFace& face : discovered) {
    if (face.family != "Interface") {
        continue;
    }

    (void)FlowUi::ValueOrThrow(fonts.addFamilyFace(
        interfaceFamily,
        FlowUi::FontFaceCreateInfo{
            .path = face.path,
            .pixelSize = face.pixelSize,
            .weight = face.weight,
            .style = face.style,
            .name = face.name,
        }));
}
```

The `FontFamilyId` overload is useful when setup code has already cached the family id. It avoids another lookup by name.

<a id="fonts-add-faces-by-family-name"></a>

### Add Faces by Family Name

For `"Mono"`, use the family-name overload.

```cpp
for (const DiscoveredFontFace& face : discovered) {
    if (face.family != "Mono") {
        continue;
    }

    (void)FlowUi::ValueOrThrow(fonts.addFamilyFace(
        "Mono",
        FlowUi::FontFaceCreateInfo{
            .path = face.path,
            .pixelSize = face.pixelSize,
            .weight = face.weight,
            .style = face.style,
            .name = face.name,
        }));
}
```

Literal family names convert to `ResourceKey` at compile time. For a runtime spelling, use `FlowUi::ResourceKey::fromName(face.family)`. Keep the spelling alive for as long as a development build can read the key’s borrowed name.

<a id="fonts-look-up-family-ids-later"></a>

### Look Up Family Ids Later

If another part of the app needs a family id later, use `getFamilyId()`.

```cpp
FlowUi::FontFamilyId defaultFamily = FlowUi::ValueOrThrow(fonts.getFamilyId("Default"));
FlowUi::FontFamilyId cachedMonoFamily = FlowUi::ValueOrThrow(fonts.getFamilyId("Mono"));
```

Missing families return `std::numeric_limits<FlowUi::FontFamilyId>::max()`.

```cpp
if (cachedMonoFamily == std::numeric_limits<FlowUi::FontFamilyId>::max()) {
    cachedMonoFamily = defaultFamily;
}
```

This check lets a theme omit a font and still use `"Default"`.

<a id="fonts-chapter-3-resolve-fonts-for-text"></a>

## Chapter 3: Resolve Fonts for Text

<a id="fonts-resolve-existing-variants"></a>

### Resolve Existing Variants

`resolveFont()` turns a logical family, weight, and style into a concrete `FlowUi::FontId` for Clay.

```cpp
FlowUi::FontId interfaceRegular = FlowUi::ValueOrThrow(fonts.resolveFont(
    interfaceFamily,
    400,
    FlowUi::FontStyle::Normal));

FlowUi::FontId interfaceItalic = FlowUi::ValueOrThrow(fonts.resolveFont(
    interfaceFamily,
    400,
    FlowUi::FontStyle::Italic));

FlowUi::FontId monoBold = FlowUi::ValueOrThrow(fonts.resolveFont(
    "Mono",
    700,
    FlowUi::FontStyle::Normal));
```

The first two calls use the `FontFamilyId` overload. The last call uses the family-name overload.

<a id="fonts-resolve-missing-weights"></a>

### Resolve Missing Weights

Resolution first filters faces by the requested style, then chooses the closest weight inside that style.

Our `"Interface"` family has normal `400` and normal `600`, but not normal `700`.

```cpp
FlowUi::FontId interfaceRequested700 = FlowUi::ValueOrThrow(fonts.resolveFont(
    "Interface",
    700,
    FlowUi::FontStyle::Normal));
```

Because a normal `700` face does not exist, FlowUi picks the closest normal weight. Here the nearest weight is `600`.

Load a semibold or bold face to keep bold requests close to the target. If you only load `400 Normal`, every normal-weight request resolves to that face.

<a id="fonts-resolve-missing-styles"></a>

### Resolve Missing Styles

If no face matches the requested style, FlowUi falls back to the first face stored in the family.

For predictable fallback behavior, add `400 Normal` first.

```cpp
FlowUi::FontId monoItalicRequest = FlowUi::ValueOrThrow(fonts.resolveFont(
    "Mono",
    400,
    FlowUi::FontStyle::Italic));
```

Our `"Mono"` family has only normal faces. Because no italic face exists, resolution returns the first face in `"Mono"`. Since we added `400 Normal` first, this behaves like a default `400 Normal` fallback.

If the family is missing or empty, resolution returns `0`.

```cpp
FlowUi::FontId missing = FlowUi::ValueOrThrow(fonts.resolveFont("NotRegistered", 400, FlowUi::FontStyle::Normal));
```

<a id="fonts-use-the-resolved-fontids"></a>

### Use the Resolved FontIds

Resolved ids are assigned to `Clay_TextElementConfig::fontId`.

```cpp
Clay_TextElementConfig titleText{};
titleText.fontId = interfaceRequested700;
titleText.fontSize = 28;
titleText.textColor = FlowUi::Flow_Color("#f5f7fbff");

Clay_TextElementConfig bodyText{};
bodyText.fontId = interfaceRegular;
bodyText.fontSize = 18;
bodyText.textColor = FlowUi::Flow_Color("#c8d0dcff");

Clay_TextElementConfig noteText{};
noteText.fontId = interfaceItalic;
noteText.fontSize = 16;
noteText.textColor = FlowUi::Flow_Color("#8ea0b8ff");

Clay_TextElementConfig codeText{};
codeText.fontId = monoBold;
codeText.fontSize = 16;
codeText.textColor = FlowUi::Flow_Color("#d9e6ffff");
```

Use these configs in the builder with the supplied `ui`.

```cpp
Clay_ElementDeclaration panel{};
panel.layout.sizing = {.width = CLAY_SIZING_FIXED(560.0f), .height = CLAY_SIZING_FIT(0)};
panel.layout.padding = CLAY_PADDING_ALL(18);
panel.layout.childGap = 10;
panel.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
panel.backgroundColor = FlowUi::Flow_Color("#151922ff");
panel.cornerRadius = CLAY_CORNER_RADIUS(8);

CLAY(ui.toClaySID("typography/panel"), panel) {
    CLAY_TEXT(ui.toClayString("Typography"), CLAY_TEXT_CONFIG(titleText));
    CLAY_TEXT(ui.toClayString("Normal interface copy"), CLAY_TEXT_CONFIG(bodyText));
    CLAY_TEXT(ui.toClayString("Italic note from the same family"), CLAY_TEXT_CONFIG(noteText));
    CLAY_TEXT(ui.toClayString("Mono bold code label"), CLAY_TEXT_CONFIG(codeText));
}
```

The runtime finishes layout and submits the frame when the builder returns.

<a id="fonts-chapter-4-inspect-font-resources"></a>

## Chapter 4: Inspect Font Resources

<a id="fonts-get-font-data-by-id"></a>

### Get Font Data by Id

`getFontById()` exposes the loaded face data for diagnostics, custom layout, or renderer interop.

```cpp
const FlowUi::Font::FontFaceData* face = fonts.getFontById(interfaceRegular);
if (face) {
    std::cout << face->name << " on layer " << face->atlasLayer << std::endl;
}
```

If you need the default baked variant, call `defaultVariant()`.

```cpp
const FlowUi::Font::FontVariantData* variant = face ? face->defaultVariant() : nullptr;
```

The variant exposes metrics, glyph data, Unicode lookup and kerning pairs. Compare the advance for A followed by V with its kerning key.

```cpp
const float avKerning = variant ? variant->kerningAdvance(U'A', U'V') : 0.0f;
const uint64_t avKey = FlowUi::Font::FontVariantData::kerningKey(U'A', U'V');
std::cout << avKey << " has advance " << avKerning << std::endl;
```

Most application UI code does not need this data. It is there when you need to inspect or extend text behavior.

<a id="fonts-get-the-atlas-resource"></a>

### Get the Atlas Resource

`getAtlasResource()` returns a checked, provider-independent snapshot. Use its dimensions, layer counts and binding revision for diagnostics.

```cpp
const FlowUi::Font::AtlasPublication atlas = FlowUi::ValueOrThrow(fonts.getAtlasResource());
std::cout << atlas.width << " x " << atlas.height << ", "
          << atlas.layersUsed << "/" << atlas.layersCapacity
          << " layers, revision " << atlas.bindingRevision << std::endl;
```

Only Vulkan integrations need the native [atlas observer](include/FlowUi/Public/Providers/renderer/vulkan/FontAtlas.hpp). Here is a separate helper to place at file scope after including `Flow.hpp`. Check the result and allow for unpublished handles.

```cpp
#if FLOWUI_CONFIG_RENDERER_VULKAN
#include <FlowUi/Public/Providers/renderer/vulkan/FontAtlas.hpp>
#include <optional>

std::optional<VkDescriptorImageInfo> atlasDescriptor(const FlowUi::FontManager& fonts) {
    const auto binding = FlowUi::vulkan::fontAtlasResource(fonts);
    if (!binding) throw FlowUi::FlowUiException(binding.error());
    if (!binding->view || !binding->sampler) return std::nullopt;

    return VkDescriptorImageInfo{
        .sampler = binding->sampler,
        .imageView = binding->view,
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    };
}
#endif
```

FlowUi owns the atlas. Reacquire the view and sampler whenever `bindingRevision` changes, update dependent bindings and discard borrowed handles before the service retires. For a native viewport recording, use the [per-attempt sampling API](docs/tutorials/viewports_vulkan_interop.md).

<a id="fonts-final-shape"></a>

## Final Shape

Use these five project files from Chapter 1. This C++23 program creates both families with their faces in setup and resolves text styles inside the builder.

```cpp
#include <FlowUi/Public/Core/BootStrap/Flow.hpp>

#include <filesystem>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

void registerFonts(FlowUi::AppService& app) {
    auto& fonts = FlowUi::ValueOrThrow(app.fonts()).get();
    const auto interfaceId = FlowUi::ValueOrThrow(fonts.createFamily("Interface", {.faces = {
        {.path = "fonts/Inter-Regular.arfont"},
        {.path = "fonts/Inter-SemiBold.arfont", .weight = 600},
        {.path = "fonts/Inter-Italic.arfont", .style = FlowUi::FontStyle::Italic},
    }}));
    const auto monoId = FlowUi::ValueOrThrow(fonts.createFamily("Mono", {.faces = {
        {.path = "fonts/JetBrainsMono-Regular.arfont"},
        {.path = "fonts/JetBrainsMono-Bold.arfont", .weight = 700},
    }}));

    const auto atlas = FlowUi::ValueOrThrow(fonts.getAtlasResource());
    std::cout << "Family IDs " << interfaceId << ", " << monoId
              << " and atlas layers used " << atlas.layersUsed << std::endl;
}

void drawText(FlowUi::AppService& app, FlowUi::UiManager& ui) {
    auto& fonts = FlowUi::ValueOrThrow(app.fonts()).get();
    const auto line = [&](FlowUi::ResourceKey family, uint32_t weight,
                          FlowUi::FontStyle style, uint16_t size, std::string_view text) {
        Clay_TextElementConfig label{};
        label.fontId = FlowUi::ValueOrThrow(fonts.resolveFont(family, weight, style));
        label.fontSize = size;
        label.textColor = FlowUi::Flow_Color("#f5f7fbff");
        CLAY_TEXT(ui.toClayString(text), CLAY_TEXT_CONFIG(label));
    };

    Clay_ElementDeclaration panel{};
    panel.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
    panel.layout.padding = CLAY_PADDING_ALL(18);
    panel.layout.childGap = 10;
    panel.backgroundColor = FlowUi::Flow_Color("#151922ff");
    CLAY(ui.toClaySID("typography/panel"), panel) {
        line("Interface", 700, FlowUi::FontStyle::Normal, 28, "Typography");
        line("Interface", 400, FlowUi::FontStyle::Normal, 18, "Normal interface copy");
        line("Interface", 400, FlowUi::FontStyle::Italic, 16, "Italic note");
        line("Mono", 700, FlowUi::FontStyle::Normal, 16, "Mono bold code label");
    }
}

int main() {
    FlowUi::AppConfig config{};
    config.window.title = "Font Tutorial";
    config.ui.defaultFontFamilyKey = "Default";
    const auto outcome = FlowUi::run(config, drawText, registerFonts);
    if (std::holds_alternative<FlowUi::RunRejected>(outcome)) return 1;
    if (const auto* completed = std::get_if<FlowUi::RunCompleted>(&outcome)) {
        return completed->terminalStatus ? 0 : 1;
    }
    return 0;
}
```

Close the window to finish or check `app.requestStop()` to request a stop from code. On a callback-driven host, `RunAccepted` returns control to the host. Continue dispatch and keep any borrowed state alive through retirement. Acceptance alone says nothing about the eventual startup or shutdown result.
