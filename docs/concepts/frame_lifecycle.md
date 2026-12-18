# Frame Lifecycle

## One managed run

Call [`FlowUi::run`](docs/api/app.md) once with a window builder and optional setup. FlowUi binds its runtime to the calling thread. The selected driver supplies maintenance turns and visual opportunities. `RunRejected` means launch failed. The native driver blocks through retirement and returns `RunCompleted` with the terminal status. The browser and other callback drivers can return `RunAccepted` before startup. Keep borrowed captures alive through retirement and let the host continue delivering turns even after requesting a stop.

| Phase | Owner-thread work | Decision before proceeding |
| --- | --- | --- |
| Startup | Initialize the platform, register input, bind the main target and start the renderer domain. | A pending operation keeps its identity and resumes on a later maintenance turn. |
| Resources | Attach storage, initialize managers and window graphics, publish the default font. | Wait for required uploads. Native startup drains transfers once. A ticket-based renderer must prove readiness for every required upload. |
| Setup | Publish service access and invoke setup once. | Failure or a stop request leads to retirement. A successful setup returns to the driver before the first visual turn. |
| Maintenance | Poll input, process a bounded request epoch, collect completion reports, reconcile targets and progress closing windows. | Urgent work requests another turn. Waiting work requests a finite retry deadline. Maintenance continues even when there are no visual offers. |
| Visible sweep | Consider each eligible window in order. Admit at most one frame per window. | A pending admission leaves frame state and queued input untouched and lets other windows proceed. |
| Retirement | Stop admissions, revoke partial operations, seal storage, prove graphics release and dispose of owned state. | Only certified terminal progress lets the driver release the runtime. An observed error alone cannot grant permission. |

`AppConfig::renderer.framesInFlight` chooses the number of frame slots. Invalid counts are rejected at launch. Slots cover command buffers, fences, semaphores, UI arenas and per-frame resources. Each window tracks its own frame number and timestamp. Shared maintenance polls input before the window sweep.

## Window lifetime

`app.requestWindow(config, builder)` reserves an identity. Core owns the queued configuration and builder. Construction proceeds in request order at a safe point. A pending binding or renderer step retains its own stable state. `app.hasWindow(id)` becomes true only after successful publication. Existing eligible windows can continue while another request waits.

`app.requestWindowClose(id)` can cancel construction before publication. A live closing window stops accepting visible frames and offscreen jobs. After input delivery is quiesced, a graphics drain must finish before the window's UI, storage and host target can be released. If global shutdown intervenes, remaining graphics work becomes part of the terminal proof. Closing the main window stops the run by default.

## Begin Frame

Only a fresh visual opportunity can run a visible sweep. A deferring renderer attempts admission before the selected window advances replay state, consumes input, updates timing or begins storage. A pending result schedules a later retry. The immediate native renderer retains its regular synchronous admission order. A successful attempt must finish or unwind in this turn. No Clay context, frame storage lease or borrowed input view can remain active across a yield.

Each window measures elapsed time from its previous begin call. `FrameInput::dt` drives caret blinking, key repeat, scroll updates and user element timing.

The [runtime](src/FlowUi/Private/Core/Runtime/AppRuntime.cpp) asks the selected renderer for the window's `frameSlot`. It starts viewport tracking for that slot and opens a storage frame with the window ID, slot and new frame number. This frame also supplies the font publication used during layout and rendering.

A slot can recur while a resource is still in use elsewhere. [Storage](include/FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.hpp) tracks accepted submissions by their exact receipts. Reclamation requires the corresponding completion proofs or a certified drain covering those uses. Slot rotation and the largest reported serial alone provide no such guarantee.

FlowUi drains the selected window's queued input into its current frame snapshot.
This is still window/input-space data. FlowUi then computes layout-space values
using `AppConfig::ui.uiScale`, the current logical window extent, and the current
framebuffer extent.

Two scale relationships determine how pointer coordinates and UI dimensions reach the screen.

- Input is divided by `uiScale` before Clay sees it.
- UI-to-framebuffer scale is computed so render commands can later be converted into framebuffer pixels.

`UiManager::beginFrame()` then starts the UI layer for this frame. Internally it selects the active string arena, resets that arena's offset, advances previous/current interaction snapshots, stores current and previous layout input, begins popup, input-field, and shortcut processing, resets cursor request priority, sets the Clay context and dimensions, updates Clay pointer and scroll state, clears constructed-element bookkeeping, begins developer runtime capture when enabled, and calls `Clay_BeginLayout()`. Popup dismissal is evaluated first from current input and the last committed popup stack and bounds, allowing its outside-press policy to filter the dismissing press before other interaction systems observe it.

