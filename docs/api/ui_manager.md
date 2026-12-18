# UI Manager API

[FlowUi::run](include/FlowUi/Public/Core/BootStrap/Run.hpp) supplies a borrowed [UiManager](include/FlowUi/Public/Core/UserInterface/UiManager.hpp) to each window's build callback. Use `ui` directly in the active build.

```cpp
const auto build = [](FlowUi::AppService&, FlowUi::UiManager& ui) {
    ui.createElement(FlowUi::kButton, FlowUi::LocalElementName{"save"})
        .setParameters(FlowUi::ButtonParameters{.label = "Save"})
        .draw();
};
auto outcome = FlowUi::run(FlowUi::AppConfig{}, build);
```

`ui.actions()` and `ui.elements()` borrow application-wide managers directly. `AppService::actions()` and `AppService::elements()` return checked wrappers. For the current window use [ui.inputFields()](docs/api/input_field_manager.md), [ui.popups()](docs/api/popup_manager.md) and [ui.shortcuts()](docs/api/shortcut_manager.md).

Builder creation, drawing, Clay conversions and `imageData(TextureRef)` return direct values or throw. Library validation raises `FlowUiException`. Exceptions from application parameters and callbacks propagate unchanged. Typed viewport images, payload submission, theme lookup, clipboard text operations and frame status use checked results. `resolveFont()` returns a direct `FontId` without throwing. See [result handling](docs/api/result_handling.md).

When construction fails, abandon the builder and propagate the exception or return a failed `Status`. Managed dispatch checks `frameStatus()` and cancels failed frames. Catching an exception does not clear a recorded failure. Application mutations from hooks or actions survive cancellation.

`Clay_String` and image pointers borrow current-frame storage. Copy [FrameInput](include/FlowUi/Public/Core/Runtime/input/InputTypes.hpp) and [InteractionSnapshot](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp) to retain history. The latter header also defines pointer policies. [TextureRef](include/FlowUi/Public/Core/Service/graphics/TextureRef.hpp) carries texture identity and render options. Font aliases are `FontId = uint16_t` and `FontFamilyId = uint32_t`. `CursorType` names platform cursor shapes.

The `createElement()` examples use the complete `Counter` definition in [the element API](docs/api/elements.md). Development builds append an optional `std::source_location` argument to every `createElement()` overload. `FLOWUI_CONFIG_DEV_MODE` and `FLOWUI_CONFIG_AGENTIC_WORKFLOW` also expose observation/configuration helpers for tooling; those conditional implementation-facing services are outside the application reference below.

### **UiManager::frameStatus**

#### `[[nodiscard]] Status frameStatus() const noexcept;`

Each manager retains its first failure for this frame. This observer checks UI errors first, then input fields, then popups, regardless of which occurred first. A builder returning `Status` can return this value directly.

**Example:**

```cpp
auto result = ui.frameStatus();
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::recordFrameError**

#### `void recordFrameError(FlowUiError error) const noexcept;`

Latch the first error for this frame so partially built output cannot be submitted. Later calls preserve the earlier error.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::toClayString**

#### `[[nodiscard]] Clay_String toClayString(std::string_view s);`

Copy text into current-frame storage and return a Clay_String borrowing that storage.

**Example:**

```cpp
const std::string_view text = "Save";
const Clay_String clayText = ui.toClayString(text);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::imageData**

#### `[[nodiscard]] TextureRef* imageData(TextureRef textureRef);`

Copy a texture reference into current-frame storage and return the pointer used by Clay image configuration. The pointee is valid for this frame only.

**Example:**

