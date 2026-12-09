# UI renderer

The [renderer provider architecture](RendererProviderArchitecture.md) defines the selected runtime/work/viewport/resource contracts. Shared rendering meaning lives at the renderer root; native encoding and execution live under the provider.

## Shared compilation

[UiRenderCompiler](include/FlowUi/Private/Core/renderPreparation/UiRenderCompiler.hpp) translates Clay commands and captured font/resource metadata into [RenderPacket](include/FlowUi/Private/Contracts/renderer/RenderPacket.hpp): contiguous rectangular primitives, ordered effective clip intervals and logical resources. Revision 4 retains one resource table with explicit color-texture and distance-atlas roles and per-resource layer counts. It also represents the typed inside-border rules and a rounded image destination mask separate from the fitted sample rectangle. Images and glyphs reference packet-local entries; glyphs retain their per-instance atlas layer. Primitive colors retain authored straight sRGB bytes and independent alpha until the shader converts them to floating-point linear premultiplied values. Packets carry their storage domain, window, frame epoch, target extent and relevant publication identity.

[CommonViewportCompiler](include/FlowUi/Private/Core/renderPreparation/CommonViewportCompiler.hpp) copies preparation callbacks' commands into bounded reusable arenas. It validates geometry, clipping/transforms and opaque attempt-scoped resource uses. Common primitive colors use the same authored straight sRGB convention as ordinary UI. Positioned managed glyphs preserve application placement. A helper/draw failure latches even when ignored by the callback.

[ViewportRegistry](include/FlowUi/Private/Core/managers/viewports/ViewportRegistry.hpp) and [ViewportManager](src/FlowUi/Private/Core/managers/viewports/ViewportManager.cpp) plan output demand and declared producer dependencies before callbacks. They reject cycles, stale identities, self reads and foreign windows/domains. Producers run once in dependency order; explicit production tickets also schedule jobs while windows cannot present. Observation alone schedules nothing.

Resize allocation stages a complete candidate while retaining the prior registration. Accepted work commits the new generation; proven cancellation restores the old extent, texture identity, physical content revision and layout. The failed frame does not continue by sampling old output. Retirement rows are reserved during preparation, and owner-reference release occurs during cold collection or terminal cleanup.

## Storage and preparation

The selected resource operations allocate registered native payloads; generic storage owns logical identities, reference/use tracking, binding revisions, scoped arenas and retirement. Core supplies ordered `FinalizedRenderPacket` layers with independently captured target context. Checked builders validate while emitting; arbitrary candidates require complete admission. Finalized backing remains unchanged until synchronous consumption finishes and is invalidated before reusable vectors mutate. The selected renderer gathers and resolves declarations, prepares and acknowledges the exact descriptor/binding sink, registers every native use, then seals. Font metadata and developer authoring buffers stay in core. A common viewport binds only its own packet's declared source resources, so a parent sampling its output cannot accidentally bind that output as a source of the producer itself.

Each captured font view owns an ordinary registered atlas alias through preparation, so later font growth cannot unpublish the captured resource. Metadata copies used by layout and input borrow that owner. Retained atlas snapshots pin their exact image; adding font layers then uses copy-on-write, including when spare array capacity remains.

Manager uploads are asynchronous. A valid resource pending upload yields `FrameNotReady` through common resource helpers; the canceled attempt can retry after the normal event pump observes completion. Removed handles fail as stale, and missing image keys return a finite lookup error.

Frame/job preparation closes CPU writes, collects the complete resource closure and seals an affine read lease before native recording. Submission reserves accepted and terminal report capacity before calling the driver. Accepted accounting and viewport commit do not allocate; uncertain native acceptance follows quarantine/loss handling rather than unsubmitted cancellation.

## Vulkan provider

Native implementation is grouped under [Providers/renderer/vulkan](include/FlowUi/Private/Providers/renderer/vulkan/):

| Directory | Ownership |
|---|---|
| `vulkanService` | Device/runtime roots, acquisition, presentation, packet encoding, shader/pipeline caches, submission, readback and native diagnostics. |
| `vulkanStorageBridge` | Vulkan/VMA payloads and resource operation implementations for semantic storage. |
| `vulkanPlatformBridge` | The selected GLFW/Vulkan presentation attachment and host requirements. |
| `vulkanViewPort` | Native targets, command assets, InPass/SeparatePass scopes, declared native resource ranges and provider-specific developer rendering. |

The Vulkan encoder privately packs packet primitives into its native instance ABI and derives adjacent native runs from mixed-kind clip intervals, preserving painter order and effective scissors. Glyph runs select the exact retained atlas bundle; changing pages within one atlas does not force a run split. Every bundle carries the correct color bindings for its frame slot. Native instance and push layouts remain 88 and 16 bytes. Every UI pass uses linear premultiplied source-over with `ONE` / `ONE_MINUS_SRC_ALPHA` factors for RGB and alpha. Image/icon uploads normalize color texels before filtering; sRGB texture formats decode their stored premultiplied RGB values during sampling. MSDF atlases retain their distance-data interpretation. Rectangle, image and glyph quads use the same rectangular instance path.

Window presentation requires an sRGB color attachment so linear blending precedes automatic display encoding. Unsupported surface formats fail explicitly. Common offscreen sRGB targets encode premultiplied linear output for storage, preserving dark-color precision. Explicit native UNORM targets store premultiplied linear output directly. Native viewport commands and imported color textures must produce the same sampled-color representation.

InPass borrows a begun inherited secondary buffer. SeparatePass borrows a begun primary outside rendering and returns its final managed-output boundary. Registered groups retain every private native asset through accepted use completion; prospective image/range journals become accepted only after submission acceptance. Physical frame slots preserve their own contents and revisions.

## Progress and diagnostics

Only exact completion proofs advance storage retirement. Graphics completion remains distinct from presentation retirement. The bounded event queue retains rejected sink deliveries for retry and keeps completion accounting independent of observation backpressure. `App::rendererDiagnostics()` exposes attributed delivered counts without exporting native handles.

Shared developer tools consume semantic traces, memory/cost quality and capture metadata. Native timestamp/query operations, allocation probes and image-copy mechanics remain in the provider. An actual native device-loss result reaches the service's loss latch; a callback-authored error code does not invent native device loss.
