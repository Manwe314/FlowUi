#pragma once

// Included by RecordingRuntime.cpp alongside its owner-thread test driver.
void verifyFselPointers() {
	static constexpr auto increment =
		UiAction("verification.pointer.increment", [](unsigned& count) { ++count; });
	const Clay_Sizing controlSize{CLAY_SIZING_FIXED(140), CLAY_SIZING_FIXED(40)};
	constexpr auto rowId = Global<FSEL::kButton>("verification/row");
	constexpr auto buttonId = Global<FSEL::kButton>("verification/button");
	constexpr auto numberId = Global<FSEL::kNumberInputInt>("verification/number");
	constexpr auto stepUp =
		PartID(FSEL::kNumberInputInt, numberId, FSEL::NumberInput<int>::Parts::increment);
	constexpr std::array options{
		FSEL::ComboBoxOption{.value = 1, .text = "One", .enabled = false},
		FSEL::ComboBoxOption{.value = 2, .text = "Two"},
	};
	unsigned setups = 0, builds = 0, rowClicks = 0, actions = 0, cancels = 0;
	bool enabled = true, open = false, focused = false, readOnly = false;
	bool rowHovered = false, buttonHovered = false, stepHovered = false, fieldHovered = false;
	PointerPolicy policy{};
	auto capture = CLAY_POINTER_CAPTURE_MODE_CAPTURE;
	std::uint64_t selection = 0;
	std::string text;
	int number = 5, scrub = 0;
	double fraction = 0;
	float extent = 40;
	enum class Control {
		Button,
		Label,
		Progress,
		Checkbox,
		Switch,
		Radio,
		Selectable,
		Text,
		Area,
		Number,
		Combo,
		Scrub,
		Slider,
		Splitter,
		Popup
	};
	auto control = Control::Button;
	auto dismissal = PopupOutsidePressPolicy::DismissAndBlockAnchor;
	bool coverField = false;
	auto runtime = bind(makeLaunch(
		configuration(),
		[&](AppService&, UiManager& ui) -> Status {
			++builds;
			const auto& snapshot = ui.getPreviousFramesInteraction();
			rowHovered = snapshot.isHovered(rowId);
			buttonHovered = snapshot.isHovered(buttonId);
			fieldHovered = snapshot.isHovered(numberId);
			stepHovered = snapshot.isHovered(stepUp);
			auto& bindings = ui.actions().uiActions();
			const ActionCall action{require(bindings.make(increment, actions))};
			ui.createElement(FSEL::kButton, rowId)
				.setParameters(
					{.onActivate = ActionCall{require(bindings.make(increment, rowClicks))},
					 .sizing = {CLAY_SIZING_FIXED(240), CLAY_SIZING_FIXED(56)},
					 .padding = CLAY_PADDING_ALL(0),
					 .childAlignment = Clay_ChildAlignment{CLAY_ALIGN_X_LEFT, CLAY_ALIGN_Y_TOP}})
				.construct();
			switch (control) {
			case Control::Button:
				ui.createElement(FSEL::kButton, buttonId)
					.setPointerPolicy(policy)
					.setParameters(
						{.onActivate = action, .sizing = controlSize, .enabled = enabled})
					.draw();
				break;
			case Control::Label:
				ui.createElement(FSEL::kBox, "wrapper").construct();
				ui.createElement(FSEL::kLabel, "label")
					.setParameters({.text = "Passive", .sizing = controlSize})
					.draw();
				ui.createElement(FSEL::kSpacer, "spacing").draw();
				ui.drawConstructed();
				break;
			case Control::Progress:
				ui.createElement(FSEL::kProgressBar, "bar")
					.setParameters({.value = 0.5, .sizing = controlSize})
					.draw();
				break;
			case Control::Checkbox:
				ui.createElement(FSEL::kCheckbox, "check")
					.setParameters({.onToggle = action, .enabled = enabled})
					.draw();
				break;
			case Control::Switch:
				ui.createElement(FSEL::kSwitch, "toggle")
					.setParameters({.enabled = enabled, .onToggle = action})
					.draw();
				break;
			case Control::Radio:
				ui.createElement(FSEL::kRadioChoice, "radio")
					.setParameters({.onSelected = action,
									.choiceValue = 7,
									.selectedValue = &selection,
									.style = {.sizing = controlSize},
									.enabled = enabled})
					.construct();
				ui.drawConstructed();
				break;
			case Control::Selectable:
				ui.createElement(FSEL::kSelectableSurface, "surface")
					.setParameters({.onSelected = action,
									.style = {.sizing = controlSize},
									.enabled = enabled})
					.construct();
				ui.drawConstructed();
				break;
			case Control::Text:
				ui.createElement(FSEL::kTextInput, "text")
					.setParameters({.value = &text, .sizing = controlSize, .enabled = enabled})
					.draw();
				break;
			case Control::Area:
				ui.createElement(FSEL::kTextArea, "area")
					.setParameters({.value = &text, .sizing = controlSize, .enabled = enabled})
					.draw();
				break;
			case Control::Number:
				ui.createElement(FSEL::kNumberInputInt, numberId)
					.setParameters({.value = &number, .sizing = controlSize, .readOnly = readOnly})
					.draw();
				break;
			case Control::Combo:
				ui.createElement(FSEL::kComboBox, "combo")
					.setParameters({.onChanged = action,
									.options = options,
									.selectedValue = &selection,
									.open = &open,
									.sizing = controlSize,
									.optionHeight = 32.0f,
									.outsidePress = dismissal})
					.draw();
				break;
			case Control::Scrub:
				ui.createElement(FSEL::kDragValueInt, "scrub")
					.setParameters({.edit = {.onCommit = action,
											 .onCancel = ActionCall{require(
												 bindings.make(increment, cancels))}},
									.value = &scrub,
									.sizing = controlSize})
					.draw();
				break;
			case Control::Slider:
				ui.createElement(FSEL::kSlider, "slider")
					.setParameters({.onCommit = action,
									.value = &fraction,
									.length = 140.0f,
									.hitThickness = 40.0f})
					.draw();
				break;
			case Control::Splitter:
				ui.createElement(FSEL::kSplitterHandle, "split")
					.setParameters({.targetExtent = &extent, .hitThickness = 20})
					.draw();
				break;
			case Control::Popup:
				ui.createElement(FSEL::kPopupSurface, "overlay")
					.setParameters({.popupRequest = {.anchor = PopupAnchor::position({0, 0}),
													 .expectedSize = Clay_Dimensions{140, 40},
													 .pointerCaptureMode = capture},
									.sizing = controlSize})
					.construct();
				ui.drawConstructed();
				break;
			}
			ui.drawConstructed();
			if (coverField) {
				Clay_ElementDeclaration shield{};
				shield.layout.sizing = controlSize;
				shield.floating.attachTo = CLAY_ATTACH_TO_ROOT;
				shield.floating.zIndex = 8;
				shield.floating.pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_CAPTURE;
				CLAY(CLAY_ID("verification/field-shield"), shield) {}
			}
			focused = ui.inputFields().hasPrimaryFieldFocus();
			return {};
		},
		[&](AppService&) -> Status {
			++setups;
			return {};
		}));
	start(*runtime, setups);
	auto& provider = RuntimeAccess::renderer(*runtime);
	auto& host = RuntimeAccess::record(*runtime, MainWindowId)->platformState;
	const auto frame = [&] {
		const auto previous = builds;
		provider.advanceCompletions();
		RuntimeAccess::expireFrameRetry(*runtime, MainWindowId);
		FLOWUI_RUNTIME_CHECK(
			std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
		FLOWUI_RUNTIME_CHECK(builds == previous + 1);
	};
	const auto move = [&](float horizontal, float vertical) {
		FLOWUI_RUNTIME_CHECK(
			host.queueInputForTest(PointerMoveEvent{.x = horizontal, .y = vertical}));
	};
	const auto edge = [&](bool pressed) {
		FLOWUI_RUNTIME_CHECK(host.queueInputForTest(PointerButtonEvent{.pressed = pressed}));
	};
	const auto click = [&](float horizontal, float vertical) {
		move(horizontal, vertical);
		edge(true);
		edge(false);
		frame();
		frame();
	};

	frame();
	click(15, 15);
	FLOWUI_RUNTIME_CHECK(actions == 1 && rowClicks == 0 && buttonHovered && !rowHovered);
	enabled = false;
	click(15, 15);
	FLOWUI_RUNTIME_CHECK(actions == 1 && rowClicks == 0 && !buttonHovered && !rowHovered);
	enabled = true;
	policy = {PointerResponse::PassThrough, PointerResponse::Ignore};
	click(15, 15);
	FLOWUI_RUNTIME_CHECK(actions == 1 && rowClicks == 1 && buttonHovered && rowHovered);
	policy = {PointerResponse::Ignore, PointerResponse::PassThrough};
	click(15, 15);
	FLOWUI_RUNTIME_CHECK(actions == 2 && rowClicks == 2 && !buttonHovered && rowHovered);
	policy = {};
	move(15, 15);
	edge(true);
	frame();
	move(180, 15);
	edge(false);
	frame();
	frame();
	FLOWUI_RUNTIME_CHECK(actions == 2 && rowClicks == 2 && rowHovered);
	move(15, 15);
	edge(true);
	frame();
	enabled = false;
	frame();
	enabled = true;
	edge(false);
	frame();
	frame();
	FLOWUI_RUNTIME_CHECK(actions == 2 && rowClicks == 2);

	for (const auto passive : {Control::Label, Control::Progress}) {
		control = passive;
		const auto before = rowClicks;
		click(15, 15);
		FLOWUI_RUNTIME_CHECK(rowClicks == before + 1 && rowHovered);
	}
	for (const auto target :
		 {Control::Checkbox, Control::Switch, Control::Selectable, Control::Radio}) {
		control = target;
		const auto before = actions;
		enabled = false;
		click(6, 6);
		FLOWUI_RUNTIME_CHECK(actions == before && !rowHovered);
		enabled = true;
		click(6, 6);
		FLOWUI_RUNTIME_CHECK(actions == before + 1 && !rowHovered);
	}
	click(6, 6);
	FLOWUI_RUNTIME_CHECK(selection == 7 && actions == 6 && rowClicks == 4);

	for (const auto target : {Control::Text, Control::Area}) {
		control = target;
		enabled = false;
		click(20, 20);
		FLOWUI_RUNTIME_CHECK(!focused && !rowHovered);
		enabled = true;
		coverField = true;
		click(20, 20);
		FLOWUI_RUNTIME_CHECK(!focused && !rowHovered);
		coverField = false;
		click(20, 20);
		FLOWUI_RUNTIME_CHECK(focused && !rowHovered);
	}
	control = Control::Number;
	click(20, 20);
	FLOWUI_RUNTIME_CHECK(focused && fieldHovered && !rowHovered);
	click(130, 10);
	FLOWUI_RUNTIME_CHECK(number == 6 && fieldHovered && stepHovered && focused);
	click(130, 30);
	FLOWUI_RUNTIME_CHECK(number == 5 && !stepHovered && focused);
	readOnly = true;
	click(130, 10);
	FLOWUI_RUNTIME_CHECK(number == 5 && !stepHovered && !rowHovered && rowClicks == 4);

	control = Control::Combo;
	click(20, 20);
	frame();
	click(20, 20);
	frame();
	FLOWUI_RUNTIME_CHECK(!open && rowClicks == 4);
	dismissal = PopupOutsidePressPolicy::DismissAndConsume;
	click(20, 20);
	frame();
	click(180, 15);
	frame();
	FLOWUI_RUNTIME_CHECK(!open && rowClicks == 4);
	dismissal = PopupOutsidePressPolicy::DismissAndBlockAnchor;
	click(20, 20);
	FLOWUI_RUNTIME_CHECK(open);
	frame();
	click(30, 70);
	FLOWUI_RUNTIME_CHECK(open && selection == 7 && actions == 6);
	click(30, 104);
	FLOWUI_RUNTIME_CHECK(!open && selection == 2 && actions == 7);

	// A pending scrub released vertically cannot be revived by a new press.
	control = Control::Scrub;
	move(15, 15);
	edge(true);
	frame();
	move(15, 130);
	edge(false);
	frame();
	move(280, 130);
	edge(true);
	frame();
	edge(false);
	frame();
	frame();
	FLOWUI_RUNTIME_CHECK(!focused && scrub == 0 && actions == 7);
	move(15, 15);
	edge(true);
	frame();
	move(35, 130);
	frame();
	move(55, 130);
	edge(false);
	frame();
	frame();
	FLOWUI_RUNTIME_CHECK(scrub == 10 && actions == 8);
	move(15, 15);
	edge(true);
	frame();
	move(35, 15);
	frame();
	frame();
	FLOWUI_RUNTIME_CHECK(scrub == 15);
	FLOWUI_RUNTIME_CHECK(host.queueInputForTest(DeviceResetEvent{.device = NativeInputDevice}));
	frame();
	frame();
	FLOWUI_RUNTIME_CHECK(scrub == 10 && cancels == 1 && actions == 8);
	click(15, 15);
	frame();
	FLOWUI_RUNTIME_CHECK(focused);

	control = Control::Slider;
	frame();
	move(70, 15);
	edge(true);
	edge(false);
	frame();
	move(0, 15);
	frame();
	FLOWUI_RUNTIME_CHECK(fraction == 0.5 && actions == 9);
	control = Control::Splitter;
	move(5, 15);
	edge(true);
	frame();
	move(35, 15);
	edge(false);
	frame();
	frame();
	FLOWUI_RUNTIME_CHECK(extent == 70 && rowClicks == 4);
	control = Control::Popup;
	frame();
	click(15, 15);
	FLOWUI_RUNTIME_CHECK(rowClicks == 4 && !rowHovered);
	capture = CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH;
	frame();
	click(15, 15);
	FLOWUI_RUNTIME_CHECK(rowClicks == 5 && rowHovered);

	// Drive the same target across both DPI scales. A disabled or covered control
	// must also prevent the parent from receiving its activation.
	control = Control::Button;
	policy = {};
	const auto previousRows = rowClicks;
	unsigned completedRows = 0;
	for (const unsigned scale : {1u, 2u}) {
		const auto density = static_cast<float>(scale);
		FLOWUI_RUNTIME_CHECK(
			host.resizeForTest({320, 240}, {320 * scale, 240 * scale}, {density, density}));
		for (const bool disabled : {false, true}) {
			enabled = !disabled;
			for (const bool overlay : {false, true}) {
				coverField = overlay;
				for (const bool samePoll : {false, true}) {
					frame();
					const auto before = actions;
					move(15, 15);
					edge(true);
					if (!samePoll)
						frame();
					edge(false);
					frame();
					frame();
					FLOWUI_RUNTIME_CHECK(actions == before + (!disabled && !overlay));
					FLOWUI_RUNTIME_CHECK(rowClicks == previousRows);
					++completedRows;
				}
			}
		}
	}
	FLOWUI_RUNTIME_CHECK(completedRows == 16);
	provider.advanceCompletions();
	FLOWUI_RUNTIME_CHECK(RuntimeAccess::service(*runtime).requestStop() && finish(*runtime));
}