```cpp
Clay_ImageElementConfig image{};
image.imageData = ui.imageData(texture);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::imageData**

#### `template <typename Payload> [[nodiscard]] Result<TextureRef*> imageData(CommonViewportHandle<Payload> handle, Clay_ElementId occurrence, ViewportPresentation presentation = {}) noexcept;`

Declare an image for a [typed viewport](docs/api/viewport_manager.md). The nonzero `occurrence` must match the Clay image ID in this window. Supply any required producer input separately through another occurrence or `supplyPayload()` in this build. Success declares a frame-local image for planning. Rendering still depends on later preparation and execution.

In these examples `handle` is a registered `CommonViewportHandle<int>`, `payload` is an `int` and `occurrence` is a `Clay_ElementId`. Check each result before using its pointer. A failure is also recorded in `frameStatus()`.

```cpp
auto result = ui.imageData(handle, occurrence);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
Clay_ImageElementConfig image{};
image.imageData = *result;
```

### **UiManager::imageData**

#### `template <typename Payload, typename Source> [[nodiscard]] Result<TextureRef*> imageData(CommonViewportHandle<Payload> handle, Source&& payload, Clay_ElementId occurrence, ViewportPresentation presentation = {}) noexcept;`

Declare the image and offer input for the producer. The first payload supplied for this producer during the build is copied or moved into frame storage. Later offers leave it unchanged. Keep borrowed members alive through use. For both operations that accept a payload, `std::remove_cvref_t<Source>` must match `Payload` and `Payload` must be constructible from `Source&&`.

```cpp
auto result = ui.imageData(handle, payload, occurrence);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
Clay_ImageElementConfig image{};
image.imageData = *result;
```

### **UiManager::supplyPayload**

#### `template <typename Payload, typename Source> [[nodiscard]] Status supplyPayload(CommonViewportHandle<Payload> handle, Source&& payload) noexcept;`

Offer input without declaring an image occurrence. The first offer across both `supplyPayload()` and `imageData()` wins. A failed status is also recorded in `frameStatus()`.

```cpp
auto status = ui.supplyPayload(handle, payload);
if (!status) {
    throw FlowUi::FlowUiException(status.error());
}
```

### **UiManager::inputContentElement**

#### `[[nodiscard]] Clay_ElementDeclaration inputContentElement(const Clay_TextElementConfig& textConfig) const;`

Return an input-content declaration with growing width and a height derived from the resolved font metrics. The declaration can be passed directly to Clay.

**Example:**

```cpp
const Clay_ElementDeclaration content = ui.inputContentElement(textConfig);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::toClaySID**

#### `[[nodiscard]] Clay_ElementId toClaySID(std::string_view s);`

Copy the supplied string identity into current-frame storage and return its Clay string ID.

**Example:**

```cpp
const std::string_view name = "toolbar/save";
const Clay_ElementId clayId = ui.toClaySID(name);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::toClayEID**

#### `[[nodiscard]] Clay_ElementId toClayEID(FlowElementID id);`

Bridge a nonzero resolved element ID to its Clay identity in this window.

**Example:**

```cpp
const Clay_ElementId clayId = ui.toClayEID(id);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::toClayEID**

#### `[[nodiscard]] Clay_ElementId toClayEID(GlobalFlowID id);`

Bridge a nonzero global element ID to its Clay identity in this window.

**Example:**

```cpp
const Clay_ElementId clayId = ui.toClayEID(id);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::toClayEID**

#### `[[nodiscard]] Clay_ElementId toClayEID(FlowElementPartID id);`

Bridge a nonzero semantic part ID to its Clay identity in this window.

**Example:**

```cpp
const Clay_ElementId clayId = ui.toClayEID(id);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::createElement**

#### `template <FlowElement Element> [[nodiscard]] ElementBuilder<Element> createElement(const Element&, LocalElementName localName );`

Create a typed builder using a literal local name under the current parent.

**Example:**

```cpp
ui.createElement(counter, "counter")
    .setParameters({.width = 160.0f})
    .draw();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::createElement**

#### `template <FlowElement Element> [[nodiscard]] ElementBuilder<Element> createElement(const Element&, RuntimeElementName localName );`

Resolve a runtime name under the captured parent. Keep the name's backing bytes valid while developer metadata borrows them.

**Example:**

```cpp
ui.createElement(counter, FlowUi::RuntimeName("counter"))
    .setParameters({.width = 160.0f})
    .draw();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::createElement**

