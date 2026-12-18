# Action Manager API

[ActionManager](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp) dispatches retained application actions and compact local UI calls. Acquire it through checked `AppService::actions()` or use the borrowed `ui.actions()` during a build. The latter throws if detached.

In the examples, `manager` is the dispatcher, `appActions` is the `AppActions&` returned by `manager.appActions()` and `uiActions` is the `UiActions&` returned by `manager.uiActions()`. The manager owns both interfaces.

```cpp
static unsigned saveCount = 0;
auto managerResult = app.actions();
if (!managerResult) {
    throw FlowUi::FlowUiException(managerResult.error());
}
FlowUi::ActionManager& manager = managerResult->get();
auto& appActions = manager.appActions();
auto& uiActions = manager.uiActions();
auto result = appActions.bind("editor.save",
    [](unsigned& count) { ++count; }, std::ref(saveCount));
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const FlowUi::AppActionCall save = *result;
```

The examples use a process-lifetime `saveCount` so a one-time setup callback can return safely. For application-owned state, retire the binding and let active invocations finish before destroying any borrowed targets. Binding accepts function or member pointers, stateless concrete callables and explicitly borrowed callable objects. Arguments supplied as pointers or `std::ref`/`std::cref` are borrowed. Existing `AppActionCall` values resolve by identity. A `rebind()` affects future calls while active invocations finish their original binding.

`bind()`/`rebind()` return checked `Result<AppActionCall>` while arbitrary callable construction exceptions can propagate. Ordinary invocation returns a direct `ActionInvocationStatus`; typed invocation uses the separate `ActionResult<T>` dispatch-error domain. Callback/result-movement exceptions propagate unchanged and side effects are not rolled back or automatically retried. See [result handling](docs/api/result_handling.md).

Resource names use `ResourceKey`: literals hash at compile time, and runtime text uses `ResourceKey::fromName(text)`. Keep the input spelling alive while its developer-build key is in use. App actions validate `AppAction` domain and app scope before resolving a binding. `select(ResourceKey)` returns `Result<AppActionCall>` and `isBound(ResourceKey)` returns `Result<bool>`; a valid unbound name selects successfully and its membership result is false. `bind`, `rebind`, `unbind` and `setAvailability` accept the same key boundary. `AppActionCall` retains the compact normalized token for invocation and call-based membership queries. A successful `Result<bool>` must be unwrapped to read membership; its boolean conversion reports whether the query succeeded. All names share the same versioned name hash; action domain and window attribution do not alter it.

`UiActions::make()` returns `Result<UiActionCall>`. Invalid, wrong-domain and window-attributed named recipes return selector errors before packing. Anonymous recipes retain their direct callable-type path and cannot reconstruct through an authored-name reference.

UI recipes must be stateless, trivial, concrete and return `void`. `UiActionCall::InlineBytes` holds two pointer widths with a minimum of 16 bytes. Reference arguments require matching lvalues; value arguments are stored in the fixed payload. Fallible argument conversion must happen before the `noexcept make()` call. Release-mode size assertions bound `UiActionCall` and `ActionCall` to 24 and 32 bytes respectively on supported 64-bit targets; development metadata can enlarge them.

`ActionCall{}` is inert. Availability observers do not invoke anything. `AppActionAvailability{.enabled = false}` disables a live app binding; UI calls with an operation are enabled directly. Conditional developer observation methods do not alter these application contracts.

### **AppActions::bind**

#### `template <typename Callable, typename... Resources> [[nodiscard]] Result<AppActionCall> bind(ResourceKey key, Callable&& callable, Resources&&... resources);`

Bind the callable to a valid, unbound application key and return its `AppActionCall`.

**Example:**

```cpp
static unsigned saveCount = 0;
auto result = appActions.bind(FlowUi::ResourceKey{"docs.save"},
    [](unsigned& count) { ++count; }, std::ref(saveCount));
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const FlowUi::AppActionCall save = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **AppActions::bind**

#### `template <typename Callable, typename... Resources> [[nodiscard]] Result<AppActionCall> bind(AppActionDescriptor descriptor, Callable&& callable, Resources&&... resources);`

Bind a valid, unbound application key and copy the descriptor's diagnostic name. This is an alternative to the key-only example above.

**Example:**

```cpp
static unsigned saveCount = 0;
auto result = appActions.bind(
    FlowUi::AppActionDescriptor{.key = FlowUi::ResourceKey{"docs.save"}, .debugName = "Save"},
    [](unsigned& count) { ++count; }, std::ref(saveCount));
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const FlowUi::AppActionCall save = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **AppActions::select**

