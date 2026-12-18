#pragma once

// Included by the owner-thread recording driver. Keep this independent of FSEL.
struct PointerProbe {
	struct Parameters {
		std::string* events;
		float width;
	};
	static constexpr auto definitionId = DefinitionID("verification.pointer.probe");
	using Interaction = ElementInteractionContext<PointerProbe>;
	static void onHovered(Interaction& context) { *context.params.events += 'H'; }
	static void onPressed(Interaction& context) { *context.params.events += 'P'; }
	static void onHeld(Interaction& context) { *context.params.events += 'D'; }
	static void onReleased(Interaction& context) { *context.params.events += 'R'; }
	[[nodiscard]] static Clay_ElementDeclaration
	constructElement(ElementBuildContext<PointerProbe>& context) {
		Clay_ElementDeclaration declaration{};
		declaration.layout.sizing = {CLAY_SIZING_FIXED(context.params.width),
									 CLAY_SIZING_FIXED(60)};
		return declaration;
	}
};
struct PassiveField {
	static constexpr auto definitionId = DefinitionID("verification.pointer.field");
	static void buildElement(ElementBuildContext<PassiveField>& context) {
		const auto id = context.clayID();
		const auto field = context.uiManager.inputFields().requestField(
			context.id,
			{.layout = {.viewportWidth = 80, .viewportHeight = 60}, .contentElementId = id});
		FLOWUI_RUNTIME_CHECK(field.field);
		Clay_ElementDeclaration declaration{};
		declaration.layout.sizing = {CLAY_SIZING_FIXED(80), CLAY_SIZING_FIXED(60)};
		CLAY(id, declaration) {}
	}
};
inline constexpr PointerProbe probe{};
void verifyPointers() {
	constexpr auto row = Global<probe>("row");
	constexpr auto child = Global<probe>("child");
	constexpr auto other = Global<probe>("other");
	using Response = PointerResponse;
	using Options = ElementDrawOptions;
	constexpr std::array responses{Response::Consume, Response::Ignore, Response::PassThrough,
								   Response::Block};
	PointerPolicy policy{};
	std::string rowEvents, childEvents, otherEvents;
	InteractionSnapshot last;
	unsigned setups = 0, builds = 0, rawHovers = 0;
	bool present = true, reverse = false, clip = false, cover = false, capture = false;
	bool skipChild = false, collision = false, duplicate = false;
	bool field = false, focused = false;
	// Two different 64-bit Flow IDs that project to one Clay ID.
	constexpr FlowElementID firstId{.value = 11162}, secondId{.value = 62723};
	static_assert(FlowIDToClayID(firstId) == FlowIDToClayID(secondId));
	unsigned floatingCount = 0;
	const auto front = CLAY_ID("probe-front");
	const auto back = CLAY_ID("probe-back");
	auto config = configuration();
	config.ui.uiScale = 2;
	config.window.width *= 2;
	config.window.height *= 2;
	auto runtime = bind(makeLaunch(
		config,
		[&](AppService&, UiManager& ui) -> Status {
			++builds;
			last = ui.getPreviousFramesInteraction();
			rowEvents.clear();
			childEvents.clear();
			otherEvents.clear();
			ui.createElement(probe, row).setParameters({&rowEvents, 260}).construct();
			const auto sibling = [&] {
				ui.createElement(probe, other).setParameters({&otherEvents, 80}).construct();
				ui.drawConstructed();
			};
			if (reverse)
				sibling();
			focused = ui.inputFields().hasPrimaryFieldFocus();
			if (field) {
				ui.createElement(PassiveField{}, "passive-field").draw();
			} else if (collision) {
				ui.setPointerPolicy(firstId, {});
				ui.setPointerPolicy(secondId, {});
				Clay_ElementDeclaration alias{};
				alias.layout.sizing = {CLAY_SIZING_FIXED(80), CLAY_SIZING_FIXED(60)};
				CLAY(ui.toClayEID(firstId), alias) {}
			} else if (present) {
				const auto drawChild = [&] {
					ui.createElement(probe, child)
						.setParameters({&childEvents, 80})
						.setPointerPolicy(policy)
						.construct(skipChild ? Options::SkipEventCallbacks : Options::Default);
					Clay_OnHover([](Clay_ElementId, Clay_PointerData,
									void* counter) noexcept { ++*static_cast<unsigned*>(counter); },
								 &rawHovers);
					ui.drawConstructed();
				};
				if (clip) {
					Clay_ElementDeclaration bounds{};
					bounds.layout.sizing = {CLAY_SIZING_FIXED(30), CLAY_SIZING_FIXED(60)};
					bounds.clip.horizontal = true;
					CLAY(CLAY_ID("clip"), bounds) {
						drawChild();
					}
				} else {
					drawChild();
					if (duplicate)
						drawChild();
				}
			}
			if (!reverse)
				sibling();
			ui.drawConstructed();
			for (unsigned index = 0; index < floatingCount; ++index) {
				Clay_ElementDeclaration floating{};
				floating.layout.sizing = {CLAY_SIZING_FIXED(80), CLAY_SIZING_FIXED(60)};
				floating.floating.attachTo = CLAY_ATTACH_TO_ROOT;
				floating.floating.zIndex = 5;
				floating.floating.pointerCaptureMode = capture
														   ? CLAY_POINTER_CAPTURE_MODE_CAPTURE
														   : CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH;
				const auto id = index == 0 ? back : front;
				ui.setPointerPolicy(id, cover ? PointerPolicy{}
											  : PointerPolicy{Response::Consume, Response::Ignore});
				CLAY(id, floating) {}
			}
			return {};
		},
		[&](AppService&) -> Status {
			++setups;
			return {};
		}));
	start(*runtime, setups);
	auto& host = RuntimeAccess::record(*runtime, MainWindowId)->platformState;
	const auto frame = [&] {
		const auto before = builds;
		RuntimeAccess::renderer(*runtime).advanceCompletions();
		RuntimeAccess::expireFrameRetry(*runtime, MainWindowId);
		FLOWUI_RUNTIME_CHECK(
			std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
		FLOWUI_RUNTIME_CHECK(builds == before + 1);
	};
	const auto move = [&](float horizontal, bool inside = true) {
		FLOWUI_RUNTIME_CHECK(host.queueInputForTest(
			PointerMoveEvent{.x = horizontal * 2, .y = 30, .inside = inside}));
	};
	const auto edge = [&](bool down) {
		FLOWUI_RUNTIME_CHECK(host.queueInputForTest(PointerButtonEvent{.pressed = down}));
	};
	const auto pair = [&] {
		edge(true);
		edge(false);
	};
	const auto deliver = [&] {
		frame();
		frame();
	};
	const auto receives = [](Response response) {
		return response == Response::Consume || response == Response::PassThrough;
	};
	const auto forwards = [](Response response) {
		return response == Response::PassThrough || response == Response::Ignore;
	};
	frame();
	move(15);
	for (const auto hover : responses) {
		for (const auto primary : responses) {
			policy = {hover, primary};
			const auto before = rawHovers;
			pair();
			frame();
			FLOWUI_RUNTIME_CHECK(rowEvents.find('P') == std::string::npos &&
								 childEvents.find('P') == std::string::npos);
			frame();
			FLOWUI_RUNTIME_CHECK(rawHovers == before + 2);
			const auto expected = [&](auto accept) {
				return std::string(accept(hover) ? "H" : "") + (accept(primary) ? "PR" : "");
			};
			FLOWUI_RUNTIME_CHECK(childEvents == expected(receives) &&
								 rowEvents == expected(forwards));
			FLOWUI_RUNTIME_CHECK(otherEvents.empty() && last.heldElementIds.empty());
			FLOWUI_RUNTIME_CHECK(last.isHovered(child) == receives(hover) &&
								 last.isHovered(row) == forwards(hover));
			FLOWUI_RUNTIME_CHECK(last.isPressed(child) == receives(primary) &&
								 last.isReleased(child) == receives(primary));
			FLOWUI_RUNTIME_CHECK(last.isPressed(row) == forwards(primary) &&
								 last.isReleased(row) == forwards(primary));
			if (primary == Response::PassThrough)
				FLOWUI_RUNTIME_CHECK(
					(last.pressedElementIds ==
					 std::vector<uint32_t>{FlowIDToClayID(child), FlowIDToClayID(row)}));
		}
	}
	policy = {};
	pair();
	pair();
	deliver();
	FLOWUI_RUNTIME_CHECK(childEvents == "HPR" && rowEvents.empty());
	FLOWUI_RUNTIME_CHECK(last.pressedElementIds.size() == 1 && last.releasedElementIds.size() == 1);
	edge(true);
	frame();
	move(110);
	frame();
	FLOWUI_RUNTIME_CHECK(childEvents == "HP" && otherEvents.empty());
	edge(false);
	frame();
	FLOWUI_RUNTIME_CHECK(childEvents == "D" && otherEvents == "H");
	frame();
	FLOWUI_RUNTIME_CHECK(last.releasedElementIds.empty() && last.heldElementIds.empty());
	move(15);
	edge(true);
	frame();
	move(15, false);
	frame();
	edge(false);
	frame();
	FLOWUI_RUNTIME_CHECK(last.hoveredElementIds.empty() && childEvents == "D");
	frame();
	FLOWUI_RUNTIME_CHECK(last.releasedElementIds.empty() && last.hoveredElementIds.empty());
	move(15);
	edge(true);
	frame();
	reverse = true;
	edge(false);
	deliver();
	FLOWUI_RUNTIME_CHECK(childEvents.empty() && otherEvents == "H");
	reverse = false;
	edge(true);
	frame();
	present = false;
	frame();
	present = true;
	edge(false);
	deliver();
	FLOWUI_RUNTIME_CHECK(childEvents == "H" && rowEvents.empty());
	edge(true);
	frame();
	policy.primary = Response::Block;
	frame();
	policy.primary = Response::Consume;
	edge(false);
	deliver();
	FLOWUI_RUNTIME_CHECK(childEvents == "H" && rowEvents.empty());
	edge(true);
	frame();
	skipChild = true;
	frame();
	skipChild = false;
	edge(false);
	deliver();
	FLOWUI_RUNTIME_CHECK(childEvents == "H" && rowEvents.empty());
	// Skipping an observer cannot cancel the underlying consumer.
	policy.primary = Response::PassThrough;
	edge(true);
	frame();
	skipChild = true;
	frame();
	skipChild = false;
	edge(false);
	deliver();
	FLOWUI_RUNTIME_CHECK(childEvents == "H" && rowEvents == "R");
	policy = {};
	// Moving over a different control before the same-poll release cancels both hooks.
	edge(true);
	move(110);
	edge(false);
	deliver();
	FLOWUI_RUNTIME_CHECK(last.pressedElementIds.empty() && last.releasedElementIds.empty());
	move(15);
	edge(true);
	FLOWUI_RUNTIME_CHECK(host.queueInputForTest(PointerButtonEvent{.phase = InputPhase::Cancel}));
	deliver();
	FLOWUI_RUNTIME_CHECK(childEvents.find('P') == std::string::npos &&
						 last.releasedElementIds.empty());
	move(15);
	edge(true);
	frame();
	FLOWUI_RUNTIME_CHECK(host.queueInputForTest(FocusInputEvent{.focused = false}));
	frame();
	FLOWUI_RUNTIME_CHECK(childEvents.find('P') == std::string::npos);
	FLOWUI_RUNTIME_CHECK(host.queueInputForTest(FocusInputEvent{.focused = true}));
	edge(false);
	deliver();
	FLOWUI_RUNTIME_CHECK(last.releasedElementIds.empty() && last.heldElementIds.empty());
	move(15);
	FLOWUI_RUNTIME_CHECK(host.queueInputForTest(
		PointerButtonEvent{.button = PointerButton::Secondary, .pressed = true}));
	FLOWUI_RUNTIME_CHECK(host.queueInputForTest(
		PointerButtonEvent{.button = PointerButton::Secondary, .pressed = false}));
	deliver();
	FLOWUI_RUNTIME_CHECK(childEvents == "H");
	// A second source can neither release the first nor acquire its captured targets.
	edge(true);
	frame();
	FLOWUI_RUNTIME_CHECK(host.queueInputForTest(PointerMoveEvent{.source = 7, .x = 220, .y = 30}));
	FLOWUI_RUNTIME_CHECK(host.queueInputForTest(PointerButtonEvent{.source = 7, .pressed = true}));
	FLOWUI_RUNTIME_CHECK(host.queueInputForTest(PointerButtonEvent{.source = 7, .pressed = false}));
	deliver();
	FLOWUI_RUNTIME_CHECK(last.isHeld(child) && last.releasedElementIds.empty() &&
						 !last.isPressed(other));
	edge(false);
	deliver();
	FLOWUI_RUNTIME_CHECK(last.isReleased(child) && !last.isReleased(other));
	move(16);
	pair();
	move(110);
	pair();
	deliver();
	FLOWUI_RUNTIME_CHECK(last.isReleased(child) && last.isReleased(other));
	const auto childSample = last.positionsFor(FlowIDToClayID(child));
	const auto otherSample = last.positionsFor(FlowIDToClayID(other));
	FLOWUI_RUNTIME_CHECK(childSample.press && childSample.release && childSample.press->x == 16 &&
						 childSample.release->x == 16 && otherSample.press && otherSample.release &&
						 otherSample.press->x == 110);
	// The two siblings share their inclusive edge. The later one paints on top.
	move(80);
	pair();
	deliver();
	FLOWUI_RUNTIME_CHECK(otherEvents == "HPR" && childEvents.empty());
	// Retiring the primary touch keeps its release coordinates. Another contact
	// present in the same batch does not become a second mouse click.
	const auto touch = [&](InputContactId contact, float horizontal, bool down) {
		FLOWUI_RUNTIME_CHECK(host.queueInputForTest(PointerMoveEvent{.device = 9,
																	 .contact = contact,
																	 .kind = PointerKind::Touch,
																	 .x = horizontal * 2,
																	 .y = 30}));
		FLOWUI_RUNTIME_CHECK(host.queueInputForTest(PointerButtonEvent{
			.device = 9, .contact = contact, .kind = PointerKind::Touch, .pressed = down}));
	};
	touch(1, 15, true);
	touch(2, 110, true);
	touch(1, 15, false);
	touch(2, 110, false);
	deliver();
	FLOWUI_RUNTIME_CHECK(last.isReleased(child) && !last.isReleased(other));
	move(15);
	collision = true;
	pair();
	deliver();
	FLOWUI_RUNTIME_CHECK(last.hoveredElementIds.empty() && last.releasedElementIds.empty());
	collision = false;
	duplicate = true;
	pair();
	deliver();
	FLOWUI_RUNTIME_CHECK(!last.isReleased(row) && !last.isReleased(child));
	duplicate = false;
	// Final hover uses the new geometry, independently of both ordered edge positions.
	pair();
	move(110);
	deliver();
	FLOWUI_RUNTIME_CHECK(childEvents == "PR" && otherEvents == "H");
	move(45);
	clip = true;
	pair();
	deliver();
	FLOWUI_RUNTIME_CHECK(childEvents.empty() && otherEvents == "HPR");
	clip = false;
	floatingCount = 2;
	pair();
	deliver();
	FLOWUI_RUNTIME_CHECK(last.isHovered(front) && !last.isHovered(back) && childEvents == "PR");
	capture = true;
	pair();
	deliver();
	FLOWUI_RUNTIME_CHECK(last.isHovered(front) && childEvents.empty() &&
						 last.pressedElementIds.empty());
	cover = true;
	pair();
	deliver();
	FLOWUI_RUNTIME_CHECK(last.isReleased(front) && !last.isReleased(back) && childEvents.empty());
	floatingCount = 0;
	field = true;
	pair();
	deliver();
	FLOWUI_RUNTIME_CHECK(focused && !last.isPressed(row));
	move(280);
	pair();
	deliver();
	FLOWUI_RUNTIME_CHECK(!focused);
	FLOWUI_RUNTIME_CHECK(runtime->requestStop() && finish(*runtime));
}
