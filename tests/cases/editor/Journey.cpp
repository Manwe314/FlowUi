#include "apps/editor/Editor.hpp"
#include "support/Checks.hpp"
#include "workloads/editor/Actions.hpp"

#if EDITOR_RECORDING
#include "adapters/Recording.hpp"
#else
#include "adapters/Desktop.hpp"
#endif

#include <chrono>
#include <cstdio>

namespace verification::editor {
using namespace FlowUi::test;

namespace {
using Clock = std::chrono::steady_clock;

[[nodiscard]] std::string read(const std::filesystem::path& document) {
	std::ifstream stream(document, std::ios::binary);
	return {std::istreambuf_iterator<char>(stream), {}};
}

/** Observe committed state independently of the consumer's event dispatch. */
struct Driver {
	const Journey& journey;
	Editor editor;
	Clock::time_point deadline = Clock::now() + std::chrono::seconds(20);
	std::size_t next = 0;
	unsigned issuedAt = 0;
	int splitterX = 0;
	int splitterY = 0;
	unsigned savedPreviewBuilds = 0;
	std::uint64_t lastSubmission = 0;
	bool keyboardHeld = false;
	bool verified = false;

	[[nodiscard]] bool initial(AppService& app) {
		auto fonts = app.fonts();
		if (!expect(fonts && fonts->get().getFontById(0), "assets.font") ||
			!expect(editor.order.size() == journey.records && editor.visible[0] == 42 &&
						editor.visible[1] == 43 && editor.record(42).title == "Beta" &&
						editor.record(43).title == "Gamma" && !editor.changes,
					"fixture.records"))
			return false;
		for (unsigned index = 0; index < journey.records; ++index)
			if (!expect(editor.order[index] == 42 + index, "fixture.unique"))
				return false;
		checkpoint("ready");
		return true;
	}

	[[nodiscard]] bool verify(Gesture action, UiManager& ui) {
		switch (action) {
		case Gesture::activate:
			return expect(editor.activations == 1, "activate.once");
		case Gesture::select:
			if (!expect(editor.selected == 42, "select.identity"))
				return false;
			checkpoint("select");
			break;
		case Gesture::focus:
			return expect(ui.inputFields().hasPrimaryFieldFocus(), "title.focus");
		case Gesture::selectAll:
			return expect(ui.inputFields().getSelectedText() == "Beta", "title.selection");
		case Gesture::type:
			if (!expect(editor.record(42).title == "Zulu" && editor.record(43).title == "Gamma",
						"title.exact") ||
				!expect(editor.changes == 1, "title.one_edit"))
				return false;
			checkpoint("edit");
			break;
		case Gesture::sort:
			if (!expect(editor.visible[0] == 43 && editor.visible[1] == 42 && editor.selected == 42,
						"sort.retains_id"))
				return false;
			checkpoint("sort");
			break;
		case Gesture::scrollAway:
			return expect(std::ranges::find(editor.visible, 42) == editor.visible.end(),
						  "scroll.hides");
		case Gesture::reveal:
			if (!expect(editor.visible[1] == 42 && editor.selected == 42 &&
							editor.record(42).title == "Zulu",
						"scroll.restores"))
				return false;
			checkpoint("scroll");
			break;
		case Gesture::open:
			if (!expect(editor.menuOwner == 42 && Clay_GetElementData(ui.toClayEID(popupId)).found,
						"menu.visible"))
				return false;
			checkpoint("menu");
			break;
		case Gesture::erase:
			if (journey.name == "editor.popup.activate")
				return expect(editor.deletes.size() == 1 && editor.deletes[0] == 43 &&
								  editor.order.size() == 1 && editor.order.front() == 42,
							  "delete.once");
			if (!editor.deletes.empty())
				std::fprintf(stderr, "expected Delete IDs [], actual [%u], frame %u\n",
							 editor.deletes.front(), editor.builds);
			if (!expect(editor.deletes.empty(), "popup.dismiss.no_activation") ||
				!expect(!editor.menuOwner && !Clay_GetElementData(ui.toClayEID(popupId)).found &&
							editor.selected == 42 && editor.order.size() == journey.records &&
							editor.record(43).title == "Gamma" &&
							editor.record(42).title == (journey.records == 2 ? "Beta" : "Zulu"),
						"popup.dismiss.preserve"))
				return false;
			checkpoint("dismiss");
			break;
		case Gesture::preview:
			return expect(editor.preview != InvalidWindowId && editor.previewBuilds > 0,
						  "preview.visible");
		case Gesture::close:
			return expect(editor.confirming, "close.confirmation");
		case Gesture::save:
			if (editor.rejectSave)
				return expect(editor.failedWrites == 1 && !editor.writes && editor.confirming &&
								  editor.record(42).title == "Zulu" &&
								  read(editor.document) == "Beta",
							  "save.atomic_failure");
			return expect(editor.writes == 1 && editor.preview == InvalidWindowId &&
							  !editor.confirming && read(editor.document) == "Zulu",
						  "save.reopened");
		case Gesture::cancel:
			return expect(!editor.confirming && editor.preview != InvalidWindowId &&
							  editor.record(42).title == "Zulu",
						  "close.cancel");
		case Gesture::suspend:
			savedPreviewBuilds = editor.previewBuilds;
			return expect(ui.getPreviousFramesInteraction().heldElementIds.empty(),
						  "drag.cancelled");
		case Gesture::restore:
			return expect(editor.previewBuilds > savedPreviewBuilds && editor.panelWidth == 440,
						  "preview.restored");
		case Gesture::release:
			return expect(editor.panelWidth > 440 &&
							  ui.getPreviousFramesInteraction().heldElementIds.empty(),
						  "drag.fresh");
		case Gesture::drag:
		case Gesture::freshDrag:
			return expect(!ui.getPreviousFramesInteraction().heldElementIds.empty(),
						  "drag.captured");
		case Gesture::move:
			return expect(editor.panelWidth > 440, "drag.resized");
		case Gesture::allowSave:
			return expect(!editor.rejectSave, "storage.recovered");
		}
		return true;
	}

