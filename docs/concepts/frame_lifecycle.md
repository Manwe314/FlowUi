# Frame Lifecycle

## One managed run

Call [`FlowUi::run`](docs/api/app.md) once with a window builder and optional setup. FlowUi owns a single cold runtime and binds it to the calling thread. The selected driver supplies maintenance turns and visual opportunities. Native execution blocks through retirement. A custom callback driver can return an accepted session before startup. Both drivers follow the same Core state transitions.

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

Next, the runtime resolves the current frame slot:

```text
frameSlot = frames.currentFrame % frames.frames.size()
```

That slot is passed to frame-aware managers. The texture registry reclaims descriptor slots that were retired in the same bucket during an earlier frame. The image manager starts its frame and can retire image resources safely. The viewport manager starts its frame and resets or advances per-frame viewport tracking.

FlowUi drains the selected window's queued input into its current frame snapshot.
This is still window/input-space data. FlowUi then computes layout-space values
using `AppConfig::ui.uiScale`, the current logical window extent, and the current
framebuffer extent.

This produces two important scale relationships:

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

The code between `beginFrame()` and `endFrame()` is where user code describes the frame. This is immediate-mode UI: the tree is emitted again every frame, but long-lived data is stored elsewhere.

Typical user code touches several layers at once:

```cpp
FlowUi::TextureRef icon = FlowUi::ValueOrThrow(FlowUi::ValueOrThrow(app.icons()).get().textureRef("save"));
FlowUi::FontId labelFont = ui.resolveFont("Body", 600, FlowUi::FontStyle::Normal);

ui.createElement(kToolbarButton, "toolbar/save")
    .setParameters(ToolbarButtonParams{.icon = icon, .label = "Save", .fontId = labelFont})
    .draw();
```

The element builder turns this into a structured callback sequence. It converts the element id string into a Flow id and Clay root id, checks previous-frame interaction for event callbacks, optionally runs logic, applies dev-mode parameter overrides when enabled, and then calls either `buildElement` or `constructElement`.

Inside the element callback, user-authored code emits Clay nodes. The callback may also ask managers for subsystem state:

- Fonts resolve through `FlowUi::FontManager`, usually from `UiManager::resolveFont()`.
- Images and icons provide `TextureRef` values for Clay image commands.
- Input fields request persistent editable text state.
- Shortcuts may use focused element ids or input-field focus.
- Popups request placement, measurement, stacking, and dismissal state from `UiManager::popups()`.
- Viewports provide texture refs that will later be detected and sized.
- Developer capture records element definition and instance metadata.

This phase does not present anything. It builds a layout description and registers enough frame-local metadata for later systems to interpret the Clay output correctly.

## End Frame

`endFrame()` closes UI construction and turns the frame's immediate-mode description into renderable command data.

Core calls `UiManager::endFrame()` after the builder returns successfully. The UI manager ensures constructed elements are closed. If user code called `construct()` without a matching `drawConstructed()`, FlowUi auto-closes those roots and warns. In developer mode, the dev panel can be drawn before the root is closed.

Then `Clay_EndLayout()` finalizes layout and produces a `Clay_RenderCommandArray`. At this point Clay has measured text, resolved layout sizes, generated bounding boxes, and produced commands such as rectangles, borders, text, images, and custom commands.

After layout, `UiManager` captures interaction state from Clay. It reads pointer-over ids, classifies hovered, pressed, held, and released elements from current and previous primary pointer state, then stores that snapshot for the next frame. This is why element event callbacks use the previous completed frame's interaction data: callbacks run while building the next frame, but interaction was only known after the last layout finished.

This is a deliberate tradeoff in FlowUi's immediate-mode model. During UI construction, Clay has not yet produced final bounds for the nodes currently being emitted, so FlowUi cannot know which of those new nodes are hovered or pressed until `Clay_EndLayout()` runs. The current snapshot captured at `endFrame()` therefore becomes useful on the following frame. Public element callbacks use that previous snapshot internally, which gives interaction-driven visuals and state changes a one-frame lag.

