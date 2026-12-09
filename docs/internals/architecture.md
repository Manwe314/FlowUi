# Architecture

FlowUi selects one coherent renderer package for the whole library. The default platform/rendering pair is GLFW/Vulkan. The [renderer provider guide](RendererProviderArchitecture.md) describes the selected contracts, ownership and package configuration.

The runtime is organized into these layers:

```text
+-------------------------------------------------------------------+
|                        Application Layer                          |
|                   FlowUi::App / Window Loops                      |
+-------------------------------------------------------------------+
|                         Manager Layer                             |
| ThemeManager | UiManager | PopupManager | Fonts | Images | Icons |
+-------------------------------------------------------------------+
|                      Clay Layout Engine                           |
|         Immediate-Mode Element System & Command Generation        |
+-------------------------------------------------------------------+
|                   Storage System (FlowStorageSystem)              |
| Generational Handles | Manager Records | Multi-Window Arenas      |
+-------------------------------------------------------------------+
|                 Selected Renderer Service                         |
| Runtime | Work | Viewports | ResourceOps | Diagnostics | Readback |
+-------------------------------------------------------------------+
```

## Repository layout

Headers and source files keep Public/Private visibility first, then group files by architectural role:

```text
include/
├── FlowUi.hpp                         # Application umbrella
├── FlowUi/
│   ├── Public/
│   │   ├── Core/
│   │   │   ├── application/           # App.hpp, Flow.hpp and application values
│   │   │   ├── configuration/
│   │   │   ├── elementSystem/         # Builders and element sets
│   │   │   ├── managers/              # Facades, with shared payloads under types/
│   │   │   └── defaults/, graphics/, identificationTypes/, input/, ...
│   │   ├── Contracts/                # Element, input and renderer authoring boundaries
│   │   │   └── elementSystem/, input/, renderer/
│   │   └── Providers/
│   │       ├── elementSystem/standard/
│   │       └── renderer/vulkan/       # Public native interop
│   └── Private/
│       ├── Core/
│       │   ├── application/, elementSystem/, input/, windows/
│       │   ├── managers/              # State, access and controllers by manager
│       │   ├── providerSelection/, renderPreparation/
│       │   └── layout/clay/, memory/, resources/, text/, ...
│       ├── Contracts/                # Extension requirements and shared vocabulary
│       │   └── elementSystem/, platform/, renderer/, resources/, storage/, textLayout/
│       └── Providers/
│           ├── platform/glfw/
│           ├── renderer/vulkan/       # Services, platform/storage bridges and viewports
│           ├── resources/fontMSDF/msdfAtlas/
│           ├── resources/iconRaster/plutoSvg/
│           ├── storage/flowStorage/
│           └── textLayout/basic/
├── FSEL/                              # Standard element library
└── devSystems/                        # Developer services and interface
src/
├── FlowUi/
│   ├── Public/Core/                   # App, shared values, manager facades
│   └── Private/
│       ├── Core/                      # Runtime, managers and preparation
│       ├── Contracts/                 # Shared provider-output validation
│       └── Providers/                 # Concrete implementation sources
└── devSystems/                        # Developer implementations
```

[Public headers](../../include/FlowUi/Public/) define the supported application API. [Private headers](../../include/FlowUi/Private/) hold runtime state, controllers, backends, and template support; the subset required by public templates is installed with the library. `Private` identifies implementation ownership, including headers that consumers need to compile supported APIs.

`Core` owns application orchestration, state and policy; `Contracts` defines extension requirements; `Providers` supplies concrete implementations. Provider selection and render preparation stay in Core, and the fixed Clay integration lives under `Core/layout/clay`.

[Public sources](../../src/FlowUi/Public/) implement the application and manager facades. [Private sources](../../src/FlowUi/Private/) implement the runtime and services in their owning domains. Source directories exist where out-of-line implementations are needed; header-only concepts, values, and templates do not require matching `.cpp` files. FSEL stays under [include/FSEL](../../include/FSEL/), while shared developer headers and sources stay under [include/devSystems](include/devSystems/) and [src/devSystems](src/devSystems/). Native developer rendering, timing, capture and allocation probes belong to the selected renderer provider. The same role layout applies to both headers and `.cpp` implementations.

## Subsystems

1. **Application Lifecycle & Window Backend**
   - Managed by `FlowUi::App`, the selected `PlatformProviderService`, renderer service and their explicit platform/rendering bridge. `AppWindow` coordinates their window-local state.
   - Supports multi-window creation (`createWindow`), frame iteration (`beginFrame`, `endFrame`, `drawFrame`), and global event polling (`pollEvents()`).

2. **Storage System (`StorageSystemConcept` / `FlowStorageSystem`)**
   - Centralized memory subsystem managing persistent CPU/GPU memory pools, frame-scoped transient arenas, generational handles (`TextureHandle`, `BufferHandle`, `BlobHandle`), semantic binding revisions, and manager record storage (`ResourceKind::UiTheme`, `ResourceKind::UiFont`, `ResourceKind::UiImage`, `ResourceKind::UiIcon`).
   - Uses the selected associated graphics types/resource operations. Exact accepted submission receipts and completion proofs govern retirement; a maximum observed serial is not a completion watermark.

3. **Manager Layer**
   - **`ThemeManager`**: Manages registrable C++ theme structs, multi-variant mappings, active variant dispatch, and atomic frame-boundary staged mutations.
   - **`UiManager`**: Frame authoring surface owning Clay context, string/texture arenas, interaction/input snapshots, font resolution, caret management, and element builders.
   - **`FontManager`**: Manages font families, MSDF font atlas baking, and `FontId` resolution.
   - **`ImageManager` / `IconManager`**: Asset texture loading, SVG rasterization, and `TextureRef` lookup.
   - **`ShortcutManager` / `InputFieldManager`**: Input chord matching and text field state tracking.
   - **`PopupManager`**: Floating placement, measurement, stacking, overflow correction, and dismissal.
   - **`ViewPortManager`**: Shared producer registry, demand/dependency planning, common commands, camera/input mapping and explicit hidden production, plus the selected native extension when enabled.

4. **Selected Renderer**
   - Shared `UiRenderCompiler`/`CommonViewportCompiler` produce checked revision-4 packets with mixed-kind clip intervals, explicit color/atlas declarations, and typed destination coverage. The provider receives neutral finalized layers and independent target context, prepares exact resource bindings, derives native runs, and records them.
   - One service owns device roots, acquisition/presentation, frame/job/transfer/readback submission, completion authority and attributed reporting.
   - The Vulkan provider owns native contexts, bindings, shader packing, pipelines, viewport passes and diagnostics under `Providers/renderer/vulkan`. Generic platform/storage code uses semantic contracts and associated types.
   - A recording provider executes the actual shared planner and default storage with noninteger handles and retained command traces; it does not claim pixels.
