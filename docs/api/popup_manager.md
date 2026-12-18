# Popup Manager API

[Public declarations](include/FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp) · [Popup values](include/FlowUi/Public/Core/UserInterface/popups/PopupTypes.hpp)

Submit each open popup once during the active window UI build. `PopupRequest` defaults to parent anchoring, bottom-left to top-left placement, flip/shift overflow handling, hidden first-frame measurement, casual layer, pointer capture, anchor-blocking outside-press dismissal, and Escape dismissal. `expectedSize` supplies an optional positive finite layout-pixel estimate. Missing-anchor, duplicate, and capacity behavior follows the window error policy.

Placement uses the last measured size, then a valid `expectedSize`. With neither, the default first build measures the popup while hidden. When size and anchor geometry are known, `request()` adjusts for overflow before returning. Emit a floating root with the popup's ID and returned configuration whenever `visible` or `measureOnly` is set. Layout supplies a measurement for later builds. Omit an entirely hidden popup.

A duplicate normally produces a diagnostic and returns the first frame. `RejectDuplicate` returns `PopupDuplicateSubmission`. A missing anchor can hide the popup, defer it or select the viewport according to `PopupMissingAnchorPolicy`. Skipping discards the previous measurement.

Placement, dismissal and consumption commit with the window build and roll back if it is canceled. Dismissals requested outside a build update committed state immediately.

## Acquire the manager

Borrow the current window's manager directly from the build callback.

```cpp
auto& manager = ui.popups();
```

In each example, `popupId` has the type shown in that overload. Keep the manager within its owning window's lifetime. Check every `request()` result, even if `frameStatus()` succeeds. A rejected duplicate can be handled locally.

`dismiss()` returns `void` and `consumeDismissed()` returns a direct `bool`. An ordinary `false` means there was no notification to consume. Operational failures in these calls throw and latch the frame error. Stop building and propagate the exception or return a failed status. Managed dispatch cancels the build. Application-side changes survive cancellation. Catching an exception leaves the failure recorded. `UiManager::frameStatus()` checks UI, input field and popup errors in that order.

## Value helpers: FlowUi

### **toClayAttachment**

#### `[[nodiscard]] constexpr Clay_FloatingAttachPointType toClayAttachment( PopupAttachmentPoint point) noexcept`

- **Returns:** `Clay_FloatingAttachPointType`
- **Arguments:** `point`

Convert a popup attachment point to Clay's alignment enum. An unrecognized enum value maps to CLAY_ATTACH_POINT_CENTER_CENTER.

This is a constexpr/noexcept value conversion.

**Example:**

```cpp
const auto attachment = FlowUi::toClayAttachment(FlowUi::PopupAttachmentPoint::BottomLeft);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupTypes.hpp).

## Value helpers: PopupAnchor

### **parent**

#### `[[nodiscard]] static constexpr PopupAnchor parent() noexcept`

- **Returns:** `PopupAnchor`
- **Arguments:** none.

Create an anchor for the current Clay parent. Returns a value descriptor; placement accounts for the anchor when resolving the request.

This constexpr/noexcept factory owns no UI object.

**Example:**

```cpp
const auto anchor = FlowUi::PopupAnchor::parent();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupTypes.hpp).

### **element**

#### `[[nodiscard]] static constexpr PopupAnchor element(FlowElementID id) noexcept`

- **Returns:** `PopupAnchor`
- **Arguments:** `id` window-scoped identity

Create an anchor for a Flow element or semantic part in the current window. Returns an Element descriptor containing the supplied identity value.

Local, global, and semantic part IDs all resolve in the popup's current window; a global name does not select a different window.

**Example:**

```cpp
const auto anchor = FlowUi::PopupAnchor::element(localId);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupTypes.hpp).

### **element**

#### `[[nodiscard]] static constexpr PopupAnchor element(GlobalFlowID id) noexcept`

- **Returns:** `PopupAnchor`
- **Arguments:** `id` window-scoped identity

Create an anchor for a Flow element or semantic part in the current window. Returns an Element descriptor containing the supplied identity value.

Local, global, and semantic part IDs all resolve in the popup's current window; a global name does not select a different window.

**Example:**

```cpp
const auto anchor = FlowUi::PopupAnchor::element(globalId);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupTypes.hpp).