For most UI, that lag is minor because the next frame is normally only one refresh interval away. If the app is configured with `RendererConfig::presentMode = PresentMode::Immediate`, presentation does not wait for vertical sync in the same way as FIFO-style presentation, so the perceived delay can be even less noticeable. The cost of the tradeoff is one-frame delayed callbacks; the benefit is that interaction tests are based on Clay's final, correct element bounds instead of guessed bounds from partially built UI.

Input fields also finish their frame during `endFrame()`. `InputFieldManager::endFrame()` receives the Clay render commands, checks which fields were requested this frame, clears focus for fields that disappeared, reads Clay element bounds for text/content nodes, computes caret and selection geometry, and produces render overrides for selection rectangles, carets, and selected text color. Those overrides are later passed to the renderer alongside the Clay commands.

`PopupManager::endFrame()` reads the final Clay bounds of submitted popup roots. Measurement-only submissions retain their size for placement on the next frame; visible submissions also commit bounds and stacking order for the next frame's outside-press dismissal test. Popup identities not submitted in the frame are retired from the manager's active session state.

Core then lets resource-dependent systems prepare the command array.

- `ViewPortManager::prepareFrameTargets()` looks at rendered image areas that reference viewport textures, calculates desired framebuffer-sized targets, and prepares target metadata for the upcoming draw.
- `IconManager::prepareFrameTextures()` looks at icon texture requests, rasterizes SVG variants at the requested draw size when needed, stores them in atlas pages, and rewrites the frame's texture references to concrete atlas-backed entries.

After `endFrame()`, the frame has a stable command array and any per-command texture or viewport remapping needed for rendering has been prepared.

## Draw Frame

Core revalidates the target before submitting GPU work. Acquisition can still be pending after the builder ran. In that case Core cancels the storage attempt before leaving the turn. Once a submission is accepted, a pending presentation has already consumed its output. Retrying that submission could duplicate work. Completion is proven separately from presentation.

The following sequence describes the built-in Vulkan renderer.

The function first checks whether frame resources and swapchain views exist. If the framebuffer size changed, or if a previous acquire/present reported the swapchain as out of date, FlowUi attempts to recreate the swapchain before drawing. If the framebuffer has zero width or height, such as while minimized, swapchain recreation is deferred and drawing returns early.

After resize handling, FlowUi grabs the current `FrameVk::Frame`. That frame contains the command pool, primary command buffer, image-available semaphore, and in-flight fence for the current frame slot. The runtime waits on the frame's fence so the CPU does not overwrite resources still in use by the GPU.

The next step is swapchain image acquisition. `vkAcquireNextImageKHR()` chooses the swapchain image that will receive this frame. FlowUi tracks fences per swapchain image as well as per frame slot. If the acquired swapchain image is still associated with an older in-flight submission, FlowUi waits for that image fence before reusing it.

Once the image is safe, FlowUi resets the frame fence, resets the frame command pool, begins the primary command buffer, and transitions the acquired swapchain image into attachment layout. From here, all recorded work targets the current frame slot and current swapchain image.

Viewport rendering happens before the main UI renderer. `ViewPortManager::remapRenderCommandsForFrame()` changes viewport texture references to the correct per-frame viewport image. `ViewPortManager::recordFramePasses()` then records managed offscreen viewport passes into command buffers, invoking user render callbacks with `ViewPortRenderContext`. This is where custom rendering such as scene previews, graphs, or editors gets rendered before the UI samples those images.

Then `VulkanUiRenderer::render()` handles the main UI pass. Conceptually it does three jobs:

1. It checks and updates per-frame descriptors when texture bindings or font atlas revisions changed.
2. It builds a contiguous vector of UI instances and render runs from the Clay render command array.
3. It records Vulkan dynamic-rendering commands that flush those runs into the swapchain image.

The instance building step is where Clay command data becomes renderer data. Rectangle and border commands become solid instances. Text commands are laid out against the current font face and become MSDF glyph instances. Image and custom commands become textured instances using `TextureRef` values. Input-field selection and caret overrides are interleaved into the command stream. Runs group contiguous instances by pipeline type and scissor so the renderer can draw many instances with fewer state changes.

