# Theme Manager API

[ThemeManager](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp) owns registered payloads and indexes variants by theme type and numeric key. In setup, check `AppService::themes()` before borrowing the manager.

```cpp
auto managerResult = app.themes();
if (!managerResult) {
    throw FlowUi::FlowUiException(managerResult.error());
}
FlowUi::ThemeManager& themes = managerResult->get();
auto status = themes.registerTheme(FlowUi::FlowUiTheme::dark());
if (!status) {
    throw FlowUi::FlowUiException(status.error());
}
```

Variants use a nonzero `ResourceKey` in the `Theme` or `Auto` domain with no explicit window. The manager validates the key in application scope. Literals convert directly. For runtime text use `ResourceKey::fromName` and keep the bytes valid through the last use of any key that borrows them.

Registration, selection and staged updates return validation failures in `Status`. These overloads can also propagate exceptions from copying, callback construction or allocation. The development mutation functions marked `noexcept` report failures through `Status`. The runtime applies staged changes between builds. A throwing mutator can leave partial changes. See [result handling](docs/api/result_handling.md).

Read functions return `Result<std::reference_wrapper<const T>>` without throwing. Check the result and extract `const T& theme = result->get()`; the reference does not keep the manager or payload alive. Reacquire after replacing variants or applying registry changes. `UiManager::theme<T>()` additionally respects development local scopes, whereas a named variant query addresses that registered variant directly.

`FlowUiTheme::dark()` and `FlowUiTheme::light()` are `[[nodiscard]] static FlowUiTheme ... noexcept` factories declared in [FlowUiTheme.hpp](include/FlowUi/Public/Core/Service/defaults/FlowUiTheme.hpp). Tokens cover colors, radii, typography and spacing. The legacy default color tokens use the normalization documented by that type; copying them does not imply converting Clay channel conventions.

```cpp
auto dark = FlowUi::FlowUiTheme::dark();
auto light = FlowUi::FlowUiTheme::light();
light.fontSizeMedium = 16.0f;
```

The runtime calls `init()` and `destroy()`. Applications borrow the initialized manager. Preview and catalogue inspection require developer mode.

### **ThemeManager::ThemeManager**

#### `ThemeManager() noexcept;`

Construct a detached manager. Use `app.themes()` for an initialized instance.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::~ThemeManager**

#### `~ThemeManager() noexcept;`

Release owned service data. The runtime controls the manager’s lifetime.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::ThemeManager**

#### `ThemeManager(const ThemeManager&) = delete;`

Copying and moving are disabled. Use the runtime-owned instance by reference.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::operator =**

#### `ThemeManager& operator=(const ThemeManager&) = delete;`

Copying and moving are disabled. Use the runtime-owned instance by reference.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::registerTheme**

#### `template <typename T> [[nodiscard]] Status registerTheme(ResourceKey variantName, const T& themeData, bool makeActive = true);`

Register an owned copy of the payload. Omitting the key selects the name `"default"`. The first variant for a type becomes active even when `makeActive` is false. For later registrations, `true` switches to that variant immediately.

Validation failures return a failed `Status`. Copying, assignment and allocation can throw. Discard a partially assigned payload after a failed replacement.

**Example:**

```cpp
const std::string runtimeName{"light"};
const auto variant = FlowUi::ResourceKey::fromName(runtimeName);
auto result = themes.registerTheme(variant, FlowUi::FlowUiTheme::light(), false);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::registerTheme**

#### `template <typename T> [[nodiscard]] Status registerTheme(const T& themeData, bool makeActive = true);`

Register an owned copy of the payload. Omitting the key selects the name `"default"`. The first variant for a type becomes active even when `makeActive` is false. For later registrations, `true` switches to that variant immediately.

Validation failures return a failed `Status`. Copying, assignment and allocation can throw. Discard a partially assigned payload after a failed replacement.

**Example:**

```cpp
auto result = themes.registerTheme<FlowUi::FlowUiTheme>(FlowUi::FlowUiTheme::dark());
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::setActiveVariant**