#### `template <FlowElement Element> [[nodiscard]] ElementBuilder<Element> createElement(const Element&, IndexedElementName indexedName );`

Resolve an indexed or keyed name under the captured parent. An index follows position, while a stable data key follows the item through reordering.

**Example:**

```cpp
ui.createElement(counter, FlowUi::Indexed("counter", 0))
    .setParameters({.width = 160.0f})
    .draw();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::createElement**

#### `template <FlowElement Element> [[nodiscard]] ElementBuilder<Element> createElement(const Element&, AutoElementName automaticName = AutoID() );`

Use the `AutoID()` call site under the captured parent. Omitting the name selects this overload. Give repeated loop calls distinct explicit identities.

**Example:**

```cpp
ui.createElement(counter, FlowUi::AutoID())
    .setParameters({.width = 160.0f})
    .draw();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::createElement**

#### `template <FlowElement Element> [[nodiscard]] ElementBuilder<Element> createElement(const Element&, GlobalFlowID globalId );`

Use a nonzero global ID scoped to this definition. The example's `id` is a `GlobalFlowID`.

**Example:**

```cpp
ui.createElement(counter, id)
    .setParameters({.width = 160.0f})
    .draw();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::createElement**

#### `template <FlowElement Element> [[nodiscard]] ElementBuilder<Element> createElement(const Element&, FlowElementID resolvedId );`

Use an already resolved, nonzero `FlowElementID` directly.

**Example:**

```cpp
ui.createElement(counter, id)
    .setParameters({.width = 160.0f})
    .draw();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::createElement**

#### `template <FlowElement Element> [[nodiscard]] ElementBuilder<Element> createElement(const Element&, FlowElementPartID partId );`

Use a nonzero `FlowElementPartID` bound to a specific owner.

**Example:**

```cpp
ui.createElement(counter, id)
    .setParameters({.width = 160.0f})
    .draw();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::drawConstructed**

#### `void drawConstructed();`

Close the most recent root opened by ElementBuilder::construct(), including its FlowUi scope and development capture. Each successful construct needs one close.

**Example:**

```cpp
ui.createElement(counter, "panel").construct();
ui.createElement(counter, "child").draw();
ui.drawConstructed();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::setPointerPolicy**

#### `void setPointerPolicy(Clay_ElementId id, PointerPolicy policy) noexcept;`

#### `void setPointerPolicy(FlowElementID id, PointerPolicy policy) noexcept;`

#### `void setPointerPolicy(FlowElementPartID id, PointerPolicy policy) noexcept;`

#### `void setPointerPolicy(GlobalFlowID id, PointerPolicy policy) noexcept;`

Override a surface's hover and primary responses for the active build. The last override for the surface wins. These setters report errors through the current `frameStatus()`. A zero ID records `InvalidElementId`. Calling outside a build records `FrameNotReady`. Recording a declaration can also fail.

```cpp
ui.setPointerPolicy(clayId, {.hover = FlowUi::PointerResponse::Consume,
                            .primary = FlowUi::PointerResponse::Block});
```

### **UiManager::getPreviousFramesInteraction**

#### `[[nodiscard]] const InteractionSnapshot& getPreviousFramesInteraction() const noexcept;`

Borrow the previous completed frame interaction snapshot. It remains the stable source for current element pointer callbacks.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::getCurrentFrameInput**

#### `[[nodiscard]] const FrameInput& getCurrentFrameInput() const noexcept;`

Borrow this frame input in scaled FlowUi layout coordinates; do not retain this reference as an immutable historical snapshot.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::getPreviousFrameInput**

#### `[[nodiscard]] const FrameInput& getPreviousFrameInput() const noexcept;`

Borrow the previous layout-frame input, useful with current input for edge and drag calculations.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::inputFields**

#### `[[nodiscard]] InputFieldManager& inputFields() noexcept;`

Borrow this window InputFieldManager directly; the const overload exposes read-only access.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::inputFields**

#### `[[nodiscard]] const InputFieldManager& inputFields() const noexcept;`