If the per-frame instance buffer is too small, the renderer grows it and updates the descriptor for that frame slot. The renderer then uploads the instance vector, begins dynamic rendering against the swapchain image view, binds viewport/scissor, the quad vertex buffer, descriptor sets, and the appropriate pipeline per run. Each run is flushed with one instanced draw over a quad vertex buffer.

After UI rendering, FlowUi transitions the swapchain image to present layout, ends the command buffer, submits it to the graphics queue, and signals the semaphore that presentation will wait on. Finally, it presents through the present queue. If presentation reports the swapchain as out of date or suboptimal, FlowUi marks the framebuffer as resized and attempts recreation.

At the very end, `frames.advance()` moves `currentFrame` to the next frame slot. The next loop iteration will use a different command pool, command buffer, fence, descriptors, arenas, and per-frame resource bucket according to the configured frames in flight.

## Swapchain Recreation and Resize

Window resizing is detected in two places. `beginFrame()` compares the current framebuffer extent with the previously observed extent and marks `framebufferResized` when it changes. `drawFrame()` repeats that check before acquiring the next swapchain image. Vulkan can also report resize-related state through `VK_ERROR_OUT_OF_DATE_KHR` or `VK_SUBOPTIMAL_KHR` during acquire or present.

When recreation is needed, FlowUi waits for the device to become idle, recreates the swapchain with the new framebuffer extent, updates frame data that depends on the number of swapchain images, notifies the renderer about the swapchain format, resets tracked image layouts to undefined, and clears the resize flag.

If the framebuffer extent is zero, FlowUi does not recreate immediately. This commonly happens when a window is minimized. In that case the resize flag stays set and drawing returns early until a non-zero framebuffer size is available.

From user code's perspective, this means normal resize handling is internal. Applications generally keep writing the same frame loop. Layout dimensions, UI-to-framebuffer scale, swapchain images, and renderer targets are refreshed by FlowUi as the window changes.

## Failures and cancellation

A user builder can return `Status` or throw. The runtime cancels its frame and preserves a previously latched UI error. A builder returning `FrameNotReady` reports a genuine user failure. An ordinary pending admission is a separate provider outcome. Cancellation unwinds frame resources and cannot undo arbitrary application side effects.

`app.requestStop()` acts at Core checkpoints. A session stop reaches the next owner turn. Keep pumping maintenance during shutdown and retain the runtime until outstanding work has been accounted for. Pending storage quiescence blocks renderer proof. A successful, binding-specific release permit can be consumed once. Core resumes interrupted disposal at the first unfinished operation. The driver destroys the runtime before returning a blocking terminal status or notifying a callback host of retirement.

## User Code Rules of Thumb

Build UI only inside your builder. The runtime owns event polling, layout finalization, target acquisition, submission and presentation.

Do not store pointers returned from `UiManager::toClayString()` or `UiManager::imageData()` beyond the frame. They are backed by frame-local arena storage.

Use stable ids for anything that must survive across frames. The UI tree is rebuilt every frame, but state, resources, input fields, shortcut focus, viewport references, and developer capture need stable names.

Use managers for long-lived subsystem state. Font faces, image textures, icon documents, input text, shortcuts, and viewports should live in their managers rather than in temporary frame-local code.

Remember that Flow element interaction callbacks read the previous completed interaction snapshot. If an interaction must react to raw input in the same construction frame, read `UiManager::getCurrentFrameInput()` directly and do your own hit or state logic. For normal root hover, press, hold, and release behavior, prefer the built-in callbacks and accept the intentional one-frame delay.

## What to Read Next

- [Core Mental Model](docs/concepts/mental_model.md)
- [Element System](docs/concepts/element_system.md)
- [Managers](docs/concepts/managers.md)
- [Viewports and Vulkan Interop](docs/tutorials/viewports_vulkan_interop.md)