### **element**

#### `[[nodiscard]] static constexpr PopupAnchor element(FlowElementPartID id) noexcept`

- **Returns:** `PopupAnchor`
- **Arguments:** `id` window-scoped identity

Create an anchor for a Flow element or semantic part in the current window. Returns an Element descriptor containing the supplied identity value.

Local, global, and semantic part IDs all resolve in the popup's current window; a global name does not select a different window.

**Example:**

```cpp
const auto anchor = FlowUi::PopupAnchor::element(partId);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupTypes.hpp).

### **pointerSnapshot**

#### `[[nodiscard]] static constexpr PopupAnchor pointerSnapshot() noexcept`

- **Returns:** `PopupAnchor`
- **Arguments:** none.

Create an anchor at the pointer position first resolved for this popup. Returns a value descriptor; the resolved coordinate is retained while the popup remains open.

This constexpr/noexcept factory does not sample input immediately.

**Example:**

```cpp
const auto anchor = FlowUi::PopupAnchor::pointerSnapshot();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupTypes.hpp).

### **pointerFollow**

#### `[[nodiscard]] static constexpr PopupAnchor pointerFollow() noexcept`

- **Returns:** `PopupAnchor`
- **Arguments:** none.

Create an anchor that follows the current frame pointer. Returns a value descriptor sampled when submitted.

This constexpr/noexcept factory owns no pointer state.

**Example:**

```cpp
const auto anchor = FlowUi::PopupAnchor::pointerFollow();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupTypes.hpp).

### **position**

#### `[[nodiscard]] static constexpr PopupAnchor position(Clay_Vector2 value) noexcept`

- **Returns:** `PopupAnchor`
- **Arguments:** `value`

Create an anchor at an explicit window-layout coordinate. Returns a Position descriptor storing the coordinate.

Coordinates use logical layout pixels, not framebuffer pixels.

**Example:**

```cpp
const auto anchor = FlowUi::PopupAnchor::position(Clay_Vector2{24.0f, 48.0f});
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupTypes.hpp).

### **viewport**

#### `[[nodiscard]] static constexpr PopupAnchor viewport() noexcept`

- **Returns:** `PopupAnchor`
- **Arguments:** none.

Create an anchor for the current window viewport rectangle. Returns a descriptor for the current viewport when the request is resolved.

This constexpr/noexcept factory owns no viewport object.

**Example:**

```cpp
const auto anchor = FlowUi::PopupAnchor::viewport();
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupTypes.hpp).

## Public API

### **frameStatus**

#### `[[nodiscard]] Status frameStatus() const noexcept`

- **Returns:** `Status`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** none.

Read the first popup failure recorded for this frame. `UiManager` checks this status during frame completion. A successful status can coexist with a rejected `request()`, so check the request result separately.

**Example:**

```cpp
auto result = manager.frameStatus();
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp).

### **request**

#### `[[nodiscard]] Result<PopupFrame> request(FlowElementID popupId, const PopupRequest& request) noexcept`

- **Returns:** `Result<PopupFrame>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `popupId`, `request` operation configuration

Submit a popup using a local element ID. During an active build a zero ID yields an empty frame. An inactive build, a rejected duplicate or an operational failure returns an error.

**Example:**

```cpp
FlowUi::PopupRequest request{};
request.anchor = FlowUi::PopupAnchor::parent();
request.expectedSize = Clay_Dimensions{240.0f, 160.0f};
auto result = manager.request(popupId, request);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto popup = *result;
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp).

### **request**

#### `[[nodiscard]] Result<PopupFrame> request(GlobalFlowID popupId, const PopupRequest& request) noexcept`

