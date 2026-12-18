# Agentic Workflow frame evidence

Keep runtime evidence, screenshots, logs, coverage reports and verification matrices
(including Markdown reports) under `.flowui/agentic/`. The `docs/` tree is reserved
for authored Markdown documentation and generated Doxygen output. Use
`.flowui/agentic/verification/<suite>/` for harness exports and
`.flowui/agentic/v1/` for the versioned runtime store.

For batched test cases, click sequences, assertions, and selected screenshots, start
with [verification suites](docs/agentic-verification.md).

Build with `FLOWUI_DEV_MODE=ON` and `FLOWUI_AGENTIC_WORKFLOW=ON`. The generated public
`FLOWUI_CONFIG_AGENTIC_WORKFLOW` value controls the API, renderer hooks, and installed
package. Runtime collection requires explicit application configuration; building
the feature alone creates no evidence directory and starts no endpoint.

## Launch with evidence enabled

Configure permissions before calling [FlowUi::run](docs/api/app.md). This example enables attachment, images, input and registered actions. Enable only the operations your application wants to expose.

```cpp
#include <FlowUi/Public/Core/BootStrap/Flow.hpp>
#include <devSystems/DevApplication.hpp>

int main() {
    FlowUi::AppConfig configuration{};
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
    auto& workflow = configuration.agentic_workflow;
    workflow.enabled = true;
    workflow.store_path = ".flowui/agentic/v1";
    workflow.application_id = "my_application";
    workflow.local_attachment_enabled = true;
    workflow.visual_capture_enabled = true;
    workflow.input_control_enabled = true;
    workflow.action_control_enabled = true;
#endif
    const auto outcome = FlowUi::run(configuration,
        [](FlowUi::AppService&, FlowUi::UiManager& ui) {
            Clay_ElementDeclaration panel{};
            panel.layout.sizing = {.width = CLAY_SIZING_GROW(0),
                                   .height = CLAY_SIZING_GROW(0)};
            panel.backgroundColor = {17, 26, 42, 255};
            CLAY(ui.toClaySID("evidence"), panel) {}
        });
    if (std::holds_alternative<FlowUi::RunRejected>(outcome))
        return 1;
    if (const auto* completed = std::get_if<FlowUi::RunCompleted>(&outcome))
        return completed->terminalStatus ? 0 : 1;
    return 0; // The callback host continues dispatch after this entry point returns.
}
```

`RunRejected::error` describes failure before acceptance. A blocking driver
returns `RunCompleted` after retirement. Check `terminalStatus` for startup
and later failures. With `RunAccepted` the host must deliver callbacks from
the first turn through retirement. The session can request stop. Acceptance
alone gives no guarantee that the evidence service is ready.

One managed run per library instance can serve multiple windows. Use separate
processes for independent applications and select the run ID with `--instance`.
In the optional setup callback, check the result of
[FlowUi::devSystems::agentic_workflow(app)](include/devSystems/DevApplication.hpp)
before registering scenarios. Setup and builders borrow the run's `AppService&`
on the owner thread. Keep captured state alive through retirement. The
workflow observes normal dispatch and cannot produce frames while it is stopped.

## Attachment and control

An explicit `flowui-agent launch` passes `FLOWUI_AGENTIC_STORE`,
`FLOWUI_AGENTIC_RUN_ID`, and `FLOWUI_AGENTIC_ENDPOINT_ENABLE` once at startup.
Leave `enabled` unset and `store_path` empty to accept that handoff. Explicit
configuration takes precedence; `enabled = false` keeps the service dormant and
`local_attachment_enabled = false` disables attachment. Visual resource support
requires `visual_capture_enabled` before launch.

Input replacement and exported application actions have separate runtime opt-ins:
`input_control_enabled` and `action_control_enabled`. Enable each only when the
application should expose that execution path. Planning works offline through
`flowui-agent interaction plan --plan-file plan.json`; execution, target discovery
and recording select a live run. Input plans are finite declarative data. They
replace assessed input at the normal window input boundary, before coordinate
conversion and UI consumption. The runtime continues to own polling,
layout, rendering, action dispatch and cleanup.

