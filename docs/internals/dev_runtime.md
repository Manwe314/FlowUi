# Developer Systems

Build with `FLOWUI_DEV_MODE=ON` to include the [developer services](include/devSystems/) and their [implementations](src/devSystems/). Guard C++ access with `#if FLOWUI_CONFIG_DEV_MODE`. `AppConfig::dev.enabled` controls the developer interface at runtime. The runtime, UI builders and selected renderer each supply part of the integration.

## Ownership and data flow

[AppRuntime](include/FlowUi/Private/Core/Runtime/AppRuntime.hpp) owns [DevTooling](include/devSystems/devTooling/DevTooling.hpp), [DevMonitoringAndReporting](include/devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp) and the dedicated-window [DevInterface](include/devSystems/devInterface/Permanents/Backend/DevInterface.hpp). Applications can obtain checked access through `FlowUi::devSystems::devTooling(app)`.

Each window's UI manager borrows the schema and override services and keeps its own tree capture. The [element builder](include/FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp) connects those services to each invocation. The runtime publishes shared changes at an application safe point outside active layout construction.

The `FlowUi::devSystems::tooling` namespace contains schema descriptors and their registry, catalogues, tree snapshots, the typed override engine and the baking pipeline. Descriptors discover types through ADL, intrusive `devSchema()` or explicit adapters. The registry queues roots and publishes immutable schema views. Each view and each capture of effective parameters or themes retains its schema generation.

During a builder invocation, baked and live overrides modify the parameter draft before callbacks run. The effective value capture and Flow/Clay tree correlation then feed Inspect and Catalogue. `DevOverrideEngine` accepts typed transactions, validates targets/fields/constraints against the schema, and commits at a safe point. The interface reads these services and submits changes through the same command path.

[Monitoring](include/devSystems/devMonitoringAndReporting/) has separate timing, memory and error services. The Performance interface reads bounded timing captures and immutable analysis snapshots. The selected provider owns native frame capture. For example, the [Vulkan service](src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererWork.cpp) records a requested readback on a supported surface and collects it after completion.

## Durable changes and optional evidence

[DevBakePipeline](include/devSystems/devTooling/bake/DevBakePipeline.hpp) reviews and writes `.flowui/changes/active.flowchanges`. [CMake baking](cmake/FlowUiBaking.cmake) generates typed overlays compiled into the next build, including builds without developer support. Schema, target, source, and revision diagnostics remain explicit.

[Agentic workflow](docs/agentic-workflow.md) requires separate build and runtime opt-ins. Its immutable observations and frame images live in an evidence store. They neither replace the change manifest nor authorize source mutation.

See the [Developer Systems tutorial](docs/tutorials/developer_mode.md) for configuration, schemas, catalogue ingestion and current authoring examples.
