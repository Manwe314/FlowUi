#include "../TestHarness.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

#include <FlowUi/Private/Core/application/RuntimeTestAccess.hpp>
#include <FlowUi/Public/Core/application/Flow.hpp>

#include "DemoElementSchemas.hpp"
#if FLOW_UI_DEV_MODE
#include "devSystems/DevApplication.hpp"
#include "devSystems/devTooling/catalogue/DevElementPreviews.hpp"
#endif

namespace {

using namespace FlowUi;
using namespace FlowUi::FSEL;

void requireStatus(Status status) {
	if (!status) throw FlowUiException(status.error());
}

void printFlowUiError(std::string_view context, const FlowUiError& error) {
	std::cerr << context << errorMessage(error.code) << " [" << errorName(error.code) << " at "
			  << errorSiteName(error.site) << ", subject=" << error.subject
			  << ", auxiliary=" << error.auxiliary << ", native=" << error.nativeCode << "]\n";
}

constexpr GlobalFlowID kAnchoredPopupTriggerId =
	Global<FlowUi::FSEL::kButton>("demo.popup.anchor-trigger");
constexpr GlobalFlowID kAnchoredPopupSurfaceId =
	Global<FlowUi::FSEL::kPopupSurface>("demo.popup.anchored");
constexpr GlobalFlowID kPointerPopupSurfaceId =
	Global<FlowUi::FSEL::kPopupSurface>("demo.popup.pointer");
constexpr GlobalFlowID kHeadsUpPopupSurfaceId =
	Global<FlowUi::FSEL::kPopupSurface>("demo.popup.heads-up");
constexpr GlobalFlowID kHoverPopupAreaId =
	Global<FlowUi::FSEL::kBox>("demo.popup.hover-area");
constexpr GlobalFlowID kHoverPopupSurfaceId =
	Global<FlowUi::FSEL::kPopupSurface>("demo.popup.hover-follow");

enum class DemoPage : uint8_t {
	Gallery = 0,
	WritingStudio,
};

struct DemoState {
	DemoPage page = DemoPage::Gallery;
	uint64_t buttonActivations = 0;
	bool surfaceSelected = false;
	uint64_t selectedTool = 1;
	bool checkboxChecked = false;
	bool switchOn = true;
	double volume = 0.64;
	double temperature = 42.0;
	double invisibleValue = 0.25;
	uint64_t sliderBegins = 0;
	uint64_t sliderChanges = 0;
	uint64_t sliderCommits = 0;
	float leftPaneWidth = 465.0f;
	std::string quickNote = "FSEL text fields";
	uint64_t quickNoteChanges = 0;
	uint64_t quickNoteCommits = 0;
	uint64_t quickNoteSubmits = 0;
	int retryCount = 3;
	unsigned int batchSize = 12;
	float exposure = 0.5f;
	std::string documentTitle = "Field notes · August study";
	std::string document =
		"A quiet place to test TextArea\n"
		"\n"
		"This page is deliberately arranged like a small writing application. "
		"The document remains an ordinary application-owned std::string while "
		"InputFieldManager owns editing mechanics, selection, caret placement, "
		"navigation, and the visible-line window.\n"
		"\n"
		"Things to try\n"
		"  • Click anywhere in a line to place the caret.\n"
		"  • Drag across text, then use the arrow keys with Shift.\n"
		"  • Add enough lines to make the editor scroll.\n"
		"  • Toggle soft wrap from the side panel.\n"
		"\n"
		"A tab follows this label:\tcolumn two\n"
		"The editor asks Clay to draw only the currently materialized visible lines, "
		"so this same element shape can scale beyond this friendly demo document.\n";
	bool editorSoftWrap = true;
	uint64_t documentChanges = 0;
	uint64_t documentCommits = 0;
	uint64_t documentFocuses = 0;
	uint64_t undoRequests = 0;
	uint64_t redoRequests = 0;
	bool anchoredPopupOpen = false;
	bool pointerPopupOpen = false;
	bool headsUpPopupOpen = false;
	uint64_t comboSelection = 2;
	uint64_t comboChanges = 0;
};

struct DemoParameters {
	Clay_Color backgroundColor = Flow_Color("#0c111bff");
	Clay_Padding galleryPadding = CLAY_PADDING_ALL(22);
	Clay_Padding writingPadding = CLAY_PADDING_ALL(22);
	uint16_t pageGap = 18;
};

struct DemoResources {
	TextureRef incrementIcon{};
	TextureRef decrementIcon{};
	TextureRef comboOpenIcon{};
	TextureRef comboClosedIcon{};

	DemoResources() = default;
	explicit DemoResources(AppService& app) {
#if FLOWUI_INCLUDE_ICON_MANAGER
		auto& icons = ::FlowUi::test::requireValue(app.icons()).get();
		if (::FlowUi::test::requireValue(icons.contains(standard_icons::kIncrementKey))) {
			incrementIcon = ::FlowUi::test::requireValue(icons.textureRef(standard_icons::kIncrementKey));
		}
		if (::FlowUi::test::requireValue(icons.contains(standard_icons::kDecrementKey))) {
			decrementIcon = ::FlowUi::test::requireValue(icons.textureRef(standard_icons::kDecrementKey));
		}
		if (::FlowUi::test::requireValue(icons.contains(standard_icons::kComboBoxOpenKey))) {
			comboOpenIcon = ::FlowUi::test::requireValue(icons.textureRef(standard_icons::kComboBoxOpenKey));
		}
		if (::FlowUi::test::requireValue(icons.contains(standard_icons::kComboBoxClosedKey))) {
			comboClosedIcon = ::FlowUi::test::requireValue(icons.textureRef(standard_icons::kComboBoxClosedKey));
		}
#else
		(void)app;
#endif
	}
};

constexpr auto kIncrement = UiAction(
	"fsel.demo.increment",
	[](uint64_t& value) { ++value; });
constexpr auto kToggle = UiAction(
	"fsel.demo.toggle",
	[](bool& value) { value = !value; });
constexpr auto kSelect = UiAction(
	"fsel.demo.select",
	[](bool& value) { value = true; });
constexpr auto kClear = UiAction(
	"fsel.demo.clear",
	[](bool& value) { value = false; });
constexpr auto kReset = UiAction(
	"fsel.demo.reset",
	[](DemoState& state) { state = DemoState{}; });
constexpr auto kShowGallery = UiAction(
	"fsel.demo.show-gallery",
	[](DemoState& state) { state.page = DemoPage::Gallery; });
constexpr auto kShowWritingStudio = UiAction(
	"fsel.demo.show-writing-studio",
	[](DemoState& state) { state.page = DemoPage::WritingStudio; });

struct DemoActions {
	ActionCall activateButton{};
	ActionCall selectSurface{};
	ActionCall clearSurface{};
	ActionCall toggleCheckbox{};
	ActionCall toggleSwitch{};
	ActionCall sliderBegin{};
	ActionCall sliderChange{};
	ActionCall sliderCommit{};
	ActionCall quickNoteChange{};
	ActionCall quickNoteCommit{};
	ActionCall quickNoteSubmit{};
	ActionCall documentChange{};
	ActionCall documentCommit{};
	ActionCall documentFocus{};
	ActionCall undoRequested{};
	ActionCall redoRequested{};
	ActionCall toggleEditorWrap{};
	ActionCall showGallery{};
	ActionCall showWritingStudio{};
	ActionCall openAnchoredPopup{};
	ActionCall closeAnchoredPopup{};
	ActionCall openPointerPopup{};
	ActionCall closePointerPopup{};
	ActionCall openHeadsUpPopup{};
	ActionCall closeHeadsUpPopup{};
	ActionCall comboChanged{};
	ActionCall reset{};
};

DemoActions makeActions(UiManager& ui, DemoState& state) {
	auto& actions = ui.actions().uiActions();
	return {
		.activateButton =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kIncrement, state.buttonActivations))},
		.selectSurface =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kSelect, state.surfaceSelected))},
		.clearSurface =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kClear, state.surfaceSelected))},
		.toggleCheckbox =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kToggle, state.checkboxChecked))},
		.toggleSwitch = ActionCall{FlowUi::ValueOrThrow(actions.make(kToggle, state.switchOn))},
		.sliderBegin =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kIncrement, state.sliderBegins))},
		.sliderChange =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kIncrement, state.sliderChanges))},
		.sliderCommit =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kIncrement, state.sliderCommits))},
		.quickNoteChange =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kIncrement, state.quickNoteChanges))},
		.quickNoteCommit =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kIncrement, state.quickNoteCommits))},
		.quickNoteSubmit =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kIncrement, state.quickNoteSubmits))},
		.documentChange =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kIncrement, state.documentChanges))},
		.documentCommit =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kIncrement, state.documentCommits))},
		.documentFocus =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kIncrement, state.documentFocuses))},
		.undoRequested =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kIncrement, state.undoRequests))},
		.redoRequested =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kIncrement, state.redoRequests))},
		.toggleEditorWrap =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kToggle, state.editorSoftWrap))},
		.showGallery = ActionCall{FlowUi::ValueOrThrow(actions.make(kShowGallery, state))},
		.showWritingStudio =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kShowWritingStudio, state))},
		.openAnchoredPopup =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kSelect, state.anchoredPopupOpen))},
		.closeAnchoredPopup =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kClear, state.anchoredPopupOpen))},
		.openPointerPopup =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kSelect, state.pointerPopupOpen))},
		.closePointerPopup =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kClear, state.pointerPopupOpen))},
		.openHeadsUpPopup =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kSelect, state.headsUpPopupOpen))},
		.closeHeadsUpPopup =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kClear, state.headsUpPopupOpen))},
		.comboChanged =
			ActionCall{FlowUi::ValueOrThrow(actions.make(kIncrement, state.comboChanges))},
		.reset = ActionCall{FlowUi::ValueOrThrow(actions.make(kReset, state))},
	};
}