#### `[[nodiscard]] Result<AppActionCall> select(ResourceKey key) const noexcept;`

Validate the selector domain and app scope, then return a compact logical call. A valid unbound key succeeds; binding membership and availability are resolved during invocation. `Auto` and explicit `AppAction` selectors reach the same binding.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **AppActions::isBound**

#### `[[nodiscard]] Result<bool> isBound(ResourceKey key) const noexcept;`

Validate the selector and return current binding membership. Invalid domain/window attribution returns an error. A valid unbound name returns successful `false`.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **AppActions::isBound**

#### `[[nodiscard]] bool isBound(AppActionCall call) const noexcept;`

Return whether the call currently resolves to a live binding; an empty or unavailable call is false.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **AppActions::unbind**

#### `[[nodiscard]] Result<bool> unbind(ResourceKey key) noexcept;`

Retire a binding and return whether one was removed. Successful false is ordinary absence; already active invocations may finish.

**Example:**

```cpp
auto result = appActions.unbind(key);
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const bool removed = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **AppActions::rebind**

#### `template <typename Callable, typename... Resources> [[nodiscard]] Result<AppActionCall> rebind(ResourceKey key, Callable&& callable, Resources&&... resources);`

#### `template <typename Callable, typename... Resources> [[nodiscard]] Result<AppActionCall> rebind(AppActionDescriptor descriptor, Callable&& callable, Resources&&... resources);`

Replace the existing binding for the same key. Active invocations finish on their original binding. Future calls resolve the replacement. This example assumes `docs.save` is already bound. A missing binding returns an error.

**Example:**

```cpp
static unsigned saveCount = 0;
auto result = appActions.rebind(
    FlowUi::AppActionDescriptor{.key = FlowUi::ResourceKey{"docs.save"}, .debugName = "Save"},
    [](unsigned& count) { ++count; }, std::ref(saveCount));
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const FlowUi::AppActionCall save = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **AppActions::invoke**

#### `[[nodiscard]] ActionInvocationStatus invoke(AppActionCall call);`

Invoke synchronously and directly return Invoked, Empty, Unbound or Disabled. An unavailable call does not run its callable.

Here `call` is an `AppActionCall`, the call type accepted by [shortcut registration](docs/api/shortcut_manager.md). Exceptions from the callback propagate without rollback or retries.

**Example:**

```cpp
const FlowUi::ActionInvocationStatus outcome = appActions.invoke(call);
const bool invoked = outcome == FlowUi::ActionInvocationStatus::Invoked;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **AppActions::invokeFor**

#### `template <typename Result> [[nodiscard]] ActionResult<Result> invokeFor(AppActionCall call);`

Invoke only when the bound result type exactly matches Result. Return ActionResult<Result>, whose errors are Empty, Unbound, Disabled and ResultTypeMismatch. This is distinct from FlowUi::Result<T>.

Callback and owned-result movement exceptions propagate unchanged. Side effects are not rolled back or automatically retried. invokeFor requires nonthrowing destruction of owned payloads; reference and array result types are rejected.

**Example:**

```cpp
auto result = appActions.invokeFor<int>(countCall);
if (!result) {
    const FlowUi::ActionInvokeError error = result.error();
    return; // Handle the dispatch failure in the surrounding application code.
}
const int displayedCount = result.value();
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **AppActions::availability**

#### `[[nodiscard]] AppActionAvailability availability(AppActionCall call) const noexcept;`

Observe effective enabled state directly; empty, unavailable and unbound calls are disabled.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **AppActions::setAvailability**

#### `[[nodiscard]] Result<bool> setAvailability(ResourceKey key, AppActionAvailability availability) noexcept;`

Update the enabled flag of a live binding. Successful false means that no live binding matched the identity.

**Example:**

