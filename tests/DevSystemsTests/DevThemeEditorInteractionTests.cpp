#include "../TestHarness.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "FSEL/Slider.hpp"
#include "FSEL/Theme.hpp"
#include "FlowUi/Public/Core/application/Flow.hpp"
#include "devSystems/devInterface/Inspect/DevThemeEditorData.hpp"
#include "devSystems/devInterface/Inspect/Inspector/DevInspectInspector.hpp"
#include "devSystems/devInterface/Inspect/Inspector/DevThemeInspector.hpp"
#include "devSystems/devInterface/Inspect/Inspector/TypeEditorElements/DevTypeEditorElements.hpp"
#include "devSystems/devInterface/Inspect/Selector/DevInspectSelector.hpp"
#include "devSystems/devInterface/Inspect/Selector/DevInspectSelectorElements.hpp"
#include "devSystems/devInterface/Inspect/Selector/DevThemeSelector.hpp"
#include "devSystems/devInterface/Inspect/Workbench/DevInspectWorkbench.hpp"
#include "devSystems/devInterface/Inspect/Workbench/DevThemeWorkbench.hpp"
#include "devSystems/devTooling/DevTooling.hpp"
#include <GLFW/glfw3.h>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>

using namespace FlowUi;
using namespace FlowUi::devSystems;
using namespace FlowUi::devSystems::interface_elements;
struct RuntimeTheme {
	float radius = 4;
};
FLOWUI_DEV_SCHEMA(RuntimeTheme, FLOWUI_DEV_FIELD(RuntimeTheme, radius))
namespace {
struct BrandTheme {
	std::string name = "Owned string baseline";
	float radius = 8;
	bool enabled = false;
};
FLOWUI_DEV_SCHEMA(BrandTheme, FLOWUI_DEV_FIELD(BrandTheme, name),
				  FLOWUI_DEV_FIELD(BrandTheme, radius), FLOWUI_DEV_FIELD(BrandTheme, enabled))
constexpr auto selector_id = Global<kDevInspectSelector>("theme-test.selector");
constexpr auto inspector_id = Global<kDevInspectInspector>("theme-test.inspector");
constexpr auto workbench_id = Global<kDevInspectWorkbench>("theme-test.workbench");
} // namespace
int main() {
	AppConfig config{};
	config.window.title = "Theme editor verification";
	config.window.width = 1440;
	config.window.height = 940;
	config.dev.excludeInternalDevElementsFromCapture = false;
	config.renderer.enableValidation = true;
	config.renderer.presentMode = PresentMode::Immediate;
	auto app = ::FlowUi::test::requireValue(makeApplication(config));
	DevInterfaceState session{};
	session.inspectForest = kDevInterfaceFlowForest;
	assert(::FlowUi::test::requireValue(app.themes()).get().registerTheme<BrandTheme>("dark", BrandTheme{}, true));
	assert(::FlowUi::test::requireValue(app.themes()).get().registerTheme<BrandTheme>("light", BrandTheme{"Light variant", 14, false},
												  false));
	assert(::FlowUi::test::requireValue(app.themes()).get().registerTheme<FSEL::FSELTheme>("light", FSEL::FSELTheme{}, false));
	auto& pipeline = ::FlowUi::test::requireValue(app.devTooling()).get().bakePipeline();
	const auto manifest =
		std::filesystem::temp_directory_path() /
		("flowui-theme-test-" + std::to_string(reinterpret_cast<std::uintptr_t>(&app))) /
		"active.flowchanges";
	pipeline.setManifestPath(manifest);
	uint64_t frames = 0;
	double last_ui_build_ms = 0, last_frame_ms = 0;
	const auto draw = [&](FlowElementID control = {}, int event = 0, float inspector_width = 340,
						  float panel_height = 940) {
		const auto frame_start = std::chrono::steady_clock::now();
		assert(app.beginFrame());
		auto& ui = ::FlowUi::test::requireValue(app.ui()).get();
		auto& interaction = const_cast<InteractionSnapshot&>(ui.getPreviousFramesInteraction());
		interaction = {};
		auto& input = const_cast<FrameInput&>(ui.getCurrentFrameInput());
		input.mouseX = -1;
		input.mouseY = -1;
		input.mouseDown = {};
		input.mouseDown[0] = event == 1;
		input.windowFocused = true;
		if (control) {
			const auto element = ui.toClayEID(control);
			const auto bounds = Clay_GetElementData(element).boundingBox;
			input.mouseX = bounds.x + bounds.width / 2;
			input.mouseY = bounds.y + bounds.height / 2;
			interaction.hoveredElementIds.emplace_back(element.id);
			if (event == 1)
				interaction.pressedElementIds.emplace_back(element.id);
			if (event == 2)
				interaction.releasedElementIds.emplace_back(element.id);
		}
		const auto build_start = std::chrono::steady_clock::now();
		Clay_ElementDeclaration root{};
		root.layout.sizing = {CLAY_SIZING_FIXED(1440), CLAY_SIZING_FIXED(panel_height)};
		root.backgroundColor = Flow_Color("#071A22");
		// The renderer loads its attachment; clear the whole window even when
		// exercising a shorter panel inside it.
		Clay_ElementDeclaration background{};
		background.layout.sizing = {CLAY_SIZING_FIXED(1440), CLAY_SIZING_FIXED(940)};
		background.backgroundColor = Flow_Color("#071A22");
		CLAY(CLAY_ID("theme-test-background"), background) {
			CLAY(CLAY_ID("theme-test-root"), root) {
				Clay_ElementDeclaration selector{};
				selector.layout.sizing = {CLAY_SIZING_FIXED(300), CLAY_SIZING_GROW(0)};
				selector.clip = {true, true};
				CLAY(CLAY_ID("theme-test-selector"), selector)
				ui.createElement(kDevInspectSelector, selector_id)
					.setParameters({&app, &session})
					.draw();
				Clay_ElementDeclaration workbench{};
				workbench.layout.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0)};
				workbench.clip = {true, true};
				CLAY(CLAY_ID("theme-test-workbench"), workbench)
				ui.createElement(kDevInspectWorkbench, workbench_id)
					.setParameters({&app, &session})
					.draw();
				Clay_ElementDeclaration inspector{};
				inspector.layout.sizing = {CLAY_SIZING_FIXED(inspector_width), CLAY_SIZING_GROW(0)};
				inspector.clip = {true, true};
				CLAY(CLAY_ID("theme-test-inspector"), inspector)
				ui.createElement(kDevInspectInspector, inspector_id)
					.setParameters({&app, &session})
					.draw();
			}
		}
		last_ui_build_ms = std::chrono::duration<double, std::milli>(
							   std::chrono::steady_clock::now() - build_start)
							   .count();
		assert(app.endFrame());
		assert(app.drawFrame());
		last_frame_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
																  frame_start)
							.count();
		++frames;
	};
	const auto click = [&](FlowElementID control) {
		draw(control, 1);
		draw(control, 2);
		draw();
	};
	draw();
	draw();
	const auto controls = ::FlowUi::detail::element_id::resolveLocal(
		FlowElementID{selector_id.value}, DevInterfaceSelectorControls::definitionId,
		LocalElementName{"controls"}.token);
	const auto themes_choice = ::FlowUi::detail::element_id::resolveLocal(
		controls, FSEL::RadioChoice::definitionId, LocalElementName{"themes-choice"}.token);
	click(themes_choice);
	assert(session.inspectForest == kDevInterfaceThemeForest);
	if (std::getenv("FLOWUI_THEME_BENCHMARK")) {
		session.inspect_theme_type = ::FlowUi::detail::typeHash<FSEL::FSELTheme>();
		session.inspect_theme_variant = "default";
		std::vector<double> timings, frame_timings;
		timings.reserve(40);
		frame_timings.reserve(40);
		uint64_t warm_refresh_count = 0, warm_serialization_count = 0, warm_leaf_count = 0;
		for (std::size_t frame = 0; frame < 48; ++frame) {
			draw();
			if (frame == 8) {
				warm_refresh_count = session.theme_editor_model.value_refresh_count();
				warm_serialization_count = session.theme_editor_model.serialization_count();
				warm_leaf_count = session.theme_editor_model.leaf_rebuild_count();
			}
			if (frame >= 8) {
				timings.emplace_back(last_ui_build_ms);
				frame_timings.emplace_back(last_frame_ms);
			}
		}
		assert(session.theme_editor_model.value_refresh_count() == warm_refresh_count);
		assert(session.theme_editor_model.serialization_count() == warm_serialization_count);
		assert(session.theme_editor_model.leaf_rebuild_count() == warm_leaf_count);
		std::ranges::sort(timings);
		std::ranges::sort(frame_timings);
		std::cout << "Theme benchmark: ui_build_median_ms=" << timings[timings.size() / 2]
				  << " ui_build_p95_ms=" << timings[timings.size() * 95 / 100]
				  << " frame_median_ms=" << frame_timings[frame_timings.size() / 2]
				  << " frame_p95_ms=" << frame_timings[frame_timings.size() * 95 / 100]
				  << " clay_nodes=" << ::FlowUi::test::requireValue(app.ui()).get().devTreeSnapshot().clay.nodes.size()
				  << " idle_value_refreshes=0 idle_serializations=0 idle_leaf_rebuilds=0" << '\n';
		return 0;
	}

	auto schema = ::FlowUi::test::requireValue(app.devTooling()).get().schemas().view();
	const auto theme_type = ::FlowUi::detail::typeHash<BrandTheme>();
	const auto* brand = schema->findTheme(theme_type);
	assert(brand);
	const auto key = [&](devSystems::tooling::DevTypeId type,
						 std::initializer_list<std::string_view> names) {
		const auto* theme = schema->findTheme(type);
		assert(theme);
		auto owner = theme->themeType;
		tooling::DevOverrideFieldKey result{type, 0, {}};
		std::size_t remaining = names.size();
		for (const auto name : names) {
			const auto fields = schema->fieldsOf(owner);
			const auto found = std::ranges::find_if(
				fields, [&](const auto& field) { return schema->string(field.name) == name; });
			assert(found != fields.end());
			if (--remaining) {
				result.nestedPath.emplace_back(found->id);
				owner = found->valueType;
			} else
				result.field = found->id;
		}
		return result;
	};
	const auto radius = key(theme_type, {"radius"});
	const auto cached_token = [&](devSystems::tooling::DevTypeId type, std::string_view variant,
								  std::string_view path) -> const theme_editor::ThemeTokenValue& {
		for (const auto& view : session.theme_editor_model.catalogue())
			if (view.type == type && view.variant == variant) {
				const auto* presentation = session.theme_editor_model.find(view);
				assert(presentation);
				for (std::size_t leaf_index = 0; leaf_index < presentation->fields.size();
					 ++leaf_index)
					if (presentation->fields[leaf_index].path == path)
						return presentation->values[leaf_index];
			}
		std::abort();
	};

	const auto submit = [&](tooling::DevOverrideCommandKind kind, std::string variant,
							const tooling::DevOverrideFieldKey& field, const auto& value,
							bool preview_clear = false) {
		tooling::DevOverrideCommand command{};
		command.kind = kind;
		command.theme = {field.ownerType, std::move(variant)};
		command.field = field;
		if (kind != tooling::DevOverrideCommandKind::ClearThemeField &&
			kind != tooling::DevOverrideCommandKind::ResetThemeField)
			assert(::FlowUi::test::requireValue(app.devTooling()).get().overrides().copyValue(value, command.value) ==
				   devSystems::tooling::DevValueOperationStatus::Success);
		if (preview_clear)
			command.layer = tooling::DevOverrideLayer::EphemeralPreview;
		tooling::DevChangeSet changes{};
		changes.transaction = session.nextEditTransaction++;
		changes.commands.emplace_back(std::move(command));
		assert(::FlowUi::test::requireValue(app.devTooling()).get().overrides().submit(std::move(changes)));
		draw();
		assert(!::FlowUi::test::requireValue(app.devTooling()).get().overrides().commandResults().empty());
		assert(::FlowUi::test::requireValue(app.devTooling()).get().overrides().commandResults().back().applied);
	};
	using Kind = tooling::DevOverrideCommandKind;
	submit(Kind::SetThemeField, "*", radius, 20.0f);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("dark")).get().radius == 20);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("light")).get().radius == 20);
	assert(cached_token(theme_type, "dark", "radius").live_text == "20");
	assert(cached_token(theme_type, "dark", "radius").live_edit);
	assert(!cached_token(theme_type, "dark", "radius").startup_edit);
	assert(session.theme_editor_model.mixed(theme_type, radius.field) == false);

	submit(Kind::SetThemeField, "light", radius, 30.0f);
	assert(cached_token(theme_type, "light", "radius").live_text == "30");
	assert(session.theme_editor_model.mixed(theme_type, radius.field));

	submit(Kind::SetThemeField, "*", radius, 22.0f);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("dark")).get().radius == 22);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("light")).get().radius == 30);
	submit(Kind::BeginBatchDrag, "dark", radius, 35.0f);
	submit(Kind::UpdateBatchDrag, "dark", radius, 36.0f);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("dark")).get().radius == 36);
	for (const auto& record : ::FlowUi::test::requireValue(app.devTooling()).get().overrides().themeBakeRecords())
		if (record.target.variant == "dark")
			assert(record.preview_only);
	submit(Kind::ClearThemeField, "dark", radius, 0.0f, true);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("dark")).get().radius == 22);
	submit(Kind::BeginBatchDrag, "light", radius, 37.0f);
	submit(Kind::EndBatchDrag, "light", radius, 38.0f);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("light")).get().radius == 38);
	submit(Kind::BeginBatchDrag, "light", radius, 40.0f);
	submit(Kind::ClearThemeField, "light", radius, 0.0f, true);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("light")).get().radius == 38);
	assert(::FlowUi::test::requireValue(app.themes()).get().clone_dev_variant(theme_type, "dark", "cloned"));
	draw();
	assert(!::FlowUi::test::requireValue(app.themes()).get().clone_dev_variant(theme_type, "dark", "cloned"));
	assert(!::FlowUi::test::requireValue(app.themes()).get().set_dev_active_variant(theme_type, "missing"));
	assert(::FlowUi::test::requireValue(app.themes()).get().set_dev_active_variant(theme_type, "light"));
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getActiveTheme<BrandTheme>()).get().radius == 38);
	assert(
		::FlowUi::test::requireValue(app.themes()).get().registerTheme<BrandTheme>("future", BrandTheme{"Future", 70, false}, false));
	draw();
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("future")).get().radius == 22);
	submit(Kind::ClearThemeField, "*", radius, 0.0f);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("dark")).get().radius == 8);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("light")).get().radius == 38);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("cloned")).get().radius == 22);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("future")).get().radius == 70);
	assert(!cached_token(theme_type, "dark", "radius").changed);
	assert(cached_token(theme_type, "light", "radius").changed);
	assert(!cached_token(theme_type, "future", "radius").changed);

	const auto name = key(theme_type, {"name"});
	submit(Kind::SetThemeField, "dark", name, std::string("Changed owned value"));
	submit(Kind::ClearThemeField, "dark", name, std::string{});
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("dark")).get().name == "Owned string baseline");
	const auto fsel_type = ::FlowUi::detail::typeHash<FSEL::FSELTheme>();
	const auto color_key = key(fsel_type, {"buttonTheme", "idle", "backgroundColor"});
	submit(Kind::SetThemeField, "default", color_key, Flow_Color("#d96c35"));
	session.inspect_theme_type = fsel_type;
	session.inspect_theme_variant = "default";
	session.inspect_theme_group = color_key.nestedPath.front();
	session.inspect_theme_key = 0;
	session.inspect_theme_all_variants = false;
	draw();
	draw();
	const auto theme_inspector = ::FlowUi::detail::element_id::resolveLocal(
		FlowElementID{inspector_id.value}, DevThemeInspector::definitionId,
		LocalElementName{"themes"}.token);
	const auto scope_button = ::FlowUi::detail::element_id::resolveLocal(
		theme_inspector, FSEL::Button::definitionId, LocalElementName{"scope"}.token);
	const auto scope_bounds = Clay_GetElementData(::FlowUi::test::requireValue(app.ui()).get().toClayEID(scope_button)).boundingBox;
	assert(scope_bounds.width > 60 && scope_bounds.height >= 28);
	const auto theme_workbench = ::FlowUi::detail::element_id::resolveLocal(
		FlowElementID{workbench_id.value}, DevThemeWorkbench::definitionId,
		LocalElementName{"themes"}.token);
	const auto sample_button = ::FlowUi::detail::element_id::resolveLocal(
		theme_workbench, FSEL::Button::definitionId, RuntimeName("sample-button-0").token);
	const auto sample_bounds = Clay_GetElementData(::FlowUi::test::requireValue(app.ui()).get().toClayEID(sample_button)).boundingBox;
	assert(sample_bounds.width > 100 && sample_bounds.height > 20);

	const auto local_clay = [&](FlowElementID owner, FlowDefinitionID definition,
								std::string_view name) {
		return ::FlowUi::test::requireValue(app.ui()).get().toClayEID(
			::FlowUi::detail::element_id::resolveLocal(owner, definition, RuntimeName(name).token));
	};
	const auto bounds = [&](std::string_view name) {
		return Clay_GetElementData(
				   local_clay(theme_workbench, DevThemeWorkbench::definitionId, name))
			.boundingBox;
	};
	for (std::size_t warm_frame = 0; warm_frame < 8; ++warm_frame)
		draw();
	const auto warm_refresh_count = session.theme_editor_model.value_refresh_count();
	const auto warm_leaf_count = session.theme_editor_model.leaf_rebuild_count();
	const auto warm_serialization_count = session.theme_editor_model.serialization_count();
	draw();
	draw();
	assert(session.theme_editor_model.value_refresh_count() == warm_refresh_count);
	assert(session.theme_editor_model.leaf_rebuild_count() == warm_leaf_count);
	assert(session.theme_editor_model.serialization_count() == warm_serialization_count);
	auto* token_state =
		::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.elements()).get().getStatePointer(kDevThemeWorkbench, ::FlowUi::test::requireValue(app.ui()).get().windowId(), theme_workbench));
	assert(token_state && token_state->token_indices.size() > token_state->emitted_token_rows);
	assert(token_state->emitted_token_rows < 20);
	const auto token_viewport_id =
		local_clay(theme_workbench, DevThemeWorkbench::definitionId, "tokens-scroll");
	const auto token_content_height =
		Clay_GetScrollContainerData(token_viewport_id).contentDimensions.height;
	const auto* cached_fsel = session.theme_editor_model.find(
		*theme_editor::selected_theme(session.theme_editor_model.catalogue(), session));
	assert(cached_fsel && !cached_fsel->fields.empty());
	const auto final_token = cached_fsel->fields[token_state->token_indices.back()].path;
	*Clay_GetScrollContainerData(token_viewport_id).scrollPosition = {0, -token_content_height};
	draw();
	draw();
	assert(bounds("token-" + final_token).height > 0);
	assert(std::abs(Clay_GetScrollContainerData(token_viewport_id).contentDimensions.height -
					token_content_height) < 1);
	assert(token_state->emitted_token_rows < 20);
	*Clay_GetScrollContainerData(token_viewport_id).scrollPosition = {};
	draw();
	draw();
	const auto specimen_card = bounds("specimens");
	const auto tokens_card = bounds("tokens");
	const auto changes_card = bounds("changes");
	const auto code_card = bounds("code");
	assert(specimen_card.x < tokens_card.x && changes_card.x < code_card.x);
	assert(std::abs(specimen_card.y - tokens_card.y) < 1);
	assert(std::abs(changes_card.y - code_card.y) < 1);
	assert(changes_card.y >= specimen_card.y + specimen_card.height + 11);
	assert(std::abs(specimen_card.width - tokens_card.width) < 1);
	assert(std::abs(specimen_card.height - changes_card.height) < 1);
	assert(bounds("header").height == 44);
	const auto inspector_title = ::FlowUi::detail::element_id::resolveLocal(
		theme_inspector, DevInterfaceInspectorTitle::definitionId, LocalElementName{"title"}.token);
	assert(Clay_GetElementData(::FlowUi::test::requireValue(app.ui()).get().toClayEID(inspector_title)).boundingBox.height == 36);
	const auto metadata_bounds =
		Clay_GetElementData(
			local_clay(theme_inspector, DevThemeInspector::definitionId, "metadata"))
			.boundingBox;
	assert(metadata_bounds.width == 340);
	const auto scroll_panel = [&](FlowElementID owner, FlowDefinitionID definition,
								  std::string_view viewport_name, std::string_view content_name,
								  float panel_height = 940) {
		const auto viewport_id = local_clay(owner, definition, viewport_name);
		const auto content_id = local_clay(owner, definition, content_name);
		const auto viewport = Clay_GetElementData(viewport_id).boundingBox;
		const auto content_before = Clay_GetElementData(content_id).boundingBox;
		const auto scroll_before = Clay_GetScrollContainerData(viewport_id);
		assert(scroll_before.found && scroll_before.scrollPosition);
		std::cerr << "Scroll review " << viewport_name
				  << " content=" << scroll_before.contentDimensions.height
				  << " viewport=" << scroll_before.scrollContainerDimensions.height << '\n';
		assert(scroll_before.contentDimensions.height >
			   scroll_before.scrollContainerDimensions.height);
		auto* native_window = static_cast<GLFWwindow*>(::FlowUi::test::requireValue(app.nativeWindowHandle()));
		const auto cursor_callback = glfwSetCursorPosCallback(native_window, nullptr);
		glfwSetCursorPosCallback(native_window, cursor_callback);
		const auto scroll_callback = glfwSetScrollCallback(native_window, nullptr);
		glfwSetScrollCallback(native_window, scroll_callback);
		assert(cursor_callback && scroll_callback);
		const double pointer_x = viewport.x + viewport.width / 2;
		const double pointer_y = viewport.y + viewport.height / 2;
		glfwSetCursorPos(native_window, pointer_x, pointer_y);
		glfwPollEvents(); // Drain the native cursor warp before synthesizing the wheel gesture.
		cursor_callback(native_window, pointer_x, pointer_y);
		// Let Clay update pointer-over IDs before dispatching a wheel event.
		draw({}, 0, 340, panel_height);
		cursor_callback(native_window, pointer_x, pointer_y);
		scroll_callback(native_window, 0, -3);
		draw({}, 0, 340, panel_height);
		assert(Clay_GetScrollContainerData(viewport_id).scrollPosition->y < 0);
		const auto content_after = Clay_GetElementData(content_id).boundingBox;
		assert(content_after.y < content_before.y - 1);
		const auto viewport_after = Clay_GetElementData(viewport_id).boundingBox;
		assert(std::abs(viewport_after.y - viewport.y) < 1);
		*Clay_GetScrollContainerData(viewport_id).scrollPosition = {};
		draw({}, 0, 340, panel_height);
	};
	scroll_panel(theme_workbench, DevThemeWorkbench::definitionId, "tokens-scroll",
				 "tokens-content");
	const auto theme_selector = ::FlowUi::detail::element_id::resolveLocal(
		FlowElementID{selector_id.value}, DevThemeSelector::definitionId,
		LocalElementName{"themes"}.token);
	scroll_panel(theme_selector, DevThemeSelector::definitionId, "tree", "tree-content");
	session.inspect_theme_group = 0;
	draw({}, 0, 340, 640);
	draw({}, 0, 340, 640);
	scroll_panel(theme_inspector, DevThemeInspector::definitionId, "fields", "cards", 640);
	session.inspect_theme_group = color_key.nestedPath.front();
	draw();
	std::cout << "Theme review frame=" << frames - 1 << " phase=fsel-group\n";
	session.inspect_theme_tab = 1;
	draw();
	draw();
	std::cout << "Theme review frame=" << frames - 1 << " phase=changes\n";
	const auto bake_reviewed_fsel_changes = [&] {
		// This source-only anonymous theme intentionally remains live for later preview checks.
		// Its retained edits cannot become generated defaults, so omit them explicitly.
		tooling::DevChangesReviewRequest request{};
		const auto pending = pipeline.query_review();
		request.decisions.reserve(pending.rows.size());
		for (const auto& row : pending.rows)
			if (row.has_proposal && row.proposed_entry &&
				row.proposed_entry->themeType == theme_type)
				request.decisions.emplace_back(tooling::DevChangesDecisionEntry{
					row.key, tooling::DevChangesDecision::OmitProposal, pending.disk_revision});
		const auto reviewed = pipeline.query_review(request);
		if (!reviewed.can_commit)
			for (const auto& row : reviewed.rows)
				if (row.blocking)
					std::cerr << "Theme bake blocked: " << row.target_name << ' ' << row.field_path
							  << ": " << row.reason << '\n';
		assert(reviewed.can_commit);
		assert(pipeline.commit_review(reviewed).applied);
	};
	bake_reviewed_fsel_changes();
	bool saw_fsel = false;
	for (const auto& entry : pipeline.manifest().entries)
		if (entry.themeType == fsel_type) {
			saw_fsel = true;
			assert(entry.fieldPath == "buttonTheme.idle.backgroundColor");
			assert(!entry.cppValue.empty());
			assert(entry.sourceHeader.ends_with("Theme.hpp"));
		}
	assert(saw_fsel);
	submit(Kind::ResetThemeField, "default", color_key, Clay_Color{});
	bake_reviewed_fsel_changes();
	for (const auto& entry : pipeline.manifest().entries)
		assert(entry.themeType != fsel_type);
	submit(Kind::SetThemeField, "*", color_key, Flow_Color("#26a69a"));
	bake_reviewed_fsel_changes();
	bool saw_general = false;
	for (const auto& entry : pipeline.manifest().entries)
		if (entry.themeType == fsel_type) {
			saw_general = true;
			assert(entry.themeVariant == "*");
		}
	assert(saw_general);

	// At a short panel height, data cards scroll and the preview stays clipped.
	tooling::DevChangeSet additional_changes{};
	additional_changes.transaction = session.nextEditTransaction++;
	for (std::string_view appearance : {"idle", "hovered", "pressed", "disabled"})
		for (std::string_view channel : {"r", "g", "b"}) {
			tooling::DevOverrideCommand command{};
			command.kind = Kind::SetThemeField;
			command.theme = {fsel_type, "default"};
			command.field = key(fsel_type, {"buttonTheme", appearance, "backgroundColor", channel});
			const float value = 72.f;
			assert(::FlowUi::test::requireValue(app.devTooling()).get().overrides().copyValue(value, command.value) ==
				   devSystems::tooling::DevValueOperationStatus::Success);
			additional_changes.commands.emplace_back(std::move(command));
		}
	assert(::FlowUi::test::requireValue(app.devTooling()).get().overrides().submit(std::move(additional_changes)));
	session.inspect_theme_tab = 0;
	draw({}, 0, 340, 400);
	draw({}, 0, 340, 400);
	for (std::string_view name : {"tokens", "changes", "code"})
		scroll_panel(theme_workbench, DevThemeWorkbench::definitionId,
					 std::string(name) + "-scroll", std::string(name) + "-content", 400);
	assert(bounds("code").y + bounds("code").height <= 400);
	const auto sample_slider = ::FlowUi::detail::element_id::resolveLocal(
		theme_workbench, FSEL::Slider::definitionId, LocalElementName{"sample-slider"}.token);
	for (std::string_view part : {"track", "fill", "thumb"}) {
		const auto part_id = local_clay(sample_slider, FSEL::Slider::definitionId, part);
		bool found_part = false;
		for (const auto& node : ::FlowUi::test::requireValue(app.ui()).get().devTreeSnapshot().clay.nodes)
			if (node.clayId == part_id.id) {
				found_part = true;
				assert(node.clipClayId != 0);
				assert(node.declaration.floating.clipTo == CLAY_CLIP_TO_ATTACHED_PARENT);
			}
		assert(found_part);
	}

	std::cout << "Theme review frame=" << frames - 1 << " phase=compact-grid\n";
	draw();
	draw();
	session.inspect_theme_type = theme_type;
	session.inspect_theme_variant = "dark";
	session.inspect_theme_group = 0;
	session.inspect_theme_tab = 0;
	draw();
	draw();
	const auto has_text = [&](std::string_view query) {
		const auto& snapshot = ::FlowUi::test::requireValue(app.ui()).get().devTreeSnapshot();
		return std::ranges::any_of(snapshot.clay.nodes, [&](const auto& node) {
			return snapshot.string(node.text).find(query) != std::string_view::npos;
		});
	};
	assert(has_text("No component preview registered"));
	assert(!has_text("Bake Changes"));
	std::size_t first_preview_draws = 0;
	std::size_t second_preview_draws = 0;
	assert(!::FlowUi::test::requireValue(app.themes()).get().registerDevPreview<BrandTheme>("", {}));
	assert(::FlowUi::test::requireValue(app.themes()).get().registerDevPreview<BrandTheme>("Brand panel", [&](App&, UiManager& ui) {
		++first_preview_draws;
		const auto& theme = ::FlowUi::test::requireValue(ui.theme<BrandTheme>()).get();
		Clay_ElementDeclaration panel{};
		panel.layout.sizing = {CLAY_SIZING_FIXED(640), CLAY_SIZING_FIXED(440)};
		panel.cornerRadius = CLAY_CORNER_RADIUS(theme.radius);
		panel.backgroundColor = theme.enabled ? Flow_Color("#236b60") : Flow_Color("#26414f");
		CLAY(CLAY_ID("custom-brand-preview"), panel) {
			FSEL::LabelParameters label{};
			label.text = theme.name;
			ui.createElement(FSEL::kLabel, "brand-label")
				.setParameters(label)
				.setDevInternalCapture(true)
				.draw();
		}
	}));
	assert(::FlowUi::test::requireValue(app.themes()).get().registerDevPreview<BrandTheme>("Brand caption", [&](App&, UiManager& ui) {
		++second_preview_draws;
		FSEL::LabelParameters label{};
		label.text = ::FlowUi::test::requireValue(ui.theme<BrandTheme>()).get().name;
		ui.createElement(FSEL::kLabel, "brand-caption")
			.setParameters(label)
			.setDevInternalCapture(true)
			.draw();
	}));
	// Dark is inactive: the message explains why the scene cannot show this variant.
	draw();
	assert(has_text("Activate this variant"));
	assert(first_preview_draws == 0);
	assert(::FlowUi::test::requireValue(app.themes()).get().setActiveVariant<BrandTheme>("dark"));
	draw();
	draw();
	assert(first_preview_draws > 0 && second_preview_draws > 0);
	auto* workbench_state =
		::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.elements()).get().getStatePointer(kDevThemeWorkbench, ::FlowUi::test::requireValue(app.ui()).get().windowId(), theme_workbench));
	assert(workbench_state && workbench_state->preview_options.size() == 4);
	const auto layout_combo = ::FlowUi::detail::element_id::resolveLocal(
		theme_workbench, FSEL::ComboBox::definitionId, LocalElementName{"preview-layout"}.token);
	click(layout_combo);
	const auto horizontal_option = ::FlowUi::detail::element_id::resolveLocal(
		layout_combo, FSEL::ComboBox::definitionId, Keyed("option", uint64_t{1}).token);
	click(horizontal_option);
	assert(workbench_state->preview_layout == 1);
	draw();
	draw();
	const auto panel_horizontal = Clay_GetElementData(CLAY_ID("custom-brand-preview")).boundingBox;
	assert(panel_horizontal.width == 640 && panel_horizontal.height == 440);
	const auto& snapshot = ::FlowUi::test::requireValue(app.ui()).get().devTreeSnapshot();
	const auto custom_node = std::ranges::find_if(snapshot.clay.nodes, [](const auto& node) {
		return node.clayId == CLAY_ID("custom-brand-preview").id;
	});
	assert(custom_node != snapshot.clay.nodes.end() && custom_node->clipClayId != 0);
	const auto custom_clip =
		Clay_GetElementData(Clay_ElementId{.id = custom_node->clipClayId}).boundingBox;
	assert(custom_clip.width <= bounds("specimens").width &&
		   custom_clip.height <= bounds("specimens").height);
	workbench_state->preview_layout = 3;
	const auto previous_first_draws = first_preview_draws;
	draw();
	draw();
	assert(first_preview_draws == previous_first_draws);
	assert(!Clay_GetElementData(CLAY_ID("custom-brand-preview")).found);
	// The search input must fit both placeholder and typed text vertically.
	const auto search_id = ::FlowUi::detail::element_id::resolveLocal(
		theme_workbench, FSEL::TextInput::definitionId, LocalElementName{"token-search"}.token);
	const auto search_bounds = Clay_GetElementData(::FlowUi::test::requireValue(app.ui()).get().toClayEID(search_id)).boundingBox;
	const auto check_input_text = [&](FlowElementPart part) {
		const auto part_bounds =
			Clay_GetElementData(
				Clay_ElementId{.id = FlowIDToClayID(PartID(FSEL::kTextInput, search_id, part))})
				.boundingBox;
		assert(part_bounds.height > 0);
		assert(part_bounds.y >= search_bounds.y &&
			   part_bounds.y + part_bounds.height <= search_bounds.y + search_bounds.height);
		assert(std::abs((part_bounds.y + part_bounds.height / 2) -
						(search_bounds.y + search_bounds.height / 2)) < 2);
	};
	check_input_text(FSEL::TextInput::Parts::placeholder);
	workbench_state->token_search = "RaDiUs";
	draw();
	draw();
	check_input_text(FSEL::TextInput::Parts::text);
	assert(bounds("token-radius").height > 0);
	assert(!Clay_GetElementData(
				local_clay(theme_workbench, DevThemeWorkbench::definitionId, "token-name"))
				.found);
	workbench_state->token_search = "no-such-token";
	draw();
	assert(has_text("No tokens match this filter"));
	workbench_state->token_search.clear();
	session.inspect_theme_all_variants = true;
	draw();
	draw();
	assert(has_text("Active variant preview"));
	assert(has_text("Compare registered variants"));
	// Row identity follows numeric variants; readable labels do not identify their payloads.
	const std::string darkComparisonRowName =
		"compare-" + std::to_string(ResourceKey{"dark"}.value) + "-radius";
	const std::string lightComparisonRowName =
		"compare-" + std::to_string(ResourceKey{"light"}.value) + "-radius";
	assert(bounds(darkComparisonRowName).height > 0 && bounds(lightComparisonRowName).height > 0);
	std::cout << "Theme review frame=" << frames - 1 << " phase=registered-preview\n";
	session.inspect_theme_all_variants = false;
	workbench_state->preview_layout = 0;
	draw();
	assert(::FlowUi::test::requireValue(app.themes()).get().setActiveVariant<BrandTheme>("light"));
	draw();
	// Drive the shared field-card header and boolean editor through real retained callbacks.
	const auto inspector = ::FlowUi::detail::element_id::resolveLocal(
		FlowElementID{inspector_id.value}, DevThemeInspector::definitionId,
		LocalElementName{"themes"}.token);
	const auto enabled = key(theme_type, {"enabled"});
	const auto field_id = ::FlowUi::detail::element_id::resolveLocal(
		inspector, DevEditorCard::definitionId,
		RuntimeName("field-" + std::to_string(enabled.field) + "-0").token);
	const auto header = ::FlowUi::detail::element_id::resolveLocal(
		field_id, DevEditorCardHeader::definitionId, LocalElementName{"header"}.token);
	click(header);
	bool expanded = false;
	for (const auto& node : ::FlowUi::test::requireValue(app.ui()).get().devTreeSnapshot().flow.nodes)
		if (node.definition == DevBooleanTypeEditor::definitionId)
			expanded = true;
	assert(expanded);
	FlowElementID toggle{};
	for (const auto& node : ::FlowUi::test::requireValue(app.ui()).get().devTreeSnapshot().flow.nodes)
		if (node.definition == DevBooleanTypeEditor::definitionId)
			toggle = ::FlowUi::detail::element_id::resolveLocal(FlowElementID{node.instance.value},
																FSEL::Switch::definitionId,
																LocalElementName{"value"}.token);
	assert(toggle);
	click(toggle);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("dark")).get().enabled);
	assert(session.editUndoStack.size() == 1);
	const auto transaction = session.editUndoStack.back();
	assert(
		::FlowUi::test::requireValue(app.devTooling()).get().overrides().submit({session.nextEditTransaction++, transaction.inverse}));
	draw();
	assert(!::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("dark")).get().enabled);
	assert(
		::FlowUi::test::requireValue(app.devTooling()).get().overrides().submit({session.nextEditTransaction++, transaction.forward}));
	draw();
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("dark")).get().enabled);
	session.inspect_theme_all_variants = true;
	draw();
	click(toggle);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("light")).get().enabled);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("dark")).get().enabled);
	const auto general_transaction = session.editUndoStack.back();
	assert(::FlowUi::test::requireValue(app.devTooling()).get().overrides().submit(
		{session.nextEditTransaction++, general_transaction.inverse}));
	draw();
	assert(!::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("light")).get().enabled);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getTheme<BrandTheme>("dark")).get().enabled);
	std::cout << "Theme review frame=" << frames - 1 << " phase=custom-editor\n";
	// Test a narrower inspector and the empty-selection route without leaking Clay parents.
	draw({}, 0, 260);
	session.inspect_theme_type = 0;
	draw();
	draw();
	std::cout << "Theme review frame=" << frames - 1 << " phase=empty\n";
	// Publish a new schema, mutate a retained payload, then replace its baselines.
	const auto runtime_type = ::FlowUi::detail::typeHash<RuntimeTheme>();
	assert(::FlowUi::test::requireValue(app.themes()).get().registerTheme<RuntimeTheme>("runtime-cache", RuntimeTheme{}, true));
	draw();
	draw();
	assert(!cached_token(runtime_type, "runtime-cache", "radius").changed);
	const auto leaf_count_before_update = session.theme_editor_model.leaf_rebuild_count();
	const auto refresh_count_before_update = session.theme_editor_model.value_refresh_count();
	assert(::FlowUi::test::requireValue(app.themes()).get().updateTheme<RuntimeTheme>("runtime-cache",
												  [](RuntimeTheme& theme) { theme.radius = 9; }));
	draw();
	assert(cached_token(runtime_type, "runtime-cache", "radius").live_text == "9");
	assert(cached_token(runtime_type, "runtime-cache", "radius").live_edit);
	assert(session.theme_editor_model.leaf_rebuild_count() == leaf_count_before_update);
	assert(session.theme_editor_model.value_refresh_count() == refresh_count_before_update + 1);
	assert(::FlowUi::test::requireValue(app.themes()).get().registerTheme<RuntimeTheme>("runtime-cache", RuntimeTheme{11}, true));
	draw();
	assert(cached_token(runtime_type, "runtime-cache", "radius").live_text == "11");
	assert(!cached_token(runtime_type, "runtime-cache", "radius").changed);
	assert(::FlowUi::test::requireValue(app.themes()).get().clone_dev_variant(runtime_type, "runtime-cache", "runtime-clone"));
	draw();
	assert(cached_token(runtime_type, "runtime-clone", "radius").live_text == "11");
	assert(::FlowUi::test::requireValue(app.themes()).get().setActiveVariant<RuntimeTheme>("runtime-clone"));
	draw();
	for (const auto& view : session.theme_editor_model.catalogue())
		if (view.type == runtime_type) {
			const auto* presentation = session.theme_editor_model.find(view);
			assert(presentation &&
				   presentation->code.find(view.active ? ", theme, true)" : ", theme, false)") !=
					   std::string::npos);
		}
	std::filesystem::remove_all(manifest.parent_path());
	std::cout << "Theme editor verification passed in " << frames << " frames\n";
}