Clay_TextElementConfig textStyle(
	UiManager& ui,
	uint16_t size,
	Clay_Color color,
	uint32_t weight = 400,
	Clay_TextElementConfigWrapMode wrap = CLAY_TEXT_WRAP_WORDS) {
	Clay_TextElementConfig style{};
	style.textColor = color;
	style.fontId = ui.resolveFont(0, weight, FontStyle::Normal);
	style.fontSize = size;
	style.wrapMode = wrap;
	style.textAlignment = CLAY_TEXT_ALIGN_LEFT;
	return style;
}

const Clay_Color kText = Flow_Color("#eef4ffff");
const Clay_Color kMuted = Flow_Color("#91a0b8ff");
const Clay_Color kAccent = Flow_Color("#70d6ffff");
const Clay_Color kWarm = Flow_Color("#ffb86cff");
const Clay_Color kCard = Flow_Color("#151d2aff");
const Clay_Color kCardBorder = Flow_Color("#2d3a50ff");

void drawText(
	UiManager& ui,
	std::string_view text,
	const Clay_TextElementConfig& style) {
	CLAY_TEXT(ui.toClayString(text), CLAY_TEXT_CONFIG(style));
}

std::string decimal(double value, int precision = 2) {
	std::ostringstream stream;
	stream << std::fixed << std::setprecision(precision) << value;
	return stream.str();
}

size_t lineCount(std::string_view text) {
	return 1u + static_cast<size_t>(std::ranges::count(text, '\n'));
}

BoxParameters cardParameters() {
	return {
		.sizing = {
			.width = CLAY_SIZING_GROW(0),
			.height = CLAY_SIZING_FIT(0),
		},
		.padding = CLAY_PADDING_ALL(16),
		.childGap = 10,
		.childAlignment = {
			.x = CLAY_ALIGN_X_LEFT,
			.y = CLAY_ALIGN_Y_TOP,
		},
		.layoutDirection = CLAY_TOP_TO_BOTTOM,
		.backgroundColor = kCard,
		.borderColor = kCardBorder,
		.cornerRadius = CLAY_CORNER_RADIUS(10),
		.borderWidth = Clay_BorderWidth{1, 1, 1, 1, 0},
	};
}

Clay_ElementDeclaration row(float gap = 10.0f) {
	Clay_ElementDeclaration declaration{};
	declaration.layout.sizing = {
		.width = CLAY_SIZING_GROW(0),
		.height = CLAY_SIZING_FIT(0),
	};
	declaration.layout.childGap = static_cast<uint16_t>(gap);
	declaration.layout.childAlignment = {
		.x = CLAY_ALIGN_X_LEFT,
		.y = CLAY_ALIGN_Y_CENTER,
	};
	declaration.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
	return declaration;
}

Clay_ElementDeclaration badge(Clay_Color color) {
	Clay_ElementDeclaration declaration{};
	declaration.layout.sizing = {
		.width = CLAY_SIZING_FIT(0),
		.height = CLAY_SIZING_FIT(0),
	};
	declaration.layout.padding = {
		.left = 8,
		.right = 8,
		.top = 4,
		.bottom = 4,
	};
	declaration.backgroundColor = color;
	declaration.cornerRadius = CLAY_CORNER_RADIUS(999);
	return declaration;
}

void drawCardHeading(UiManager& ui, std::string_view title, std::string_view detail) {
	drawText(ui, title, textStyle(ui, 17, kText, 650));
	drawText(ui, detail, textStyle(ui, 12, kMuted));
}

void drawButtonsCard(UiManager& ui, const DemoState& state, const DemoActions& actions) {
	ui.createElement(kBox, "buttons")
		.setParameters(cardParameters())
		.construct();
	drawCardHeading(
		ui,
		"Button",
		"One control supports a built label or caller-authored constructed children.");

	CLAY(ui.toClaySID("demo/buttons/row"), row()) {
		ui.createElement(FlowUi::FSEL::kButton, "built")
			.setParameters(FlowUi::FSEL::ButtonParameters{
				.onActivate = actions.activateButton,
				.text = "Built button",
				.contentMode = ButtonContentMode::TextOnly,})
			.draw();

		ui.createElement(FlowUi::FSEL::kButton, "constructed")
			.setParameters(FlowUi::FSEL::ButtonParameters{
				.onActivate = actions.activateButton,
				.contentMode = ButtonContentMode::None,
				.contentGap = 8,})
			.construct();
		drawText(ui, "Constructed", textStyle(ui, 14, kText, 550, CLAY_TEXT_WRAP_NONE));
		CLAY(ui.toClaySID("demo/buttons/custom-badge"), badge(Flow_Color("#163c4aff"))) {
			drawText(ui, "USER CHILD", textStyle(ui, 10, kAccent, 700, CLAY_TEXT_WRAP_NONE));
		}
		ui.drawConstructed();
	}

	CLAY(ui.toClaySID("demo/buttons/status"), row()) {
		drawText(
			ui,
			"Activations: " + std::to_string(state.buttonActivations),
			textStyle(ui, 13, kWarm, 600, CLAY_TEXT_WRAP_NONE));
		ui.createElement(FlowUi::FSEL::kButton, "disabled")
			.setParameters(FlowUi::FSEL::ButtonParameters{
				.onActivate = actions.activateButton,
				.text = "Disabled",
				.contentMode = ButtonContentMode::TextOnly,
				.padding = Clay_Padding{8, 8, 5, 5},
				.enabled = false,
			})
			.draw();
	}
	ui.drawConstructed();
}

void drawSelectableCard(
	UiManager& ui,
	const DemoState& state,
	const DemoActions& actions) {
	ui.createElement(kBox, "selectable")
		.setParameters(cardParameters())
		.construct();
	drawCardHeading(
		ui,
		"SelectableSurface",
		"A controlled, construct-only surface. It reports selection once and then becomes selected.");

	ui.createElement(kSelectableSurface, "surface")
		.setParameters(SelectableSurfaceParameters{
			.onSelected = actions.selectSurface,
			.style = SelectableSurfaceStyle{
				.sizing = {
					.width = CLAY_SIZING_GROW(0),
					.height = CLAY_SIZING_FIT(0),
				},
			},
			.selected = state.surfaceSelected,})
		.construct();
	drawText(
		ui,
		state.surfaceSelected ? "Selected surface" : "Select this surface",
		textStyle(ui, 14, kText, 550));
	ui.createElement(kSpacer, "spacer")
		.setParameters(SpacerParameters{
			.sizing = {
				.width = CLAY_SIZING_GROW(0),
				.height = CLAY_SIZING_FIXED(1),
			},
		})
		.draw();
	CLAY(ui.toClaySID("demo/selectable/state"), badge(
		state.surfaceSelected
			? Flow_Color("#16452fff")
			: Flow_Color("#3a3047ff"))) {
		drawText(
			ui,
			state.surfaceSelected ? "SELECTED" : "READY",
			textStyle(ui, 10, state.surfaceSelected ? kAccent : kWarm, 700));
	}
	ui.drawConstructed();

	ui.createElement(FlowUi::FSEL::kButton, "clear")
		.setParameters(FlowUi::FSEL::ButtonParameters{
			.onActivate = actions.clearSurface,
			.text = "Clear external selection",
			.contentMode = ButtonContentMode::TextOnly,
			.padding = Clay_Padding{8, 8, 5, 5},
			.enabled = state.surfaceSelected,})
		.draw();
	ui.drawConstructed();
}

void drawRadioOption(
	UiManager& ui,
	DemoState& state,
	uint64_t value,
	std::string_view label) {
	ui.createElement(kRadioChoice, Indexed("option", value))
		.setParameters(RadioChoiceParameters{
			.choiceValue = value,
			.selectedValue = &state.selectedTool,
			.style = SelectableSurfaceStyle{
				.padding = Clay_Padding{12, 12, 8, 8},
			},
		})
		.construct();
	drawText(ui, label, textStyle(ui, 13, kText, 550, CLAY_TEXT_WRAP_NONE));
	ui.drawConstructed();
}

void drawRadioCard(UiManager& ui, DemoState& state) {
	ui.createElement(kBox, "radio")
		.setParameters(cardParameters())
		.construct();
	drawCardHeading(
		ui,
		"RadioChoice",
		"Each option is one constructed element. All three borrow the same selected value.");
	CLAY(ui.toClaySID("demo/radio/options"), row(8)) {
		drawRadioOption(ui, state, 1, "Move");
		drawRadioOption(ui, state, 2, "Paint");
		drawRadioOption(ui, state, 3, "Crop");
	}
	const std::string_view selected = state.selectedTool == 1
		? "Move"
		: state.selectedTool == 2 ? "Paint" : "Crop";
	drawText(
		ui,
		std::string("Shared selected value: ") + std::string(selected),
		textStyle(ui, 12, kAccent, 600));
	ui.drawConstructed();
}

