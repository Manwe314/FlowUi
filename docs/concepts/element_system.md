# Element System

Flow elements package Clay layout, interaction and runtime data behind a typed C++ contract. Each builder invokes the visible elements again. The runtime keeps per-instance state and shared resources between builds.

## Definition and capabilities

An element is an empty, trivially default-constructible and trivially copyable tag satisfying `FlowUi::FlowElement`. It declares a nonzero constant `FlowDefinitionID` and at least one static build or construct callback. Optional aliases add parameter, state, resource and semantic-part capabilities. The following tag changes height on a press. It borrows its title during the invocation.

```cpp
#include <FlowUi/Public/Core/BootStrap/Flow.hpp>
#include <string_view>
struct DisclosureParameters {
    std::string_view title = "Details";
};

struct DisclosureState {
    bool expanded = false;
};

struct Disclosure {
    using Parameters = DisclosureParameters;
    using State = DisclosureState;
    using BuildContext = FlowUi::ElementBuildContext<Disclosure>;
    using InteractionContext = FlowUi::ElementInteractionContext<Disclosure>;

    static constexpr auto definitionId = FlowUi::DefinitionID("example.disclosure");
    static constexpr std::string_view debugName = "Disclosure";

    static void onPressed(InteractionContext& context) {
        context.state().expanded = !context.state().expanded;
    }

    static void buildElement(BuildContext& context) {
        Clay_ElementDeclaration root{};
        root.layout.sizing = {
            .width = CLAY_SIZING_FIXED(240.0f),
            .height = CLAY_SIZING_FIXED(context.state().expanded ? 160.0f : 40.0f),
        };
        root.backgroundColor = FlowUi::Flow_Color("#354052ff");
        Clay_TextElementConfig text{};
        text.fontSize = 16;
        text.textColor = {255, 255, 255, 255};
        CLAY(context.clayID(), root) {
            CLAY_TEXT(context.uiManager.toClayString(context.params.title), CLAY_TEXT_CONFIG(text));
        }
    }
};

inline constexpr Disclosure kDisclosure{};
static_assert(FlowUi::FlowElement<Disclosure>);
```

Declare only capabilities the element uses. An element without parameters receives `NoElementParameters`. An element without state or resources omits those aliases. `context.state()` and `context.resources()` are then unavailable at compile time. `ParametersOf`, `StateOf`, `ResourcesOf`, `HasState`, `HasResources`, and `HasParts` expose these contracts to generic code.

## Invocation and callbacks

Use the `UiManager& ui` supplied to the window builder.

```cpp
ui.createElement(kDisclosure, "sidebar/details")
    .setParameters({.title = "Details"})
    .draw();
```

`ElementBuilder<Element>` stores the resolved identity and parameter draft for this invocation. `setParameters()` copies or moves a complete value. `mergeParams()` mutates the draft. `withID()` resolves another identity within the builder's captured parent scope.

The builder applies baked defaults and live overrides before calling `onHovered`, `onPressed`, `onHeld` and `onReleased` for the previous completed interaction snapshot. Then `runLogic` can update the instance before output. These optional hooks receive `ElementInteractionContext<Element>` with the effective `params`, `id`, `uiManager`, `previousInteraction` and capability-dependent state and resource access. `ElementDrawOptions` can skip callback phases.

The [builder](include/FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp) infers two independent pointer responses from the definition.

| Hooks declared | Hover | Primary gesture |
| --- | --- | --- |
| Any press, hold or release hook | Consume | Consume |
| Hover only | Consume | Ignore |
| No pointer hooks | Ignore | Ignore |

Declare a static `pointerPolicy` to change the defaults for a definition, or call `setPointerPolicy()` on a specific invocation. [PointerPolicy](include/FlowUi/Public/Core/UserInterface/UiTypes.hpp) lets each channel receive and stop (`Consume`), receive and continue (`PassThrough`), skip and continue (`Ignore`), or stop without receiving (`Block`). Press recipients can continue a drag beyond the control. A release outside its eligible area can have a final position without triggering `onReleased`.