Borrow this window InputFieldManager directly; the const overload exposes read-only access.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::shortcuts**

#### `[[nodiscard]] ShortcutManager& shortcuts() noexcept;`

Borrow this window ShortcutManager directly; the const overload exposes read-only access.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::shortcuts**

#### `[[nodiscard]] const ShortcutManager& shortcuts() const noexcept;`

Borrow this window ShortcutManager directly; the const overload exposes read-only access.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::popups**

#### `[[nodiscard]] PopupManager& popups() noexcept;`

Borrow this window popup placement and dismissal manager directly; the const overload exposes read-only access.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::popups**

#### `[[nodiscard]] const PopupManager& popups() const noexcept;`

Borrow this window popup placement and dismissal manager directly; the const overload exposes read-only access.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::actions**

#### `[[nodiscard]] ActionManager& actions();`

Borrow the attached app-wide action manager directly. A detached UiManager throws FlowUiException.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::actions**

#### `[[nodiscard]] const ActionManager& actions() const;`

Borrow the attached app-wide action manager directly. A detached UiManager throws FlowUiException.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::invoke**

#### `[[nodiscard]] ActionInvocationStatus invoke(ActionCall call);`

Invoke synchronously with the current window and UI manager as the source. Returns `Invoked`, `Empty`, `Unbound` or `Disabled`. Callback exceptions propagate unchanged and application effects persist.

**Example:**

```cpp
const FlowUi::ActionInvocationStatus outcome = ui.invoke(call);
const bool invoked = outcome == FlowUi::ActionInvocationStatus::Invoked;
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::setClipboardText**

#### `[[nodiscard]] Status setClipboardText(std::string_view text) const noexcept;`

Copy text to the attached platform clipboard. Detached, unsupported, and failed platform operations are returned as errors; check the Status.

**Example:**

```cpp
auto result = ui.setClipboardText("Copied text");
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::clipboardText**

#### `[[nodiscard]] Result<std::string> clipboardText() const noexcept;`

Return an owned copy of clipboard text. An empty successful string is valid text; detached/platform failures are errors.

**Example:**

```cpp
auto result = ui.clipboardText();
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const std::string pasted = std::move(*result);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::hasClipboardAccess**

#### `[[nodiscard]] bool hasClipboardAccess() const noexcept;`

Return whether the attached window currently supports immediate clipboard reads and writes; detached managers return false.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::requestCursor**

#### `void requestCursor(CursorType cursorType, uint8_t priority = 0) noexcept;`

Request this frame cursor shape. Highest priority wins; a later equal-priority request may replace the earlier one. Requests reset at frame start.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::resolveFont**

#### `[[nodiscard]] FontId resolveFont(FontFamilyId familyId, uint32_t weight = 400, FontStyle style = FontStyle::Normal) const noexcept;`

Resolve against the attached window's prepared font view. Face ID zero can be an exact match or the startup fallback. An absent family queried through [FontManager::getFamilyId](docs/api/font_manager.md) uses the maximum `FontFamilyId` value. New faces loaded during this build may first appear in a later frame.

**Example:**

```cpp
const FlowUi::FontId font = ui.resolveFont(family, 400, FlowUi::FontStyle::Normal);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::resolveFont**

#### `[[nodiscard]] FontId resolveFont(ResourceKey familyKey, uint32_t weight = 400, FontStyle style = FontStyle::Normal) const noexcept;`

Resolve an application-wide family key in the attached window's prepared frame view. Invalid or unresolved keys select face zero, which can also be a matching face. Resolution does not load fonts.

**Example:**

```cpp
const FlowUi::ResourceKey familyKey{"body"};
const FlowUi::FontId font = ui.resolveFont(familyKey, 400, FlowUi::FontStyle::Normal);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::theme**

#### `template <typename T> [[nodiscard]] Result<std::reference_wrapper<const T>> theme() const noexcept;`

Borrow the active theme, respecting any matching local developer override.

Check the Result before result->get(). The wrapper and extracted reference do not own the payload. Reacquire after theme registry changes; a development override also limits the borrow to its enclosing scope.

**Example:**

```cpp
auto result = ui.theme<FlowUi::FlowUiTheme>();
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const FlowUi::FlowUiTheme& theme = result->get();
const float fontSize = theme.fontSizeMedium;
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::theme**