void drawTextInputCard(
	UiManager& ui,
	DemoState& state,
	const DemoActions& actions) {
	ui.createElement(kBox, "text")
		.setParameters(cardParameters())
		.construct();
	drawCardHeading(
		ui,
		"TextInput",
		"Single-line editing with live binding. Press Enter to submit and release focus.");

	ui.createElement(kTextInput, "input")
		.setParameters(TextInputParameters{
			.actions = TextFieldActions{
				.onChanged = actions.quickNoteChange,
				.onCommit = actions.quickNoteCommit,
				.onSubmit = actions.quickNoteSubmit,
			},
			.caret = TextFieldCaretOverrides{
				.shape = InputCaretShape::Underline,
				.thicknessPx = 2.0f,
				.blockWidthPx = 9.0f,
				.color = kWarm,
				.selectionBoxColor = Flow_Color("#247ba066"),
				.blinkPeriodSeconds = 0.9,
			},
			.placeholder = "Type a short note…",
			.value = &state.quickNote,
			.focusedOverrides = TextFieldStateOverrides{
				.borderColor = kAccent,
			},
			.sizing = Clay_Sizing{
				.width = CLAY_SIZING_GROW(0),
				.height = CLAY_SIZING_FIXED(38),
			},
			.syncPolicy = TextFieldSyncPolicy::Live,})
		.draw();

	drawText(
		ui,
		"change " + std::to_string(state.quickNoteChanges) +
			"  ·  commit " + std::to_string(state.quickNoteCommits) +
			"  ·  submit " + std::to_string(state.quickNoteSubmits),
		textStyle(ui, 11, kMuted, 550, CLAY_TEXT_WRAP_NONE));
	ui.drawConstructed();
}

void drawNumberInputCard(UiManager& ui, DemoState& state) {
	ui.createElement(kBox, "numbers")
		.setParameters(cardParameters())
		.construct();
	drawCardHeading(
		ui,
		"NumberInput",
		"Native int, uint, and float bindings with soft bounds and optional step controls.");

	CLAY(ui.toClaySID("demo/number-input/retry"), row(12)) {
		drawText(ui, "Retries", textStyle(ui, 12, kMuted, 550, CLAY_TEXT_WRAP_NONE));
		ui.createElement(kNumberInputInt, "retries")
			.setParameters(NumberInputParameters<int>{
				.value = &state.retryCount,
				.sizing = Clay_Sizing{
					.width = CLAY_SIZING_FIXED(150),
					.height = CLAY_SIZING_FIXED(36),
				},
				.minimum = 0,
				.maximum = 20,
				.step = 1,
				.stepButtons = NumberInputStepButtons::TrailingVertical,})
			.draw();
	}

	CLAY(ui.toClaySID("demo/number-input/batch"), row(12)) {
		drawText(ui, "Batch", textStyle(ui, 12, kMuted, 550, CLAY_TEXT_WRAP_NONE));
		ui.createElement(kNumberInputUInt, "batch")
			.setParameters(NumberInputParameters<unsigned int>{
				.value = &state.batchSize,
				.sizing = Clay_Sizing{
					.width = CLAY_SIZING_FIXED(150),
					.height = CLAY_SIZING_FIXED(36),
				},
				.minimum = 1u,
				.maximum = 128u,
				.step = 4u,
				.stepButtons = NumberInputStepButtons::TrailingHorizontal,
			})
			.draw();
	}

	CLAY(ui.toClaySID("demo/number-input/exposure"), row(12)) {
		drawText(ui, "Exposure", textStyle(ui, 12, kMuted, 550, CLAY_TEXT_WRAP_NONE));
		ui.createElement(kNumberInputFloat, "exposure")
			.setParameters(NumberInputParameters<float>{
				.value = &state.exposure,
				.sizing = Clay_Sizing{
					.width = CLAY_SIZING_FIXED(150),
					.height = CLAY_SIZING_FIXED(36),
				},
				.format = NumericFormatOptions{
					.notation = NumericFloatNotation::Fixed,
					.precision = 2,
				},
				.minimum = -2.0f,
				.maximum = 2.0f,
				.step = 0.1f,
				.stepButtons = NumberInputStepButtons::None,})
			.draw();
	}

	ui.drawConstructed();
}

void drawDragValueCard(UiManager& ui, DemoState& state) {
	ui.createElement(kBox, "drag-values")
		.setParameters(cardParameters())
		.construct();
	drawCardHeading(
		ui,
		"DragValue",
		"Drag horizontally to scrub. A short click enters native numeric text editing.");

	CLAY(ui.toClaySID("demo/drag-value/retry"), row(12)) {
		drawText(ui, "Retries", textStyle(ui, 12, kMuted, 550, CLAY_TEXT_WRAP_NONE));
		ui.createElement(kDragValueInt, "retries")
			.setParameters(DragValueParameters<int>{
				.value = &state.retryCount,
				.sizing = Clay_Sizing{
					.width = CLAY_SIZING_FIXED(150),
					.height = CLAY_SIZING_FIXED(36),
				},
				.minimum = 0,
				.maximum = 20,
				.step = 1,
				.pixelsPerStep = 6.0f,})
			.draw();
	}

	CLAY(ui.toClaySID("demo/drag-value/exposure"), row(12)) {
		drawText(ui, "Exposure", textStyle(ui, 12, kMuted, 550, CLAY_TEXT_WRAP_NONE));
		ui.createElement(kDragValueFloat, "exposure")
			.setParameters(DragValueParameters<float>{
				.value = &state.exposure,
				.sizing = Clay_Sizing{
					.width = CLAY_SIZING_FIXED(150),
					.height = CLAY_SIZING_FIXED(36),
				},
				.format = NumericFormatOptions{
					.notation = NumericFloatNotation::Fixed,
					.precision = 2,
				},
				.minimum = -2.0f,
				.maximum = 2.0f,
				.step = 0.05f,
				.pixelsPerStep = 3.0f,})
			.draw();
	}

	CLAY(ui.toClaySID("demo/drag-value/batch"), row(12)) {
		drawText(ui, "Drag only", textStyle(ui, 12, kMuted, 550, CLAY_TEXT_WRAP_NONE));
		ui.createElement(kDragValueUInt, "batch")
			.setParameters(DragValueParameters<unsigned int>{
				.value = &state.batchSize,
				.sizing = Clay_Sizing{
					.width = CLAY_SIZING_FIXED(150),
					.height = CLAY_SIZING_FIXED(36),
				},
				.minimum = 1u,
				.maximum = 128u,
				.step = 4u,
				.allowTextEntry = false,})
			.draw();
	}

	ui.drawConstructed();
}

void drawBooleanCard(
	UiManager& ui,
	const DemoState& state,
	const DemoActions& actions) {
	ui.createElement(kBox, "booleans")
		.setParameters(cardParameters())
		.construct();
	drawCardHeading(
		ui,
		"Checkbox + Switch",
		"Both are controlled booleans: parameters show the value; actions mutate application state.");

	CLAY(ui.toClaySID("demo/booleans/checkbox"), row(12)) {
		ui.createElement(kCheckbox, "checkbox")
			.setParameters(CheckboxParameters{
				.onToggle = actions.toggleCheckbox,
				.isChecked = state.checkboxChecked,})
			.draw();
		drawText(
			ui,
			state.checkboxChecked ? "Checkbox is checked" : "Checkbox is unchecked",
			textStyle(ui, 14, kText, 500));
	}

	CLAY(ui.toClaySID("demo/booleans/switch"), row(12)) {
		ui.createElement(kSwitch, "switch")
			.setParameters(SwitchParameters{
				.isOn = state.switchOn,
				.onToggle = actions.toggleSwitch,
				.roundness = 1.0f,
			})
			.draw();
		drawText(
			ui,
			state.switchOn ? "Switch is on" : "Switch is off",
			textStyle(ui, 14, kText, 500));
	}
	ui.drawConstructed();
}