```cpp
auto result = appActions.setAvailability(key, {.enabled = false});
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const bool updated = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **UiActions::make**

#### `template <typename Operation, typename... Resources> [[nodiscard]] Result<UiActionCall> make( UiActionRecipe<Operation> recipe, Resources&&... resources) const noexcept;`

Pack a stateless, trivial, concrete void-returning UiAction recipe and its arguments into a direct UiActionCall with no retained app binding.

Arguments must match the recipe and fit `UiActionCall::InlineBytes` (two pointer widths, at least 16 bytes). Referenced lvalues must outlive every call copy; value arguments are stored inline. Argument conversion must be nothrow; perform fallible conversion before make(). Size and argument rules are compile-time checks.

**Example:**

```cpp
bool panelOpen = false;
constexpr auto toggle = FlowUi::UiAction("docs.toggle", [](bool& open) { open = !open; });
auto result = uiActions.make(toggle, panelOpen);
if (!result) throw FlowUi::FlowUiException(result.error());
const FlowUi::UiActionCall call = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **ActionManager::ActionManager**

#### `ActionManager() noexcept;`

Construct a detached manager; application code normally obtains the initialized runtime-owned manager.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **ActionManager::~ActionManager**

#### `~ActionManager();`

Release owned service data. The runtime controls the manager's lifetime.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **ActionManager::ActionManager**

#### `ActionManager(const ActionManager&) = delete;`

Copying and moving are disabled as declared; use the runtime-owned instance by reference.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **ActionManager::operator =**

#### `ActionManager& operator=(const ActionManager&) = delete;`

Copying and moving are disabled as declared; use the runtime-owned instance by reference.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **ActionManager::ActionManager**

#### `ActionManager(ActionManager&&) = delete;`

Copying and moving are disabled as declared; use the runtime-owned instance by reference.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **ActionManager::operator =**

#### `ActionManager& operator=(ActionManager&&) = delete;`

Copying and moving are disabled as declared; use the runtime-owned instance by reference.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **ActionManager::appActions**

#### `[[nodiscard]] AppActions& appActions() noexcept;`

Borrow the mutable or const facade for retained application actions. The manager owns this facade.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **ActionManager::appActions**

#### `[[nodiscard]] const AppActions& appActions() const noexcept;`

Borrow the mutable or const facade for retained application actions. The manager owns this facade.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **ActionManager::uiActions**

#### `[[nodiscard]] UiActions& uiActions() noexcept;`

Borrow the mutable or const facade for inline UI action creation. The manager owns this facade.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **ActionManager::uiActions**

#### `[[nodiscard]] const UiActions& uiActions() const noexcept;`

Borrow the mutable or const facade for inline UI action creation. The manager owns this facade.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **ActionManager::invoke**

#### `[[nodiscard]] ActionInvocationStatus invoke(ActionCall call, ActionInvocationSource source = {});`

Invoke synchronously and directly return Invoked, Empty, Unbound or Disabled. An unavailable call does not run its callable.

Here `call` is an `ActionCall`. Callback exceptions propagate without rollback or retries. Use `ui.invoke(call)` during a build or `context.invoke(call)` inside an element hook to record the window and the relevant UI or element source.

**Example:**

