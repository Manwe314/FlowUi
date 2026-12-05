#include "../TestHarness.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "FSEL/Button.hpp"
#include "FlowUi/Public/Core/application/Flow.hpp"
#include "devSystems/devInterface/Permanents/Elements/DevContentHeader.hpp"
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#include "FlowUi/Private/Core/resources/discovery/ExecutableDirectory.hpp"
#include <algorithm>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <sstream>
using namespace FlowUi;
using namespace FlowUi::devSystems;
using namespace FlowUi::devSystems::interface_elements;
int main() {
	AppConfig config;
	config.window.title = "Performance CSV export interaction verification";
	config.window.width = 1200;
	config.dev.excludeInternalDevElementsFromCapture = false;
	config.renderer.enableValidation = true;
	config.renderer.presentMode = PresentMode::Immediate;
	auto app = ::FlowUi::test::requireValue(makeApplication(config));
	DevInterfaceState session;
	session.activeTab = static_cast<uint64_t>(DevInterfaceTab::Performance);
	constexpr auto header_id = Global<kDevContentHeader>("export.test.header");
	const auto export_id = ::FlowUi::detail::element_id::resolveLocal(
		FlowElementID{.value = header_id.value}, FSEL::Button::definitionId,
		LocalElementName{"export-capture"}.token);
	const auto draw = [&](int pointer_event = 0) {
		assert(app.beginFrame());
		auto& interaction =
			const_cast<InteractionSnapshot&>(::FlowUi::test::requireValue(app.ui()).get().getPreviousFramesInteraction());
		interaction = {};
		auto& input = const_cast<FrameInput&>(::FlowUi::test::requireValue(app.ui()).get().getCurrentFrameInput());
		input.windowFocused = true;
		input.mouseDown = {};
		input.mouseX = -10;
		input.mouseY = -10;
		if (pointer_event) {
			const auto clay_id = ::FlowUi::test::requireValue(app.ui()).get().toClayEID(export_id).id;
			interaction.hoveredElementIds.emplace_back(clay_id);
			if (pointer_event == 1) {
				interaction.pressedElementIds.emplace_back(clay_id);
				input.mouseDown[0] = true;
			} else
				interaction.releasedElementIds.emplace_back(clay_id);
		}
		Clay_ElementDeclaration root{};
		root.layout.sizing = {.width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_GROW(0)};
		CLAY(CLAY_ID("export-verification"), root) {
			::FlowUi::test::requireValue(app.ui()).get()
				.createElement(kDevContentHeader, header_id)
				.setParameters({&app, &session})
				.draw();
		}
		assert(app.endFrame());
		assert(app.drawFrame());
	};
#if FLOW_UI_DEV_CAPTURE_CLAY
	const auto has_export_content = [&](std::string_view label) {
		const auto& tree = ::FlowUi::test::requireValue(app.ui()).get().devTreeSnapshot();
		const auto control = std::ranges::find(
			tree.clay.nodes, ::FlowUi::test::requireValue(app.ui()).get().toClayEID(export_id).id,
			&tooling::DevClayNode::clayId);
		if (control == tree.clay.nodes.end() || control->bounds.width <= 0 ||
			control->bounds.height <= 0)
			return false;
		bool has_icon = false, has_caption = false;
		for (auto node = control;
			 node != tree.clay.nodes.end() &&
			 static_cast<std::size_t>(node - tree.clay.nodes.begin()) < control->subtreeEnd;
			 ++node) {
			has_icon = has_icon || node->pointerPresence.imageData;
			has_caption = has_caption || tree.string(node->text) == label;
		}
#if FLOWUI_INCLUDE_ICON_MANAGER
		return has_icon && !has_caption;
#else
		return !has_icon && has_caption;
#endif
	};
	const auto hasExportableContent = [&] { return has_export_content("Export"); };
	const auto hasExportedContent = [&] { return has_export_content("Exported"); };
#else
	// Capture is optional: use live control geometry and retain all CSV/state assertions below.
	const auto hasExportableContent = [&] {
		const auto element =
			Clay_GetElementData(::FlowUi::test::requireValue(app.ui()).get().toClayEID(export_id));
		return element.found && element.boundingBox.width > 0 && element.boundingBox.height > 0;
	};
	const auto hasExportedContent = hasExportableContent;
#endif
	const auto click = [&] {
		draw(1);
		draw(2);
		draw();
	};
	draw();
	draw();
	assert(hasExportableContent());
	click();
	assert(session.performance_export_generation == 0 && session.performance_export_path.empty());
	auto& reporting = ::FlowUi::test::requireValue(app.devMonitoring()).get().timingReporting();
	assert(reporting.begin_capture(1) == 1);
	reporting.admit_tick(1, 100);
	reporting.note_tick_boundary(2, 200);
	reporting.stop_capture(2);
	reporting.seal_capture();
	session.performance_timeline.capture_generation = 1;
	draw();
	assert(hasExportableContent());
	click();
	assert(session.performance_export_generation == 1 && hasExportedContent());
	const auto path = ::FlowUi::test::requireValue(path_from_utf8(session.performance_export_path));
	assert(path.parent_path() == ::FlowUi::detail::executable_directory());
	assert(path.filename().string().starts_with("performance-capture-1-") &&
		   path.extension() == ".csv");
	std::ifstream exported(path, std::ios::binary);
	std::ostringstream contents;
	contents << exported.rdbuf();
	assert(contents.str().starts_with("\"schema_version\",\"record_kind\""));
	assert(contents.str().find("\"app_tick\"") != std::string::npos);
	assert(contents.str().find("\"1\",\"app_tick\",\"1\",\"1\"") != std::string::npos);
	const auto saved_path = session.performance_export_path;
	session.performance_selection.selected_scope = {99, DevPerformanceScopeKind::Window};
	session.performance_timeline.zoom = 10;
	draw();
	assert(hasExportedContent());
	click();
	assert(session.performance_export_path == saved_path);
	assert(reporting.begin_capture(3) == 2);
	reporting.admit_tick(3, 300);
	reporting.note_tick_boundary(4, 400);
	reporting.stop_capture(4);
	reporting.seal_capture();
	session.performance_timeline.capture_generation = 2;
	draw();
	assert(hasExportableContent());
	click();
	assert(session.performance_export_generation == 2 && hasExportedContent());
	assert(session.performance_export_path != saved_path);
	exported.close();
	std::filesystem::remove(path);
	std::filesystem::remove(::FlowUi::test::requireValue(path_from_utf8(session.performance_export_path)));
}
