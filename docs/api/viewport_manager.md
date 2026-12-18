# Viewport Manager API

[Public manager](include/FlowUi/Public/Core/Service/managers/ViewPortManager.hpp) · [Common values and commands](include/FlowUi/Public/Contracts/renderer/ViewportTypes.hpp) · [Common viewport tests](tests/cases/render/Viewport.cpp) · [Explicit Vulkan extension](include/FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp)

The common viewport API is available with every selected renderer, including builds with `FLOWUI_VIEWPORT_INTEROP=OFF`. It uses logical coordinates, `PixelExtent`, managed resource identities and owned preparation callbacks. Ordinary application headers do not require Vulkan, GLFW or VMA declarations.

A viewport is a window-local producer with one physical output per frame slot. Reacquire its `TextureRef` when constructing each UI frame. The selected renderer owns output allocation, encoding, submission and completion. A recording renderer can execute preparation and retain command traces without claiming rasterized pixels.

## Declare a typed common viewport

Register a `CommonViewportDefinition<Payload, RenderCallback>` through `ViewPortManager::registerCommon`. It owns the nonthrowing callback and returns a window-local `CommonViewportHandle<Payload>`. The callback receives the resolved `ViewportContext` and a const reference to the frame's payload. Return `Result<std::span<const ViewportPrimitive>>` or a checked owning contiguous result such as `Result<std::array<ViewportPrimitive, N>>`.

```cpp
#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"
#include <array>

struct IndicatorPayload {
    float position = 0;
};

[[nodiscard]] auto registerIndicator(FlowUi::ViewPortManager& viewports) noexcept
    -> FlowUi::Result<FlowUi::CommonViewportHandle<IndicatorPayload>> {
    using namespace FlowUi;
    auto render = [](ViewportContext& viewport, const IndicatorPayload& payload) noexcept
        -> Result<std::array<ViewportPrimitive, 2>> {
        return std::array<ViewportPrimitive, 2>{
            ViewportSolid{
                .placement = {.bounds = {payload.position, -8, 12, 16}},
                .fillRgba8 = 0xff70bc30u},
            ViewportSolid{
                .placement = {.bounds = {0, 0, viewport.surfaceBounds().width, 2},
                              .space = ViewportSpace::SurfacePixels},
                .fillRgba8 = 0xff604020u}};
    };
    return viewports.registerCommon(CommonViewportDefinition<IndicatorPayload, decltype(render)>{
        .key = "example/indicator", .render = render});
}
```

Register the producer once during setup. In the builder, supply the payload and place an image using the same Clay occurrence ID passed to `imageData()`. Both operations are checked. The following launch helper uses `registerIndicator` above.

```cpp
#include <FlowUi/Public/Core/BootStrap/Flow.hpp>

[[nodiscard]] FlowUi::RunResult runIndicator(const FlowUi::AppConfig& config) {
    return FlowUi::run(config,
        [](FlowUi::AppService& app, FlowUi::UiManager& ui) {
            auto& viewports = FlowUi::ValueOrThrow(app.viewPorts(ui.windowId())).get();
            const auto handle = FlowUi::ValueOrThrow(
                viewports.getCommon<IndicatorPayload>("example/indicator"));
            const auto occurrence = ui.toClaySID("preview/indicator");
            const IndicatorPayload payload{.position = 12.0f};
            FlowUi::ValueOrThrow(ui.supplyPayload(handle, payload));

            Clay_ElementDeclaration panel{};
            panel.layout.sizing = {CLAY_SIZING_FIXED(200), CLAY_SIZING_FIXED(120)};
            panel.image.imageData = FlowUi::ValueOrThrow(ui.imageData(handle, occurrence));
            CLAY(occurrence, panel) {}
        },
        [](FlowUi::AppService& app) {
            auto& viewports = FlowUi::ValueOrThrow(app.viewPorts(app.mainWindowId())).get();
            (void)FlowUi::ValueOrThrow(registerIndicator(viewports));
        });
}
```