`buildElement(ElementBuildContext<Element>&)` emits the complete subtree for `.draw()`. For an open-ended container, implement `constructElement(...)` returning `Clay_ElementDeclaration`, call `.construct()`, emit caller-owned children, then close with `ui.drawConstructed()`.

## Identity and child scopes

A `FlowDefinitionID` identifies the reusable type. A resolved `FlowElementID` identifies a concrete local invocation under a parent, using the definition and local name. Reusing one local name under different parent instances creates distinct state. Use a stable literal for ordinary names, `RuntimeName()` for explicit runtime text, and `Keyed()` for repeated items whose identity must follow stable data. Positional `Indexed()`/`IndexedIDs()` deliberately make state follow position.

`Global<kElement>("name")` creates a definition-scoped `GlobalFlowID` reproducible outside the local branch. `AutoID()` identifies a call site and is the default when no name is supplied. Repeated invocations from one loop call site need distinct explicit names or keys.

Use `context.clayID()` directly for the root. A named lookup returns a checked result. In a parent element's build callback with configured `root` and `content` declarations, unwrap the named ID before giving it to Clay.

```cpp
CLAY(context.clayID(), root) {
    CLAY(FlowUi::ValueOrThrow(context.clayID("content")), content) {}
    context.uiManager.createElement(kDisclosure, "nested/details").draw();
}
```

`context.childID("content")` returns `Result<FlowElementID>`. The named `clayID` overload resolves and bridges that identity to `Result<Clay_ElementId>`. For a semantic part, declare `Part("handle")` and check the `Result<FlowElementPartID>` from `context.part(declaration)`. Unwrap with `ValueOrThrow` inside a throwing callback or propagate a checked failure where the signature permits it. Nested builders inherit the parent scope. See the [identity factories](docs/api/values.md).

## State and resources

During setup or a build, check `app.elements()` on the borrowed `AppService&`. The shared [element manager](include/FlowUi/Public/Core/Service/managers/ElementManager.hpp) manages definition metadata, window-scoped instance state, application-wide resources and state retirement.

`context.state()` resolves and caches this invocation's state. A definition can choose `ElementStatePolicy::transient()` or `windowLifetime()` through its supported state-policy declaration. Default transient state is retained through a short grace interval of successfully committed absent frames. Failed/canceled frames do not count as successful absence. Window destruction releases that window's state.

`context.resources()` lazily constructs immutable resources from `Resources(AppService&)` or the default constructor. All instances of that definition in the run share the resources. The runtime releases them with their storage ownership.

Outside the element's own hook, while the service and window remain live, `ElementManager::getStatePointer()` and `getStatePointerConst()` query existing state by tag, window and resolved identity. Check the result and handle a successful null pointer. Reacquire transient state each frame. Explicit erase, collection or window destruction can invalidate the borrow. Use application-owned data passed through parameters when several controls edit a shared value.

## Developer integration

With `FLOWUI_DEV_MODE` enabled at build time, invocation discovers schemas, captures effective parameters and correlates Flow and Clay trees. Describe editable structs and enums with `FLOWUI_DEV_SCHEMA`, `FLOWUI_DEV_FIELD` and `FLOWUI_DEV_ENUM_SCHEMA`. Declare schemas before first instantiation. The descriptors and registry live in `FlowUi::devSystems::tooling`. Runtime maintenance publishes staged changes outside active layout construction.

See [Developer Systems](docs/tutorials/developer_mode.md), [custom elements](docs/tutorials/custom_elements.md), and the [element API](docs/api/elements.md). The [current element concepts](include/FlowUi/Public/Contracts/elementSystem/ElementConcepts.hpp), [contexts](include/FlowUi/Public/Contracts/elementSystem/ElementContexts.hpp), and [builder](include/FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp) define the supported signatures.