void drawSlidersCard(
	UiManager& ui,
	DemoState& state,
	const DemoActions& actions) {
	ui.createElement(kBox, "sliders")
		.setParameters(cardParameters())
		.construct();
	drawCardHeading(
		ui,
		"Slider",
		"The full root is draggable. Values stay application-owned and can snap to an interval.");

	CLAY(ui.toClaySID("demo/sliders/volume-row"), row(14)) {
		drawText(ui, "Volume", textStyle(ui, 13, kText, 550, CLAY_TEXT_WRAP_NONE));
		ui.createElement(kSlider, "volume")
			.setParameters(SliderParameters{
				.onBegin = actions.sliderBegin,
				.onChanged = actions.sliderChange,
				.onCommit = actions.sliderCommit,
				.roundingStep = 0.01,
				.value = &state.volume,
				.minimum = 0.0,
				.maximum = 1.0,
				.length = 260.0f,})
			.draw();
		drawText(
			ui,
			decimal(state.volume),
			textStyle(ui, 13, kAccent, 700, CLAY_TEXT_WRAP_NONE));
	}

	CLAY(ui.toClaySID("demo/sliders/variants"), row(18)) {
		Clay_ElementDeclaration verticalGroup{};
		verticalGroup.layout.sizing = {
			.width = CLAY_SIZING_FIXED(105),
			.height = CLAY_SIZING_FIT(0),
		};
		verticalGroup.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
		verticalGroup.layout.childGap = 6;
		verticalGroup.layout.childAlignment = {
			.x = CLAY_ALIGN_X_CENTER,
			.y = CLAY_ALIGN_Y_TOP,
		};
		CLAY(ui.toClaySID("demo/sliders/vertical"), verticalGroup) {
			drawText(ui, "100", textStyle(ui, 11, kMuted, 500));
			ui.createElement(kSlider, "temperature")
				.setParameters(SliderParameters{
					.roundingStep = 1.0,
					.value = &state.temperature,
					.minimum = 0.0,
					.maximum = 100.0,
					.idleOverrides = SliderStateOverrides{
						.fillColor = kWarm,
					},
					.length = 112.0f,
					.axis = SliderAxis::Vertical,})
				.draw();
			drawText(ui, "0", textStyle(ui, 11, kMuted, 500));
		}

		Clay_ElementDeclaration invisibleGroup{};
		invisibleGroup.layout.sizing = {
			.width = CLAY_SIZING_GROW(0),
			.height = CLAY_SIZING_FIT(0),
		};
		invisibleGroup.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
		invisibleGroup.layout.childGap = 8;
		CLAY(ui.toClaySID("demo/sliders/invisible-group"), invisibleGroup) {
			drawText(
				ui,
				"Invisible mode",
				textStyle(ui, 13, kText, 600));
			drawText(
				ui,
				"Drag anywhere inside the outlined lane. The Slider emits no track, fill, or thumb.",
				textStyle(ui, 11, kMuted));

			Clay_ElementDeclaration invisibleLane{};
			invisibleLane.layout.sizing = {
				.width = CLAY_SIZING_FIT(0),
				.height = CLAY_SIZING_FIT(0),
			};
			invisibleLane.layout.padding = CLAY_PADDING_ALL(4);
			invisibleLane.backgroundColor = Flow_Color("#101722ff");
			invisibleLane.cornerRadius = CLAY_CORNER_RADIUS(6);
			invisibleLane.border = {
				.color = Flow_Color("#3a4b66ff"),
				.width = {1, 1, 1, 1, 0},
			};
			CLAY(ui.toClaySID("demo/sliders/invisible-lane"), invisibleLane) {
				ui.createElement(kSlider, "invisible")
					.setParameters(SliderParameters{
						.roundingStep = 0.05,
						.value = &state.invisibleValue,
						.minimum = -1.0,
						.maximum = 1.0,
						.length = 245.0f,
						.hitThickness = 28.0f,
						.pressBehavior = SliderPressBehavior::DragFromCurrent,
						.visualParts = SliderVisualParts::None,})
					.draw();
			}
			drawText(
				ui,
				"Invisible value: " + decimal(state.invisibleValue),
				textStyle(ui, 12, kAccent, 650));
		}
	}

	drawText(
		ui,
		"Drag lifecycle — begin " + std::to_string(state.sliderBegins) +
			"  change " + std::to_string(state.sliderChanges) +
			"  commit " + std::to_string(state.sliderCommits),
		textStyle(ui, 11, kMuted, 500));
	ui.drawConstructed();
}

void drawProgressBarsCard(UiManager& ui, const DemoState& state) {
	ui.createElement(kBox, "progress")
		.setParameters(cardParameters())
		.construct();
	drawCardHeading(
		ui,
		"ProgressBar",
		"A stateless display of the value snapshot supplied for this frame.");

	CLAY(ui.toClaySID("demo/progress/horizontal-row"), row(14)) {
		drawText(ui, "Volume", textStyle(ui, 13, kText, 550, CLAY_TEXT_WRAP_NONE));
		ui.createElement(kProgressBar, "volume")
			.setParameters(ProgressBarParameters{
				.value = state.volume,
				.sizing = Clay_Sizing{
					.width = CLAY_SIZING_GROW(0),
					.height = CLAY_SIZING_FIXED(14),
				},
				.baseColor = Flow_Color("#101722ff"),
				.borderColor = Flow_Color("#3a4b66ff"),
				.fillColor = kAccent,
			})
			.draw();
		drawText(
			ui,
			decimal(state.volume * 100.0, 0) + "%",
			textStyle(ui, 12, kAccent, 650, CLAY_TEXT_WRAP_NONE));
	}

	CLAY(ui.toClaySID("demo/progress/vertical-row"), row(14)) {
		drawText(
			ui,
			"Temperature",
			textStyle(ui, 13, kText, 550, CLAY_TEXT_WRAP_NONE));
		ui.createElement(kProgressBar, "temperature")
			.setParameters(ProgressBarParameters{
				.axis = ProgressBarAxis::Vertical,
				.value = state.temperature,
				.minimum = 0.0,
				.maximum = 100.0,
				.sizing = Clay_Sizing{
					.width = CLAY_SIZING_FIXED(14),
					.height = CLAY_SIZING_FIXED(64),
				},
				.fillColor = kWarm,
			})
			.draw();
		drawText(
			ui,
			decimal(state.temperature, 0),
			textStyle(ui, 12, kWarm, 650, CLAY_TEXT_WRAP_NONE));
	}
	ui.drawConstructed();
}

void drawLayoutCard(UiManager& ui, const DemoState& state) {
	ui.createElement(kBox, "layout")
		.setParameters(cardParameters())
		.construct();
	drawCardHeading(
		ui,
		"Box + Spacer + SplitterHandle",
		"Every card is an FSEL Box. The header Spacer pushes its badge right, and the center handle authors this pane width.");
	drawText(
		ui,
		"Left pane extent: " + std::to_string(static_cast<int>(state.leftPaneWidth)) + " px",
		textStyle(ui, 14, kWarm, 650));
	ui.drawConstructed();
}