#### `template <typename T> [[nodiscard]] Result<std::reference_wrapper<const T>> theme(ResourceKey variantName) const noexcept;`

Borrow a registered variant by key, bypassing local developer overrides. Keep the spelling of a runtime input key alive through lookup in developer builds. Check the result before `result->get()` and reacquire the theme after registry changes.

**Example:**

```cpp
auto result = ui.theme<FlowUi::FlowUiTheme>(FlowUi::ResourceKey{"light"});
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const FlowUi::FlowUiTheme& theme = result->get();
const float fontSize = theme.fontSizeMedium;
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::flowTheme**

#### `[[nodiscard]] Result<std::reference_wrapper<const FlowUiTheme>> flowTheme() const noexcept;`

Borrow the active built-in FlowUiTheme through Result<reference_wrapper<const FlowUiTheme>>, including a development local theme scope.

Check the Result before result->get(). The wrapper and extracted reference do not own the payload. Reacquire after theme registry changes; a development override also limits the borrow to its enclosing scope.

**Example:**

```cpp
auto result = ui.flowTheme();
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const FlowUi::FlowUiTheme& theme = result->get();
const float fontSize = theme.fontSizeMedium;
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::elements**

#### `[[nodiscard]] ElementManager& elements();`

Borrow the attached app-wide element manager directly. A detached UiManager throws FlowUiException.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::elements**

#### `[[nodiscard]] const ElementManager& elements() const;`

Borrow the attached app-wide element manager directly. A detached UiManager throws FlowUiException.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

### **UiManager::windowId**

#### `[[nodiscard]] WindowId windowId() const noexcept;`

Return the window whose frame is built by this manager.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiManager.hpp).

## Interaction snapshots and texture values