The interaction snapshot advance is important. `UiManager` keeps both a previous interaction snapshot and a current interaction snapshot. At the start of a new frame, the current snapshot from the last completed layout becomes the previous snapshot that element callbacks can read. A fresh empty current snapshot is then prepared for the layout that is about to be built.

When the builder starts, the following conditions hold.

- The supplied `UiManager& ui` is ready for frame-local construction.
- `UiManager::toClayString()` and `imageData()` have fresh arena space.
- `UiManager::getCurrentFrameInput()` returns this frame's layout-space input.
- Shortcuts have already had a chance to dispatch from the current input transition.
- Input fields have already applied keyboard edits for the active field.
- Popups have already processed one topmost eligible outside-press or Escape dismissal.
- Clay is inside an active layout.

## UI Construction

On each admitted frame the runtime calls your builder with `AppService& app` and `UiManager& ui`. Emit the current UI tree here. For example, with the [Disclosure definition](docs/concepts/element_system.md) in scope, use the same local identity each time so the expanded state persists.

```cpp
ui.createElement(kDisclosure, "sidebar/details")
    .setParameters({.title = "Details"})
    .draw();
```

The [element builder](include/FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp) resolves the Flow identity and Clay root ID. It applies baked defaults and live overrides to the parameter draft. Eligible interaction hooks then use the previous completed snapshot, followed by optional `runLogic` and the selected `buildElement` or `constructElement` callback. These callbacks see the effective parameters.

Inside the element callback, user-authored code emits Clay nodes. The callback can also use the window and application services.

- Fonts resolve through `FlowUi::FontManager`, usually from `UiManager::resolveFont()`.
- Images and icons provide `TextureRef` values for Clay image commands.
- Input fields request persistent editable text state.
- Shortcuts may use focused element ids or input-field focus.
- Popups request placement, measurement, stacking, and dismissal state from `UiManager::popups()`.
- Viewports provide texture refs that will later be detected and sized.
- Developer capture records element definition and instance metadata.

This phase does not present anything. It builds a layout description and registers enough frame-local metadata for later systems to interpret the Clay output correctly.

## End Frame

After a successful builder invocation, Core calls `UiManager::endFrame()`. It closes any remaining constructed roots and warns about missing `drawConstructed()` calls. The developer interface has its own window. Optional inspection overlays for the application window become a separate render layer.

Then `Clay_EndLayout()` finalizes layout and produces a `Clay_RenderCommandArray`. At this point Clay has measured text, resolved layout sizes, generated bounding boxes, and produced commands such as rectangles, borders, text, images, and custom commands.

[UiManager](src/FlowUi/Public/Core/UserInterface/UiManager.cpp) resolves pointer interaction using the completed bounds, this frame's pointer transitions and each surface's [pointer policy](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp).

- Hover and primary input walk hits independently from front to back. `Consume` receives and stops, `PassThrough` receives and continues, `Ignore` skips the hit and `Block` stops without delivery. A raw Clay hit without a policy passes both channels through.
- A press selects the [gesture recipients](src/FlowUi/Private/Core/UserInterface/PointerInteraction.cpp). They can receive holds as the pointer moves outside. Release activates only recipients still eligible at the release position. Cancellation or loss of the consuming owner ends the gesture.
- Popup dismissal can consume an outside press or suppress the anchor that would otherwise immediately reopen the popup.

Callbacks see the result when the next admitted frame starts. This keeps hit testing tied to finished layout even when a window skips visual opportunities. `ui.getCurrentFrameInput()` already exposes this frame's layout-space input during construction.

`InputFieldManager::endFrame()` checks which fields were requested, clears focus for fields that disappeared and reads Clay bounds for text and content nodes. It computes caret and selection geometry and produces selection rectangles, carets and selected-text color overrides for the UI compiler.

`PopupManager::endFrame()` reads the final Clay bounds of submitted popup roots. Measurement-only submissions retain their size for placement on the next frame. Visible submissions also commit bounds and stacking order for the next outside-press test. Popups omitted from the frame leave the active session.

[Core render preparation](src/FlowUi/Private/Core/Runtime/AppRuntime.cpp) then prepares work for this window.

