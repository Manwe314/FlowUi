# Viewport Manager API

[Public manager](../../include/FlowUi/Public/Core/managers/ViewPortManager.hpp) · [Common values and commands](../../include/FlowUi/Public/Contracts/renderer/ViewportTypes.hpp) · [Runnable common example](../../tests/demo/CommonViewportDemo.cpp) · [Explicit Vulkan extension](../../include/FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp)

The common viewport API is available with every selected renderer, including builds with `FLOWUI_VIEWPORT_INTEROP=OFF`. It uses logical coordinates, `PixelExtent`, managed resource identities and owned preparation callbacks. Ordinary application headers do not require Vulkan, GLFW or VMA declarations.

A viewport is a window-local producer with one physical output per frame slot. Reacquire its `TextureRef` when constructing each UI frame. The selected renderer owns output allocation, encoding, submission and completion. A recording renderer can execute preparation and retain command traces without claiming rasterized pixels.

## Declare a typed common viewport

Register a `CommonViewportDefinition<Payload, RenderCallback>` through `ViewPortManager::registerCommon`. It owns the nonthrowing callback and returns a window-local `CommonViewportHandle<Payload>`. The callback receives the resolved `ViewportContext` and a const reference to the frame's payload. Return `Result<std::span<const ViewportPrimitive>>` or a checked owning contiguous result such as `Result<std::array<ViewportPrimitive, N>>`.

```cpp
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"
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

At the home element, attach `ui.imageData(handle, payload, elementId)`. Other image elements can attach `ui.imageData(handle, elementId)` in any branch, even before the home. The first successfully supplied payload in UI build order wins for the current frame. The manager owns the value through preparation. Any views or pointers inside it follow their own borrowing rules. Copy values from FlowElement state while its build callback can access the state. Use `ui.supplyPayload(handle, payload)` for a dependency that has no image occurrence. Use `std::monostate` for payload-free definitions.

Clay finishes layout before the producer is called. Every drawable image use contributes to `FollowLargestUiUse`, and each producer renders once per attempt. A demanded producer with no required value returns `ViewportPayloadMissing` from frame preparation. An unused producer needs no data that frame. Each image keeps its own fit and input mapping, including an explicit outside result for positions in letterboxing.

The default `{0, 0}` camera extent resolves from the selected target width and height independently. At `zoom = 1`, each auto axis maps one world unit to one output pixel. Larger targets then show more world. A positive fixed extent keeps the world range fixed through resize at the same zoom. Zoom divides both visible extents around the camera center. `Expand` preserves aspect when both configured extents are fixed. Surface coordinates always use fractional pixels with X right and Y down from the top left. Configure the world Y direction independently and select `World` or `SurfacePixels` per primitive.

Use the context's bounded buffer to append rounded solids, fitted managed images, and singular managed glyphs. `finish()` returns the contiguous result. A borrowed span must remain valid through the ingestion immediately after callback return. Return a local array by value or copy it to context storage before returning. Camera bounds and intersection helpers support application culling. Resource and output failures latch for the candidate. Keep managed keys and catalogue references between frames and resolve fresh use tokens during preparation. The optional text facade uses the selected provider and emits the same glyph primitives as explicit placement.

Read `pointerEvents()` for ordered observations mapped against the last accepted presentation and `pointers()` for current candidate and presented mappings. Each observation identifies its Clay occurrence. Capture can deliver release outside its image. Build new payloads and update the camera through ordinary element logic. Rendering callbacks can run again and should use observations without consuming application actions.

For a complete typed source, producer composition and nested mirror, see the runnable [common viewport demo](../../tests/demo/CommonViewportDemo.cpp). The `Status(CommonViewportContext&) noexcept` authoring path below remains available for existing applications.

## Register a common producer

`App::viewPorts()` returns a checked borrowed manager. `getViewPort()` returns a checked borrowed pointer, which can be null for an absent key. The App/window must outlive the manager, and removal invalidates the corresponding viewport pointer. `Result<bool>` separates operational failure from an existing/absent registration outcome.

This complete helper registers a callback that draws a rounded rectangle:

```cpp
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"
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