```cpp
const FlowUi::ActionInvocationStatus outcome = manager.invoke(call);
const bool invoked = outcome == FlowUi::ActionInvocationStatus::Invoked;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **ActionManager::availability**

#### `[[nodiscard]] ActionAvailability availability(ActionCall call) const noexcept;`

Observe effective enabled state directly; empty, unavailable and unbound calls are disabled.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

### **ActionManager::debugInfo**

#### `[[nodiscard]] std::optional<ActionDebugInfo> debugInfo(ActionCall call) const noexcept;`

Available only with `FLOWUI_CONFIG_DEV_MODE`. Return a direct diagnostic snapshot of the call without invoking it.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).

## Action value types and helpers

`ResourceKey` names application actions through the same resource API as images, fonts, and named UI recipes. A nonzero key does not prove a binding exists. `AppActionCall` stores the normalized numeric token, plus borrowed diagnostic spelling in developer builds, and remains 8 bytes in production. `AppActionDescriptor` carries a `key` and a diagnostic `debugName` copied at bind time. `UiActionRecipe<Fn>` stores its stateless operation and generated identity; use `UiAction()` rather than editing that identity. `ActionCall` wraps either kind and copying it never extends a borrowed resource lifetime. `ActionStableReference` stores a kind and numeric stable identity without a live binding. Numeric reconstruction requires the current `ResourceKeyFormatVersion`; saved JSON action values carry `resourceKeyFormat: 1`. Legacy salted values lacking this format are rejected, and must be reauthored from their names.

`ActionInvocationStatus` contains `Invoked`, `Empty`, `Unbound` and `Disabled`. `ActionInvokeError` additionally describes `ResultTypeMismatch` for typed invocation. `ActionInvocationSource` carries `kind`, `window`, `element` and `sourceId` attribution; it does not own the invoking UI or element. `ActionInvocationSourceKind` identifies direct, UI manager, element-hook or shortcut sources, with additional agentic attribution when enabled. Developer builds also expose `ActionSourceLocation::current(...)` and `ActionDebugInfo` snapshots; their source/name text remains borrowed.

### **AppActionCall::operator bool**

#### `[[nodiscard]] constexpr explicit operator bool() const noexcept;`

Return whether the call contains a nonempty operation identity. This does not resolve app binding, resource lifetime or enabled state.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **UiActionCall::operator bool**

#### `[[nodiscard]] constexpr explicit operator bool() const noexcept;`

Return whether the call contains a nonempty operation identity. This does not resolve app binding, resource lifetime or enabled state.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionCall::operator bool**

#### `[[nodiscard]] constexpr explicit operator bool() const noexcept;`

Return whether the call contains a nonempty operation identity. This does not resolve app binding, resource lifetime or enabled state.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **UiActionCall::UiActionCall**

#### `constexpr UiActionCall() noexcept = default;`

Create an empty UI call. Obtain populated calls from UiActions::make().

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionCall::ActionCall**

#### `constexpr ActionCall() noexcept;`

Construct an empty type-erased call.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionCall::ActionCall**

#### `constexpr ActionCall(AppActionCall call) noexcept;`

Wrap an app call without creating a binding. An invalid ID becomes an empty call.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionCall::ActionCall**

#### `constexpr ActionCall(UiActionCall call) noexcept;`

Wrap an inline UI call without extending the lifetime of its borrowed resources.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionCall::kind**

#### `[[nodiscard]] constexpr ActionCallKind kind() const noexcept;`

Return the stored representation: None, App, Ui, or the unresolved UiRecipe representation. This is an observation, not dispatch.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionCall::stableReference**

#### `[[nodiscard]] constexpr ActionStableReference stableReference() const noexcept;`

Return a reproducible app identity or an unresolved UI recipe identity. A normal inline UI call only exposes its recipe identity in development builds when reconstructable; otherwise this returns an empty reference. It does not serialize borrowed UI argument values.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionCall::fromStable**

#### `[[nodiscard]] static constexpr ActionCall fromStable( ActionCallKind kind, uint64_t stableId, uint32_t formatVersion) noexcept;`

An `App` identity becomes an `AppActionCall`. A serialized `Ui` identity becomes an unresolved `UiRecipe`. A zero ID, unsupported kind or unknown format version yields an empty call. Reconstruction creates no binding and restores no borrowed resources. Dispatch reports `Unbound` when the recipe is unavailable.

**Example:**

```cpp
const FlowUi::ActionCall call{original};
const auto stable = call.stableReference();
const FlowUi::ActionCall restored = FlowUi::ActionCall::fromStable(stable.kind, stable.id, FlowUi::ResourceKeyFormatVersion);
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionResult<Result>::ActionResult**

#### `ActionResult(Result result);`

Own a successful result value; copying/moving that value may throw.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionResult<Result>::ActionResult**

#### `ActionResult(ActionInvokeError error) noexcept;`

Store a dispatch failure without running a callable.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionResult<Result>::hasValue**

#### `[[nodiscard]] bool hasValue() const noexcept;`

Return whether invocation produced an owned result.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionResult<Result>::operator bool**

#### `[[nodiscard]] explicit operator bool() const noexcept;`

Return hasValue(); inspect this before value().

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionResult<Result>::value**

#### `[[nodiscard]] Result& value() &;`

Borrow the successful value mutably; failure throws std::bad_optional_access.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionResult<Result>::value**

#### `[[nodiscard]] const Result& value() const&;`

Borrow the successful value immutably; failure throws std::bad_optional_access.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionResult<Result>::value**