#### `template <typename T> [[nodiscard]] Status setActiveVariant(ResourceKey variantName);`

Select a previously registered variant for this theme type. Missing initialization/type/variant failures are returned in Status.

Exceptions from name preparation or allocation can propagate.

**Example:**

```cpp
auto result = themes.setActiveVariant<FlowUi::FlowUiTheme>("light");
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::getActiveTheme**

#### `template <typename T> [[nodiscard]] Result<std::reference_wrapper<const T>> getActiveTheme() const noexcept;`

Borrow the active registered payload through Result<reference_wrapper<const T>>; missing initialization or active variant is an error.

Check the Result, then use const T& value = result->get(). This is a borrow: reacquire after replacing variants, registry mutations or manager destruction/reinitialization.

**Example:**

```cpp
auto result = themes.getActiveTheme<FlowUi::FlowUiTheme>();
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const FlowUi::FlowUiTheme& theme = result->get();
const float fontSize = theme.fontSizeMedium;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::getTheme**

#### `template <typename T> [[nodiscard]] Result<std::reference_wrapper<const T>> getTheme(ResourceKey variantName) const noexcept;`

Borrow one named registered payload through Result<reference_wrapper<const T>>; missing initialization or variant is an error.

Check the Result, then use const T& value = result->get(). This is a borrow: reacquire after replacing variants, registry mutations or manager destruction/reinitialization.

**Example:**

```cpp
auto result = themes.getTheme<FlowUi::FlowUiTheme>("light");
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const FlowUi::FlowUiTheme& theme = result->get();
const float fontSize = theme.fontSizeMedium;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::updateTheme**

#### `template <typename T, typename Mutator> [[nodiscard]] Status updateTheme(ResourceKey variantName, Mutator&& mutator);`

Queue a mutator for the named variant. Success confirms acceptance. Keep borrowed captures alive until the runtime applies the change.

Initialization, type and variant failures return a failed `Status`. Constructing or storing the callback can throw. The mutator itself can throw when applied.

**Example:**

```cpp
auto result = themes.updateTheme<FlowUi::FlowUiTheme>("light", [](FlowUi::FlowUiTheme& theme) { theme.fontSizeMedium = 16.0f; });
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::updateActiveTheme**

#### `template <typename T, typename Mutator> [[nodiscard]] Status updateActiveTheme(Mutator&& mutator);`

Queue a mutator for the variant active at the time of this call. The queue stores that variant’s ID. A later selection change leaves the target unchanged. Keep borrowed captures alive until application.

Initialization, type and variant failures return a failed `Status`. Constructing or storing the callback can throw. The mutator itself can throw when applied.

**Example:**

