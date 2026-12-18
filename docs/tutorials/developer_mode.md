# Developer Systems

FlowUi's developer support lives in `devSystems`. It combines a dedicated developer-interface window with schema-driven inspection, typed overrides, resource catalogues, monitoring, and manifest-driven baking. Use the [Quick Start project](docs/tutorials/quick_start.md). The C++ blocks through **Inspect and edit** form a complete `src/main.cpp` when copied in order.

## Enable the systems

Compile the feature before adding FlowUi to your CMake project:

```cmake
include(external/FlowUi/cmake/FlowUi.cmake)
flowui_configure(DEV_MODE ON)
add_subdirectory(external/FlowUi)
```

Configure the panel before launch. The native driver manages polling, layout and presentation. The default **Ctrl+Shift+D** chord uses FlowUi key codes, so the platform translates input before matching.

```cpp
#include <FlowUi/Public/Core/BootStrap/Flow.hpp>
#include <FlowUi/Public/Contracts/input/Key.hpp>
#include <devSystems/devTooling/schema/DevSchemaDescriptor.hpp>
#include <cstdint>
#include <string_view>
#include <variant>

FlowUi::AppConfig cardConfiguration() {
    FlowUi::AppConfig configuration{};
    configuration.window.title = "Dashboard";
#if FLOWUI_CONFIG_DEV_MODE
    configuration.dev.enabled = true;
    configuration.dev.excludeInternalDevElementsFromCapture = true;
    configuration.dev.useShortcutManagerForPanelToggle = true;
    configuration.dev.panelToggleChord.key = FlowUi::keyCode(FlowUi::Key::D);
    configuration.dev.panelToggleChord.ctrl = true;
    configuration.dev.panelToggleChord.shift = true;
#endif
    return configuration;
}
```

The runtime owns the developer interface and synchronizes its dedicated window at a safe point. Opening it requires secondary-window presentation support. `configuration.dev.enabled` controls panel activation. The monitoring levels, agentic workflow and capture permissions are separate settings.

Use `configuration.dev.monitoring` for collection and retention, and `configuration.dev.tooling` for schema, override and tree-capture capacities. With the panel enabled, `configuration.dev.capture_timing_on_startup` can retain the first timing capture until the ring fills or the panel opens.

## Describe editable values

Schema descriptors live in [DevSchemaDescriptor.hpp](include/devSystems/devTooling/schema/DevSchemaDescriptor.hpp), in `FlowUi::devSystems::tooling`. Put schema declarations in the same namespace as their C++ types so argument-dependent lookup can find them.

```cpp
namespace dashboard {

enum class CardTone : std::uint8_t { Neutral, Warning, Success };

struct CardParameters {
    Clay_Sizing sizing{
        .width = CLAY_SIZING_FIXED(240.0f),
        .height = CLAY_SIZING_FIXED(100.0f),
    };
    CardTone tone = CardTone::Neutral;
    float corner_radius = 8.0f;
};

FLOWUI_DEV_ENUM_SCHEMA(
    CardTone,
    FLOWUI_DEV_ENUM_VALUE(CardTone, CardTone::Neutral),
    FLOWUI_DEV_ENUM_VALUE(CardTone, CardTone::Warning),
    FLOWUI_DEV_ENUM_VALUE(CardTone, CardTone::Success))

FLOWUI_DEV_SCHEMA(
    CardParameters,
    FLOWUI_DEV_FIELD(CardParameters, sizing),
    FLOWUI_DEV_FIELD(CardParameters, tone),
    FLOWUI_DEV_FIELD(
        CardParameters, corner_radius,
        FlowUi::devSystems::tooling::DevFieldOptions{}.numericRange(0.0, 32.0)))

struct Card {
    using Parameters = CardParameters;
    using BuildContext = FlowUi::ElementBuildContext<Card>;

    static constexpr auto definitionId = FlowUi::DefinitionID("dashboard.card");
    static constexpr std::string_view debugName = "Dashboard Card";

    static void buildElement(BuildContext& context) {
        Clay_ElementDeclaration root{};
        root.layout.sizing = context.params.sizing;
        root.cornerRadius = CLAY_CORNER_RADIUS(context.params.corner_radius);
        switch (context.params.tone) {
        case CardTone::Neutral: root.backgroundColor = FlowUi::Flow_Color("#354052ff"); break;
        case CardTone::Warning: root.backgroundColor = FlowUi::Flow_Color("#b87b20ff"); break;
        case CardTone::Success: root.backgroundColor = FlowUi::Flow_Color("#287c51ff"); break;
        }
        CLAY(context.clayID(), root) {}
    }
};

inline constexpr Card kCard{};
static_assert(FlowUi::FlowElement<Card>);

} // namespace dashboard
```

The macros describe types at compile time and expand away with developer support disabled. `FLOWUI_DEV_FIELD` records source metadata. The underlying `devField`, `devFieldAt`, `devStruct`, and `devEnum` factories support explicit descriptors. A type can instead expose `static consteval auto devSchema()`, or a third-party type can use a `DevTypeAdapter`/`DevEnumAdapter`. Use one descriptor route per type.

Field options can mark a value read-only or hidden and supply numeric, text, choice, and editor constraints. Unsupported values retain explicit capability reasons instead of being presented as editable scalar data. Clay and FlowUi adapters are provided by [DevClayTypeAdapters.hpp](include/devSystems/devTooling/schema/DevClayTypeAdapters.hpp) and [DevFlowUiTypeAdapters.hpp](include/devSystems/devTooling/schema/DevFlowUiTypeAdapters.hpp).

## Publish schema and catalogue entries

