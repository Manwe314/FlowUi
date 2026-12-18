---
topic_id: viewports.rendering_and_capture
pack_version: "1.0"
supported_flowui_versions: ["0.1.0"]
required_capabilities: []
owning_subsystem: renderer
source_selectors: ["viewports.rendering_and_capture.primary"]
---

# Viewport production and visual evidence

Typed common viewport callbacks return ordered contiguous leaves with world or surface coordinates. The first supplied payload per producer and frame is used after layout. The planner validates dependencies and produces each required viewport once per attempt. Core compiles finalized revision-4 jobs with effective clip intervals, explicit image/atlas resources and typed geometric coverage. Provider preparation resolves exact publications and derives adjacent native runs without a structural rescan. Reusable packet backing invalidates its finalized observer before mutation. Native callbacks use the explicit selected extension in either InPass or SeparatePass mode, with registered resource declarations and renderer submission authority in both modes.

Window capture observes the actual accepted App submission. Independent viewport readback retains an exact published texture revision and has its own job/submission accounting; source removal or window close does not release accepted backing early. Attach submission/device/queue identities only after acceptance and publish completed bytes only after exact completion and host visibility. A canceled or unsubmitted command buffer yields no completed image.

The provider prepares registered staging before sealing a frame and handles noncoherent invalidation where required. Core readback returns bounded CPU-owned bytes with semantic pixel format and crop/layer metadata; Agentic image export converts these into its declared RGB representation before writer work. GPU allocator/device destruction stays with the renderer owner. Capture requires transfer-source capability and supported formats, with layouts restored.

PPM preserves simple RGB source bytes. PNG is a portable derivative. Alpha discard, half-float clamping, color space and unknown transforms remain declared limitations; encoding a PNG cannot recover discarded fidelity. Crops use physical coordinates and retain the transform to the original image.

Frame slots are reusable resources, not image identity. Prior viewport-image revisions sampled by a window need an explicit producer-to-consumer relation. Retained preview snapshots pin their exact image/icon/atlas publications; subsequent writes replace pinned viewport backing and preserve initialized contents where LOAD is requested. All UI composition uses linear-sRGB premultiplied color. Primitive color bytes retain authored sRGB values until shader conversion; common viewport storage uses sRGB encoding so sampling recovers linear-premultiplied values. `artifact image` exports an inventoried image/crop; visual comparison supplies pixel evidence without replacing product review.

Source: [FlowUi::ViewPortManager](include/FlowUi/Public/Core/Service/managers/ViewPortManager.hpp).
