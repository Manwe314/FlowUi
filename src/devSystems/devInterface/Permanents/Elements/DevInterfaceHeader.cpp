#include "FlowUi/Public/Core/Service/graphics/Color.hpp"
#include "devSystems/DevApplication.hpp"
#include "devSystems/devInterface/Permanents/Elements/DevInterfaceHeader.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "FSEL/Button.hpp"
#include "devSystems/devInterface/Permanents/Backend/DevInterfaceIcons.hpp"
#include "devSystems/devInterface/Permanents/Backend/DevTheme.hpp"
#include "devSystems/devInterface/Permanents/Elements/DevActionButton.hpp"
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevMemoryReporting.hpp"
#include "devSystems/devTooling/DevTooling.hpp"
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"

namespace FlowUi::devSystems::interface_elements {
namespace {

constexpr float kHeaderHeight = 44.0f;
inline constexpr LocalElementName kTitleSeparatorInset{"title-separator-inset"};
inline constexpr LocalElementName kTitleSeparatorLine{"title-separator-line"};
inline constexpr LocalElementName kActionSpacer{"action-spacer"};
inline constexpr LocalElementName kHeaderActions{"header-actions"};
inline constexpr LocalElementName kUndoAction{"undo"};
inline constexpr LocalElementName kHistoryAction{"history"};
inline constexpr LocalElementName kRedoAction{"redo"};
inline constexpr LocalElementName kConfigurationsAction{"configurations"};

bool submitHistoryCommands(
	AppService& app,
	DevInterfaceState& state,
	const std::vector<tooling::DevOverrideCommand>& commands) {
	if (commands.empty()) return true;
	return FlowUi::ValueOrThrow(devTooling(app)).get().overrides().submit(tooling::DevChangeSet{
		.transaction = state.nextEditTransaction++,
		.commands = commands,
	});
}

constexpr auto kUndoEditorTransaction = UiAction(
	"flowui.dev_interface.editor.undo",
	[](AppService& app, DevInterfaceState& state) {
		if (state.editUndoStack.empty()) return;
		DevInterfaceEditTransaction transaction = state.editUndoStack.back();
		if (!submitHistoryCommands(app, state, transaction.inverse)) return;
		state.editUndoStack.pop_back();
		if (transaction.changesClipboard) {
			state.editorClipboard = transaction.clipboardBefore;
		}
		state.lastActionMessage = "Undo: " + transaction.description;
		state.editRedoStack.push_back(std::move(transaction));
	});

constexpr auto kRedoEditorTransaction = UiAction(
	"flowui.dev_interface.editor.redo",
	[](AppService& app, DevInterfaceState& state) {
		if (state.editRedoStack.empty()) return;
		DevInterfaceEditTransaction transaction = state.editRedoStack.back();
		if (!submitHistoryCommands(app, state, transaction.forward)) return;
		state.editRedoStack.pop_back();
		if (transaction.changesClipboard) {
			state.editorClipboard = transaction.clipboardAfter;
		}
		state.lastActionMessage = "Redo: " + transaction.description;
		state.editUndoStack.push_back(std::move(transaction));
	});

Clay_TextElementConfig textConfig(Clay_Color color, uint16_t fontSize) {
	Clay_TextElementConfig config{};
	config.textColor = color;
	config.fontId = 0;
	config.fontSize = fontSize;
	config.wrapMode = CLAY_TEXT_WRAP_NONE;
	config.textAlignment = CLAY_TEXT_ALIGN_LEFT;
	return config;
}

std::string formatBytes(uint64_t bytes) {
	constexpr double kMegabyte = 1'000'000.0;
	constexpr double kGigabyte = 1'000.0 * kMegabyte;
	char buffer[48]{};
	if (static_cast<double>(bytes) >= kGigabyte) {
		std::snprintf(buffer, sizeof(buffer), "%.2f GB", static_cast<double>(bytes) / kGigabyte);
	} else {
		std::snprintf(buffer, sizeof(buffer), "%.1f MB", static_cast<double>(bytes) / kMegabyte);
	}
	return buffer;
}

uint64_t currentMemoryBytes(const AppService& app) {
	const auto environment = FlowUi::ValueOrThrow(devMonitoring(app)).get().memoryReporting().environmentSnapshot();
	if (environment && environment->process.residentBytes > 0u) {
		return environment->process.residentBytes;
	}

	return FlowUi::ValueOrThrow(devMonitoring(app)).get().memoryReporting().current_backing_bytes();
}

void drawInsetSeparator(DevInterfaceHeader::BuildContext& context) {
	Clay_ElementDeclaration inset{};
	inset.layout.sizing = {
		.width = CLAY_SIZING_FIXED(1),
		.height = CLAY_SIZING_GROW(0),
	};
	inset.layout.padding = Clay_Padding{0, 0, 10, 10};

	Clay_ElementDeclaration line{};
	line.layout.sizing = {
		.width = CLAY_SIZING_FIXED(1),
		.height = CLAY_SIZING_GROW(0),
	};
	line.backgroundColor = interface_theme::kBorderPrimary;

	CLAY(FlowUi::ValueOrThrow(context.clayID(kTitleSeparatorInset)), inset) {
		CLAY(FlowUi::ValueOrThrow(context.clayID(kTitleSeparatorLine)), line);
	}
}

void drawActionButton(DevInterfaceHeader::BuildContext& context, LocalElementName id,
					  std::string_view label, ActionCall action = {}, bool enabled = true,
					  TextureRef icon = {}) {
	FSEL::ButtonParameters parameters{};
	parameters.onActivate = action;
	parameters.enabled = enabled && static_cast<bool>(action);
	parameters.contentMode =
		icon.handle ? FSEL::ButtonContentMode::IconOnly : FSEL::ButtonContentMode::TextOnly;
	parameters.text = label;
	parameters.icon = icon;
	parameters.tintIcon = true;
	parameters.sizing = {
		.width = icon.handle ? CLAY_SIZING_FIXED(28) : CLAY_SIZING_FIT(0),
		.height = CLAY_SIZING_FIXED(28),
	};
	parameters.padding = icon.handle ? Clay_Padding{5, 5, 5, 5} : Clay_Padding{7, 7, 5, 5};
	parameters.childAlignment = {CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER};
	parameters.layoutDirection = CLAY_LEFT_TO_RIGHT;
	parameters.contentGap = 0;
	parameters.labelFontFamily = 0;
	parameters.labelFontWeight = 400;
	parameters.labelFontStyle = FontStyle::Normal;
	parameters.labelWrapMode = CLAY_TEXT_WRAP_NONE;
	parameters.labelAlignment = CLAY_TEXT_ALIGN_CENTER;
	parameters.borderWidth = Clay_BorderWidth{1, 1, 1, 1, 0};
	parameters.cornerRadius = CLAY_CORNER_RADIUS(3);
	parameters.idleOverrides.backgroundColor = interface_theme::kDepth3Elevated;
	parameters.idleOverrides.labelColor = interface_theme::kTextSecondary;
	parameters.idleOverrides.iconColor = interface_theme::kTextSecondary;
	parameters.idleOverrides.borderColor = interface_theme::kBorderVisible;
	parameters.hoveredOverrides.backgroundColor = interface_theme::kHoverSurface;
	parameters.hoveredOverrides.labelColor = interface_theme::kTextCanvas;
	parameters.hoveredOverrides.iconColor = interface_theme::kTextCanvas;
	parameters.hoveredOverrides.borderColor = interface_theme::kBorderVisible;
	parameters.pressedOverrides.backgroundColor = interface_theme::kSelectedRow;
	parameters.pressedOverrides.labelColor = interface_theme::kTextCanvas;
	parameters.pressedOverrides.iconColor = interface_theme::kTextCanvas;
	parameters.pressedOverrides.borderColor = interface_theme::kAccentCurrent;
	parameters.disabledOverrides.backgroundColor = interface_theme::kDepth2Ink;
	parameters.disabledOverrides.labelColor = interface_theme::kTextMuted;
	parameters.disabledOverrides.iconColor = interface_theme::kTextMuted;
	parameters.disabledOverrides.borderColor = interface_theme::kBorderPrimary;
	parameters.labelFontSize = 12;
	parameters.iconSize = 14.0f;

	context.uiManager.createElement(FSEL::kButton, id)
		.setParameters(std::move(parameters))
		.setDevInternalCapture(true)
		.draw();
	if (icon.handle)
		action_button::tooltip(context, id, label);
}

void draw_telemetry_section(DevInterfaceHeader::BuildContext& context, LocalElementName identity,
							std::string_view text, float width) {
	Clay_ElementDeclaration section{};
	section.layout.sizing = {CLAY_SIZING_FIXED(width), CLAY_SIZING_GROW(0)};
	section.layout.padding = Clay_Padding{6, 6, 0, 0};
	section.layout.childAlignment.y = CLAY_ALIGN_Y_CENTER;
	section.clip = {.horizontal = true, .vertical = true, .scrollInputDisabled = true};
	const Clay_TextElementConfig style = textConfig(interface_theme::kTextSecondary, 11);
	CLAY(FlowUi::ValueOrThrow(context.clayID(identity)), section) {
		CLAY_TEXT(context.uiManager.toClayString(text), CLAY_TEXT_CONFIG(style));
	}
}

void drawHeaderContents(DevInterfaceHeader::BuildContext& context, AppService* app,
						DevInterfaceState* state, const std::vector<DevWindowInfo>& windows) {
	const float available_width = Clay_GetLayoutDimensions().width;
	const Clay_TextElementConfig titleStyle = textConfig(interface_theme::kTextCanvas, 15);
	CLAY_TEXT(context.uiManager.toClayString(available_width < 520.0f ? "FlowUi Dev"
																	  : "FlowUi DevInterface"),
			  CLAY_TEXT_CONFIG(titleStyle));

	if (available_width >= 700.0f)
		drawInsetSeparator(context);

	uint32_t framesInFlight = 0u;
	double frames_per_second = 0.0;
	std::string target_title = "No application windows";
	if (app && state && state->selectedWindowId != InvalidWindowId) {
		const auto selected =
			std::ranges::find(windows, state->selectedWindowId, &DevWindowInfo::id);
		if (selected != windows.end()) {
			framesInFlight = selected->framesInFlight;
			target_title = selected->title.empty() ? "Window " + std::to_string(selected->id)
												   : selected->title;
		}
		if (app->hasWindow(state->selectedWindowId)) {
			const double frame_delta_seconds =
				FlowUi::ValueOrThrow(devUi(*app, state->selectedWindowId)).get().getCurrentFrameInput().dt;
			frames_per_second = frame_delta_seconds > 0.0 ? 1.0 / frame_delta_seconds : 0.0;
		}
	}

	if (available_width >= 700.0f) {
		char fps_text[32]{};
		char frames_text[32]{};
		const std::string memoryText =
			app ? formatBytes(currentMemoryBytes(*app)) : std::string{"Unavailable"};
		std::snprintf(fps_text, sizeof(fps_text), "FPS %.0f", frames_per_second);
		std::snprintf(frames_text, sizeof(frames_text), "Max frames %u", framesInFlight);
		Clay_ElementDeclaration telemetry{};
		telemetry.layout.sizing = {CLAY_SIZING_FIT(0), CLAY_SIZING_GROW(0)};
		telemetry.layout.childAlignment.y = CLAY_ALIGN_Y_CENTER;
		telemetry.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
		telemetry.clip = {.horizontal = true, .vertical = true, .scrollInputDisabled = true};
		CLAY(FlowUi::ValueOrThrow(context.clayID("telemetry")), telemetry) {
			draw_telemetry_section(context, LocalElementName{"telemetry-target"}, target_title,
								   std::clamp(available_width - 660.0f, 40.0f, 300.0f));
			draw_telemetry_section(context, LocalElementName{"telemetry-fps"}, fps_text, 72.0f);
			draw_telemetry_section(context, LocalElementName{"telemetry-frames"}, frames_text,
								   100.0f);
			draw_telemetry_section(context, LocalElementName{"telemetry-memory"}, memoryText,
								   84.0f);
		}
	}

	Clay_ElementDeclaration spacer{};
	spacer.layout.sizing = {
		.width = CLAY_SIZING_GROW(0),
		.height = CLAY_SIZING_FIXED(1),
	};
	CLAY(FlowUi::ValueOrThrow(context.clayID(kActionSpacer)), spacer);

	Clay_ElementDeclaration actions{};
	actions.layout.sizing = {
		.width = CLAY_SIZING_FIT(0),
		.height = CLAY_SIZING_GROW(0),
	};
	actions.layout.childGap = 6;
	actions.layout.childAlignment = {
		.x = CLAY_ALIGN_X_LEFT,
		.y = CLAY_ALIGN_Y_CENTER,
	};
	actions.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
	CLAY(FlowUi::ValueOrThrow(context.clayID(kHeaderActions)), actions) {
		ActionCall undo{};
		ActionCall redo{};
		if (app && state) {
			undo =
				ActionCall{FlowUi::ValueOrThrow(FlowUi::ValueOrThrow(app->actions())
													.get()
													.uiActions()
													.make(kUndoEditorTransaction, *app, *state))};
			redo =
				ActionCall{FlowUi::ValueOrThrow(FlowUi::ValueOrThrow(app->actions())
													.get()
													.uiActions()
													.make(kRedoEditorTransaction, *app, *state))};
		}
		drawActionButton(context, kUndoAction, "Undo", undo, state && !state->editUndoStack.empty(),
						 context.resources().undoIcon);
		if (available_width >= 480.0f)
			drawActionButton(context, kHistoryAction, "History", {}, false,
							 context.resources().history_icon);
		drawActionButton(context, kRedoAction, "Redo", redo, state && !state->editRedoStack.empty(),
						 context.resources().redoIcon);
		if (available_width >= 480.0f)
			drawActionButton(context, kConfigurationsAction, "Settings", {}, false,
							 context.resources().settings_icon);
	}
}

} // namespace

DevInterfaceHeaderResources::DevInterfaceHeaderResources(AppService& app) {
#if FLOWUI_CONFIG_ICON_MANAGER
	IconManager& icons = FlowUi::ValueOrThrow(app.icons()).get();
	interface_icons::registerDevInterfaceIcons(icons);
	if (FlowUi::ValueOrThrow(icons.contains(interface_icons::kUndoKey))) {
		undoIcon = FlowUi::ValueOrThrow(icons.textureRef(interface_icons::kUndoKey));
	}
	if (FlowUi::ValueOrThrow(icons.contains(interface_icons::kRedoKey))) {
		redoIcon = FlowUi::ValueOrThrow(icons.textureRef(interface_icons::kRedoKey));
	}
	if (FlowUi::ValueOrThrow(icons.contains(interface_icons::kHistoryKey)))
		history_icon = FlowUi::ValueOrThrow(icons.textureRef(interface_icons::kHistoryKey));
	if (FlowUi::ValueOrThrow(icons.contains(interface_icons::kSettingsKey)))
		settings_icon = FlowUi::ValueOrThrow(icons.textureRef(interface_icons::kSettingsKey));
#else
	(void)app;
#endif
}

void DevInterfaceHeader::buildElement(BuildContext& context) {
	AppService* const app = context.params.app;
	DevInterfaceState* const state = context.params.interfaceState;

	std::vector<DevWindowInfo> windows = app ? FlowUi::ValueOrThrow(devWindowSnapshot(*app)) : std::vector<DevWindowInfo>{};
	std::erase_if(windows, [&](const DevWindowInfo& window) {
		return window.id == context.params.interfaceWindowId;
	});

	Clay_ElementDeclaration header{};
	header.layout.sizing = {
		.width = CLAY_SIZING_PERCENT(1),
		.height = CLAY_SIZING_FIXED(kHeaderHeight),
	};
	header.layout.padding = Clay_Padding{16, 16, 0, 0};
	header.layout.childGap = 10;
	header.layout.childAlignment = {
		.x = CLAY_ALIGN_X_LEFT,
		.y = CLAY_ALIGN_Y_CENTER,
	};
	header.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
	header.clip = {.horizontal = true, .vertical = true, .scrollInputDisabled = true};
	header.backgroundColor = interface_theme::kDepth1Panel;
	header.border = {
		.color = interface_theme::kBorderPrimary,
		.width = Clay_BorderWidth{0, 0, 0, 1, 0},
	};

	CLAY(context.clayID(), header) {
		drawHeaderContents(context, app, state, windows);
	}
}

} // namespace FlowUi::devSystems::interface_elements

#endif
