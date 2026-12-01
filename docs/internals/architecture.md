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

Core headers and source files use the following layout:

```text
include/
├── FlowUi.hpp                         # Application umbrella
├── FlowUi/
│   ├── Public/
│   │   ├── configurationStructs/
│   │   ├── elementAuthoring/
│   │   ├── elements/
│   │   ├── errorManagement/
│   │   ├── identificationTypes/
│   │   ├── interop/vulkan/
│   │   ├── managerStructs/
│   │   ├── managers/
│   │   └── App.hpp, Flow.hpp, Color.hpp, Resources.hpp, ...
│   └── Private/
│       ├── actionService/
│       ├── elementSystem/
│       ├── inputService/
│       ├── layoutService/
│       ├── renderer/                  # Shared semantics, contracts, compilers and planner
│       │   └── providers/vulkan/      # All Vulkan implementation code
│       │       ├── vulkanService/
│       │       ├── vulkanStorageBridge/
│       │       ├── vulkanPlatformBridge/
│       │       └── vulkanViewPort/
│       ├── resourceService/
│       ├── storageSystem/
│       ├── textLayoutService/
│       ├── windowService/
│       └── AppRuntime.hpp, shared support headers
├── FSEL/                              # Standard element library
└── devSystems/                        # Developer services and interface
src/
├── FlowUi/
│   ├── Public/                        # App, shared values, manager facades
│   └── Private/                       # Runtime and service implementations
└── devSystems/                        # Developer implementations
```

[Public headers](../../include/FlowUi/Public/) define the supported application API. [Private headers](../../include/FlowUi/Private/) hold runtime state, controllers, backends, and template support; the subset required by public templates is installed with the library. `Private` identifies implementation ownership, including headers that consumers need to compile supported APIs.

[Public sources](../../src/FlowUi/Public/) implement the application and manager facades. [Private sources](../../src/FlowUi/Private/) implement the runtime and services in their owning domains. Source directories exist where out-of-line implementations are needed; header-only concepts, values, and templates do not require matching `.cpp` files. FSEL stays under [include/FSEL](../../include/FSEL/), while shared developer headers and sources stay under [include/devSystems](include/devSystems/) and [src/devSystems](src/devSystems/). Native developer rendering, timing, capture and allocation probes belong to the selected renderer provider. The same shared/provider layout applies to both headers and `.cpp` implementations.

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
   - Shared `UiRenderCompiler`/`CommonViewportCompiler` produce checked revision-3 packets with mixed-kind clip intervals and explicit color/atlas declarations. The provider receives neutral finalized layers and independent target context, prepares exact resource bindings, derives native runs, and records them.
   - One service owns device roots, acquisition/presentation, frame/job/transfer/readback submission, completion authority and attributed reporting.
   - The Vulkan provider owns native contexts, bindings, shader packing, pipelines, viewport passes and diagnostics under `renderer/providers/vulkan`. Generic platform/storage code uses semantic contracts and associated types.
   - A recording provider executes the actual shared planner and default storage with noninteger handles and retained command traces; it does not claim pixels.
