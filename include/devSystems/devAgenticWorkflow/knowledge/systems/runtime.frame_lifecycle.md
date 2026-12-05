---
topic_id: runtime.frame_lifecycle
pack_version: "1.0"
supported_flowui_versions: ["0.1.0"]
required_capabilities: []
owning_subsystem: runtime
source_selectors: ["runtime.frame_lifecycle.primary"]
---

# Frame lifecycle and identity

Call shared polling once for an application cadence, then complete each successful window begin/end/draw triplet. UI authoring belongs between begin and end. End freezes layout, compiles checked revision-3 semantic packets and ordered finalized overlay layers, and coordinates common producer dependencies. The selected renderer resolves color and atlas declarations, prepares exact bindings and native runs, then seals the storage read lease. Draw acquires, records, submits and presents through the selected renderer contract. Polling progresses uploads/readbacks, retires exact completed work and consumes renderer diagnostics before the next tick. A transport thread enqueues commands and cannot render a frame or mutate platform state.

An app tick can include multiple windows. A window frame is assigned by App; the frame slot is a reusable GPU resource index. Submission serials identify actual submissions. A canceled frame may consume a window frame identity and never submit. Keep run, tick, window, frame, device, queue and submission fields separate. Never infer joins from counters or timestamps.

Acquired, prepared and presentation capabilities have one owner. Proven no-work cancellation permits ordinary retry; accepted or uncertain work retains its resources until exact completion or terminal loss. Graphics completion and presentation retirement are separate obligations. Offscreen producer jobs and independent uploads/readbacks have their own accounting and do not fabricate window-frame identities.

Start-to-start cadence includes work and waiting outside the CPU frame scope. Successful present-call cadence observes calls, not physical display. A stopped polling loop is unresponsive; an IPC worker cannot manufacture progress. Retrieve frame relations first, then inspect only the implicated lifecycle phase.

Useful commands: `status`, `query performance`, `artifact read --artifact frame_relations`. Invariants are exercised by frame contract and agentic identity tests.

Source: [FlowUi::App](include/FlowUi/Public/Core/application/App.hpp).
