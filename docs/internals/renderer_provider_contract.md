# Renderer provider contract

The library selects one renderer package at compile time. Match each revision to the header in the configured checkout. [Manifest checks](include/FlowUi/Private/Contracts/renderer/RendererManifestConcept.hpp) enforce package compatibility. The common viewport vocabulary, controller and optional native extension have separate revisions.

| Contract | Revision | Source constant |
| --- | ---: | --- |
| Renderer service | 6 | [`rendererServiceContractRevision`](include/FlowUi/Private/Contracts/renderer/RendererRuntimeTypes.hpp) |
| Full storage bridge | 3 | [`rendererStorageBridgeContractRevision`](include/FlowUi/Private/Contracts/renderer/RendererContractTypes.hpp) |
| Render packet | 4 | [`renderPacketRevision`](include/FlowUi/Private/Contracts/renderer/RenderPacket.hpp) |
| Common viewport | 2 | [`commonViewportContractRevision`](include/FlowUi/Private/Contracts/renderer/RendererContractTypes.hpp) |
| Viewport controller | 5 | [`rendererViewportContractRevision`](include/FlowUi/Private/Contracts/renderer/RendererViewportConcept.hpp) |
| Native viewport extension | 2 | [`nativeViewportContractRevision`](include/FlowUi/Private/Contracts/renderer/RendererViewportConcept.hpp) |
| Resource allocation | 1 | [`rendererResourceAllocationContractRevision`](include/FlowUi/Private/Contracts/renderer/RendererResourceAllocationConcept.hpp) |
| Platform bridge | 1 | [`rendererPlatformBridgeRevision`](include/FlowUi/Private/Contracts/renderer/RendererPlatformBridgeConcept.hpp) |
| Storage contract | 6 | [`storageContractRevision`](include/FlowUi/Private/Contracts/storage/StorageContractMetadata.hpp) |
| Storage interface | 12 | [`currentStorageInterfaceVersion`](include/FlowUi/Private/Contracts/storage/StorageContractMetadata.hpp) |

Core owns visual meaning, resource identity, painter order and viewport planning. The provider owns native preparation, encoding, execution and observations. Registered storage controls retained resource interests and retirement.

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
| `RendererViewportConcept<Renderer, Storage>` | Common facade execution, viewport-manager lifecycle, shared controller integration, and configured captures and encoder observations. |
| `RendererDiagnosticConcept` | Configured service diagnostics, detailed memory observations, and agentic readback integration. |
| `RendererPlatformBridgeConcept` | Typed host requirements, attachment, observation, refresh and release. A renderer with replaceable targets also needs the runtime to connect its refresh operation to the platform. |

The overarching `RendererConcept` composes these roles and checks package identity. Validate function bodies, driver behavior, visual correctness and synchronization separately.

## Ownership and lifecycle

The renderer service and each window state remain at stable addresses while capabilities borrow them. Do not copy or relocate these owners. Default construction may report failure through the checked launch boundary. Destruction must never throw.

`PreparedFrame`, `PresentableOutput` and `AcceptedSubmission` require nonthrowing default construction, move construction, move assignment and destruction. Disable copying. Prepared work exposes the exact sealed `FrameReadLease` and captured `FrameEpoch` consumed by Core. The accepted aggregate owns a `storage::SubmissionToken receipt` and the selected `PresentableOutput output` by value. References and convertible proxies cannot satisfy this contract.

Initialize shared resources after storage configuration and attachment. Release their registered interests while storage and domain prerequisites remain alive. The full storage bridge checks the service methods for both operations.

Preparation seals the complete resource closure before native recording. Submission reserves accounting and report capacity, submits once and commits storage acceptance before returning the receipt and presentation authority. Ordinary retirement requires exact completion evidence.

Cancel only work proven unsubmitted. Accepted or uncertain native work retains its interests until exact completion or authorized terminal disposal. Presentation consumes output on every outcome. Verify that moves disarm their sources as a behavioral test.

Terminal release uses the existing checked preparation and certified disposal protocol. A failed drain does not invent successful completion. Storage borrows and registered payloads must be released before graphics roots. An actual destructor cannot continue through unresolved ownership simply because failure was reported.