Relative offset `0` is the first valid selected input frame after the declared
baseline. Startup frames 1–2 can be unrepresentative; optionally begin at offset
`2` or `3` with explicit neutral input covering earlier frames. This is guidance,
not a minimum accepted offset. Exact-address schedules use run/window/window-frame
keys. Input delivery, completed interaction observations, callback completion and
presentation remain separate facts. See the [input-control knowledge topic](include/devSystems/devAgenticWorkflow/knowledge/systems/interaction.execution.md)
and [replay workflow](include/devSystems/devAgenticWorkflow/knowledge/workflows/interaction_replay.md).

## Frame capture

Enable visual resource support before creating application windows and viewports.
The application-owned service selects a bounded visual capture at its safe point.
The renderer receives the service's exact run, capture, app tick, window frame,
tree generation, and theme revision when that frame starts. Successful submission
adds the real device, queue, and submission serial. A reusable GPU frame slot is
never used as an evidence identity.

The [capture request types](include/devSystems/devAgenticWorkflow/frameCapture/AgenticFrameCaptureTypes.hpp)
identify the frame and delivery sink. The [Vulkan producer](include/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanAgenticFrameCapture.hpp)
records transfer commands and restores the image layout. After the normal frame
fence signals, it invalidates noncoherent memory and converts the completed
readback into a bounded, owned RGB payload. The service receives that payload
through a nonthrowing sink. It does not receive Vulkan allocations. Unsubmitted
or canceled records produce no completed image. Submitted buffers remain alive
until their fences retire, including during cancellation and shutdown.

Viewport content has its own revision and committed producer tick/frame/submission.
A load-only pass with no callback can sample content produced by an earlier frame;
the image record retains that producer alongside the current consumer key. New
producer identities commit only after successful submission, including frames
outside a selected capture. Failed device drains discard untrusted readback bytes.

The [image contract](include/devSystems/devAgenticWorkflow/AgenticImage.hpp)
provides PPM source encoding, portable PNG derivatives, physical-pixel crops,
contact sheets, and equal-size pixel comparisons. It records the original image
dimensions and crop offset so callers can preserve logical-to-physical/DPI
transforms. Image bytes and metadata are published only as inventoried artifacts
of an immutable capture. The renderer performs no filesystem operations.

The Vulkan path converts RGBA8, BGRA8 and RGBA16 half float. Alpha is
discarded. Half-float RGB is clamped to `[0, 1]` before RGB8 conversion, explicitly
recorded as `linear-clamped-rgb8`; this is unsuitable for an HDR color-accuracy
claim. Window captures retain the selected Vulkan color-space metadata.
Viewport images with no declared color space retain `unknown`. PNG encoding
does not recover discarded alpha or clipped dynamic range.

Readback reserves GPU-to-CPU bytes and reports failures instead of waiting for
disk output or allocating without a limit. Fence-completion copying still costs
CPU time and memory bandwidth. Use `visual_inspect` for appearance and a separate
`performance_verify` pass for clean cadence acceptance. A screenshot establishes
appearance. Interaction observations and scenario assertions establish their
declared input, focus and application outcomes separately.

## Verification

The [renderer test registration](tests/CMake/Suite.cmake) adds
`flowui.renderer.presentation` for static Vulkan builds. Its
[presentation checks](tests/cases/render/Presentation.cpp) cover completion
evidence and failed waits. With development, agentic support and tests enabled,
the [developer test registration](tests/cases/dev/CMakeLists.txt) adds
`flowui.agentic.image` for [GPU-independent image checks](tests/cases/agentic/Image.cpp).
With Vulkan and GLFW it also registers `flowui.agentic.live_cli` and
`flowui.agentic.verification_live`. The [live harness](tests/cases/agentic/live.py)
matches images to the selected editor window, tree generation, frame and tick.
See [editor verification](docs/agentic-verification.md#verify-the-editor) for setup
and [visual references](docs/agentic-verification.md#review-visual-references)
for optional pixel comparisons.