void drawPopupSurfaceCard(
	UiManager& ui,
	const DemoState& state,
	const DemoActions& actions) {
	ui.createElement(kBox, "popups")
		.setParameters(cardParameters())
		.construct();
	drawCardHeading(
		ui,
		"PopupSurface",
		"The same construct-only surface can anchor to an element, snapshot the pointer, or attach to the viewport.");

	CLAY(ui.toClaySID("demo/popup/anchor-row"), row(10)) {
		ui.createElement(FlowUi::FSEL::kButton, "anchor-trigger")
			.withID(kAnchoredPopupTriggerId)
			.setParameters(FlowUi::FSEL::ButtonParameters{
				.onActivate = actions.openAnchoredPopup,
				.text = "Anchored dropdown",
				.contentMode = ButtonContentMode::TextOnly,
				.enabled = true,})
			.draw();

		if (state.anchoredPopupOpen) {
			ui.createElement(kPopupSurface, "anchor")
				.withID(kAnchoredPopupSurfaceId)
				.setParameters(PopupSurfaceParameters{
					.popupRequest = PopupRequest{
						.anchor = PopupAnchor::element(kAnchoredPopupTriggerId),
						.placement = PopupPlacement{
							.anchorPoint = PopupAttachmentPoint::BottomLeft,
							.popupPoint = PopupAttachmentPoint::TopLeft,
							.offset = Clay_Vector2{0.0f, 8.0f},
						},
					},
					.onDismissed = actions.closeAnchoredPopup,
					.sizing = Clay_Sizing{
						.width = CLAY_SIZING_FIXED(250),
						.height = CLAY_SIZING_FIXED(72),
					},
				})
				.construct();
			drawText(
				ui,
				"Anchored surfaces work well for dropdowns and compact inspectors.",
				textStyle(ui, 13, kText));
			ui.drawConstructed();
		}
	}

	CLAY(ui.toClaySID("demo/popup/free-row"), row(10)) {
		ui.createElement(FlowUi::FSEL::kButton, "pointer-trigger")
			.setParameters(FlowUi::FSEL::ButtonParameters{
				.onActivate = actions.openPointerPopup,
				.text = "Pointer popup",
				.contentMode = ButtonContentMode::TextOnly,
				.enabled = !state.pointerPopupOpen,})
			.draw();

		if (state.pointerPopupOpen) {
			ui.createElement(kPopupSurface, "pointer")
				.withID(kPointerPopupSurfaceId)
				.setParameters(PopupSurfaceParameters{
					.popupRequest = PopupRequest{
						.anchor = PopupAnchor::pointerSnapshot(),
						.placement = PopupPlacement{
							.anchorPoint = PopupAttachmentPoint::TopLeft,
							.popupPoint = PopupAttachmentPoint::TopLeft,
							.offset = Clay_Vector2{12.0f, 12.0f},
						},
						.expectedSize = Clay_Dimensions{230.0f, 64.0f},
					},
					.onDismissed = actions.closePointerPopup,
					.sizing = Clay_Sizing{
						.width = CLAY_SIZING_FIXED(230),
						.height = CLAY_SIZING_FIXED(64),
					},
					.backgroundColor = Flow_Color("#173342ff"),
					.borderColor = Flow_Color("#2d7894ff"),
				})
				.construct();
			drawText(ui, "The opening pointer position is captured once.", textStyle(ui, 13, kAccent));
			ui.drawConstructed();
		}

		ui.createElement(FlowUi::FSEL::kButton, "notice-trigger")
			.setParameters(FlowUi::FSEL::ButtonParameters{
				.onActivate = actions.openHeadsUpPopup,
				.text = "Heads-up notice",
				.contentMode = ButtonContentMode::TextOnly,
				.enabled = !state.headsUpPopupOpen,})
			.draw();

		if (state.headsUpPopupOpen) {
			ui.createElement(kPopupSurface, "notice")
				.withID(kHeadsUpPopupSurfaceId)
				.setParameters(PopupSurfaceParameters{
					.popupRequest = PopupRequest{
						.anchor = PopupAnchor::viewport(),
						.placement = PopupPlacement{
							.anchorPoint = PopupAttachmentPoint::TopMiddle,
							.popupPoint = PopupAttachmentPoint::TopMiddle,
							.offset = Clay_Vector2{0.0f, 24.0f},
						},
						.expectedSize = Clay_Dimensions{340.0f, 66.0f},
						.layer = PopupLayer::WarningPopup,
						.outsidePress = PopupOutsidePressPolicy::DismissAndConsume,
					},
					.onDismissed = actions.closeHeadsUpPopup,
					.sizing = Clay_Sizing{
						.width = CLAY_SIZING_FIXED(340),
						.height = CLAY_SIZING_FIXED(66),
					},
					.backgroundColor = Flow_Color("#46351bff"),
					.borderColor = kWarm,
				})
				.construct();
			drawText(ui, "Viewport-relative warning popup · click outside or press Escape.", textStyle(ui, 13, kWarm, 650));
			ui.drawConstructed();
		}
	}

	ui.createElement(kBox, "hover-area")
		.withID(kHoverPopupAreaId)
		.setParameters(BoxParameters{
			.sizing = {
				.width = CLAY_SIZING_GROW(0),
				.height = CLAY_SIZING_FIXED(54),
			},
			.padding = CLAY_PADDING_ALL(10),
			.childAlignment = {.x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER},
			.backgroundColor = Flow_Color("#101f2dff"),
			.borderColor = Flow_Color("#2d7894ff"),
			.cornerRadius = CLAY_CORNER_RADIUS(7),
			.borderWidth = Clay_BorderWidth{1, 1, 1, 1, 0},
		})
		.construct();
	drawText(ui, "Hover here · this popup follows the pointer", textStyle(ui, 12, kAccent, 600));
	ui.drawConstructed();

	if (ui.getPreviousFramesInteraction().isHovered(kHoverPopupAreaId)) {
		ui.createElement(kPopupSurface, "hover-follow")
			.withID(kHoverPopupSurfaceId)
			.setParameters(PopupSurfaceParameters{
				.popupRequest = PopupRequest{
					.anchor = PopupAnchor::pointerFollow(),
					.placement = PopupPlacement{
						.anchorPoint = PopupAttachmentPoint::TopLeft,
						.popupPoint = PopupAttachmentPoint::TopLeft,
						.offset = Clay_Vector2{14.0f, 14.0f},
					},
					.expectedSize = Clay_Dimensions{220.0f, 52.0f},
					.pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH,
					.outsidePress = PopupOutsidePressPolicy::Ignore,
					.dismissOnEscape = false,
				},
				.sizing = Clay_Sizing{
					.width = CLAY_SIZING_FIXED(220),
					.height = CLAY_SIZING_FIXED(52),
				},
				.backgroundColor = Flow_Color("#173342ff"),
				.borderColor = kAccent,
			})
			.construct();
		drawText(ui, "PointerFollow updates every frame.", textStyle(ui, 12, kText));
		ui.drawConstructed();
	}
	ui.drawConstructed();
}

void drawComboBoxCard(UiManager& ui, DemoState& state, const DemoActions& actions) {
	static constexpr ComboBoxOption kOptions[] = {
		{.value = 1, .text = "Design"},
		{.value = 2, .text = "Implementation"},
		{.value = 3, .text = "Verification"},
		{.value = 4, .text = "Documentation"},
		{.value = 5, .text = "Release"},
		{.value = 6, .text = "Archived", .enabled = false},
		{.value = 7, .text = "Long option list"},
		{.value = 8, .text = "Scrollable menu"},
		{.value = 9, .text = "Final review"},
	};

	ui.createElement(kBox, "combo")
		.setParameters(cardParameters())
		.construct();
	drawCardHeading(
		ui,
		"ComboBox",
		"The standard element owns the common text/icon option contract; arbitrary option rows remain a custom composition.");
	ui.createElement(kComboBox, "workflow")
		.setParameters(ComboBoxParameters{
			.onChanged = actions.comboChanged,
			.options = kOptions,
			.selectedValue = &state.comboSelection,
			.popupMaxHeight = 154.0f,})
		.draw();
	drawText(
		ui,
		"Selected value " + std::to_string(state.comboSelection) +
			" · changes " + std::to_string(state.comboChanges),
		textStyle(ui, 11, kMuted, 500));
	ui.drawConstructed();
}

void drawHeader(
	UiManager& ui,
	const DemoState& state,
	const DemoActions& actions) {
	const bool isGallery = state.page == DemoPage::Gallery;
	Clay_ElementDeclaration header = row(14);
	header.layout.childAlignment.y = CLAY_ALIGN_Y_CENTER;
	CLAY(ui.toClaySID("demo/header"), header) {
		Clay_ElementDeclaration titleGroup{};
		titleGroup.layout.sizing = {
			.width = CLAY_SIZING_FIT(0),
			.height = CLAY_SIZING_FIT(0),
		};
		titleGroup.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
		titleGroup.layout.childGap = 3;
		CLAY(ui.toClaySID("demo/header/title"), titleGroup) {
			drawText(
				ui,
				isGallery ? "FSEL · Immediate Gallery" : "FSEL · Writing Studio",
				textStyle(ui, 27, kText, 700));
			drawText(
				ui,
				isGallery
					? "A live tour of the first Flow Standard Element Library primitives"
					: "A focused TextArea workspace built from the same small element catalogue",
				textStyle(ui, 12, kMuted));
		}

		ui.createElement(kSpacer, "spacer")
			.setParameters(SpacerParameters{
				.sizing = {
					.width = CLAY_SIZING_GROW(0),
					.height = CLAY_SIZING_FIXED(1),
				},
			})
			.draw();

		ui.createElement(FlowUi::FSEL::kButton, "navigate")
			.setParameters(FlowUi::FSEL::ButtonParameters{
				.onActivate = isGallery
					? actions.showWritingStudio
					: actions.showGallery,
				.text = isGallery ? "Open writing studio  →" : "←  Back to gallery",
				.idleOverrides = ButtonStateOverrides{
					.backgroundColor = Flow_Color("#163c4aff"),
					.labelColor = kAccent,
					.borderColor = Flow_Color("#2d7894ff"),
				},
				.contentMode = ButtonContentMode::TextOnly,
				.padding = Clay_Padding{11, 11, 6, 6},})
			.draw();

		CLAY(ui.toClaySID("demo/header/severity"), badge(Flow_Color("#183848ff"))) {
			drawText(
				ui,
				isGallery ? "GALLERY" : "EDITOR",
				textStyle(ui, 11, kAccent, 750, CLAY_TEXT_WRAP_NONE));
		}
		ui.createElement(FlowUi::FSEL::kButton, "reset")
			.setParameters(FlowUi::FSEL::ButtonParameters{
				.onActivate = actions.reset,
				.text = "Reset demo",
				.contentMode = ButtonContentMode::TextOnly,
				.padding = Clay_Padding{10, 10, 6, 6},
			})
			.draw();
	}
}

