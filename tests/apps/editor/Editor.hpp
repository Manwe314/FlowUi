#pragma once

#include "../../workloads/editor/Model.hpp"
#include "FlowUi/Public/Core/BootStrap/Flow.hpp"

#include <array>

namespace verification::editor {
using namespace FlowUi;

inline constexpr auto activateId = Global<FSEL::kButton>("editor.activate");
inline constexpr auto navigateId = Global<FSEL::kButton>("editor.navigate");
inline constexpr auto bodyId = Global<FSEL::kTextArea>("editor.body");
inline constexpr auto sortId = Global<FSEL::kButton>("editor.sort");
inline constexpr auto splitId = Global<FSEL::kSplitterHandle>("editor.split");
inline constexpr auto popupId = Global<FSEL::kPopupSurface>("editor.popup");
inline constexpr auto previewId = Global<FSEL::kButton>("editor.preview");
inline constexpr auto closeId = Global<FSEL::kButton>("editor.close");
inline constexpr auto cancelId = Global<FSEL::kButton>("editor.cancel");
inline constexpr auto saveId = Global<FSEL::kButton>("editor.save");

enum class Part : unsigned { select, menu, erase, title };

/** Assign each record a permanent block of four element IDs. */
[[nodiscard]] constexpr FlowElementID element(RecordId id, Part part) noexcept {
	return {.value = 0x4544495400000000ULL + 4ULL * id + static_cast<unsigned>(part)};
}

/** Public consumer. A builder sees one immutable ordering throughout its frame. */
struct Editor : Model {
	static constexpr unsigned pageSize = 10;
	std::array<RecordId, pageSize> visible{};
	std::vector<Command> pending;
	WindowId preview = InvalidWindowId;
	unsigned previewBuilds = 0;
	unsigned builds = 0;
	bool bodyHasFocus = false;
	bool bodySelection = false;

	explicit Editor(unsigned count) : Model(count) { pending.reserve(16); }

	/** Rebuild the editor with normal public FSEL controls. */
	[[nodiscard]] Status build(AppService& app, UiManager& ui) {
		++builds;
		for (const auto& command : pending)
			apply(command);
		pending.clear();
		if (previewRequested && preview == InvalidWindowId) {
			auto window = app.requestWindow(
				WindowConfig{.width = 360, .height = 220, .title = "Record preview"},
				[this](AppService&, UiManager& view) {
					++previewBuilds;
					view.createElement(FSEL::kLabel, "preview-title")
						.setParameters({.text = selected ? std::string_view(record(selected).title)
														 : "Preview"})
						.draw();
				});
			if (!window)
				return unexpectedError(window.error());
			preview = *window;
			previewRequested = false;
		}
		if (closeRequested && preview != InvalidWindowId) {
			if (auto status = app.requestWindowClose(preview); !status)
				return status;
			preview = InvalidWindowId;
			closeRequested = false;
		}

		ui.createElement(FSEL::kBox, "documents")
			.setParameters({.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0)},
							.padding = CLAY_PADDING_ALL(16),
							.childGap = 12,
							.layoutDirection = CLAY_TOP_TO_BOTTOM})
			.construct();
		ui.createElement(FSEL::kBox, "commands").setParameters({.childGap = 8}).construct();
		button(ui, activateId, "Activate", Operation::activate);
		button(ui, navigateId, writing ? "Records" : "Write", Operation::navigate);
		button(ui, sortId, "Sort A-Z", Operation::sort);
		button(ui, previewId, "Preview", Operation::preview);
		button(ui, closeId, "Close view", Operation::close);
		if (confirming) {
			button(ui, saveId, "Save", Operation::save);
			button(ui, cancelId, "Cancel", Operation::cancel);
		}
		ui.drawConstructed();
		ui.createElement(FSEL::kBox, "workspace")
			.setParameters({.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0)}, .childGap = 10})
			.construct();
		drawRecords(ui);
		ui.createElement(FSEL::kSplitterHandle, splitId)
			.setParameters({.targetExtent = &panelWidth,
							.minExtent = 410,
							.maxExtent = 530,
							.hitThickness = 16})
			.draw();
		ui.createElement(FSEL::kBox, "document")
			.setParameters({.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0)},
							.childGap = 10,
							.layoutDirection = CLAY_TOP_TO_BOTTOM})
			.construct();
		if (selected) {
			ui.createElement(FSEL::kTextInput, element(selected, Part::title))
				.setParameters({.actions = {.onChanged = action(ui, Operation::edit, selected)},
								.value = &record(selected).title,
								.sizing = size(380, 44)})
				.draw();
			ui.createElement(FSEL::kNumberInputInt, "priority")
				.setParameters({.value = &priority, .sizing = size(150, 40)})
				.draw();
		}
		if (!writing)
			bodyHasFocus = bodySelection = false;
		if (writing) {
			static constexpr auto focused =
				UiAction("editor.body.focus", [](bool& field) { field = true; });
			static constexpr auto blurred =
				UiAction("editor.body.blur", [](bool& field) { field = false; });
			auto& bindings = ui.actions().uiActions();
			ui.createElement(FSEL::kTextArea, bodyId)
				.setParameters({.actions = {.onFocus = ActionCall{ValueOrThrow(
												bindings.make(focused, bodyHasFocus))},
											.onBlur = ActionCall{ValueOrThrow(
												bindings.make(blurred, bodyHasFocus))}},
								.value = &body,
								.sizing = size(390, 240)})
				.draw();
			bodySelection = !ui.inputFields().getSelectedText().empty();
		}
		ui.drawConstructed();
		ui.drawConstructed();
		if (menuOwner) {
			ui.createElement(FSEL::kPopupSurface, popupId)
				.setParameters(
					{.popupRequest = {.anchor = PopupAnchor::position({620, 280}),
									  .expectedSize = Clay_Dimensions{200, 80},
									  .outsidePress = PopupOutsidePressPolicy::DismissAndConsume},
					 .onDismissed = action(ui, Operation::dismiss),
					 .sizing = size(200, 80)})
				.construct();
			ui.createElement(FSEL::kLabel, "menu-title")
				.setParameters({.text = record(menuOwner).title})
				.draw();
			ui.drawConstructed();
		}
		ui.drawConstructed();
		return {};
	}