	[[nodiscard]] bool inject(Gesture action, AppService& app, UiManager& ui) {
		Input input{app};
		const auto locate = [&](auto target, int& horizontal, int& vertical) {
			const auto info = Clay_GetElementData(ui.toClayEID(target));
			const auto bounds = info.boundingBox;
			if (!expect(info.found && bounds.width > 0 && bounds.height > 0 && bounds.x >= 0 &&
							bounds.y >= 0 && bounds.x + bounds.width <= 1100 &&
							bounds.y + bounds.height <= 720,
						"target.visible"))
				return false;
			horizontal = static_cast<int>(bounds.x + bounds.width / 2);
			vertical = static_cast<int>(bounds.y + bounds.height / 2);
			return true;
		};
		const auto click = [&](auto target, unsigned button = 1) {
			int horizontal, vertical;
			if (!locate(target, horizontal, vertical))
				return false;
			std::printf("[event] frame=%u point=(%d,%d) button=%u\n", editor.builds, horizontal,
						vertical, button);
			if (editor.menuOwner) {
				const auto popup = Clay_GetElementData(ui.toClayEID(popupId)).boundingBox;
				if (!expect(horizontal < popup.x || horizontal > popup.x + popup.width ||
								vertical < popup.y || vertical > popup.y + popup.height,
							"dismiss.outside"))
					return false;
			}
			return input.click(horizontal, vertical, button);
		};
		switch (action) {
		case Gesture::activate:
			return click(activateId);
		case Gesture::select:
			return click(element(42, Part::select));
		case Gesture::focus:
			return click(element(42, Part::title));
		case Gesture::selectAll:
			keyboardHeld = true;
			return input.selectAll();
		case Gesture::type:
			return input.typeTitle();
		case Gesture::sort:
			return click(sortId);
		case Gesture::scrollAway:
			return click(element(42, Part::select), 5);
		case Gesture::reveal:
			return click(element(editor.visible[0], Part::select), 4);
		case Gesture::open:
			return click(element(42, Part::menu));
		case Gesture::erase:
			return click(element(43, Part::erase));
		case Gesture::preview:
			return click(previewId);
		case Gesture::close:
			return click(closeId);
		case Gesture::cancel:
			return click(cancelId);
		case Gesture::save:
			return click(saveId);
		case Gesture::allowSave:
			editor.rejectSave = false;
			return true;
#if EDITOR_RECORDING
		case Gesture::drag:
		case Gesture::freshDrag:
			return locate(splitId, splitterX, splitterY) && input.move(splitterX, splitterY) &&
				   input.send(PointerButtonEvent{.pressed = true});
		case Gesture::suspend:
			return input.send(FocusInputEvent{.focused = false}) &&
				   input.host(editor.preview).setVisibleForTest(false).has_value();
		case Gesture::restore:
			return input.send(FocusInputEvent{.focused = true}) &&
				   input.host(editor.preview).resizeForTest({360, 220}, {720, 440}, {2, 2}) &&
				   input.host(editor.preview).restoreForTest().has_value();
		case Gesture::move:
			return input.move(splitterX + 30, splitterY);
		case Gesture::release:
			return input.send(PointerButtonEvent{.pressed = false});
#else
		default:
			return false;
#endif
		}
		return false;
	}

