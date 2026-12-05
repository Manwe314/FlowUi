# Renderer provider contract

The selected renderer is one coherent package per compiled FlowUi library. Service contract revision **4** and full storage bridge revision **2** describe the application integration surface. Packet revision 3, common viewport revision 2, native viewport revision 1, allocation revision 1, and platform bridge revision 1 retain their existing meaning. Storage contract 4 and storage interface 11 are unchanged.

Implement the selected package's existing roles rather than introducing a runtime renderer selector. Core owns visual meaning, resource identity, painter order, and viewport planning. The provider owns native preparation, encoding, execution, and native observations. Registered storage controls retained resource interests and retirement.

## Required domains

| Domain | Required responsibilities |
| --- | --- |
| `RendererManifestConcept` | Immutable revisions/features/identity/options and associated service, graphics, resource operations, viewport types/controller, device context, and command representation. |
| `RendererDomainOwnerConcept` | Stable service ownership, options, roots/storage attachment, progress, shutdown, certified terminal disposal, and root destruction. |
| `RendererWindowRuntimeConcept` | Stable window state, window/target lifecycle, configured drain/reconfiguration calls, frame slots/acquisition/progress, and enabled development presentation observation. |
| `RendererSubmissionAuthorityConcept` | Move-only inline work/output owners, exact accepted receipt/output members, accounted submission, consumable presentation, and work reports. |
| `RendererServiceWorkConcept` | Semantic and offscreen preparation, ordinary/job recording, cancellation, exact prepared epoch/read lease, and escaped-work observation. |
| `RendererStorageBridgeConcept<ResourceOps, GraphicsTypes, Renderer>` | Resource allocation/transfer adapters, pinned writes, selected native views, mapping facts, configured memory properties, and service shared-resource initialization/release. All three template arguments are required. |
| `RendererViewportTypesConcept<ViewportTypes, GraphicsTypes>` | Shared viewport payload shapes, logical handles, selected opaque access state, configured capture/provenance fields, and actual value lifetime operations. |
| `RendererViewportConcept<Renderer, Storage>` | Common facade execution, viewport-manager lifecycle, shared controller integration, configured captures/encoder observations, and enabled native journal hooks. |
| `RendererDiagnosticConcept` | Configured service diagnostics, detailed memory observations, and agentic readback integration. |
| `RendererPlatformBridgeConcept` | Typed host requirements, attachment, observation, refresh, and release. A declared refresh operation alone does not connect replaceable host targets to App. |

The overarching `RendererConcept` composes these roles and checks package identity. A successful structural check is necessary; it does not prove a function body, driver behavior, visual correctness, or synchronization.

## Ownership and lifecycle

The renderer service and each window state remain at stable addresses while capabilities borrow them. Do not copy or relocate these owners. Default construction may report failure through the enclosing checked application-creation boundary; destruction must not throw.

`PreparedFrame`, `PresentableOutput`, and `AcceptedSubmission` use the existing inline owner rule: nonthrowing default/move construction, move assignment, and destruction; no copy construction or assignment. Prepared work exposes the exact sealed `FrameReadLease` and captured `FrameEpoch` consumed by App. The accepted aggregate owns an exact `storage::SubmissionToken receipt` and the selected `PresentableOutput output`; reference members and convertible proxy members are insufficient.

Initialize shared resources after storage configuration/attachment. Release their registered interests while storage and domain prerequisites remain alive. The lifecycle methods remain service methods; their checks belong to the full storage bridge because they are part of that integration.

Preparation seals the complete resource closure before native recording. Submission reserves accounting/report capacity, submits once, and commits storage acceptance before returning the receipt and presentation authority. Acceptance is not completion. Only exact completion evidence permits ordinary retirement.

Cancel only work proven unsubmitted. Accepted or uncertain native work retains its interests until exact completion or authorized terminal disposal. Presentation consumes output on every outcome. Move operations must disarm their sources; traits alone cannot establish that behavior.

Terminal release uses the existing checked preparation and certified disposal protocol. A failed drain does not invent successful completion. Storage borrows and registered payloads must be released before graphics roots. An actual destructor cannot continue through unresolved ownership simply because failure was reported.

## Viewport type and controller boundary

Viewport target generations retain contiguous image, command, and texture vectors. Shared code consumes logical resource identities, dimensions, access-state assignment, frame/content revisions, and configured capture/provenance data. Native command buffer/pool/image fields are provider implementation details. The concept does not require Vulkan names or numeric layout values.

Required viewport fields and the service's captured epoch are instance members. Inherited instance fields are valid; static fields cannot represent separate frame or viewport state. The viewport's prepared encoding type is distinct from the service's accounting owner. `DevCapture` remains copy-assignable because shared capture code assigns an lvalue. Do not impose move-only native ownership rules on every logical record.

The controller extends the common CPU registry and supports shared target negotiation/build/discard/retirement, preparation, common encoding, and configured capture operations. Internal fallible controller methods may throw inside the service's checked wrappers; do not make a blanket `noexcept` promise they cannot honor.

Native profiles require nonthrowing access-journal commit/cancel hooks. Non-native providers may omit them. Native callback preparation/recording and typed API family checks remain separate native-extension obligations.

## Configured profiles

Use the library's generated build configuration. Do not redefine profile macros over installed headers.

- Development builds supply actual timing-pointer arguments to drain, reconfiguration, and preparation, and monitoring/frame/tick arguments to ordinary recording.
- Development storage memory properties are compiled at every development memory level. Detailed service and viewport encoder samples require level 2 or above.
- Agentic workflow requires development mode and adds readback lifecycle observations and eight image provenance/pending fields.
- Native viewport interop requires a complete native package. Recording remains explicitly non-native and nonvisual; unsupported visual requests return an explicit error or unavailable result, not fabricated successful pixels or measurements.

## Header and package integration

Keep generic concept definitions dependent and supply their direct neutral/standard includes. Load complete service/controller definitions before evaluating controller constraints. Checking once with an incomplete type and again after completion is invalid: constraint satisfaction must not depend on include order.

Manifest controller/context/command aliases must match the selected forward aliases; the viewport encoder must agree with the selected service encoder. These identities remain private integration vocabulary. They do not expose new native handles through the public App API.

Install the viewport type concept and its dependencies with the provider-authoring headers. Compile both ordinary public consumers and private authoring closures from relocated installed packages. Check the generated profile/fingerprint match at the library boundary, including the service and full storage bridge revisions.

The maintained renderer lifecycle contract tests contain portable positive and independent negative fixtures. When compile commands are exported, `flowui.renderer.contract_header_closure` checks self-contained headers, include ordering, and identity-preserving selected-package mutations. Run these structural checks alongside actual application/storage/viewport compilation and focused behavioral regressions in each supported profile.