Registration and callback replacement are transactional. Callbacks may own move-only captures. `setPrepareCallback(commonCallback)` accepts the exact `Status(CommonViewportContext&) noexcept` contract. A throwing new callback or a callback returning `void` does not satisfy it. `clearPrepareCallback()` clears a common preparation callback; `hasPrepareCallback()` observes its presence.

Preparation callbacks may run for retries and hidden production. They must not advance application simulation. Commands and their nested glyph data are copied synchronously into bounded reusable storage. Their source spans need remain valid only through `draw()`; returned use tokens remain valid only for their preparation attempt. Image/font/glyph tokens expose read-only metadata and cannot be manufactured as successful public values.

## Draw commands and resources

Common commands cover rectangles, rounded fills/borders, managed images/icons, positioned glyph runs, axis-aligned transforms and rectangular clips. Packed colors use RGBA bytes with red in the low byte. Primitive colors are authored **straight sRGB** with independent alpha, matching ordinary UI colors. Rendering converts them to floating-point linear RGB and premultiplies once; callers do not premultiply packed colors. Every color texture samples as linear premultiplied RGBA and every output uses premultiplied source-over blending. Clear colors remain explicitly linear-premultiplied floating-point values.

Obtain resources through `context.resources()`:

| Helper | Input and ownership |
|---|---|
| `useImage(key)` | Registered image key; resolves and retains the publication for this attempt. |
| `useTexture(reference)` | Same-App managed texture publication; foreign or stale identities are rejected. |
| `useIcon(key, extent)` | Registered SVG and requested raster size; may queue a new asynchronous raster upload. |
| `useFont(face)` | Managed font face and immutable metrics revision. |
| `useGlyphRun(run)` | Application-positioned managed glyphs; validates face generation, metrics and catalogue indices. |
| `useViewport(source)` | A producer explicitly declared in this viewport's inputs. |

Every helper and `draw()` failure latches. Ignoring a failed result cannot make the candidate succeed. A valid resource in Queued, Decoding or Uploading state returns `FrameNotReady`; a stale/removed handle returns `ResourceHandleInvalid`, and an unregistered image key returns `ResourceNotFound`. No successful use token is returned before the resource is ready. A failed frame is canceled and can be rebuilt after the ordinary App event pump progresses transfers and observes their completion. The common demo retries this condition with a bounded smoke-test deadline. It does not flush uploads synchronously or substitute an unproven ready state.

`FontManager::managedGlyph()` and `glyphCatalogue()` export stable managed identities and metrics. Supply each glyph's final logical bounds in `PositionedGlyphRun`; this API preserves application placement and does not shape text or reinterpret a glyph index as a Unicode codepoint.

`ViewportPushTransform`/`ViewportPopTransform` compose local geometry transforms with the captured camera. Drawing supports translation and nonnegative axis-aligned scaling; rotation, shear and reflection return an explicit error. Rounded rectangles require uniform effective pixel scaling. `ViewportPushClip`/`ViewportPopClip` intersect nested clips and clamp them to the target. Fractional clips use floor/ceil pixel bounds.

## Declare producer dependencies

Copy a producer's `imageSource()` into the consumer's `ViewPortCreateInfo::inputs` or replace the input set with `setInputs()`. The manager validates window/domain/generation identity and rejects self edges, stale producers and cycles before running callbacks. `useViewport()` and producer texture resolution require this declaration; sampling an undeclared producer cannot bypass the graph.

The planner prepares dependencies before their consumers, propagates output demand and produces each required viewport once per attempt. Graph/configuration mutations are rejected while the current plan is active. Removing and recreating a key gives a new generation; an old `ViewportImageSource` never silently points to the replacement.

## Size, camera and input

The default policy is `FollowLargestUiUse`: all references contribute their framebuffer-scaled width/height, with componentwise maximum demand, eight-pixel quantization and at least four-pixel hysteresis. `FixedPixels` instead uses `pixelExtent`. `ViewportLimitPolicy` chooses explicit rejection or capability clamping. A zero logical extent follows output pixels; an explicit `logicalExtent` keeps coordinates stable while resolution changes.