Element invocation discovers its schema, and theme registration discovers theme schemas. To make types available for publication before their first invocation, ingest a catalogue once in ready setup.

```cpp
void registerDashboard(FlowUi::AppService& app) {
#if FLOWUI_CONFIG_DEV_MODE
    namespace tooling = FlowUi::devSystems::tooling;
    constexpr auto catalogue = tooling::devCatalogue(
        tooling::elements<dashboard::Card>(),
        tooling::themes<>(),
        tooling::structs<dashboard::CardParameters>());
    auto result = FlowUi::devSystems::devTooling(app);
    if (!result)
        throw FlowUi::FlowUiException(result.error());
    result->get().schemas().ingest(catalogue);
#endif
}
```

[DevSchemaRegistry](include/devSystems/devTooling/schema/DevSchemaRegistry.hpp) queues roots. The runtime publishes immutable generations at a safe point. Retain the view returned by `schemas().view()` while using that generation’s metadata.

After checking `result`, use `result->get().catalogues()` for element, theme, action, image, icon, font and atlas metadata. Reflection discovery alone gives no permission to execute an element preview. For a definition safe to draw with default parameters, explicitly opt in with `schemas().registerElementPreview<Element>(set_name, true)`.

## Inspect and edit

Pass the setup function as the third argument to `run()`. The builder receives the active window’s UI manager directly. The managed run calls setup once before the first visible frame.

```cpp
int main() {
    const auto outcome = FlowUi::run(cardConfiguration(),
        [](FlowUi::AppService&, FlowUi::UiManager& ui) {
            ui.createElement(dashboard::kCard, "dashboard/summary")
                .setParameters({.tone = dashboard::CardTone::Warning})
                .draw();
        }, registerDashboard);
    if (std::holds_alternative<FlowUi::RunRejected>(outcome))
        return 1;
    if (const auto* completed = std::get_if<FlowUi::RunCompleted>(&outcome))
        return completed->terminalStatus ? 0 : 1;
    return 0;
}
```

On native builds, launch the app and press **Ctrl+Shift+D**. A callback host that receives `RunAccepted` still owes dispatch through shutdown. The panel and the application exchange data as follows.

1. The builder resolves a strong element identity, applies baked and live parameter overrides, invokes callbacks, and records the effective reflected values.
2. Each window publishes a `DevTreeSnapshot` with Flow/Clay structure and identity correlation. Internal developer elements are excluded by default.
3. The developer interface reads those snapshots, schema generations, catalogues, and monitoring data through the development services.
4. Edits enter `DevOverrideEngine` as typed `DevChangeSet` transactions. They are validated and committed at a safe point, with result statuses for unavailable schemas, invalid targets, read-only fields, type mismatches, and rejected constraints.

Definition overrides affect every matching element definition. Exact-instance overrides include window and stable instance identity. Explicit local, keyed, global, or semantic-part identities support durable targeting. Automatic callsite identities are useful for immediate UI but must not be assumed bakeable in every context.

For custom tools, repeat the checked `FlowUi::devSystems::devTooling(app)` lookup with the callback’s `AppService&`. The borrowed [DevTooling](include/devSystems/devTooling/DevTooling.hpp) exposes `overrides()`, `schemas()`, `catalogues()` and `bakePipeline()`. Keep these accesses inside `#if FLOWUI_CONFIG_DEV_MODE`.

To observe or replay a particular window, check `FlowUi::devSystems::devUi(app, window)` before accessing `result->get()`. The borrowed UI expires at window retirement. Its `devTreeSnapshot()` is replaced on publication. Check the pointers from `devSchemaRegistry()` and `devOverrideEngine()` before use.

## Review, bake, and rebuild

The Changes interface reviews live edits and durable settings before saving. The canonical durable artifact is `.flowui/changes/active.flowchanges`, separate from agentic capture evidence. It contains typed element/theme entries, source/header provenance, generated C++ values, and supported capacity selections.

For an explicit save command, call this helper once on the owner thread. It returns the command result to the tool that requested the save. Check `applied` and inspect `status` and `mayHavePartialEffects` on failure before deciding whether to retry.

```cpp
#if FLOWUI_CONFIG_DEV_MODE
[[nodiscard]] FlowUi::devSystems::tooling::DevCommandResult
saveDashboardEdits(FlowUi::AppService& app) {
    auto result = FlowUi::devSystems::devTooling(app);
    if (!result)
        throw FlowUi::FlowUiException(result.error());
    return result->get().bakeActiveEdits();
}
#endif
```

For revision-checked review, use `bakePipeline().query_review()` and `commit_review()` with the reviewed plan. The interface uses this path to keep staged changes and revision checks consistent. Query `queryBakeStatus()` and `queryBakeDiff()` to inspect diagnostics and authored/live/baked values.

`FLOWUI_BAKED_CHANGES` enables the [CMake baking integration](cmake/FlowUiBaking.cmake). Its generator reads the active manifest, validates entries, and produces `BakedChanges.hpp` and `BakedChanges.cpp` in the build tree. Until the first save, the empty manifest lives in the build tree as well. Rebuild to compile durable changes into the application, including production builds. The generated overlay leaves application source unchanged.

Use `imageData(TextureRef)` for frame-owned Clay image payloads, configure input line behavior with `TextFieldMode`, and traverse `FieldTextView` explicitly with `contiguous()`, `copy()`, or `forEachChunk()`. Current schemas and generated values use these same supported runtime contracts.

See [Developer Systems internals](docs/internals/dev_runtime.md), [agentic workflow](docs/agentic-workflow.md), and [revision-checked review and baking](include/devSystems/devAgenticWorkflow/knowledge/systems/changes.review_and_baking.md) for the corresponding service boundaries.
