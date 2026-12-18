#include "FlowUi/Public/Core/Service/graphics/Color.hpp"
#include "devSystems/devInterface/Permanents/Backend/DevInspectSelection.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "FlowUi/Public/Core/Service/AppService.hpp"
#include "devSystems/DevApplication.hpp"
#include "devSystems/devTooling/DevTooling.hpp"
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"
#include "devSystems/devInterface/Inspect/Selector/DevInspectSelectorElements.hpp"
#include <algorithm>
#include <cctype>

namespace FlowUi::devSystems {
using namespace interface_elements;
namespace {
void assign_selection(DevInterfaceState& state, uint64_t node_kind, uint64_t node_key) noexcept {
	state.inspectSelectedNodeKind = node_key ? node_kind : 0u;
	state.inspectSelectedNodeKey = node_key;
	state.selectedElementId = node_kind == 1u ? FlowElementID{.value = node_key} : FlowElementID{};
}

void update_timing_target(AppService& app, const tooling::DevInspectTarget& target) {
	auto& timing = FlowUi::ValueOrThrow(devMonitoring(app)).get().timing();
	auto config = timing.config();
	// Picking an occurrence requests instance retention. Definition filters are
	// presentation state and must not increase recording for every occurrence.
	const auto definition = FlowDefinitionID{};
	const auto instance = target.kind == tooling::DevInspectTargetKind::Flow
							  ? FlowElementID{target.instance.value}
							  : FlowElementID{};
	if (config.selectedElementDefinition != definition ||
		config.selectedElementInstance != instance) {
		config.selectedElementDefinition = definition;
		config.selectedElementInstance = instance;
		timing.setConfig(config);
	}
}
} // namespace

void set_inspect_window(AppService& app, DevInterfaceState& state, WindowId window) noexcept try {
	const bool changed = state.validated_window_id != window;
	state.selectedWindowId = window;
	state.validated_window_id = window;
	if (!changed)
		return;
	state.inspectDefinitionFilter = 0u;
	state.inspect_reveal_frames = 0u;
	state.searchQuery.clear();
	assign_selection(state, 0u, 0u);
	auto& controller = FlowUi::ValueOrThrow(devTooling(app)).get().inspect_interaction();
	controller.cancel_pick();
	controller.clear_selection();
	state.inspect_selection_revision = controller.selection_revision();
	update_timing_target(app, {});
	state.lastActionMessage = window == InvalidWindowId ? "No application window available"
														: "Inspect target window changed";
} catch (...) {
	app.reportError(FlowUi::detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

void synchronize_inspect_window(AppService& app, DevInterfaceState& state, WindowId interface_window) {
	state.interface_window_id = interface_window;
	const auto windows = FlowUi::ValueOrThrow(devWindowSnapshot(app));
	const auto usable = [&](const DevWindowInfo& window) {
		return window.id != interface_window && app.hasWindow(window.id);
	};
	const auto selected = std::ranges::find_if(windows, [&](const DevWindowInfo& window) {
		return window.id == state.selectedWindowId && usable(window);
	});
	if (selected != windows.end()) {
		if (state.validated_window_id != state.selectedWindowId)
			set_inspect_window(app, state, state.selectedWindowId);
		return;
	}
	const auto fallback = std::ranges::find_if(windows, usable);
	set_inspect_window(app, state, fallback == windows.end() ? InvalidWindowId : fallback->id);
}

void apply_inspect_selection(AppService& app, DevInterfaceState& state, uint64_t node_kind,
							 uint64_t node_key, bool toggle) noexcept try {
	if (toggle && state.inspectSelectedNodeKind == node_kind &&
		state.inspectSelectedNodeKey == node_key)
		node_key = 0u;
	assign_selection(state, node_kind, node_key);
	auto& controller = FlowUi::ValueOrThrow(devTooling(app)).get().inspect_interaction();
	tooling::DevInspectTarget target{};
	if (node_kind == kDevInterfaceFlowNodeKind && node_key &&
		app.hasWindow(state.selectedWindowId)) {
		const auto& snapshot = FlowUi::ValueOrThrow(devUi(app, state.selectedWindowId)).get().devTreeSnapshot();
		for (const auto& node : snapshot.flow.nodes) {
			if (node.instance.value == node_key) {
				target.window = state.selectedWindowId;
				target.kind = tooling::DevInspectTargetKind::Flow;
				target.definition = node.definition;
				target.instance = node.instance;
				target.selection_key = node_key;
				break;
			}
		}
	} else if (node_kind == kDevInterfaceClayNodeKind && node_key &&
			   app.hasWindow(state.selectedWindowId)) {
#if FLOWUI_CONFIG_DEV_CAPTURE_CLAY
		const auto& snapshot = FlowUi::ValueOrThrow(devUi(app, state.selectedWindowId)).get().devTreeSnapshot();
		for (uint32_t nodeIndex = 0; nodeIndex < snapshot.clay.nodes.size(); ++nodeIndex) {
			const auto& node = snapshot.clay.nodes[nodeIndex];
			const uint64_t key = stableNodeKey(
				(static_cast<uint64_t>(node.rootIndex) << 32u) | nodeIndex, node.clayId);
			if (key == node_key) {
				target.window = state.selectedWindowId;
				target.kind = tooling::DevInspectTargetKind::Clay;
				target.clay_id = node.clayId;
				target.clay_root = node.rootIndex;
				target.clay_index = nodeIndex;
				target.selection_key = node_key;
				if (node.directFlowOwner < snapshot.flow.nodes.size()) {
					target.definition = snapshot.flow.nodes[node.directFlowOwner].definition;
					target.instance = snapshot.flow.nodes[node.directFlowOwner].instance;
				}
				break;
			}
		}
#endif
	}
	if (target)
		controller.select_primary(target);
	else
		controller.clear_selection();
	update_timing_target(app, target);
	state.inspect_selection_revision = controller.selection_revision();
} catch (...) {
	app.reportError(FlowUi::detail::currentExceptionError(ErrorSite::AppAccessUi));
}

void synchronize_inspect_selection(AppService& app, DevInterfaceState& state) {
	auto& controller = FlowUi::ValueOrThrow(devTooling(app)).get().inspect_interaction();
	if (state.activeTab != static_cast<uint64_t>(DevInterfaceTab::Inspect))
		controller.cancel_pick();
	if (state.inspect_selection_revision == controller.selection_revision())
		return;
	state.inspect_selection_revision = controller.selection_revision();
	const auto target = controller.primary_target();
	if (!target) {
		assign_selection(state, 0u, 0u);
		update_timing_target(app, {});
		return;
	}

	state.selectedWindowId = target.window;
	state.validated_window_id = target.window;
	update_timing_target(app, target);
	state.inspect_reveal_frames = 2u;

	if (target.kind == tooling::DevInspectTargetKind::Clay) {
		state.inspectForest = kDevInterfaceClayForest;
		assign_selection(state, kDevInterfaceClayNodeKind, target.selection_key);
		state.lastActionMessage = "Clay element selected in application window";
	} else {
		state.inspectForest = kDevInterfaceFlowForest;
		assign_selection(state, kDevInterfaceFlowNodeKind, target.instance.value);
		if (state.inspectDefinitionFilter != target.definition.value)
			state.inspectDefinitionFilter = 0u;
		if (app.hasWindow(target.window)) {
			const auto& snapshot = FlowUi::ValueOrThrow(devUi(app, target.window)).get().devTreeSnapshot();
			const auto resolved = tooling::resolve_inspect_target(target, snapshot);
			if (resolved.isValid() && resolved.flowNodeIndex < snapshot.flow.nodes.size()) {
				const auto& node = snapshot.flow.nodes[resolved.flowNodeIndex];
				auto name = snapshot.string(node.debugName);
				if (name.empty())
					name = snapshot.string(node.definitionName);
				const auto match =
					std::search(name.begin(), name.end(), state.searchQuery.begin(),
								state.searchQuery.end(), [](unsigned char left, unsigned char right) {
									return std::tolower(left) == std::tolower(right);
								});
				if (!state.searchQuery.empty() && match == name.end())
					state.searchQuery.clear();
			}
		}
		state.lastActionMessage = "Flow element selected in application window";
	}
}
} // namespace FlowUi::devSystems
#endif