1. Viewport image areas determine demand and framebuffer target sizes. When icons are enabled, `IconManager::prepareFrameTextures()` rasterizes requested SVG variants as needed and resolves their atlas entries. `ViewPortManager::remapRenderCommandsForFrame()` maps viewport references to the selected slot.
2. The renderer prepares common viewport targets. Core resolves dependencies, runs common producer callbacks and compiles checked common packets. The renderer encodes this work with `encodeCommonViewport()`. Native recording callbacks have a separate contract.
3. The UI compiler combines Clay commands, the frame's font view and field overrides. It emits rectangles, borders, textured images and laid-out glyphs in paint order with clip intervals. Core seals shared resource declarations and finalizes revision-4 layers for the exact target.
4. The provider's [prepare step](src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererWork.cpp) validates the layers and resolves resources. Core retains the prepared work and its storage read lease for submission or cancellation.

## Draw Frame

Core revalidates the target before submitting GPU work. Acquisition can still be pending after the builder ran. In that case Core cancels the storage attempt before leaving the turn. Once a submission is accepted, a pending presentation has already consumed its output. Retrying that submission could duplicate work. Completion is proven separately from presentation.

For the built-in Vulkan renderer, the steps below describe a successful frame.

1. The provider waits for safe reuse of the selected slot's frame resources, including the command pool and buffer. `vkAcquireNextImageKHR()` chooses a swapchain image. Its index can differ from the frame slot. A previous use of that image may require an additional fence wait.
2. [Recording](src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererWork.cpp) emits viewport work before the main UI samples those outputs. Vulkan interop producers record through their in-pass or separate-pass callbacks. Applications leave queue submission and presentation to the provider.
3. `recordPreparedFrame()` consumes the prepared UI. The [Vulkan UI renderer](docs/internals/ui_renderer.md) uses packed instances, descriptors and runs grouped by compatible pipeline and scissor. It draws instanced quads into the acquired image. When enabled and requested, the provider can also record a frame capture.
4. The provider transitions the image for presentation, submits the command buffer to the graphics queue and signals the semaphore for the present queue. Acceptance identifies the work whose completion will later release resources. Presentation can independently report a stale swapchain.

## Swapchain Recreation and Resize

Core reconciles the window's framebuffer extent during maintenance and revalidates the target before drawing. Acquisition and presentation can also report `VK_ERROR_OUT_OF_DATE_KHR` or `VK_SUBOPTIMAL_KHR`. A zero extent, common while minimized, defers recreation until a drawable size returns.

The [Vulkan window service](src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererWindow.cpp) drains affected window work and creates a replacement generation using the old swapchain handle. It refreshes image-dependent state and the renderer's target format. The old generation needs proof that presentation has released its images before destruction. Where supported, the provider waits for the relevant presentations. The [compatibility path](src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Swapchain.cpp) can fall back to a device-idle wait when suitable presentation evidence is unavailable.

Continue emitting the UI from the same builder. FlowUi updates layout dimensions, UI-to-framebuffer scale and renderer targets as the window changes.

## Failures and cancellation

A user builder can return `Status` or throw. The runtime cancels its frame and preserves a previously latched UI error. A builder returning `FrameNotReady` reports a genuine user failure. An ordinary pending admission is a separate provider outcome. Cancellation unwinds frame resources and cannot undo arbitrary application side effects.

`app.requestStop()` acts at Core checkpoints. A session stop reaches the next owner turn. Keep pumping maintenance during shutdown and retain the runtime until outstanding work has been accounted for. Pending storage quiescence blocks renderer proof. A successful, binding-specific release permit can be consumed once. Core resumes interrupted disposal at the first unfinished operation. The driver destroys the runtime before returning a blocking terminal status or notifying a callback host of retirement.

## User Code Rules of Thumb

Build UI only inside your builder. The runtime owns event polling, layout finalization, target acquisition, submission and presentation.

Keep `Clay_String` views returned by `ui.toClayString()` and pointers obtained from `ui.imageData()` within this frame. Their backing storage is transient.

Use stable ids for anything that must survive across frames. The UI tree is rebuilt every frame, but state, resources, input fields, shortcut focus, viewport references, and developer capture need stable names.

Keep fonts, images and optional icons in shared managers. Input fields, shortcuts, popups and viewports belong to their window.

Remember that Flow element interaction callbacks read the previous completed interaction snapshot. If an interaction must react to raw input in the same construction frame, read `UiManager::getCurrentFrameInput()` directly and do your own hit or state logic. For normal root hover, press, hold, and release behavior, prefer the built-in callbacks and accept the intentional one-frame delay.

## What to Read Next

- [Core Mental Model](docs/concepts/mental_model.md)
- [Element System](docs/concepts/element_system.md)
- [Managers](docs/concepts/managers.md)
- [Viewports and Vulkan Interop](docs/tutorials/viewports_vulkan_interop.md)