Check the [launch result](docs/api/app.md) in the host. A callback host can accept the run before setup. Keep borrowed state alive and continue delivering turns through retirement.

A single home element can combine both calls with `FlowUi::ValueOrThrow(ui.imageData(handle, payload, occurrence))`. Other images may request the same output with their own occurrence IDs even before the home element is built. Use `supplyPayload()` for dependencies with no image. The first successful payload in UI build order wins for this frame. The manager owns the value through preparation. Pointers or views inside it still borrow their targets. Copy data from element state during its callback. Choose `std::monostate` for payload-free definitions.

Clay finishes layout before the producer is called. Every drawable image use contributes to `FollowLargestUiUse`, and each producer renders once per attempt. A demanded producer with no required value returns `ViewportPayloadMissing` from frame preparation. An unused producer needs no data that frame. Each image keeps its own fit and input mapping, including an explicit outside result for positions in letterboxing.

The default `{0, 0}` camera extent resolves from the selected target width and height independently. At `zoom = 1`, each auto axis maps one world unit to one output pixel. Larger targets then show more world. A positive fixed extent keeps the world range fixed through resize at the same zoom. Zoom divides both visible extents around the camera center. `Expand` preserves aspect when both configured extents are fixed. Surface coordinates always use fractional pixels with X right and Y down from the top left. Configure the world Y direction independently and select `World` or `SurfacePixels` per primitive.

Use the context's bounded buffer to append rounded solids, fitted managed images, and singular managed glyphs. `finish()` returns the contiguous result. A borrowed span must remain valid through the ingestion immediately after callback return. Return a local array by value or copy it to context storage before returning. Camera bounds and intersection helpers support application culling. Resource and output failures latch for the candidate. Keep managed keys and catalogue references between frames and resolve fresh use tokens during preparation. The optional text facade uses the selected provider and emits the same glyph primitives as explicit placement.

Read `pointerEvents()` for ordered observations mapped against the last accepted presentation and `pointers()` for current candidate and presented mappings. Each observation identifies its Clay occurrence. Capture can deliver release outside its image. Build new payloads and update the camera through ordinary element logic. Rendering callbacks can run again and should use observations without consuming application actions.

The [common viewport tests](tests/cases/render/Viewport.cpp) exercise geometry ownership, painter order and clipping. The `Status(CommonViewportContext&) noexcept` authoring path below remains available for existing applications.

## Register a common producer

[`AppService::viewPorts(window)`](include/FlowUi/Public/Core/Service/AppService.hpp) returns a checked manager reference. Borrow it on the owner thread while that window and its service are live. An additional window has its own registry and needs its own registration.

For command-based drawing, call `create` during setup. This helper registers a rounded rectangle.

```cpp
#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"
#include <array>

[[nodiscard]] FlowUi::Result<bool>
registerCanvas(FlowUi::ViewPortManager& manager) noexcept {
    return manager.create(
        "canvas", FlowUi::ViewPortCreateInfo{
            .logicalExtent = {320, 200},
            .pixelExtent = {320, 200},
            .sizingPolicy = FlowUi::ViewportSizingPolicy::FixedPixels},
        [](FlowUi::CommonViewportContext& context) noexcept -> FlowUi::Status {
            const std::array<FlowUi::ViewportCommand, 1> commands{
                FlowUi::ViewportRectangle{
                    .bounds = {20, 20, 160, 80},
                    .cornerRadii = {12, 12, 12, 12},
                    .colorRgba8 = 0xff806040u}};
            return context.draw(commands);
        });
}
```

Registration and callback replacement are transactional. Callbacks may own move-only captures. `setPrepareCallback(commonCallback)` requires the exact `Status(CommonViewportContext&) noexcept` contract. `clearPrepareCallback()` clears the common preparation callback and `hasPrepareCallback()` observes its presence.

Preparation may run again or for hidden production. Keep simulation updates in application logic. `draw()` copies commands and nested glyph data synchronously into bounded storage. Source spans need remain valid only through that call. Image, font and glyph tokens expose read-only metadata and belong to this preparation attempt.

