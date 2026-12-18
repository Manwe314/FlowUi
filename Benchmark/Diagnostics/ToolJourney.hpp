#pragma once

#include "Diagnostics/AgenticReplay.hpp"
#include "FSEL/Label.hpp"
#include "FlowUi/Public/Core/BootStrap/Flow.hpp"
#include "devSystems/devInterface/Catalogue/Selector/DevCatalogueSelector.hpp"
#include "devSystems/devInterface/Inspect/Inspector/DevInspectInspector.hpp"
#include "devSystems/devInterface/Inspect/Selector/DevInspectSelectorElements.hpp"
#include "devSystems/devInterface/Performance/Workbench/DevTimelineLayout.hpp"
#include "devSystems/devTooling/DevTooling.hpp"
#include "devSystems/devTooling/inspect/DevInspectInteractionController.hpp"

namespace bench::ToolJourney {
using namespace FlowUi;
using namespace FlowUi::devSystems;
using namespace FlowUi::devSystems::interface_elements;
using Clock = std::chrono::steady_clock;
using AgenticReplay::invalid;
struct ProbeTheme {
	float radius = 8;
};
FLOWUI_DEV_SCHEMA(ProbeTheme, FLOWUI_DEV_FIELD(ProbeTheme, radius))

struct Sample {
	std::uint64_t timeNs, buildNs, displayNs, selected, rebuilds;
};

/** Exercise actual Dev panels within the benchmark window. Retain the selected
 * state, request-to-visible latency and panel build costs for every operation. */
[[nodiscard]] inline int run(const Plan& plan, std::string_view mode) {
	const auto count = plan.levels.front().load;
	const bool edits = mode == "changed" || mode == "unchanged";
	const bool history = mode == "timeline";
	const bool catalogue = mode == "catalogue";
	if (!count || count > (edits ? 64u : 1024u) ||
		(!edits && !history && !catalogue && mode != "inspect"))
		return 2;
	const unsigned operations = edits ? count : 16;
	std::vector<Sample> samples;
	samples.reserve(operations);
	std::vector<std::string> labels;
	labels.reserve(count);
	DevInterfaceState state;
	tooling::DevInspectInteractionController controller;
	auto& assets = state.catalogue.assets;
	assets.reserve(count);
	for (unsigned i = 0; i < count; ++i) {
		labels.emplace_back("Node-" + std::to_string(10000 + i));
		assets.emplace_back(DevCatalogueAsset{
			.name = labels.back(), .identity = i + 1, .domain = DevCatalogueDomain::Icons});
	}
	state.catalogue.domain = static_cast<uint64_t>(DevCatalogueDomain::Icons);
	state.catalogue.counts[state.catalogue.domain] = count;
	auto& timeline = state.performance_timeline;
	auto& snapshot = timeline.snapshot;
	state.performance_selection.selected_scope = {1, DevPerformanceScopeKind::Window};
	snapshot.frames.reserve(count);
	snapshot.frame_metrics.reserve(count);
	snapshot.blocks.reserve(count);
	const auto themeType = FlowUi::detail::typeHash<ProbeTheme>();
	tooling::DevOverrideFieldKey field{themeType, 0, {}};
	AppConfig config;
	config.window.width = 1280;
	config.window.height = 840;
	config.window.resizable = false;
	config.prefer_baked_capacities = false;
	config.dev.enabled = false;
	config.renderer.enableValidation = false;
	config.renderer.enableDebugUtils = false;
	config.renderer.framesInFlight = 2;
	config.renderer.presentMode = PresentMode::Immediate;
	std::uint64_t frames{}, lastNs{}, selected{}, rebuilds{}, buildNs{};
	const auto started = Clock::now();
	auto requested = started;
	const auto elapsed = [](auto point) {
		return static_cast<std::uint64_t>(
			std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - point).count());
	};
	const unsigned warmup = history ? count + 4 : 4;
	const auto value = [&]() {
		return mode == "changed" && samples.size() < operations ? 12.f + float(samples.size() % 5)
																: 8.f;
	};
	auto submit = [&](AppService& app) -> Status {
		auto tooling = devTooling(app);
		if (!tooling)
			return unexpectedError(tooling.error());
		auto& overrides = tooling->get().overrides();
		tooling::DevOverrideCommand command{};
		command.kind = samples.size() == operations
						   ? tooling::DevOverrideCommandKind::ClearThemeField
						   : tooling::DevOverrideCommandKind::SetThemeField;
		command.theme = {themeType, "default"};
		command.field = field;
		if (overrides.copyValue(value(), command.value) !=
			tooling::DevValueOperationStatus::Success)
			return invalid();
		tooling::DevChangeSet changes{};
		changes.transaction = state.nextEditTransaction++;
		changes.commands.emplace_back(std::move(command));
		requested = Clock::now();
		if (!overrides.submit(std::move(changes)))
			return invalid();
		return {};
	};
	auto setup = [&](AppService& app) -> Status {
		if (edits) {
			auto themes = app.themes();
			if (!themes || !themes->get().registerTheme<ProbeTheme>("default", ProbeTheme{}, true))
				return invalid();
			state.inspectForest = kDevInterfaceThemeForest;
			state.inspect_theme_type = themeType;
			state.inspect_theme_variant = "default";
			auto tooling = devTooling(app);
			if (!tooling)
				return invalid();
			tooling->get().bakePipeline().setManifestPath("active.flowchanges");
		}
		return AgenticReplay::Access::setFrameObservers(
			app,
			[&](AppService&, WindowId) noexcept -> Status {
				if (!Clay_GetElementData(CLAY_ID("Journey")).found)
					return invalid();
				return {};
			},
			[&](AppService& current, WindowId window) noexcept -> Status {
				try {
					const auto* record = AgenticReplay::Access::record(
						AgenticReplay::Access::runtime(current), window);
					if (!record || record->presentedVisibleFrames != frames + 1)
						return invalid();
					const auto now = elapsed(started);
					if (history && frames && frames <= count) {
						TimelineBlockSlice tick;
						tick.label = "Presented frame";
						tick.frame = {window, frames};
						tick.app_tick = frames;
						tick.track = 1;
						tick.start_ns = lastNs;
						tick.duration_ns = now - lastNs;
						tick.category = TimingCategory::Frame;
						if (snapshot.frames.empty())
							snapshot.start_ns = lastNs;
						snapshot.end_ns = now;
						snapshot.frames.emplace_back(tick);
						snapshot.blocks.emplace_back(tick);
						snapshot.frame_metrics.emplace_back(tick.duration_ns);
						if (frames == count)
							clamp_timeline_view(timeline);
					}
					lastNs = now;
					if (frames++ >= warmup) {
						if (samples.size() == operations)
							return current.requestStop();
						samples.emplace_back(now, buildNs, elapsed(requested), selected, rebuilds);
						if (!edits && samples.size() == operations)
							return current.requestStop();
					}
					if (edits && frames >= warmup)
						return submit(current);
					return {};
				} catch (...) {
					return invalid();
				}
			});
	};
	auto build = [&](AppService& app, UiManager& ui) -> Status {
		const auto begin = Clock::now();
		if (!edits)
			requested = begin;
		const auto index = samples.size() * (count - 1) / (operations > 1 ? operations - 1 : 1);
		Clay_ElementDeclaration root{};
		root.layout.sizing = {CLAY_SIZING_FIXED(1280), CLAY_SIZING_FIXED(840)};
		root.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
		root.backgroundColor = {17, 34, 51, 255};
		bool valid = true;
		CLAY(CLAY_ID("Journey"), root) {
			if (history) {
				if (frames > count) {
					const auto before = timeline.selected_frame;
					if (frames >= warmup && samples.size() % 4 != 2) {
						timeline.pending.action = TimelineAction::Next;
						apply_timeline_command(timeline, state.performance_selection);
						valid = timeline.selected_frame == before + 1;
					}
					selected = timeline.selected_frame;
					const auto layout = build_timeline_layout(timeline, state.performance_selection,
															  TimelineSurfaceKind::Macro, 0, 1200);
					++rebuilds;
					valid = valid && snapshot.frames.size() == count && !layout.items.empty() &&
							snapshot.frames[selected].app_tick == selected + 1;
					ui.createElement(FSEL::kLabel, Indexed("selection", selected))
						.setParameters({.text = labels[selected]})
						.draw();
				}
			} else if (catalogue) {
				constexpr auto id = Global<kDevCatalogueSelector>("catalogue-selector");
				state.catalogue.domains[state.catalogue.domain].search = labels[index];
				ui.createElement(kDevCatalogueSelector, id).setParameters({&app, &state}).draw();
				auto selector = ui.elements().getStatePointerConst(
					kDevCatalogueSelector, ui.windowId(), FlowElementID{id.value});
				valid = selector && *selector && (*selector)->browser_assets.size() == 1 &&
						(*selector)->browser_assets.front() == index;
				selected = index;
			} else {
				if (edits) {
					auto themes = app.themes();
					auto tooling = devTooling(app);
					if (!themes || !tooling)
						return invalid();
					auto theme = themes->get().getTheme<ProbeTheme>("default");
					if (!theme)
						return invalid();
					if (frames >= warmup) {
						auto results = tooling->get().overrides().commandResults();
						valid = !results.empty() && results.back().applied &&
								theme->get().radius == value();
					}
					selected = static_cast<std::uint64_t>(theme->get().radius);
					if (frames == 2) {
						const auto schema = tooling->get().schemas().view();
						const auto* definition = schema ? schema->findTheme(themeType) : nullptr;
						if (!definition)
							return invalid();
						const auto fields = schema->fieldsOf(definition->themeType);
						if (fields.empty())
							return invalid();
						field.field = fields.front().id;
					}
				} else {
					for (unsigned i = 0; i < count; ++i)
						ui.createElement(FSEL::kLabel, Indexed("node", i))
							.setParameters(
								{.text = labels[i],
								 .sizing = {CLAY_SIZING_FIXED(100), CLAY_SIZING_FIXED(.5f)}})
							.draw();
					const auto& tree = ui.devTreeSnapshot();
					if (frames >= warmup) {
						const auto& nodes = tree.flow.nodes;
						if (nodes.size() < count)
							return invalid();
						const auto& node = nodes[index];
						controller.select_primary({tree.window, node.definition, node.instance});
						const auto resolved =
							tooling::resolve_inspect_target(controller.primary_target(), tree);
						valid = resolved.isValid() && resolved.flowNodeIndex == index;
						state.inspectSelectedNodeKey = node.instance.value;
						state.inspectSelectedNodeKind = kDevInterfaceFlowNodeKind;
						selected = index;
					}
				}
				ui.createElement(kDevInspectInspector,
								 Global<kDevInspectInspector>("journey-inspector"))
					.setParameters({&app, &state})
					.draw();
				if (edits)
					rebuilds = state.theme_editor_model.value_refresh_count();
			}
		}
		buildNs = elapsed(begin);
		return valid ? Status{} : invalid();
	};
	auto result = FlowUi::run(config, build, setup);
	const auto* completed = std::get_if<RunCompleted>(&result);
	if (!completed || !completed->terminalStatus || samples.size() != operations) {
		std::cerr << "Dev journey failed at frame " << frames << ", verified actions "
				  << samples.size() << '\n';
		return 4;
	}
	std::ofstream out("journey.csv");
	out << "timeNs,buildNs,displayNs,selected,rebuilds\n";
	for (const auto& item : samples)
		out << item.timeNs << ',' << item.buildNs << ',' << item.displayNs << ',' << item.selected
			<< ',' << item.rebuilds << '\n';
	out.close();
	return out ? 0 : 4;
}
} // namespace bench::ToolJourney