void drawGallery(
	UiManager& ui,
	DemoState& state,
	const DemoActions& actions,
	const DemoParameters& parameters) {
	ui.createElement(kBox, "gallery")
		.setParameters(BoxParameters{
			.sizing = {
				.width = CLAY_SIZING_GROW(0),
				.height = CLAY_SIZING_GROW(0),
			},
			.padding = parameters.galleryPadding,
			.childGap = parameters.pageGap,
			.childAlignment = {
				.x = CLAY_ALIGN_X_LEFT,
				.y = CLAY_ALIGN_Y_TOP,
			},
			.layoutDirection = CLAY_TOP_TO_BOTTOM,
			.clipConfig = Clay_ClipElementConfig{.vertical = true},
			.backgroundColor = parameters.backgroundColor,
		})
		.construct();

	drawHeader(ui, state, actions);

	Clay_ElementDeclaration panes{};
	panes.layout.sizing = {
		.width = CLAY_SIZING_GROW(0),
		.height = CLAY_SIZING_FIT(0),
	};
	panes.layout.childAlignment = {
		.x = CLAY_ALIGN_X_LEFT,
		.y = CLAY_ALIGN_Y_TOP,
	};
	panes.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
	CLAY(ui.toClaySID("demo/panes"), panes) {
		ui.createElement(kBox, "left")
			.setParameters(BoxParameters{
				.sizing = {
					.width = CLAY_SIZING_FIXED(state.leftPaneWidth),
					.height = CLAY_SIZING_FIT(0),
				},
				.padding = Clay_Padding{0, 10, 0, 0},
				.childGap = 12,
				.childAlignment = {
					.x = CLAY_ALIGN_X_LEFT,
					.y = CLAY_ALIGN_Y_TOP,
				},
				.layoutDirection = CLAY_TOP_TO_BOTTOM,
			})
			.construct();
		drawButtonsCard(ui, state, actions);
		drawPopupSurfaceCard(ui, state, actions);
		drawComboBoxCard(ui, state, actions);
		drawSelectableCard(ui, state, actions);
		drawRadioCard(ui, state);
		drawTextInputCard(ui, state, actions);
		drawNumberInputCard(ui, state);
		ui.drawConstructed();

		ui.createElement(kSplitterHandle, "splitter")
			.setParameters(SplitterHandleParameters{
				.axis = SplitterAxis::Horizontal,
				.position = SplitterPosition::Trailing,
				.targetExtent = &state.leftPaneWidth,
				.minExtent = 390.0f,
				.maxExtent = 610.0f,
				.thickness = 2.0f,
				.hitThickness = 12.0f,
				.backgroundColor = Flow_Color("#36506fff"),
				.hoverColor = Flow_Color("#70d6ff22"),
				.draggingColor = Flow_Color("#70d6ff38"),
				.cornerRadius = CLAY_CORNER_RADIUS(4),
			})
			.draw();

		ui.createElement(kBox, "right")
			.setParameters(BoxParameters{
				.sizing = {
					.width = CLAY_SIZING_GROW(0),
					.height = CLAY_SIZING_FIT(0),
				},
				.padding = Clay_Padding{10, 0, 0, 0},
				.childGap = 12,
				.childAlignment = {
					.x = CLAY_ALIGN_X_LEFT,
					.y = CLAY_ALIGN_Y_TOP,
				},
				.layoutDirection = CLAY_TOP_TO_BOTTOM,
			})
			.construct();
		drawBooleanCard(ui, state, actions);
		drawDragValueCard(ui, state);
		drawProgressBarsCard(ui, state);
		drawSlidersCard(ui, state, actions);
		drawLayoutCard(ui, state);
		ui.drawConstructed();
	}

	ui.drawConstructed();
}

void drawEditorSidebar(
	UiManager& ui,
	DemoState& state,
	const DemoActions& actions) {
	ui.createElement(kBox, "sidebar")
		.setParameters(BoxParameters{
			.sizing = {
				.width = CLAY_SIZING_FIXED(255),
				.height = CLAY_SIZING_GROW(0),
			},
			.padding = CLAY_PADDING_ALL(16),
			.childGap = 18,
			.childAlignment = {
				.x = CLAY_ALIGN_X_LEFT,
				.y = CLAY_ALIGN_Y_TOP,
			},
			.layoutDirection = CLAY_TOP_TO_BOTTOM,
			.backgroundColor = Flow_Color("#111925ff"),
			.borderColor = kCardBorder,
			.cornerRadius = CLAY_CORNER_RADIUS(12),
			.borderWidth = Clay_BorderWidth{1, 1, 1, 1, 0},
		})
		.construct();

	drawCardHeading(
		ui,
		"Editor guide",
		"The surrounding chrome is ordinary Box, Button, Switch, Spacer, and text composition.");

	CLAY(ui.toClaySID("demo/editor/wrap-row"), row(10)) {
		ui.createElement(kSwitch, "wrap")
			.setParameters(SwitchParameters{
				.isOn = state.editorSoftWrap,
				.onToggle = actions.toggleEditorWrap,
			})
			.draw();
		drawText(
			ui,
			state.editorSoftWrap ? "Soft wrap on" : "Soft wrap off",
			textStyle(ui, 13, kText, 600, CLAY_TEXT_WRAP_NONE));
	}

	CLAY(ui.toClaySID("demo/editor/model-badge"), badge(Flow_Color("#163c4aff"))) {
		drawText(ui, "LIVE STRING BINDING", textStyle(ui, 10, kAccent, 750));
	}
	drawText(
		ui,
		"The TextArea edits DemoState::document. FSEL synchronizes the application value from manager transactions.",
		textStyle(ui, 12, kMuted));

	drawText(ui, "Try these", textStyle(ui, 13, kText, 650));
	drawText(
		ui,
		"• click to place the caret\n• Shift + arrows to select\n• Ctrl/Cmd + A to select all\n• wheel over the editor to scroll",
		textStyle(ui, 11, kMuted));

	ui.createElement(kSpacer, "spacer")
		.setParameters(SpacerParameters{
			.sizing = {
				.width = CLAY_SIZING_GROW(0),
				.height = CLAY_SIZING_GROW(0),
			},
		})
		.draw();

	drawText(ui, "External history hooks", textStyle(ui, 13, kText, 650));
	drawText(
		ui,
		"Undo and redo remain application transactions. The demo counts requests without installing a document history.",
		textStyle(ui, 11, kMuted));
	CLAY(ui.toClaySID("demo/editor/history-counts"), row(8)) {
		CLAY(ui.toClaySID("demo/editor/undo-count"), badge(Flow_Color("#2b2340ff"))) {
			drawText(
				ui,
				"UNDO " + std::to_string(state.undoRequests),
				textStyle(ui, 10, kWarm, 700, CLAY_TEXT_WRAP_NONE));
		}
		CLAY(ui.toClaySID("demo/editor/redo-count"), badge(Flow_Color("#2b2340ff"))) {
			drawText(
				ui,
				"REDO " + std::to_string(state.redoRequests),
				textStyle(ui, 10, kWarm, 700, CLAY_TEXT_WRAP_NONE));
		}
	}

	ui.drawConstructed();
}

void drawDocumentEditor(
	UiManager& ui,
	DemoState& state,
	const DemoActions& actions) {
	ui.createElement(kBox, "document")
		.setParameters(BoxParameters{
			.sizing = {
				.width = CLAY_SIZING_GROW(0),
				.height = CLAY_SIZING_GROW(0),
			},
			.padding = CLAY_PADDING_ALL(18),
			.childGap = 12,
			.childAlignment = {
				.x = CLAY_ALIGN_X_LEFT,
				.y = CLAY_ALIGN_Y_TOP,
			},
			.layoutDirection = CLAY_TOP_TO_BOTTOM,
			.backgroundColor = kCard,
			.borderColor = kCardBorder,
			.cornerRadius = CLAY_CORNER_RADIUS(12),
			.borderWidth = Clay_BorderWidth{1, 1, 1, 1, 0},
		})
		.construct();

	Clay_ElementDeclaration titleRow = row(12);
	CLAY(ui.toClaySID("demo/editor/title-row"), titleRow) {
		ui.createElement(kTextInput, "title")
			.setParameters(TextInputParameters{
				.caret = TextFieldCaretOverrides{
					.color = kAccent,
				},
				.placeholder = "Untitled document",
				.value = &state.documentTitle,
				.idleOverrides = TextFieldStateOverrides{
					.backgroundColor = Flow_Color("#101722ff"),
					.borderColor = Flow_Color("#263750ff"),
				},
				.focusedOverrides = TextFieldStateOverrides{
					.backgroundColor = Flow_Color("#101722ff"),
					.borderColor = kAccent,
				},
				.sizing = Clay_Sizing{
					.width = CLAY_SIZING_GROW(0),
					.height = CLAY_SIZING_FIXED(40),
				},
				.syncPolicy = TextFieldSyncPolicy::OnCommit,
				.fontSize = 17,})
			.draw();
		CLAY(ui.toClaySID("demo/editor/live-badge"), badge(Flow_Color("#173c32ff"))) {
			drawText(ui, "LIVE", textStyle(ui, 10, kAccent, 750, CLAY_TEXT_WRAP_NONE));
		}
	}

	drawText(
		ui,
		"The title uses OnCommit synchronization; the document body below uses Live synchronization.",
		textStyle(ui, 11, kMuted));

	ui.createElement(kTextArea, "body")
		.setParameters(TextAreaParameters{
			.actions = TextFieldActions{
				.onChanged = actions.documentChange,
				.onCommit = actions.documentCommit,
				.onFocus = actions.documentFocus,
				.onUndoRequested = actions.undoRequested,
				.onRedoRequested = actions.redoRequested,
			},
			.caret = TextFieldCaretOverrides{
				.shape = InputCaretShape::Bar,
				.thicknessPx = 2.0f,
				.color = kAccent,
				.selectionBoxColor = Flow_Color("#247ba077"),
				.selectedTextColor = Flow_Color("#ffffffff"),
				.blinkPeriodSeconds = 1.1,
				.blinkVisibleSeconds = 0.62,
			},
			.placeholder = "Start writing here…",
			.value = &state.document,
			.idleOverrides = TextFieldStateOverrides{
				.backgroundColor = Flow_Color("#0e1520ff"),
				.borderColor = Flow_Color("#263750ff"),
			},
			.focusedOverrides = TextFieldStateOverrides{
				.backgroundColor = Flow_Color("#0e1520ff"),
				.borderColor = kAccent,
			},
			.sizing = Clay_Sizing{
				.width = CLAY_SIZING_GROW(0),
				.height = CLAY_SIZING_GROW(0),
			},
			.syncPolicy = TextFieldSyncPolicy::Live,
			.transactionDetail = TransactionReportDetail::Reversible,
			.padding = CLAY_PADDING_ALL(18),
			.fontSize = 15,
			.tabWidth = 4,
			.softWrap = state.editorSoftWrap,})
		.draw();

	CLAY(ui.toClaySID("demo/editor/status-row"), row(14)) {
		drawText(
			ui,
			std::to_string(lineCount(state.document)) + " lines  ·  " +
				std::to_string(state.document.size()) + " UTF-8 bytes",
			textStyle(ui, 11, kMuted, 550, CLAY_TEXT_WRAP_NONE));
		ui.createElement(kSpacer, "spacer")
			.setParameters(SpacerParameters{
				.sizing = {
					.width = CLAY_SIZING_GROW(0),
					.height = CLAY_SIZING_FIXED(1),
				},
			})
			.draw();
		drawText(
			ui,
			"focus " + std::to_string(state.documentFocuses) +
				"  ·  changes " + std::to_string(state.documentChanges) +
				"  ·  commits " + std::to_string(state.documentCommits),
			textStyle(ui, 11, kMuted, 550, CLAY_TEXT_WRAP_NONE));
	}

	ui.drawConstructed();
}