private:
	[[nodiscard]] static Clay_Sizing size(float width, float height) noexcept {
		return {CLAY_SIZING_FIXED(width), CLAY_SIZING_FIXED(height)};
	}

	[[nodiscard]] ActionCall action(UiManager& ui, Operation operation, RecordId id = 0) {
		static constexpr auto schedule =
			UiAction("editor.dispatch",
					 [](Editor& editor, Command command) { editor.pending.emplace_back(command); });
		return ActionCall{
			ValueOrThrow(ui.actions().uiActions().make(schedule, *this, Command{id, operation}))};
	}

	void button(UiManager& ui, auto target, std::string_view label, Operation operation,
				RecordId id = 0, float width = 112) {
		ui.createElement(FSEL::kButton, target)
			.setParameters({.onActivate = action(ui, operation, id),
							.text = label,
							.sizing = size(width, 38),
							.contentMode = FSEL::ButtonContentMode::TextOnly})
			.draw();
	}

	void drawRecords(UiManager& ui) {
		const auto& input = ui.getPreviousFrameInput();
		if (input.mouseX < panelWidth && input.scrollY != 0) {
			if (input.scrollY < 0 && offset + pageSize < order.size())
				offset += pageSize;
			else if (input.scrollY > 0)
				offset -= std::min(offset, pageSize);
		}
		ui.createElement(FSEL::kBox, "list")
			.setParameters({.sizing = {CLAY_SIZING_FIXED(panelWidth), CLAY_SIZING_GROW(0)},
							.childGap = 8,
							.layoutDirection = CLAY_TOP_TO_BOTTOM,
							.clipConfig = {.vertical = true}})
			.construct();
		ui.createElement(FSEL::kTextInput, "search")
			.setParameters(
				{.placeholder = "Filter titles", .value = &query, .sizing = size(380, 40)})
			.draw();
		visible.fill(0);
		unsigned index = 0;
		for (auto id : std::span(order).subspan(std::min<std::size_t>(offset, order.size()))) {
			if (record(id).title.find(query) == std::string::npos)
				continue;
			visible[index] = id;
			ui.createElement(FSEL::kBox, Indexed("record", id))
				.setParameters({.childGap = 6})
				.construct();
			button(ui, element(id, Part::select), record(id).title, Operation::select, id, 180);
			button(ui, element(id, Part::menu), "Menu", Operation::menu, id, 96);
			button(ui, element(id, Part::erase), "Delete", Operation::erase, id, 96);
			ui.drawConstructed();
			if (++index == pageSize)
				break;
		}
		ui.drawConstructed();
	}
};

} // namespace verification::editor