```cpp
auto result = themes.updateActiveTheme<FlowUi::FlowUiTheme>([](FlowUi::FlowUiTheme& theme) { theme.fontSizeMedium = 16.0f; });
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

## Framework lifecycle

### **ThemeManager::init**

#### `void init(detail::storage::StorageBinding& storage);`

The runtime binds its storage when initializing the manager. Application code uses `AppService::themes()`.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::destroy**

#### `void destroy() noexcept;`

The runtime releases the manager’s storage records and pending mutations. Discard outstanding theme references.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::applyStagedMutations**

#### `void applyStagedMutations();`

Apply queued mutations at an application safe point. The runtime calls this service between builds. Avoid registry changes during UI construction.

Arbitrary mutator exceptions propagate; a mutator may already have changed its target. Remaining detached callbacks are abandoned after failure, with no automatic retry. Rejection before detaching retains the queued batch.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

## Built-in token fields

| Fields | Type and units |
| --- | --- |
| `primary`, `primaryHover`, `primaryActive`, `onPrimary` | `Clay_Color` primary action palette. |
| `background`, `surface`, `surfaceHeader`, `surfaceHover`, `surfaceSelected` | `Clay_Color` background/surface palette. |
| `textPrimary`, `textSecondary`, `textDisabled`, `textLink` | `Clay_Color` text palette. |
| `border`, `borderFocused`, `divider` | `Clay_Color` border/separator palette. |
| `success`, `warning`, `danger` | `Clay_Color` status palette. |
| `radiusSmall`, `radiusMedium`, `radiusLarge`, `radiusPill` | `Clay_CornerRadius`, logical pixels. |
| `defaultFontFamily` | `FontFamilyId`, default zero. |
| `fontSizeSmall`, `fontSizeMedium`, `fontSizeLarge`, `fontSizeHeader` | `float`, logical pixels; defaults 12, 14, 18, 24. |
| `spacingXs`, `spacingSm`, `spacingMd`, `spacingLg` | `uint16_t`, logical pixels; defaults 4, 8, 16, 24. |

The built-in default palettes use normalized 0..1 color components as documented in FlowUiTheme. The factory values own all tokens and can be customized before registration; this does not change the convention of separate `Flow_Color` or Clay examples.

### **FlowUiTheme::dark**

#### `[[nodiscard]] static FlowUiTheme dark() noexcept;`

Return an owned value containing the default dark palette.

See: [Owning header](include/FlowUi/Public/Core/Service/defaults/FlowUiTheme.hpp).

### **FlowUiTheme::light**

#### `[[nodiscard]] static FlowUiTheme light() noexcept;`

Return an owned value containing the default light palette.

See: [Owning header](include/FlowUi/Public/Core/Service/defaults/FlowUiTheme.hpp).

## Checked development catalogue and preview hooks

The following optional hooks exist only with `FLOWUI_CONFIG_DEV_MODE`. The same checked Result/Status usage applies to supported development services. The preview examples use the complete `Counter` definition in [the element reference](docs/api/elements.md).

### **ThemeManager::registerDevPreview**

#### `template <typename T> [[nodiscard]] Status registerDevPreview(std::string_view debug_name, const std::function<void(AppService&, UiManager&)>& draw, bool uses_local_theme = false) noexcept;`

Register or replace a named retained example for every variant of T. Name/callback must be nonempty. Callback/name storage failures inside this call become Status errors; constructing the std::function argument happens before the call and may itself throw. Captures must remain valid for the manager lifetime. Set uses_local_theme only when nested theme reads all use UiManager's scoped resolver. Preview drawing must not register previews or trigger application operations.

**Example:**

```cpp
#if FLOWUI_CONFIG_DEV_MODE
const std::function<void(FlowUi::AppService&, FlowUi::UiManager&)> draw =
    [](FlowUi::AppService&, FlowUi::UiManager& ui) {
        auto themeResult = ui.flowTheme();
        if (!themeResult) throw FlowUi::FlowUiException(themeResult.error());
        const FlowUi::FlowUiTheme& theme = themeResult->get();
        ui.createElement(counter, "theme-preview")
            .setParameters({.width = theme.fontSizeMedium * 8.0f})
            .draw();
    };
auto status = themes.registerDevPreview<FlowUi::FlowUiTheme>("Counter", draw, true);
if (!status) {
    throw FlowUi::FlowUiException(status.error());
}
#endif
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::registerDevPreview**

#### `template <typename T, typename Draw> requires (!std::is_same_v<std::remove_cvref_t<Draw>, std::function<void(AppService&, UiManager&)>>) [[nodiscard]] Status registerDevPreview(std::string_view debugName, Draw&& draw, bool usesLocalTheme = false) noexcept;`

Construct the retained std::function inside the recoverable error boundary, then register it using the same name/ownership/scoped-theme contract as the std::function overload. Callback construction and registration failures become Status errors. The drawing callback runs later; its own drawing exceptions follow that enclosing frame boundary.

**Example:**