void drawWritingStudio(
	UiManager& ui,
	DemoState& state,
	const DemoActions& actions,
	const DemoParameters& parameters) {
	ui.createElement(kBox, "writing")
		.setParameters(BoxParameters{
			.sizing = {
				.width = CLAY_SIZING_GROW(0),
				.height = CLAY_SIZING_GROW(0),
			},
			.padding = parameters.writingPadding,
			.childGap = parameters.pageGap,
			.childAlignment = {
				.x = CLAY_ALIGN_X_LEFT,
				.y = CLAY_ALIGN_Y_TOP,
			},
			.layoutDirection = CLAY_TOP_TO_BOTTOM,
			.backgroundColor = parameters.backgroundColor,
		})
		.construct();

	drawHeader(ui, state, actions);

	Clay_ElementDeclaration workspace = row(16);
	workspace.layout.sizing.height = CLAY_SIZING_GROW(0);
	workspace.layout.childAlignment.y = CLAY_ALIGN_Y_TOP;
	CLAY(ui.toClaySID("demo/editor/workspace"), workspace) {
		drawEditorSidebar(ui, state, actions);
		drawDocumentEditor(ui, state, actions);
	}

	ui.drawConstructed();
}

struct Demo {
	using Parameters = DemoParameters;
	using State = DemoState;
	using Resources = DemoResources;
	using BuildContext = ElementBuildContext<Demo>;

	static constexpr FlowDefinitionID definitionId =
		DefinitionID("flowui.demo.root");
	static constexpr ElementStatePolicy statePolicy =
		ElementStatePolicy::windowLifetime();
	static constexpr std::string_view debugName = "Demo";

	static void buildElement(BuildContext& context) {
		auto& state = context.state();
		const DemoActions actions = makeActions(context.uiManager, state);
		static_cast<void>(context.resources());
		if (state.page == DemoPage::Gallery) {
			drawGallery(context.uiManager, state, actions, context.params);
		} else {
			drawWritingStudio(context.uiManager, state, actions, context.params);
		}
	}
};

inline constexpr Demo kDemo{};

#if FLOW_UI_DEV_MODE
FLOWUI_DEV_ENUM_SCHEMA(
	DemoPage,
	FLOWUI_DEV_ENUM_VALUE(DemoPage, DemoPage::Gallery),
	FLOWUI_DEV_ENUM_VALUE(DemoPage, DemoPage::WritingStudio))

FLOWUI_DEV_SCHEMA(
	DemoState,
	FLOWUI_DEV_FIELD(DemoState, page),
	FLOWUI_DEV_FIELD(DemoState, buttonActivations),
	FLOWUI_DEV_FIELD(DemoState, surfaceSelected),
	FLOWUI_DEV_FIELD(DemoState, selectedTool),
	FLOWUI_DEV_FIELD(DemoState, checkboxChecked),
	FLOWUI_DEV_FIELD(DemoState, switchOn),
	FLOWUI_DEV_FIELD(DemoState, volume),
	FLOWUI_DEV_FIELD(DemoState, temperature),
	FLOWUI_DEV_FIELD(DemoState, invisibleValue),
	FLOWUI_DEV_FIELD(DemoState, sliderBegins),
	FLOWUI_DEV_FIELD(DemoState, sliderChanges),
	FLOWUI_DEV_FIELD(DemoState, sliderCommits),
	FLOWUI_DEV_FIELD(DemoState, leftPaneWidth),
	FLOWUI_DEV_FIELD(DemoState, quickNote),
	FLOWUI_DEV_FIELD(DemoState, quickNoteChanges),
	FLOWUI_DEV_FIELD(DemoState, quickNoteCommits),
	FLOWUI_DEV_FIELD(DemoState, quickNoteSubmits),
	FLOWUI_DEV_FIELD(DemoState, retryCount),
	FLOWUI_DEV_FIELD(DemoState, batchSize),
	FLOWUI_DEV_FIELD(DemoState, exposure),
	FLOWUI_DEV_FIELD(DemoState, documentTitle),
	FLOWUI_DEV_FIELD(DemoState, document),
	FLOWUI_DEV_FIELD(DemoState, editorSoftWrap),
	FLOWUI_DEV_FIELD(DemoState, documentChanges),
	FLOWUI_DEV_FIELD(DemoState, documentCommits),
	FLOWUI_DEV_FIELD(DemoState, documentFocuses),
	FLOWUI_DEV_FIELD(DemoState, undoRequests),
	FLOWUI_DEV_FIELD(DemoState, redoRequests),
	FLOWUI_DEV_FIELD(DemoState, anchoredPopupOpen),
	FLOWUI_DEV_FIELD(DemoState, pointerPopupOpen),
	FLOWUI_DEV_FIELD(DemoState, headsUpPopupOpen),
	FLOWUI_DEV_FIELD(DemoState, comboSelection),
	FLOWUI_DEV_FIELD(DemoState, comboChanges))

FLOWUI_DEV_SCHEMA(
	DemoParameters,
	FLOWUI_DEV_FIELD(DemoParameters, backgroundColor),
	FLOWUI_DEV_FIELD(DemoParameters, galleryPadding),
	FLOWUI_DEV_FIELD(DemoParameters, writingPadding),
	FLOWUI_DEV_FIELD(DemoParameters, pageGap))

FLOWUI_DEV_SCHEMA(
	DemoResources,
	FLOWUI_DEV_FIELD(DemoResources, incrementIcon),
	FLOWUI_DEV_FIELD(DemoResources, decrementIcon),
	FLOWUI_DEV_FIELD(DemoResources, comboOpenIcon),
	FLOWUI_DEV_FIELD(DemoResources, comboClosedIcon))
#endif

#include "AgenticScenarios.hpp"
#include "AgenticInteractions.hpp"
#include "AgenticVerificationScenarios.hpp"

} // namespace

