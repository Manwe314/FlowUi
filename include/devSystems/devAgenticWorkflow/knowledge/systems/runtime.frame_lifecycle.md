---
topic_id: runtime.frame_lifecycle
pack_version: "1.0"
supported_flowui_versions: ["0.1.0"]
required_capabilities: []
owning_subsystem: runtime
source_selectors: ["runtime.frame_lifecycle.primary", "runtime.frame_lifecycle.turn"]
---

# Frame lifecycle and identity

Call FlowUi::run once. A RunRejected contains a pre-acceptance error. RunCompleted contains the blocking run's terminal status after destruction. RunAccepted contains a stop handle for a callback host. The host delivers the first owner turn after return and must keep pumping maintenance until certified retirement. Borrowed observer state and reference captures must outlive the run. Only the embedding host can signal that release has finished.

Setup runs once after the platform, device, managers and required startup uploads are ready. Keep UI authoring in each window builder. The runtime progresses shared work once per application turn, then attempts one frame per eligible window when there is a visual opportunity. After the builder, the runtime freezes layout, compiles checked revision-4 semantic packets and ordered finalized overlay layers, and coordinates common producer dependencies. The selected renderer resolves color and atlas declarations, prepares exact bindings and native runs, then seals the storage read lease. The runtime acquires, records, submits and presents through the selected renderer contract. Shared work progresses uploads/readbacks, retires exact completed work and consumes renderer diagnostics before the next tick. A transport thread enqueues commands and cannot render a frame or mutate platform state.

An app tick can include multiple windows. A pending secondary request reserves its ID until publication or cancellation. A pending frame admission leaves input and frame numbering untouched. A later acquisition retry can follow a completed builder. Other eligible windows can still build. The runtime assigns each window frame; the frame slot is a reusable GPU resource index. Submission serials identify actual submissions. A canceled frame may consume a window frame identity and never submit. Keep run, tick, window, frame, device, queue and submission fields separate. Never infer joins from counters or timestamps.

Acquired, prepared and presentation capabilities have one owner. Proven no-work cancellation permits ordinary retry; accepted or uncertain work retains its resources until exact completion or terminal loss. Graphics completion and presentation retirement are separate obligations. Offscreen producer jobs and independent uploads/readbacks have their own accounting and do not fabricate window-frame identities.

Closing revokes input before draining the window. Global shutdown seals admissions and waits for storage quiescence, then obtains and consumes a renderer release permit once. A pending operation keeps its owner alive. A genuine failure remains visible through successful cleanup retries.

Start-to-start cadence includes work and waiting outside the CPU frame scope. Successful present-call cadence observes calls, not physical display. The native driver sleeps until the maintenance deadline when no window can draw. A worker can signal a wake after publishing owned data. Only the owner advances Core. Retrieve frame relations first, then inspect only the implicated lifecycle phase.

Useful commands: `status`, `query performance`, `artifact read --artifact frame_relations`. Invariants are exercised by frame contract and agentic identity tests.

See [FlowUi::run](include/FlowUi/Public/Core/application/Run.hpp) and [AppRuntime::advance](src/FlowUi/Private/Core/application/AppRuntimeTurn.cpp).