## Draw commands and resources

Common commands cover rectangles, rounded fills/borders, managed images/icons, positioned glyph runs, axis-aligned transforms and rectangular clips. Packed colors use RGBA bytes with red in the low byte. Primitive colors are authored **straight sRGB** with independent alpha, matching ordinary UI colors. Rendering converts them to floating-point linear RGB and premultiplies once. Callers do not premultiply packed colors. Every color texture samples as linear premultiplied RGBA and every output uses premultiplied source-over blending. Clear colors remain explicitly linear-premultiplied floating-point values.

Use `context.resources()` to resolve managed inputs during preparation.

| Helper | Input and ownership |
|---|---|
| `useImage(key)` | Resolves a registered image and retains its publication for this attempt. |
| `useTexture(reference)` | Accepts a managed texture from the same application. Foreign or stale identities fail. |
| `useIcon(key, extent)` | Requests an SVG raster at the given size when icons are enabled. This can queue an asynchronous upload. |
| `useFont(face)` | Captures a managed font face and immutable metrics revision. |
| `useGlyph(reference)` | Resolves a single `ManagedGlyphReference` for typed glyph placement. |
| `useGlyphRun(run)` | Checks face generation, metrics and catalogue indices for positioned glyphs. |
| `useViewport(source)` | Requires a producer declared in this viewport's inputs. |

A failed resource helper or `draw()` latches the failure for the attempt. A required image key that is absent reports `ResourceNotFound`. A stale handle reports `ResourceHandleInvalid`. A resource still queued, decoding or uploading can return `FrameNotReady`. Wait for required inputs to become ready before demanding the producer. Ordinary UI image fallback does not satisfy a required viewport input.

[Runtime maintenance](docs/concepts/frame_lifecycle.md) progresses transfers. A provider can defer frame admission before the builder runs. A builder or preparation callback that fails after admission cancels unsubmitted work and can stop the run. Explicit offscreen production can report a failed ticket even for `FrameNotReady`. Review the error before issuing a new request.

`FontManager::managedGlyph()` and `glyphCatalogue()` export stable managed identities and metrics. Supply each glyph's final logical bounds in `PositionedGlyphRun`. This API preserves application placement and does not shape text or reinterpret a glyph index as a Unicode codepoint.

`ViewportPushTransform`/`ViewportPopTransform` compose local geometry transforms with the captured camera. Drawing supports translation and nonnegative axis-aligned scaling. Rotation, shear and reflection return an explicit error. Rounded rectangles require uniform effective pixel scaling. `ViewportPushClip`/`ViewportPopClip` intersect nested clips and clamp them to the target. Fractional clips use floor/ceil pixel bounds.

## Declare producer dependencies

Copy a producer's `imageSource()` into the consumer's `ViewPortCreateInfo::inputs` or replace the input set with `setInputs()`. The manager validates window/domain/generation identity and rejects self edges, stale producers and cycles before running callbacks. `useViewport()` and producer texture resolution require this declaration. Sampling an undeclared producer cannot bypass the graph.

The planner prepares dependencies before their consumers, propagates output demand and produces each required viewport once per attempt. Graph/configuration mutations are rejected while the current plan is active. Removing and recreating a key gives a new generation. An old `ViewportImageSource` never silently points to the replacement.

## Size, camera and input

`FollowLargestUiUse` takes the maximum framebuffer-scaled demand on each axis across drawable uses. It rounds up in eight-pixel steps, with a minimum of eight pixels and at least four pixels of hysteresis. `FixedPixels` uses `CommonViewportSettings::fixedPixelExtent` for typed producers and `ViewPortCreateInfo::pixelExtent` for the command API. `ViewportLimitPolicy` selects rejection or capability clamping. Zero logical extent follows output pixels. Explicit `logicalExtent` keeps coordinates stable as resolution changes.