`PointerPolicy` routes `hover` and `primary` independently in front-to-back order. A default-constructed policy consumes both. A raw Clay hit without a policy passes both through. Typed elements [infer responses from their hooks](docs/api/elements.md#elementbuildersetpointerpolicy) unless explicitly overridden.

| `PointerResponse` | Receives the event | Continues to targets behind |
| --- | --- | --- |
| `Consume` | Yes | No |
| `PassThrough` | Yes | Yes |
| `Ignore` | No | Yes |
| `Block` | No | No |

`InteractionSnapshot` records Clay numeric IDs in `hoveredElementIds`, `pressedElementIds`, `heldElementIds` and `releasedElementIds`. A complete click can place an ID in both the press and release lists in one frame. The four boolean observers accept Clay, local, global and semantic part IDs. They fold strong IDs using the Clay bridge. A direct `false` means the ID is absent.

Primary recipients keep the gesture as the pointer moves, even outside the control. Hover follows the pointer independently. Release activates only recipients still eligible at that position. Losing the consuming owner cancels the gesture. A pass-through observer can drop out independently.

### **InteractionSnapshot::positionsFor**

#### `[[nodiscard]] PrimaryPositions positionsFor(uint32_t clayId) const noexcept;`

`primaryPositions` lists transitions in event order. Each entry contains an `owner`, the consuming Clay ID or zero if none, and optional `Clay_Vector2` values `press` and `release` in window layout coordinates. Only transitions observed in this frame have coordinates. A drag can finish outside its owner with a release coordinate but no `isReleased()` match or `onReleased` callback. Cancellation has no release point.

`positionsFor()` returns the latest matching entry or an empty pair of coordinates with owner zero if absent. Pass zero to look for an unconsumed gesture. Use `FlowIDToClayID()` for a strong ID.

```cpp
const auto& snapshot = ui.getPreviousFramesInteraction();
const auto positions = snapshot.positionsFor(clayId.id);
const bool releaseWithoutActivation = positions.release.has_value() && !snapshot.isReleased(clayId);
```

### **InteractionSnapshot::isHovered**

#### `[[nodiscard]] bool isHovered(Clay_ElementId id) const noexcept;`

Return whether this snapshot records the given element as hovered. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isHovered**

#### `[[nodiscard]] bool isHovered(FlowElementID id) const noexcept;`

Return whether this snapshot records the given element as hovered. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isHovered**

#### `[[nodiscard]] bool isHovered(GlobalFlowID id) const noexcept;`

Return whether this snapshot records the given element as hovered. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isHovered**

#### `[[nodiscard]] bool isHovered(FlowElementPartID id) const noexcept;`

Return whether this snapshot records the given element as hovered. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isPressed**

#### `[[nodiscard]] bool isPressed(Clay_ElementId id) const noexcept;`

Return whether this snapshot records the given element as pressed. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isPressed**

#### `[[nodiscard]] bool isPressed(FlowElementID id) const noexcept;`

Return whether this snapshot records the given element as pressed. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isPressed**

#### `[[nodiscard]] bool isPressed(GlobalFlowID id) const noexcept;`

Return whether this snapshot records the given element as pressed. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isPressed**

#### `[[nodiscard]] bool isPressed(FlowElementPartID id) const noexcept;`

Return whether this snapshot records the given element as pressed. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isHeld**

#### `[[nodiscard]] bool isHeld(Clay_ElementId id) const noexcept;`

Return whether this snapshot records the given element as held. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isHeld**

#### `[[nodiscard]] bool isHeld(FlowElementID id) const noexcept;`

Return whether this snapshot records the given element as held. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isHeld**

#### `[[nodiscard]] bool isHeld(GlobalFlowID id) const noexcept;`

Return whether this snapshot records the given element as held. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isHeld**

#### `[[nodiscard]] bool isHeld(FlowElementPartID id) const noexcept;`

Return whether this snapshot records the given element as held. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isReleased**

#### `[[nodiscard]] bool isReleased(Clay_ElementId id) const noexcept;`

Return whether this snapshot records the given element as released. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isReleased**

#### `[[nodiscard]] bool isReleased(FlowElementID id) const noexcept;`

Return whether this snapshot records the given element as released. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isReleased**

#### `[[nodiscard]] bool isReleased(GlobalFlowID id) const noexcept;`

Return whether this snapshot records the given element as released. The snapshot is read without modifying the current frame.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **InteractionSnapshot::isReleased**

#### `[[nodiscard]] bool isReleased(FlowElementPartID id) const noexcept;`

Return whether this snapshot records the given element as released. The snapshot is read without modifying the current frame.

**Example:**

```cpp
const FlowUi::InteractionSnapshot& snapshot = ui.getPreviousFramesInteraction();
const bool released = snapshot.isReleased(partId);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

### **TextureRef::fromStable**

#### `[[nodiscard]] static constexpr TextureRef fromStable( ResourceDomain domain, ResourceKey key, TextureFitMode fit = TextureFitMode::Contain, bool tint = false) noexcept;`

Create an unresolved texture selector without loading or validating the asset. The supplied domain replaces the input key's domain and preserves the numeric name identity. A `TextureRef` owns no GPU resource. Managers populate the handle, UVs and source dimensions. Applications may adjust `fitMode` (`Stretch`, `Contain`, `Cover` or `None`) and `tintEnabled`.

In developer builds a key created with `ResourceKey::fromName` borrows the spelling. Keep those bytes alive when passing the input key. At runtime `fromStable` retains stable diagnostic text when available. Constant evaluation preserves the original view, so use a spelling with static lifetime.

**Example:**

```cpp
const FlowUi::TextureRef texture = FlowUi::TextureRef::fromStable(
    FlowUi::ResourceDomain::Image, FlowUi::ResourceKey{"branding/logo"}, FlowUi::TextureFitMode::Contain, false);
```

See: [Owning header](include/FlowUi/Public/Core/Service/graphics/TextureRef.hpp).