```cpp
#if FLOWUI_CONFIG_DEV_MODE
auto status = themes.registerDevPreview<FlowUi::FlowUiTheme>("Counter",
    [](FlowUi::AppService&, FlowUi::UiManager& ui) {
        auto themeResult = ui.flowTheme();
        if (!themeResult) throw FlowUi::FlowUiException(themeResult.error());
        const FlowUi::FlowUiTheme& theme = themeResult->get();
        ui.createElement(counter, "theme-preview")
            .setParameters({.width = theme.fontSizeMedium * 8.0f})
            .draw();
    }, true);
if (!status) {
    throw FlowUi::FlowUiException(status.error());
}
#endif
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::visitDevCatalogueThemes**

#### `bool visitDevCatalogueThemes(void* userData, DevThemePayloadVisitor visitor) const noexcept;`

`devRevision()` and `devThemeCount()` report the catalogue revision and entry count. Visit the entries synchronously with a `noexcept` callback. Return `true` to continue. The call returns `false` for a stopped visit, a detached manager or a null visitor. The following example counts active variants.

```cpp
#if FLOWUI_CONFIG_DEV_MODE
std::size_t activeCount = 0;
const bool complete = themes.visitDevCatalogueThemes(&activeCount,
    [](void* data, const FlowUi::ThemeManager::DevThemePayloadView& inspectedTheme) noexcept {
        if (inspectedTheme.active)
            ++*static_cast<std::size_t*>(data);
        return true;
    });
#endif
```

In the following examples, `inspectedTheme` denotes a selected `DevThemePayloadView`. Use `variant` for display and `variantKey` for selection. The callback argument, strings and payloads are borrowed. For a later command, copy the type and key during the visit, keeping any borrowed spelling valid. Finish visiting before changing the registry and reacquire the view after any change.

### **ThemeManager::visitDevPreviews**

#### `template <typename Visitor> [[nodiscard]] Status visitDevPreviews(devSystems::tooling::DevTypeId theme_type, Visitor&& visitor) const;`

Synchronously visit examples of one reflected theme type in registration order. The preview and its fields are borrowed for the callback. A completed visit returns successful Status; arbitrary visitor exceptions propagate. This function has no noexcept contract.

**Example:**

```cpp
#if FLOWUI_CONFIG_DEV_MODE
std::size_t previewCount = 0;
auto status = themes.visitDevPreviews(inspectedTheme.type,
    [&previewCount](const FlowUi::ThemeManager::DevThemePreview& preview) {
        if (preview.draw && !preview.debug_name.empty()) ++previewCount;
    });
if (!status) {
    throw FlowUi::FlowUiException(status.error());
}
#endif
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::clone_dev_variant**

#### `[[nodiscard]] Status clone_dev_variant(devSystems::tooling::DevTypeId type, ResourceKey source, ResourceKey destination) noexcept;`

Clone the live reflected payload into a new named variant, rejecting existing destination names. Check initialization/type/source/destination failures through Status. Obtain the reflected identity from a real catalogue payload view; cloning does not change its source payload. Reacquire catalogue borrows after registry mutation.

**Example:**

```cpp
#if FLOWUI_CONFIG_DEV_MODE
constexpr FlowUi::ResourceKey destination{"custom"};
auto status = themes.clone_dev_variant(
    inspectedTheme.type, inspectedTheme.variantKey, destination);
if (!status) {
    throw FlowUi::FlowUiException(status.error());
}
#endif
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).

### **ThemeManager::set_dev_active_variant**

#### `[[nodiscard]] Status set_dev_active_variant(devSystems::tooling::DevTypeId type, ResourceKey variant) noexcept;`

Select the named variant of a reflected theme type. Return initialization/missing-variant errors through Status. Obtain the type and variant from a real catalogue payload view and reacquire theme borrows after changing the registry selection.

**Example:**

```cpp
#if FLOWUI_CONFIG_DEV_MODE
auto status = themes.set_dev_active_variant(
    inspectedTheme.type, inspectedTheme.variantKey);
if (!status) {
    throw FlowUi::FlowUiException(status.error());
}
#endif
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ThemeManager.hpp).