	[[nodiscard]] Status step(AppService& app, UiManager& ui) {
		if (auto status = editor.build(app, ui); !status)
			return status;
		if (!expect(Clock::now() < deadline, "editor.deadline"))
			return app.requestStop();
		// Input is polled on the next turn, callbacks run in a later build, and the
		// following layout must complete before we can use its target rectangles.
		if (keyboardHeld) {
			if (!expect(Input{app}.releaseKeys(), "keyboard.release"))
				return app.requestStop();
			keyboardHeld = false;
		}
		if (editor.builds - issuedAt < 5)
			return {};
		auto renderer = app.rendererDiagnostics();
		if (!expect(renderer && !renderer->lost && !renderer->rejectedSubmissionCount,
					"render.progress"))
			return app.requestStop();
		if (renderer->completedSubmissionCount <= lastSubmission) {
			if (!expect(editor.builds - issuedAt < 60, "wait.completed_submission"))
				return app.requestStop();
			return {};
		}
		lastSubmission = renderer->completedSubmissionCount;
		if (!(next ? verify(journey.actions[next - 1], ui) : initial(app)))
			return app.requestStop();
		if (next) {
			std::printf("[event] verified=%zu window=%llu frame=%u submission=%llu selected=%u "
						"deletes=%zu\n",
						next, static_cast<unsigned long long>(ui.windowId()), editor.builds,
						static_cast<unsigned long long>(lastSubmission), unsigned(editor.selected),
						editor.deletes.size());
			std::fflush(stdout);
		}
		if (next == journey.actions.size()) {
			verified = true;
			checkpoint("verified");
			return app.requestStop();
		}
		const auto action = journey.actions[next++];
		issuedAt = editor.builds;
		const auto name = gestureName(action);
		std::printf("[event] step=%zu action=%.*s frame=%u completed=%llu\n", next,
					int(name.size()), name.data(), issuedAt,
					static_cast<unsigned long long>(lastSubmission));
		std::fflush(stdout);
		if (!expect(inject(action, app, ui), "gesture.inject"))
			return app.requestStop();
		return {};
	}
};
} // namespace

[[nodiscard]] int execute(const Journey& journey) {
#if !EDITOR_RECORDING
	if (!desktopAvailable()) {
		std::puts("An isolated XTest display with FLOWUI_EDITOR_ISOLATED_DISPLAY=1 is required.");
		return 77;
	}
#endif
	Driver driver{journey, Editor{journey.records}};
	auto& editor = driver.editor;
	const bool save = journey.name == "editor.save-retry" || journey.name == "editor.installed";
	if (save) {
		editor.document =
			"editor record " + std::to_string(Clock::now().time_since_epoch().count());
		std::ofstream(editor.document, std::ios::binary) << "Beta";
		editor.rejectSave = journey.name == "editor.save-retry";
	}
	AppConfig config;
	config.window = {.width = 1100, .height = 720, .title = "FlowUi verification editor"};
	config.renderer.enableValidation = false;
	config.prefer_baked_capacities = false;
	if (journey.name == "editor.installed")
		config.resources.use_build_directory = false;
	auto result = runHost(
		config, [&](AppService& app, UiManager& ui) { return driver.step(app, ui); },
		[](AppService& app) -> Status {
			auto assets = app.fonts();
			return assets ? Status{} : unexpectedError(assets.error());
		});
	if (result && driver.verified && save) {
		Editor reopened{2};
		reopened.record(42).title = read(editor.document);
		bool restored = false;
		result = runHost(
			config,
			[&](AppService& app, UiManager& ui) -> Status {
				if (auto status = reopened.build(app, ui); !status)
					return status;
				if (reopened.builds < 4)
					return {};
				restored =
					expect(reopened.visible[0] == 42 && reopened.record(42).title == "Zulu" &&
							   reopened.record(43).title == "Gamma" && !reopened.changes,
						   "restart.persisted");
				return app.requestStop();
			},
			[](AppService& app) -> Status {
				auto assets = app.fonts();
				return assets ? Status{} : unexpectedError(assets.error());
			});
		if (result && restored)
			checkpoint("reopened");
		else
			driver.verified = false;
	}
	if (save) {
		std::error_code error;
		if (!expect(std::filesystem::remove(editor.document, error), "editor.document.cleanup"))
			return finish();
	}
	if (!result) {
		const auto message = result.error().message();
		std::fprintf(stderr, "Editor run failed: %.*s (site %u)\n", int(message.size()),
					 message.data(), unsigned(result.error().site));
	}
	if (expect(result.has_value(), "application.retired") &&
		expect(driver.verified, "journey.completed"))
		checkpoint("retired");
	return finish();
}
} // namespace verification::editor

int main(int argc, char** argv) {
	using namespace verification::editor;
	if (argc == 7 && std::string_view(argv[1]) == "--case" &&
		std::string_view(argv[3]) == "--revision" && std::string_view(argv[4]) == "1" &&
		std::string_view(argv[5]) == "--seed" && std::string_view(argv[6]) == "17") {
		for (const auto& journey : journeys)
			if (journey.name == argv[2])
				return execute(journey);
	}
	std::fputs("Expected a known --case with --revision 1 --seed 17\n", stderr);
	return 2;
}