`preparationLimits` bounds primitive and resource arenas before callbacks run. Defaults are 16,384 primitives and 2,048 resources; configured values must fit the implementation's checked hard limits. Exceeding a limit fails the candidate instead of silently dropping geometry. Resize allocation failure rolls back the complete candidate, retains the old generation for safe lifetime, and cancels the attempted frame rather than presenting an old output as a successful new one.

| Viewport operation | Result |
|---|---|
| `getKey()`, `hasValidSize()`, `getSize()` | Borrowed key, availability and renderer-neutral `PixelExtent`. |
| `metrics()` | Captured view, logical/pixel extent, target generation and camera revision. |
| `setView(view)`, `setLogicalExtent(extent)` | Checked settings for later preparation attempts. |
| `mapInput(position, elementExtent, fit, scale)` | World/logical input mapping, outside/letterbox state and checked inverse camera. |
| `textureRef()`, `imageSource()` | Current managed publication and persistent generation-checked producer identity. |
| `setClearColor(...)`, `clearColor()` | Checked linear premultiplied clear color. |
| `setClearEveryFrame(...)`, `clearEveryFrame()` | Native clear policy; common outputs always clear and replay. |

`mapInput()` handles stretch, contain, cover and native-pixel sizing, including per-axis UI/framebuffer scale. Singular camera transforms return an error. Clearing disabled for a native producer preserves each physical frame slot's own prior content; it does not copy the latest output between slots.

## Produce without a visible UI reference

`requestProduction(source, extent)` schedules an explicit root and its declared dependencies even when its window is minimized or unavailable for presentation. The manager bounds outstanding ticket metadata. Observation and capture queries alone never schedule production.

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

The source binding establishes its payload through the request builder. Binding tokens remain local to the builder and only the root token is passed to `submit()`. An incomplete closure reports `ViewportPayloadMissing`. A duplicate binding is rejected before moving its payload. The manager snapshots the closure's settings when it queues the request. Later camera changes apply to later requests. Hidden production uses its own payloads and submits separately from visible work and other typed requests. The callback has no Clay occurrence or accepted interaction for a hidden job. Keep the manager live while constructing or submitting the builder.

`pollProduction(ticket)` distinguishes Pending, Accepted, Completed, Canceled and Failed. Accepted metadata includes the actual extent, target generation, physical output content revision and submission serial. Completed requires the exact accepted work's completion proof. A transient `FrameNotReady` attempt remains Pending and may retry through the normal event pump.

`cancelProduction()` cancels the caller's pending interest; already accepted work remains owned through its completion. `releaseProduction()` releases ticket metadata and does not cancel or release accepted GPU work. Callers must release ticket metadata after consuming it.

## Native extension

Common viewports are a required renderer contract. `ViewPortManager::capabilities().nativeViewports` reports live native extension availability. Providers document concrete settings and callback types under their own namespace. For Vulkan, enable `FLOWUI_VIEWPORT_INTEROP`, link `FlowUi::VulkanInterop`, and include `FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp`. [Vulkan tutorial](../tutorials/viewports_vulkan_interop.md)

Pass `NativeViewportUiSettings` for shared sizing and producer edges, and `vulkan::VulkanNativeViewportSettings` for Vulkan settings. Register through `vulkan::createNativeViewport()`. Use `getTexture()` and `imageData()` the same way for UI composition. For a hidden native root with typed common dependencies, bind its `ViewportImageSource` as the root in `productionRequest()` and bind the dependencies with their typed payloads. Application-created native assets remain app-owned through retirement. FlowUi retains borrowed managed inputs and owns submission and output publication.

Developer catalogues, timing, memory and capture continue observing the same registry and selected execution. Observation does not schedule hidden work. Native allocation cost distinguishes measured, estimated and unavailable values; unavailable cost is never presented as measured zero.