int main(int argument_count, char** arguments) {
	try {
		// This standalone host keeps all callback state through retirement.
		static AppConfig config{};
		config.window.title = "FlowUi — FSEL Immediate Gallery";
		config.window.width = 1280;
		config.window.height = 840;
		config.ui.fontAtlasSize = 1024;
#if FLOW_UI_DEV_MODE
		config.dev.enabled = true;
		config.dev.monitoring.timing.cpuLevel = devSystems::CpuTimingLevel::Deep;
		std::optional<PresentMode> observabilityPresentMode;
		static bool openObservabilityInterface = false;
#endif

		static DemoParameters parameters{};
		static bool smoke = false;
		static std::uint64_t smokeActionInvocations = 0;
#if FLOW_UI_AGENTIC_WORKFLOW
		static DemoAgenticHarness agentic_harness;
		static DemoAgenticInteractionHarness interaction_harness;
		static DemoAgenticVerificationHarness verification_harness;
		static bool agentic_dev_interface = false;
		static std::filesystem::path agentic_changes_path;
		config.agentic_workflow.application_id = "flowui.fsel.demo";
		config.agentic_workflow.application_revision = FLOWUI_AGENTIC_APP_REVISION;
		config.agentic_workflow.provenance.set(
			"application_build_profile", devSystems::agentic::Json::make_object(
											 {{"compiler", FLOWUI_AGENTIC_APP_COMPILER},
											  {"configuration", FLOWUI_AGENTIC_APP_BUILD_TYPE},
											  {"flags", FLOWUI_AGENTIC_APP_BUILD_FLAGS}}));
#endif
		for (int argument_index = 1; argument_index < argument_count; ++argument_index) {
			const std::string_view argument(arguments[argument_index]);
			if (argument == "--help") {
				std::cout << "flowui_fsel_demo [--smoke] [--agentic-store PATH] [--agentic-visual] "
							 "[--agentic-input] [--agentic-actions] [--agentic-dev-interface] "
							 "[--agentic-changes PATH]"
#if FLOW_UI_DEV_MODE
								 " [--d03-observability=fifo|immediate] [--d03-open-dev-interface]"
#endif
							 "\n";
				return 0;
			}
			if (argument == "--smoke") {
				smoke = true;
				continue;
			}
#if FLOW_UI_DEV_MODE
			if (argument == "--d03-open-dev-interface") {
				openObservabilityInterface = true;
				continue;
			}
			if (argument == "--d03-observability=fifo" || argument == "--d03-observability=immediate") {
				observabilityPresentMode = argument.ends_with("fifo") ? PresentMode::Fifo : PresentMode::Immediate;
				config.dev.monitoring.memory.level = devSystems::MemoryMonitoringLevel::DeepAllocations;
				config.dev.monitoring.memoryReporting.retainLifetimeEvents = true;
				config.dev.monitoring.memoryReporting.managerSampleEveryTicks = 1u;
				continue;
			}
#endif
#if FLOW_UI_AGENTIC_WORKFLOW
			if (argument == "--agentic-dev-interface") {
				agentic_dev_interface = true;
				config.dev.excludeInternalDevElementsFromCapture = false;
				continue;
			}
			if (argument == "--agentic-input") {
				config.agentic_workflow.input_control_enabled = true;
				continue;
			}
			if (argument == "--agentic-actions") {
				config.agentic_workflow.action_control_enabled = true;
				continue;
			}
			if (argument == "--agentic-visual") {
				config.agentic_workflow.visual_capture_enabled = true;
				continue;
			}
			if (argument == "--agentic-changes" || argument.starts_with("--agentic-changes=")) {
				std::string_view changes_path;
				if (argument == "--agentic-changes" && argument_index + 1 < argument_count)
					changes_path = arguments[++argument_index];
				else if (argument.starts_with("--agentic-changes="))
					changes_path = argument.substr(18u);
				if (changes_path.empty()) {
					std::cerr << "--agentic-changes requires an explicit manifest path\n";
					return 2;
				}
				agentic_changes_path = changes_path;
				continue;
			}
			if (argument == "--agentic-store" || argument.starts_with("--agentic-store=")) {
				std::string_view store_path;
				if (argument == "--agentic-store" && argument_index + 1 < argument_count)
					store_path = arguments[++argument_index];
				else if (argument.starts_with("--agentic-store="))
					store_path = argument.substr(16u);
				if (store_path.empty()) {
					std::cerr << "--agentic-store requires an explicit directory\n";
					return 2;
				}
				config.agentic_workflow.store_path = store_path;
				config.agentic_workflow.enabled = true;
				config.agentic_workflow.local_attachment_enabled = true;
				continue;
			}
#endif
			std::cerr << "Unsupported demo option: " << argument << '\n';
			return 2;
		}
#if FLOW_UI_AGENTIC_WORKFLOW
		if (config.agentic_workflow.input_control_enabled)
			config.renderer.presentMode = PresentMode::Immediate;
#endif
#if FLOW_UI_DEV_MODE
		if (observabilityPresentMode)
			config.renderer.presentMode = *observabilityPresentMode;
#endif
		static std::uint32_t renderedFrames = 0;
		static constexpr std::uint32_t smokeFrameLimit = 3;
#if FLOW_UI_AGENTIC_WORKFLOW && !FLOW_UI_DEV_CAPTURE_CLAY
		static Clay_Context* completedClayContext = nullptr;
#endif
		const auto build = [](AppService&, UiManager& ui) {
			ui.createElement(kDemo, "demo").setParameters(parameters).draw();
		};
		const auto setup = [](AppService& app) -> Status {
#if FLOW_UI_DEV_MODE
			if (openObservabilityInterface)
				devSystems::request_dev_interface_toggle(app);
#endif
			if (smoke) {
#if defined(FLOWUI_FSEL_ASSETS)
				const auto& assets = ::FlowUi::test::requireValue(app.resources()).get();
				const auto inter =
					::FlowUi::test::requireValue(assets.resolve("fonts/Inter.arfont"));
				if (!std::filesystem::equivalent(inter, std::filesystem::path(FLOWUI_FSEL_ASSETS) /
															"fonts/Inter.arfont") ||
					::FlowUi::test::requireValue(read_file_bytes(inter)).empty())
					throw std::runtime_error("Application asset resolution failed");
#endif
				constexpr ResourceKey smokeActionKey{"fsel.demo.smoke.action"};
				auto& appActions = ::FlowUi::test::requireValue(app.actions()).get().appActions();
				const auto selected = ::FlowUi::test::requireValue(appActions.select(smokeActionKey));
				const auto bound = ::FlowUi::test::requireValue(appActions.bind(
					smokeActionKey, [](std::uint64_t& count) { ++count; },
					std::ref(smokeActionInvocations)));
				if (bound.id != selected.id ||
					appActions.invoke(selected) != ActionInvocationStatus::Invoked ||
					smokeActionInvocations != 1 ||
					!::FlowUi::test::requireValue(appActions.isBound(
						smokeActionKey.withDomain(ResourceDomain::AppAction))))
					throw std::runtime_error("Resource-key action dispatch failed");
				if (!::FlowUi::test::requireValue(appActions.unbind(smokeActionKey)))
					throw std::runtime_error("Resource-key action cleanup failed");
			}
#if FLOW_UI_DEV_MODE
			devSystems::tooling::register_element_catalogue(
				::FlowUi::test::requireValue(devSystems::devTooling(app)).get().schemas(), "FSEL",
				ElementSet<FSEL::Box, FSEL::Button, FSEL::Checkbox, FSEL::ComboBox,
						   FSEL::DragValue<int>, FSEL::DragValue<unsigned int>, FSEL::DragValue<float>,
						   FSEL::Label, FSEL::NumberInput<int>, FSEL::NumberInput<unsigned int>,
						   FSEL::NumberInput<float>, FSEL::ProgressBar, FSEL::RadioChoice,
						   FSEL::SelectableSurface, FSEL::Slider, FSEL::Spacer, FSEL::SplitterHandle,
						   FSEL::Switch, FSEL::TextArea, FSEL::TextInput>{},
				true);
#endif
#if FLOW_UI_AGENTIC_WORKFLOW
			if (!agentic_changes_path.empty()) {
				auto& tooling = ::FlowUi::test::requireValue(devSystems::devTooling(app)).get();
				tooling.bakePipeline().setManifestPath(std::move(agentic_changes_path));
			}
			const auto agentic_capabilities =
				::FlowUi::test::requireValue(devSystems::agentic_workflow(app)).get().capabilities();
			if (agentic_capabilities && agentic_capabilities->enabled) {
				requireStatus(register_demo_agentic_scenarios(app, parameters, agentic_harness));
				requireStatus(
					register_demo_agentic_interactions(app, agentic_harness, interaction_harness,
													   config.agentic_workflow.input_control_enabled,
													   config.agentic_workflow.action_control_enabled));
				if (agentic_dev_interface && config.agentic_workflow.input_control_enabled)
					requireStatus(
						register_demo_agentic_verification_scenario(app, verification_harness));
			}
#endif
#if !FLOW_UI_AGENTIC_WORKFLOW
			if (!smoke)
				return {};
#endif
			return FlowUi::detail::RuntimeTestAccess::setFrameObservers(
				app,
#if FLOW_UI_AGENTIC_WORKFLOW && !FLOW_UI_DEV_CAPTURE_CLAY
				[](AppService&, WindowId) -> Status {
					completedClayContext = Clay_GetCurrentContext();
					return {};
				},
#else
				{},
#endif
				[](AppService& service, WindowId window) -> Status {
					if (window == service.mainWindowId()) {
						if (smoke && ++renderedFrames == smokeFrameLimit)
							return service.requestStop();
#if FLOW_UI_AGENTIC_WORKFLOW
#if !FLOW_UI_DEV_CAPTURE_CLAY
						interaction_harness.mainClayContext = completedClayContext;
#endif
						return publish_demo_agentic_targets(
							service, agentic_harness, interaction_harness, config.ui.uiScale);
#endif
					}
#if FLOW_UI_AGENTIC_WORKFLOW && FLOW_UI_DEV_MODE && !FLOW_UI_DEV_CAPTURE_CLAY
					return observe_demo_agentic_verification_window(
						service, verification_harness, window, completedClayContext);
#else
					return {};
#endif
				});
		};
		const auto outcome = run(config, build, setup);
		if (const auto* rejection = std::get_if<RunRejected>(&outcome))
			throw FlowUiException(rejection->error);
		if (std::holds_alternative<RunAccepted>(outcome))
			return 0;
		requireStatus(std::get<RunCompleted>(outcome).terminalStatus);
		if (smoke) {
			if (renderedFrames != smokeFrameLimit)
				throw std::runtime_error("FSEL smoke run ended before three rendered frames");
			std::cout << "FSEL smoke passed: resource-key action dispatch and three rendered frames\n";
		}
		return 0;
	} catch (const FlowUi::FlowUiException& exception) {
		printFlowUiError("FSEL demo failed: ", exception.error());
		return 1;
	} catch (const std::exception& error) {
		std::cerr << "FSEL demo failed: " << error.what() << '\n';
		return 1;
	}
}