#### `[[nodiscard]] Result&& value() &&;`

Move from the successful value; failure throws std::bad_optional_access. The returned reference must not outlive this ActionResult.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionResult<Result>::error**

#### `[[nodiscard]] ActionInvokeError error() const noexcept;`

Return the dispatch error; meaningful only on failure.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionResult<void>::success**

#### `[[nodiscard]] static ActionResult success() noexcept;`

Create the successful no-value outcome.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionResult<void>::ActionResult**

#### `ActionResult(ActionInvokeError error) noexcept;`

Create a failed no-value outcome.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionResult<void>::hasValue**

#### `[[nodiscard]] bool hasValue() const noexcept;`

Return whether the void action completed successfully.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionResult<void>::operator bool**

#### `[[nodiscard]] explicit operator bool() const noexcept;`

Return whether invocation succeeded. Check this before treating the void action as complete.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionResult<void>::value**

#### `void value() const noexcept;`

No-value compatibility observer. This performs no success validation; always check bool/hasValue() first.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **ActionResult<void>::error**

#### `[[nodiscard]] ActionInvokeError error() const noexcept;`

Return the dispatch error; meaningful only on failure.

**Example:**

```cpp
auto result = appActions.invokeFor<void>(save);
if (!result) {
    const FlowUi::ActionInvokeError error = result.error();
    return; // Handle the dispatch failure before continuing.
}
result.value(); // No payload; the invocation's success was checked above.
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **FlowUi::UiAction**

#### `template <typename Fn> [[nodiscard]] constexpr auto UiAction(Fn fn) noexcept;`

Create a recipe whose identity follows the concrete callable type. The operation must be empty, trivial, default constructible, non-generic and return void. Development builds append an optional ActionSourceLocation argument recording the definition location.

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

### **FlowUi::UiAction**

#### `template <typename Fn> [[nodiscard]] constexpr auto UiAction(ResourceKey key, Fn fn) noexcept;`

Create a recipe with a shared resource name token. Literal keys hash during constant evaluation; runtime names use the explicit factory. Reusing that name denotes the same authored recipe identity; keep the operation signature consistent. Development builds append an optional ActionSourceLocation argument recording the definition location.

**Example:**

```cpp
bool open = false;
constexpr auto recipe = FlowUi::UiAction("docs.toggle", [](bool& value) { value = !value; });
auto result = uiActions.make(recipe, open);
if (!result) throw FlowUi::FlowUiException(result.error());
const FlowUi::UiActionCall call = *result;
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp).

## Checked development catalogue and preview hooks

These inspection and reconstruction APIs require `FLOWUI_CONFIG_DEV_MODE`. Neither invokes the application action.

### **ActionManager::makeDevActionCall**

#### `[[nodiscard]] std::optional<ActionCall> makeDevActionCall(ActionCallKind kind, std::uint64_t stableId, std::uint64_t expectedCallableTypeHash = 0, std::uint64_t expectedResultTypeHash = 0) const noexcept`

For an application action, each nonzero expected hash must match the live binding. A UI recipe needs a reconstructable prototype without bound resources. Missing, incompatible or unreconstructable entries return `std::nullopt`. Kind `None` and ID zero produce an engaged optional containing an empty call.

### **ActionManager::visitDevActions**

#### `[[nodiscard]] Result<bool> visitDevActions( void* userData, DevActionVisitor visitor) const noexcept;`

Synchronously visit borrowed catalogue entries. Successful true means the visit completed; successful false means a visitor stopped early or storage/visitor was unavailable. Thrown visitor/storage failures are converted to structured errors. Do not retain views or references to their metadata beyond the call.

**Example:**

```cpp
#if FLOWUI_CONFIG_DEV_MODE
std::size_t boundCount = 0;
auto result = manager.visitDevActions(&boundCount,
    [](void* userData, const FlowUi::ActionManager::DevActionView& view) {
        auto& count = *static_cast<std::size_t*>(userData);
        if (view.debug.bound) ++count;
        return true;
    });
if (!result) {
    throw FlowUi::FlowUiException(result.error());
}
const bool completed = *result;
#endif
```

See: [Owning header](include/FlowUi/Public/Core/Service/managers/ActionManager.hpp).
