#include "FlowUi/Public/Core/Service/graphics/Color.hpp"
#include "devSystems/DevApplication.hpp"
#include "devSystems/devInterface/Inspect/Selector/DevInspectSelector.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include "devSystems/devInterface/Inspect/Selector/DevThemeSelector.hpp"
#include <algorithm>
#include <cstdio>
#include <vector>

#include "devSystems/devInterface/Permanents/Backend/DevTheme.hpp"
#include "devSystems/devInterface/Inspect/Selector/DevInspectSelectorElements.hpp"
#include "devSystems/devTooling/DevTooling.hpp"
#include "devSystems/devTooling/tree/DevTreeTypes.hpp"
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"

namespace FlowUi::devSystems::interface_elements {
namespace {

inline constexpr LocalElementName kSelectorTitle{"title"};
inline constexpr LocalElementName kSelectorControls{"controls"};
inline constexpr LocalElementName kSelectorSearch{"search"};
inline constexpr LocalElementName kSelectorForest{"forest"};
inline constexpr LocalElementName kSelectorFooter{"footer"};

struct SelectorBuildData {
	std::span<const FSEL::ComboBoxOption> definitionOptions{};
	uint32_t flowNodeCount = 0u;
	uint32_t clayNodeCount = 0u;
	uint64_t generation = 0u;
	bool clayNodeCountKnown = false;
};

void refreshDefinitionOptions(
	AppService* app,
	DevInspectSelectorState& cache) {
	const tooling::DevSchemaView schema = app
		? FlowUi::ValueOrThrow(devTooling(*app)).get().schemas().view() : tooling::DevSchemaView{};
	const uint64_t generation = schema ? schema->generation : 0u;
	if (cache.definitionSchemaGeneration == generation) return;

	cache.definitionLabels.clear();
	cache.definitionOptions.clear();
	const std::size_t definitionCount = schema ? schema->elements.size() : 0u;
	cache.definitionLabels.reserve(definitionCount + 1u);
	cache.definitionOptions.reserve(definitionCount + 1u);

	cache.definitionLabels.emplace_back("All");
	if (schema) {
		for (const tooling::DevElementSchema& definition : schema->elements) {
			if (!definition.definitionId) continue;
			const std::string_view name = schema->string(definition.displayName);
			cache.definitionLabels.emplace_back(
				name.empty() ? "Unnamed Definition" : name);
		}
	}

	cache.definitionOptions.push_back(FSEL::ComboBoxOption{
		.value = kDevInterfaceAllDefinitions,
		.text = cache.definitionLabels.front(),
	});
	std::size_t labelIndex = 1u;
	if (schema) {
		for (const tooling::DevElementSchema& definition : schema->elements) {
			if (!definition.definitionId) continue;
			cache.definitionOptions.push_back(FSEL::ComboBoxOption{
				.value = definition.definitionId.value,
				.text = cache.definitionLabels[labelIndex++],
			});
		}
	}
	cache.definitionSchemaGeneration = generation;
}

SelectorBuildData selectorBuildData(
	AppService* app,
	DevInterfaceState& state,
	DevInspectSelectorState& cache) {
	SelectorBuildData data{};
	refreshDefinitionOptions(app, cache);
	data.definitionOptions = cache.definitionOptions;

	const tooling::DevTreeSnapshot* snapshot = nullptr;
	if (app && app->hasWindow(state.selectedWindowId)) {
		snapshot = &FlowUi::ValueOrThrow(devUi(*app, state.selectedWindowId)).get().devTreeSnapshot();
		data.generation = snapshot->generation;
		data.flowNodeCount = static_cast<uint32_t>(snapshot->flow.nodes.size());
#if FLOWUI_CONFIG_DEV_CAPTURE_CLAY
		data.clayNodeCount = static_cast<uint32_t>(snapshot->clay.nodes.size());
		data.clayNodeCountKnown = snapshot->generation != 0u;
#endif
	}

	const bool selectedDefinitionExists = std::ranges::any_of(
		data.definitionOptions,
		[&state](const FSEL::ComboBoxOption& option) {
			return option.value == state.inspectDefinitionFilter;
		});
	if (!selectedDefinitionExists) {
		state.inspectDefinitionFilter = kDevInterfaceAllDefinitions;
	}
#if !FLOWUI_CONFIG_DEV_CAPTURE_CLAY
	if (state.inspectForest == kDevInterfaceClayForest)
		state.inspectForest = kDevInterfaceFlowForest;
#else
	if (state.inspectForest > kDevInterfaceThemeForest) {
		state.inspectForest = kDevInterfaceFlowForest;
	}
#endif
	return data;
}

} // namespace

void DevInspectSelector::buildElement(BuildContext& context) {
	if (context.params.interfaceState &&
		context.params.interfaceState->inspectForest == kDevInterfaceThemeForest) {
		context.uiManager.createElement(kDevThemeSelector, "themes")
			.setParameters(context.params)
			.setDevInternalCapture(true)
			.draw();
		return;
	}
	DevInterfaceState* state = context.params.interfaceState;
	DevInspectSelectorState& cache = context.state();
	SelectorBuildData data{};
	if (state) {
		data = selectorBuildData(context.params.app, *state, cache);
	} else {
		refreshDefinitionOptions(context.params.app, cache);
		data.definitionOptions = cache.definitionOptions;
	}

	Clay_ElementDeclaration root{};
	// The column clips overflow, so GROW would expand to the content size.
	// Bound the panel to the column so its inner scroll region can overflow.
	root.layout.sizing = {
		.width = CLAY_SIZING_PERCENT(1),
		.height = CLAY_SIZING_PERCENT(1),
	};
	root.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
	root.backgroundColor = interface_theme::kDepth1Panel;

	CLAY(context.clayID(), root) {
		context.uiManager.createElement(kDevInterfaceSelectorTitle, kSelectorTitle)
			.setDevInternalCapture(true)
			.draw();

		context.uiManager.createElement(kDevInterfaceSelectorControls, kSelectorControls)
			.setParameters(DevInterfaceSelectorControlsParameters{
				.selectedForest = state ? &state->inspectForest : nullptr,
				.selectedDefinition = state ? &state->inspectDefinitionFilter : nullptr,
				.definitionOptions = data.definitionOptions,
#if FLOWUI_CONFIG_DEV_CAPTURE_CLAY
				.clayForestAvailable = true,
#else
				.clayForestAvailable = false,
#endif
			})
			.setDevInternalCapture(true)
			.draw();

		context.uiManager.createElement(kDevInterfaceSelectorSearch, kSelectorSearch)
			.setParameters(DevInterfaceSelectorSearchParameters{
				.query = state ? &state->searchQuery : nullptr,
			})
			.setDevInternalCapture(true)
			.draw();

		context.uiManager.createElement(kDevInterfaceSelectorForest, kSelectorForest)
			.setParameters(DevInterfaceSelectorForestParameters{
				.app = context.params.app,
				.interfaceState = state,
			})
			.setDevInternalCapture(true)
			.draw();

		context.uiManager.createElement(kDevInterfaceSelectorFooter, kSelectorFooter)
			.setParameters(DevInterfaceSelectorFooterParameters{
				.flowNodeCount = data.flowNodeCount,
				.clayNodeCount = data.clayNodeCount,
				.forestGeneration = data.generation,
				.clayNodeCountKnown = data.clayNodeCountKnown,
			})
			.setDevInternalCapture(true)
			.draw();
	}
}

} // namespace FlowUi::devSystems::interface_elements

#endif