`preparationLimits` reserves capacity before callbacks run. The defaults are 16,384 primitives and 2,048 resources. Valid limits are 1 to 1,048,576 primitives and 1 to 65,536 resources. Exceeding capacity fails the candidate. A failed resize retains the previous generation for safe retirement and cancels the attempted frame.

### Manager operations

| Checked operation | Success and absence |
| --- | --- |
| `create(key, info, ...)` | Returns true on registration. A duplicate key fails with `ViewportKeyCollision`. |
| `contains(key)`, `remove(key)` | Return false for a valid absent key. Removal invalidates the borrowed facade. |
| `getViewPort(key)` | Borrows a mutable or const facade until removal or window retirement. A valid absent key succeeds with a null pointer. |
| `getTexture(key)` | A valid absent key succeeds with an unavailable reference. The configured policy selects fallback or skipping. |
| `getCommon<Payload>(key)` | Returns a handle for the current generation. Absence fails with `ViewportNotFound`. An incompatible producer or payload type fails with `ResourceHandleInvalid`. |
| `setCamera(handle, camera)`, `setInputs(handle, inputs)`, `setClearColor(handle, color)` | Check `Status` when updating a typed producer before planning. |
| `input(handle, occurrence)` | Returns `Result<ViewportInputSnapshot>` during the UI build. Its spans expire with the frame. Events refer to the last accepted presentation. |
| `remove(handle)` | Checks and removes that exact typed generation. Check the returned `Status`. |

### Borrowed facade

| Viewport operation | Result |
|---|---|
| `getKey()` | A `ResourceKey` value. Its numeric identity is copied. Any diagnostic spelling can borrow storage, so copy the text separately to retain it. |
| `hasValidSize()`, `getSize()` | Availability and renderer-neutral `PixelExtent`. |
| `metrics()` | Captured view, logical/pixel extent, target generation and camera revision. |
| `setView(view)`, `setLogicalExtent(extent)` | Checked settings for later preparation attempts. |
| `mapInput(position, elementExtent, fit, scale)` | World/logical input mapping, outside/letterbox state and checked inverse camera. |
| `textureRef()`, `imageSource()` | Current managed publication and persistent generation-checked producer identity. |
| `setClearColor(...)`, `clearColor()` | Checked linear premultiplied clear color. |
| `setClearEveryFrame(...)`, `clearEveryFrame()` | Native clear policy. Common outputs always clear and replay. |

`mapInput()` handles stretch, contain, cover and native-pixel sizing, including per-axis UI/framebuffer scale. Singular camera transforms return an error. Clearing disabled for a native producer preserves each physical frame slot's own prior content. It does not copy the latest output between slots.

## Produce without a visible UI reference

`requestProduction(source, extent)` queues a live source and its declared dependencies when none require payloads. A minimized window can still produce offscreen output. Observation and capture queries alone schedule nothing.

Two zero dimensions request the current size. One zero dimension is invalid. A fixed-size producer requires its configured extent. Oversize requests follow the viewport limit policy. At most 64 ticket records can be outstanding per manager, including terminal results. Release observed records to recover capacity.

A typed producer with a required payload can use `requestProduction(handle, payload, extent)` when its dependencies need no payloads. For a graph with payload-bearing dependencies, bind each required producer in an owning request and submit its root. The following code belongs in a function returning `Result<ViewportProductionTicket>`. Here `producer` and `preview` are typed handles and the preview declares the producer in its inputs.

```cpp
auto request = viewports.productionRequest();
if (!request)
    return FlowUi::unexpectedError(request.error());
const auto sourceBinding = request->bind(producer, sourcePayload);
if (!sourceBinding)
    return FlowUi::unexpectedError(sourceBinding.error());
const auto rootBinding = request->bind(preview, previewPayload);
if (!rootBinding)
    return FlowUi::unexpectedError(rootBinding.error());
return request->submit(*rootBinding, {640, 480});
```

