# Architecture

FlowUi selects one renderer package per compiled library. The default native profile pairs GLFW and Vulkan. The built-in browser profile uses a callback-driven application, browser platform, WebGL renderer and virtual filesystem assets. The recording profile exercises the shared runtime without a display. The [renderer provider guide](docs/internals/renderer_provider_contract.md) describes the contracts and package configuration.

The application calls `FlowUi::run`. Core coordinates the layers below for each admitted window frame.

```text
+-------------------------------------------------------------------+
|                        Application Layer                          |
|                 FlowUi::run / AppRuntime turns                    |
+-------------------------------------------------------------------+
|                 Application build callback                        |
|               AppService& app  |  UiManager& ui                   |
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

Headers and sources follow the same order. Choose visibility (`Public` or `Private`), then architectural role (`Core`, `Contracts` or `Providers`). Within `Core`, follow the part of the application you want to understand.

```text
include/
├── FlowUi.hpp                         # Application umbrella
├── FlowUi/
│   ├── Public/
│   │   ├── Core/
│   │   │   ├── BootStrap/             # Run.hpp, Flow.hpp, RunResult.hpp, configuration
│   │   │   ├── Runtime/               # Frame input and device translators
│   │   │   ├── Service/               # AppService, managers, windows, resources and values
│   │   │   └── UserInterface/         # UiManager, element builders, input fields and popups
│   │   ├── Contracts/                 # Application, element, input and renderer contracts
│   │   │   └── application/, elementSystem/, input/, renderer/
│   │   └── Providers/
│   │       ├── application/, platform/
│   │       ├── elementSystem/standard/
│   │       └── renderer/vulkan/       # Public native interop
│   └── Private/
│       ├── Core/
│       │   ├── BootStrap/             # Owned launch, session access and provider selection
│       │   ├── Runtime/               # AppRuntime, input, memory, windows and render preparation
│       │   ├── Service/               # Manager state, controllers, resources and helpers
│       │   └── UserInterface/         # UI state, element invocation, Clay, editing and text
│       ├── Contracts/                # Extension requirements and shared vocabulary
│       │   └── application/, elementSystem/, platform/, renderer/, resources/, storage/, textLayout/
│       └── Providers/
│           ├── application/native/, application/browser/
│           ├── platform/glfw/, platform/browser/
│           ├── renderer/vulkan/, renderer/webgl/
│           ├── resources/native/, resources/browser/
│           ├── resources/fontMSDF/msdfAtlas/
│           ├── resources/iconRaster/plutoSvg/
│           ├── storage/flowStorage/
│           └── textLayout/basic/
├── FSEL/                              # Standard element library
└── devSystems/                        # Developer services and interface
src/
├── FlowUi/
│   ├── Public/Core/                   # BootStrap, Service and UserInterface
│   └── Private/
│       ├── Core/                      # BootStrap, Runtime, Service and UserInterface
│       ├── Contracts/                 # Shared provider-output validation
│       └── Providers/                 # Concrete implementation sources
└── devSystems/                        # Developer implementations
```

[Public headers](include/FlowUi/Public/) define the supported application API. [Private headers](include/FlowUi/Private/) hold runtime state, controllers, backends and template support. The library installs the subset of private headers that consumers need to compile supported APIs.

`Core` owns application orchestration, state and policy. `Contracts` defines extension requirements and `Providers` supplies concrete implementations. The [provider selectors](include/FlowUi/Private/Core/BootStrap/providerSelection/), [render preparation](src/FlowUi/Private/Core/Runtime/renderPreparation/) and [Clay integration](src/FlowUi/Private/Core/UserInterface/layout/clay/) stay in Core.

[Public sources](src/FlowUi/Public/) implement the application and manager facades. [Private sources](src/FlowUi/Private/) implement the runtime and supporting services. Source directories exist only where out-of-line definitions are needed. FSEL stays under [include/FSEL](include/FSEL/). Developer systems keep their own [headers](include/devSystems/) and [sources](src/devSystems/). Native developer rendering, timing, capture and allocation probes belong to the selected renderer provider.

## Subsystems

1. **Application Lifecycle & Window Backend**
   - [`run()`](include/FlowUi/Public/Core/BootStrap/Run.hpp) hands a configured [`AppRuntime`](include/FlowUi/Private/Core/Runtime/AppRuntime.hpp) to the selected driver. Each `AppWindow` holds its own UI, platform and renderer state.
   - The [runtime turn](src/FlowUi/Private/Core/Runtime/AppRuntimeTurn.cpp) polls events and processes window requests. For each admitted frame it calls the builder with [`AppService`](include/FlowUi/Public/Core/Service/AppService.hpp) and the window's [`UiManager`](include/FlowUi/Public/Core/UserInterface/UiManager.hpp) between `beginFrame` and `endFrame`, then calls `drawFrame`.

2. **Storage System (`StorageSystemConcept` / `FlowStorageSystem`)**
   - Storage manages persistent CPU and GPU pools, transient frame arenas, generational handles (`TextureHandle`, `BufferHandle`, `BlobHandle`), binding revisions and manager records. [`ResourceKind`](include/FlowUi/Private/Contracts/storage/StorageTypes.hpp) distinguishes `UiTheme`, `FontFamily`, `FontFace`, `FontAtlas`, `ImageAsset`, `SvgDocument`, `IconVariant` and `IconAtlasPage`, among others.
   - The selected graphics types and resource operations provide native storage. Retirement uses exact accepted submission receipts and completion proofs. A maximum observed serial cannot certify earlier work.

3. **Manager Layer**
   - [`AppService`](include/FlowUi/Public/Core/Service/AppService.hpp) provides checked access to shared services and to managers scoped by a live `WindowId`. Access is borrowed on the runtime owner thread.
   - Shared `ActionManager` registers and dispatches application actions. `ElementManager` tracks element definitions, persistent instance state and shared resources.
   - Shared `ThemeManager` resolves theme variants and applies staged changes at safe points. `FontManager` manages families, MSDF atlas publication and `FontId` resolution. `ImageManager` and the optional `IconManager` supply texture references for images and rasterized SVG variants.
   - Each window has its own `UiManager` for Clay, string and texture arenas, input and interaction snapshots, font resolution and element construction. Its `ShortcutManager`, `InputFieldManager` and `PopupManager` track bindings, editing, placement, stacking and dismissal.
   - Each window's `ViewPortManager` owns the producer registry, demand and dependency planning, common commands, camera and input mapping, explicit offscreen production and any enabled native extension.

4. **Selected Renderer**
   - Shared `UiRenderCompiler`/`CommonViewportCompiler` produce checked revision-4 packets with mixed-kind clip intervals, explicit color/atlas declarations, and typed destination coverage. The provider receives neutral finalized layers and independent target context, prepares exact resource bindings, derives native runs, and records them.
   - One service owns device roots, acquisition/presentation, frame/job/transfer/readback submission, completion authority and attributed reporting.
   - The Vulkan provider owns native contexts, bindings, shader packing, pipelines, viewport passes and diagnostics under `Providers/renderer/vulkan`. Generic platform/storage code uses semantic contracts and associated types.
- A recording provider exercises the shared planner and default storage using noninteger handles. It retains command traces for verification without producing pixels.