- **Returns:** `Result<PopupFrame>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `popupId`, `request` operation configuration

Submit the popup with a global ID in this window. A zero ID in an active build yields an empty frame. Check for an inactive build, rejected duplicate or operational failure before using the placement.

**Example:**

```cpp
FlowUi::PopupRequest request{};
request.anchor = FlowUi::PopupAnchor::parent();
request.expectedSize = Clay_Dimensions{240.0f, 160.0f};
auto result = manager.request(popupId, request);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto popup = *result;
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp).

### **request**

#### `[[nodiscard]] Result<PopupFrame> request(FlowElementPartID popupId, const PopupRequest& request) noexcept`

- **Returns:** `Result<PopupFrame>`; check success before accessing the value; use `.error()` on failure.
- **Arguments:** `popupId`, `request` operation configuration

Submit a popup using a semantic part ID in this window. A zero ID in an active build yields an empty frame. Check for an inactive build, rejected duplicate or operational failure before using the placement.

**Example:**

```cpp
FlowUi::PopupRequest request{};
request.anchor = FlowUi::PopupAnchor::parent();
request.expectedSize = Clay_Dimensions{240.0f, 160.0f};
auto result = manager.request(popupId, request);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const auto popup = *result;
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp).

### **dismiss**

#### `void dismiss(FlowElementID popupId)`

- **Returns:** `void` (no payload).
- **Arguments:** `popupId`

Dismiss a popup and record a consumable notification. A zero ID is ignored.

During a build the change commits with the frame and is rolled back on cancel. Outside a build it commits immediately. An already submitted popup becomes hidden.

**Example:**

```cpp
manager.dismiss(popupId);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp).

### **dismiss**

#### `void dismiss(GlobalFlowID popupId)`

- **Returns:** `void` (no payload).
- **Arguments:** `popupId`

Dismiss a popup and record a consumable notification. A zero ID is ignored.

During a build the change commits with the frame and is rolled back on cancel. Outside a build it commits immediately. An already submitted popup becomes hidden.

**Example:**

```cpp
manager.dismiss(popupId);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp).

### **dismiss**

#### `void dismiss(FlowElementPartID popupId)`

- **Returns:** `void` (no payload).
- **Arguments:** `popupId`

Dismiss a popup and record a consumable notification. A zero ID is ignored.

During a build the change commits with the frame and is rolled back on cancel. Outside a build it commits immediately. An already submitted popup becomes hidden.

**Example:**

```cpp
manager.dismiss(popupId);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp).

### **consumeDismissed**

#### `[[nodiscard]] bool consumeDismissed(FlowElementID popupId)`

- **Returns:** `bool`.
- **Arguments:** `popupId`

Read and consume one pending popup dismissal. Returns `true` once per notification. Zero, unknown or already-consumed IDs return `false`.

Consumption during a canceled build is rolled back.

**Example:**

```cpp
const auto dismissed = manager.consumeDismissed(popupId);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp).

### **consumeDismissed**

#### `[[nodiscard]] bool consumeDismissed(GlobalFlowID popupId)`

- **Returns:** `bool`.
- **Arguments:** `popupId`

Read and consume one pending popup dismissal. Returns `true` once per notification. Zero, unknown or already-consumed IDs return `false`.

Consumption during a canceled build is rolled back.

**Example:**

```cpp
const auto dismissed = manager.consumeDismissed(popupId);
```

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp).

### **consumeDismissed**

#### `[[nodiscard]] bool consumeDismissed(FlowElementPartID popupId)`

- **Returns:** `bool`.
- **Arguments:** `popupId`

Read and consume one pending popup dismissal. Returns `true` once per notification. Zero, unknown or already-consumed IDs return `false`.

Consumption during a canceled build is rolled back.

**Example:**

```cpp
const auto dismissed = manager.consumeDismissed(popupId);
```

## Build-gated development hooks

### **has_open_popups**

#### `[[nodiscard]] bool has_open_popups() const noexcept`

With `FLOWUI_CONFIG_DEV_MODE` enabled, this returns `true` if any popup from the last committed frame was visible and remains undismissed. Missing or unavailable manager state yields `false`. Memory accounting also requires `FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2`.

See: [Owning header](include/FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp).