## Viewport type and controller boundary

Viewport target generations retain contiguous image, command, and texture vectors. Shared code consumes logical resource identities, dimensions, access-state assignment, frame/content revisions, and configured capture/provenance data. Native command buffer/pool/image fields are provider implementation details. The concept does not require Vulkan names or numeric layout values.

Required viewport fields and the service's captured epoch are instance members. Inherited instance fields are valid. Static fields cannot represent separate frame or viewport state. The viewport's prepared encoding type is distinct from the service's accounting owner. `DevCapture` remains copy-assignable because shared capture code assigns an lvalue. Do not impose move-only native ownership rules on every logical record.

The controller extends the common CPU registry and supports shared target negotiation/build/discard/retirement, preparation, common encoding, and configured capture operations. Internal fallible controller methods may throw inside the service's checked wrappers. Do not make a blanket `noexcept` promise they cannot honor.

Typed producer callbacks still lower to the same neutral packet. `RenderPrimitive::explicitCoverage` enables the typed inside-border and asymmetric rounded-corner rules. For images it also enables `imageMaskBounds`, which is the rounded destination in surface pixels. Sample the UV range using `bounds`, then intersect its coverage with the destination mask. Legacy primitives keep their existing coverage with the flag clear. Both paths preserve painter order and the exact resource table.

Common viewport preparation and execution are mandatory. Native viewports are optional. Providers that advertise and expose the native extension satisfy its typed family and checked-resource query contract. Core stores an opaque binding and the provider-negotiated output. Provider callback scopes and any native journals stay with the provider. The same acceptance and cancellation boundaries determine whether a candidate output is published.

## Configured profiles

Use the library's generated build configuration. Do not redefine profile macros over installed headers.

- Development builds supply actual timing-pointer arguments to drain, reconfiguration, and preparation, and monitoring/frame/tick arguments to ordinary recording.
- Development storage memory properties are compiled at every development memory level. Detailed service and viewport encoder samples require level 2 or above.
- Agentic workflow requires development mode and adds readback lifecycle observations and eight image provenance/pending fields.
- `FLOWUI_VIEWPORT_INTEROP` permits an implemented extension to be exposed. A provider with common viewports only can build with that option enabled. The SDK-free capability query reports whether the live selected renderer offers native viewports. Published native APIs and native detail queries belong in the selected provider namespace. The normal Recording profile is common-only and nonvisual.

## Header and package integration

Keep generic concept definitions dependent and supply their direct neutral/standard includes. Load complete service/controller definitions before evaluating controller constraints. Checking once with an incomplete type and again after completion is invalid because constraint satisfaction must be independent of include order.

Manifest controller, context and command aliases must match the selected forward aliases. The viewport encoder must agree with the selected service encoder. These identities remain private to the integration. Applications use the public service and any enabled provider-specific interop API.

Install the viewport type concept and its dependencies with the provider-authoring headers. Compile both ordinary public consumers and private authoring closures from relocated installed packages. Check the generated profile/fingerprint match at the library boundary, including the service and full storage bridge revisions.

### Verify a package

Run the [recording profile](tests/ci/profiles/__init__.py) from the repository root to exercise the shared runtime and storage without native SDK dependencies.

```sh
python3 -B tests/ci/run.py run --profile recording-debug
```

The [standalone recording project](tests/RuntimeVerification/Recording/CMakeLists.txt) loads the [recording providers](tests/RendererTests/recording/Providers.cmake) and puts rejecting Vulkan, GLFW and VMA headers first on the include path. When auditing header dependencies, configure that project with Ninja and `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`. Use its `compile_commands.json` to reproduce the actual include paths and definitions.

The top-level `FLOWUI_BUILD_TESTS=ON` build has a separate [runtime suite](tests/RuntimeVerification/CMakeLists.txt). Its `flowui.runtime.api_contract` check compiles the [public API fixture](tests/cases/runtime/ApiContract.cpp) with both entry headers. It does not register a standalone renderer header-closure test. Use the [installed consumer](tests/RuntimeVerification/InstalledConsumer/) to probe input, header and ABI mismatches in relocated packages, and exercise actual viewport and storage behavior in each supported profile.