Bind each required dependency and the root at most once using live identities from the same window and domain. A duplicate binding fails before moving its payload. The manager rejects unrelated inputs, stale generations and cycles. An incomplete closure reports `ViewportPayloadMissing`. Tokens belong to their builder. A successful `submit()` consumes it. Abandoning the builder releases its retained payloads. Keep the manager live throughout construction and submission.

The request snapshots settings when queued. Later camera updates apply to later requests. Hidden production uses its own payloads and submits separately from visible work and other typed requests. A hidden job has no Clay occurrence or accepted interaction.

- Check `pollProduction(ticket)` for `Pending`, `Accepted`, `Completed`, `Canceled` or `Failed`. Acceptance records the actual extent, target generation, physical content revision and submission serial. Completion requires proof for that exact work.
- `cancelProduction(ticket)` cancels pending, unplanned work and drops its inputs. Repeating a successful cancellation is safe. Active planning, preparation or admission can prevent cancellation.
- `releaseProduction(ticket)` frees the record and invalidates every copy of the ticket. Releasing pending, unplanned work also removes it from scheduling. Active planning or preparation can block release. Accepted graphics work stays protected through completion. Check the result even after cancellation.

## Native extension

Check `viewports.capabilities().nativeViewports` for live native support. For Vulkan, enable `FLOWUI_VIEWPORT_INTEROP`, link `FlowUi::VulkanInterop` and include [`FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp`](include/FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp). See the [Vulkan tutorial](docs/tutorials/viewports_vulkan_interop.md).

Pass `NativeViewportUiSettings` for shared sizing and producer edges and `vulkan::VulkanNativeViewportSettings` for recording mode and output access. Check `vulkan::createNativeViewport()` for registration success. The callbacks run later when the output is demanded. Use `getTexture()` and `ui.imageData()` for UI composition. For a hidden native root, bind its `ViewportImageSource` and the typed payloads of its dependencies in `productionRequest()`.

- `InPass` uses `Status(const InPassContext&) noexcept` to record into a begun secondary buffer inside the managed pass.
- `SeparatePass` uses `Result<OutputBoundary>(const RawViewportContext&) noexcept` to record in a begun primary buffer. Close any passes opened by the callback and return the final output access.
- Optional preparation uses `Result<Value>(PrepareContext&) noexcept`. The nonvoid value must be trivially copyable and nothrow move constructible. Recording receives it by const reference as a second argument. Failure skips recording.

FlowUi owns command submission, managed input retention and output publication. Borrowed buffers and contexts expire on callback return.

### Releasing native assets

For [registered native groups](include/FlowUi/Public/Contracts/renderer/NativeViewportResources.hpp), `NativeResourceAccess::adopt` accepts a group and its dependencies. Use `useOf(owner.handle())` to identify a registered dependency. Reset or destroy the move-only owner while storage is alive. Reset drops the application's reference. Storage retains the group for outstanding uses.

For application-owned objects, use the [Vulkan use and cleanup API](include/FlowUi/Public/Providers/renderer/vulkan/NativeUse.hpp).

1. Call `registerNativeCleanup` before creating child objects from borrowed device roots. Keep its state alive through successful cleanup or explicit unregistration. Terminal cleanup runs after quiescence while those roots are still live.
2. To track an attempt, call `retainNativeUse(app, context.useReceipt)` during preparation or recording. Both offer the same receipt. Retain it once, then check `pollNativeUse`. The snapshot's `retired()` covers completion, discard or certified terminal cleanup. Pending, accepted and uncertain uses still block destruction.
3. To stop new uses by a producer, call `detachNativeViewport` and poll `pollNativeRetirement` for that generation. Check other users of shared assets independently.
4. Destroy an application-owned asset only after preventing new uses and establishing retirement for **every** use, or in the certified cleanup action. `releaseNativeUse` drops an observation and grants no destruction permission. Unregister cleanup only after independently retiring and destroying the covered objects.

Developer catalogues, timing, memory and capture observe the same registry. Observation schedules no hidden work. Native allocation cost distinguishes measured, estimated and unavailable values.
