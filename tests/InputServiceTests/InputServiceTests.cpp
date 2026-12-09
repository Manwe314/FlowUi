#include "FlowUi/Private/Core/input/InputService.hpp"
#include "FlowUi/Private/Core/managers/viewports/ViewportFrameInput.hpp"
#include "FlowUi/Private/Core/renderPreparation/CommonViewportCompiler.hpp"
#include "TestHarness.hpp"
#include <clay.h>
#include <algorithm>
#include <atomic>
#include <limits>
#include <memory>
#include <thread>

namespace {
using namespace FlowUi;
using namespace FlowUi::detail::input;

void contributionAndCadence() {
	InputState state(4);
	InputService service;
	FLOWUI_CHECK(service.initialize());
	FLOWUI_CHECK(service.registerTarget(MainWindowId, state));
	FLOWUI_CHECK(state.sink().key({.device = 10, .key = Key::A, .pressed = true}));
	FLOWUI_CHECK(state.sink().key({.device = 20, .key = Key::A, .pressed = true}));
	FLOWUI_CHECK(state.sink().text({.codepoint = U'λ'}));
	service.beginTick();
	FLOWUI_CHECK(service.poll(.01));
	FLOWUI_CHECK(service.keyDown(state, Key::A));
	FLOWUI_CHECK(state.sink().key({.device = 10, .key = Key::A, .pressed = false}));
	service.beginTick();
	FLOWUI_CHECK(service.poll(.01));
	FLOWUI_CHECK(service.keyDown(state, Key::A));
	auto frame = service.frameInput(state, .02);
	FLOWUI_CHECK(frame && frame->text == std::vector<char32_t>{U'λ'});
	FLOWUI_CHECK(frame->keyDown[keyCode(Key::A)]);
	FLOWUI_CHECK(state.events().size() == 4);
	auto second = service.frameInput(state, .01);
	FLOWUI_CHECK(second && second->text.empty() && state.events().empty());
	FLOWUI_CHECK(second->keyDown[keyCode(Key::A)]);
	FLOWUI_CHECK(state.sink().connection({.device = 20, .connected = false}));
	FLOWUI_CHECK(service.poll(.01));
	FLOWUI_CHECK(!service.keyDown(state, Key::A));
	service.shutdown();
}

void orderedEdgesAndFocus() {
	InputState state;
	InputService service;
	FLOWUI_CHECK(service.initialize());
	FLOWUI_CHECK(service.registerTarget(MainWindowId, state));
	FLOWUI_CHECK(state.sink().key({.key = Key::LeftShift, .pressed = true, .modifiers = 2}));
	FLOWUI_CHECK(state.sink().key({.key = Key::B, .pressed = true, .modifiers = 2}));
	FLOWUI_CHECK(state.sink().key({.key = Key::B, .pressed = false}));
	FLOWUI_CHECK(service.poll(0));
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(state.queue().dev_shortcut_presses[keyCode(Key::B)] == (1u << 2));
#endif
	auto frame = service.frameInput(state, .01);
	FLOWUI_CHECK(frame && frame->shift && !frame->keyDown[keyCode(Key::B)]);
	FLOWUI_CHECK(state.events().size() == 3);
	FLOWUI_CHECK(std::get<KeyEvent>(state.events()[1]).pressed);
	FLOWUI_CHECK(!std::get<KeyEvent>(state.events()[2]).pressed);
	FLOWUI_CHECK(state.sink().focus({.focused = false}));
	FLOWUI_CHECK(service.poll(0));
	FLOWUI_CHECK(!service.keyDown(state, Key::LeftShift));
	FLOWUI_CHECK(state.sink().key({.key = Key::LeftShift, .pressed = true}));
	FLOWUI_CHECK(service.poll(0));
	FLOWUI_CHECK(!service.keyDown(state, Key::LeftShift));
	service.shutdown();
}

void boundedTextAndOverflow() {
	InputState state(2, InputQueueOverflowPolicy::DropOldest, 16);
	InputService service;
	FLOWUI_CHECK(service.initialize());
	FLOWUI_CHECK(service.registerTarget(MainWindowId, state));
	for (char32_t character : {U'a', U'b', U'c'})
		FLOWUI_CHECK(state.sink().text({.codepoint = character}));
	FLOWUI_CHECK(service.poll(0));
	auto frame = service.frameInput(state, 0);
	FLOWUI_CHECK(frame && frame->text == std::vector<char32_t>{U'b', U'c'});
	FLOWUI_CHECK(frame->droppedTextInputCount == 1);
	FLOWUI_CHECK(state.sink().key({.key = Key::A, .pressed = true}));
	FLOWUI_CHECK(service.poll(0));
	FLOWUI_CHECK(service.keyDown(state, Key::A));
	for (int i = 0; i < 16; ++i)
		FLOWUI_CHECK(state.sink().text({.codepoint = U'x'}));
	FLOWUI_CHECK(!state.sink().text({.codepoint = U'y'}));
	const auto overflow = service.poll(0);
	FLOWUI_CHECK(!overflow && overflow.error().code == ErrorCode::PlatformInputQueueOverflow);
	FLOWUI_CHECK(!service.keyDown(state, Key::A));
	FLOWUI_CHECK(!state.sink().key({.key = static_cast<Key>(511), .pressed = true}));
	FLOWUI_CHECK(!state.sink().text({.codepoint = 0xd800}));
	FLOWUI_CHECK(!state.sink().pointerMove({.x = std::numeric_limits<float>::infinity()}));
	service.shutdown();
}

void routeDisableAndNavigation() {
	InputState first;
	InputState second;
	InputService service;
	FLOWUI_CHECK(service.initialize());
	FLOWUI_CHECK(service.registerTarget(1, first));
	FLOWUI_CHECK(service.registerTarget(2, second));
	FLOWUI_CHECK(first.sink().navigation({.device = 99, .action = NavigationAction::Activate}));
	FLOWUI_CHECK(
		first.sink().pointerMove({.device = 99, .kind = PointerKind::Virtual, .x = 25, .y = 30}));
	FLOWUI_CHECK(
		first.sink().pointerButton({.device = 99, .kind = PointerKind::Virtual, .pressed = true}));
	FLOWUI_CHECK(service.poll(0));
	auto frame = service.frameInput(first, .01);
	FLOWUI_CHECK(frame && frame->keyDown[keyCode(Key::Enter)] && frame->mouseDown[0]);
	FLOWUI_CHECK(frame->mouseX == 25 && frame->mouseY == 30);
	auto other = service.frameInput(second, .01);
	FLOWUI_CHECK(other && !other->mouseDown[0] && !other->keyDown[keyCode(Key::Enter)]);
	service.setTargetEnabled(1, false);
	FLOWUI_CHECK(!service.keyDown(first, Key::Enter));
	FLOWUI_CHECK(first.events().empty());
	service.unregisterTarget(1);
	service.shutdown();
}
void pointerArbitrationAndContactLifetimes() {
	InputState first;
	InputState second;
	InputService service;
	FLOWUI_CHECK(service.initialize());
	FLOWUI_CHECK(service.registerTarget(1, first));
	FLOWUI_CHECK(service.registerTarget(2, second));
	FLOWUI_CHECK(first.sink().pointerMove({.device = NativeInputDevice, .x = 0, .y = 0}));
	FLOWUI_CHECK(service.poll(0));
	FLOWUI_CHECK(service.sink().pointerMove(
		{.device = 77, .target = 1, .kind = PointerKind::Virtual, .x = 25, .y = 30}));
	FLOWUI_CHECK(service.poll(0));
	FLOWUI_CHECK(first.sink().pointerMove({.device = NativeInputDevice, .x = 0, .y = 0}));
	auto frame = service.frameInput(first, 0);
	FLOWUI_CHECK(frame && frame->mouseX == 25 && frame->mouseY == 30);
	for (InputContactId contact = 1; contact < 300; ++contact) {
		FLOWUI_CHECK(service.sink().pointerMove({.device = 80,
												 .target = 1,
												 .contact = contact,
												 .kind = PointerKind::Touch,
												 .x = 10,
												 .y = 20}));
		FLOWUI_CHECK(service.sink().pointerButton({.device = 80,
												   .target = 1,
												   .contact = contact,
												   .kind = PointerKind::Touch,
												   .pressed = true}));
		FLOWUI_CHECK(service.poll(0));
		FLOWUI_CHECK(service.sink().pointerMove({.device = 80,
												 .target = 2,
												 .contact = contact,
												 .kind = PointerKind::Touch,
												 .x = 35,
												 .y = 40}));
		FLOWUI_CHECK(service.sink().pointerButton({.device = 80,
												   .target = 2,
												   .contact = contact,
												   .kind = PointerKind::Touch,
												   .pressed = false}));
		FLOWUI_CHECK(service.poll(0));
		frame = service.frameInput(first, 0);
		FLOWUI_CHECK(frame && !frame->mouseDown[0] && frame->mouseX == 35);
		auto other = service.frameInput(second, 0);
		FLOWUI_CHECK(other && other->mouseX == 0);
	}
	service.shutdown();
}

void syntheticReplacementKeepsNativeSource() {
	InputState state;
	InputService service;
	FLOWUI_CHECK(service.initialize());
	FLOWUI_CHECK(service.registerTarget(1, state));
	FLOWUI_CHECK(state.sink().key({.key = Key::A, .pressed = true}));
	FLOWUI_CHECK(service.poll(0));
	FLOWUI_CHECK(service.frameInput(state, .1));
	FrameInput selected{};
	selected.dt = .1;
	selected.keyDown[keyCode(Key::B)] = true;
	selected.mouseX = 45;
	selected.mouseY = 50;
	selected.mouseDown[0] = true;
	selected.pointerInside = true;
	selected.windowFocused = false;
	selected.text = {U'λ'};
	const auto replacement = service.overrideFrameInput(state, selected);
	FLOWUI_CHECK(replacement && !replacement->keyDown[keyCode(Key::A)]);
	FLOWUI_CHECK(replacement->keyDown[keyCode(Key::B)] && replacement->mouseDown[0]);
	FLOWUI_CHECK(replacement->mouseX == 45 && replacement->text == selected.text);
	FLOWUI_CHECK(!replacement->windowFocused);
	FLOWUI_CHECK(!state.events().empty());
	const auto native = service.frameInput(state, .1);
	FLOWUI_CHECK(native && native->keyDown[keyCode(Key::A)] && !native->keyDown[keyCode(Key::B)]);
	service.shutdown();
}

void concurrentWorkerIngress() {
	InputState state;
	InputService service;
	FLOWUI_CHECK(service.initialize());
	FLOWUI_CHECK(service.registerTarget(1, state));
	std::atomic_bool emissionsSucceeded{true};
	auto produce = [&](InputDeviceId device) {
		for (std::size_t sample = 0; sample < 100; ++sample) {
			const auto pressed =
				state.sink().key({.device = device, .key = Key::A, .pressed = true});
			const auto text = state.sink().text({.device = device, .codepoint = U'x'});
			const auto released =
				state.sink().key({.device = device, .key = Key::A, .pressed = false});
			if (!pressed || !text || !released)
				emissionsSucceeded.store(false);
		}
	};
	std::thread first(produce, 10);
	std::thread second(produce, 20);
	first.join();
	second.join();
	FLOWUI_CHECK(emissionsSucceeded.load());
	FLOWUI_CHECK(service.poll(0));
	auto frame = service.frameInput(state, .01);
	FLOWUI_CHECK(frame && frame->text.size() == 200 && !frame->keyDown[keyCode(Key::A)]);
	FLOWUI_CHECK(state.events().size() == 600);
	std::array<bool, 2> held{};
	for (const auto& event : state.events()) {
		const auto* key = std::get_if<KeyEvent>(&event);
		if (!key)
			continue;
		const std::size_t deviceIndex = key->device == 10 ? 0 : 1;
		FLOWUI_CHECK(held[deviceIndex] != key->pressed);
		held[deviceIndex] = key->pressed;
	}
	FLOWUI_CHECK(!held[0] && !held[1]);
	service.shutdown();
}

struct TranslatorMetrics {
	std::size_t acquired = 0;
	std::size_t released = 0;
	std::size_t polls = 0;
	std::size_t resets = 0;
};

template <std::size_t Identity, bool FailAcquisition = false, bool FailPolling = false>
class SampleTranslator {
public:
	inline static TranslatorMetrics metrics{};
	[[nodiscard]] Status initialize(const InputTranslatorContext& context) noexcept {
		if (context.eventCapacity == 0)
			return unexpectedError(makeError(ErrorCode::PlatformInputQueueOverflow,
											 ErrorSite::InputManagerInitialize));
		++metrics.acquired;
		active_ = true;
		if constexpr (FailAcquisition) {
			shutdown();
			return unexpectedError(makeError(ErrorCode::PlatformInitializationFailed,
											 ErrorSite::InputManagerInitialize));
		}
		return {};
	}
	[[nodiscard]] Status poll(const InputTranslatorContext& context, InputSink& sink) noexcept {
		if (!active_)
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::InputBeginFrame));
		++metrics.polls;
		const auto emitted = sink.key({.device = Identity + 100,
						 .target = context.focusedTarget(),
						 .key = Key::A,
						 .pressed = true});
		if (!emitted) return emitted;
		if constexpr (FailPolling)
			return unexpectedError(makeError(ErrorCode::PlatformInitializationFailed, ErrorSite::InputBeginFrame));
		return {};
	}
	void resetTarget(WindowId target, InputSink& sink) noexcept {
		++metrics.resets;
		const auto status = sink.reset({.device = Identity + 100, .target = target});
		resetFailed_ = !status;
	}
	void shutdown() noexcept {
		if (active_) {
			++metrics.released;
			active_ = false;
		}
	}
	[[nodiscard]] bool resetFailed() const noexcept { return resetFailed_; }

private:
	bool active_ = false;
	bool resetFailed_ = false;
};

void translatorPackLifecycle() {
	using First = SampleTranslator<0>;
	using Second = SampleTranslator<1>;
	using Failing = SampleTranslator<2, true>;
	First::metrics = {};
	Second::metrics = {};
	Failing::metrics = {};
	const std::array<InputRoutingTarget, 1> targets{{{1, true, true}}};
	InputTranslatorContext context{.targets = targets};
	{
		InputTranslatorPack<First, Failing, Second> pack;
		const auto status = pack.initialize(context);
		FLOWUI_CHECK(!status);
		FLOWUI_CHECK(First::metrics.acquired == 1 && First::metrics.released == 1);
		FLOWUI_CHECK(Failing::metrics.acquired == 1 && Failing::metrics.released == 1);
		FLOWUI_CHECK(Second::metrics.acquired == 0);
		pack.shutdown();
		FLOWUI_CHECK(First::metrics.released == 1);
	}
	First::metrics = {};
	using PollFailure = SampleTranslator<3, false, true>;
	PollFailure::metrics = {};
	Second::metrics = {};
	{
		InputState cancelledState;
		InputService cancelledService;
		FLOWUI_CHECK(cancelledService.initialize());
		FLOWUI_CHECK(cancelledService.registerTarget(1, cancelledState));
		InputTranslatorPack<First, PollFailure, Second> pack;
		FLOWUI_CHECK(pack.initialize(context));
		FLOWUI_CHECK(!pack.poll(context, cancelledService.sink()));
		FLOWUI_CHECK(First::metrics.polls == 1 && PollFailure::metrics.polls == 1);
		FLOWUI_CHECK(Second::metrics.polls == 0);
		// Earlier translators emitted before failure; reject the tick and reset before consuming it.
		pack.resetTarget(1, cancelledService.sink());
		FLOWUI_CHECK(cancelledService.poll(.01));
		FLOWUI_CHECK(!cancelledService.keyDown(cancelledState, Key::A));
	}
	First::metrics = {};
	Second::metrics = {};
	InputState state;
	InputService service;
	FLOWUI_CHECK(service.initialize());
	FLOWUI_CHECK(service.registerTarget(1, state));
	{
		InputTranslatorPack<First, Second> pack;
		FLOWUI_CHECK(pack.initialize(context));
		FLOWUI_CHECK(pack.poll(context, service.sink()));
		FLOWUI_CHECK(service.poll(.01));
		FLOWUI_CHECK(service.keyDown(state, Key::A));
		FLOWUI_CHECK(First::metrics.polls == 1 && Second::metrics.polls == 1);
		pack.resetTarget(1, service.sink());
		FLOWUI_CHECK(!std::get<0>(pack.translators()).resetFailed());
		FLOWUI_CHECK(service.poll(.01));
		FLOWUI_CHECK(!service.keyDown(state, Key::A));
		pack.shutdown();
		pack.shutdown();
		FLOWUI_CHECK(First::metrics.released == 1 && Second::metrics.released == 1);
	}
	service.shutdown();
}

void targetRegistrationGrowsOutsidePolling() {
	std::vector<std::unique_ptr<InputState>> states;
	states.reserve(160);
	InputService service;
	FLOWUI_CHECK(service.initialize());
	for (WindowId target = 1; target <= 160; ++target) {
		states.emplace_back(
			std::make_unique<InputState>(1, InputQueueOverflowPolicy::DropNewest, 8));
		FLOWUI_CHECK(service.registerTarget(target, *states.back()));
	}
	FLOWUI_CHECK(service.sink().key({.device = 77, .target = 160, .key = Key::A, .pressed = true}));
	FLOWUI_CHECK(service.poll(.01));
	FLOWUI_CHECK(service.keyDown(*states.back(), Key::A));
	FLOWUI_CHECK(!service.keyDown(*states.front(), Key::A));
	FLOWUI_CHECK(!service.registerTarget(160, *states.front()));
	service.unregisterTarget(160);
	FLOWUI_CHECK(!service.keyDown(*states.back(), Key::A));
	service.shutdown();
}

void cancellationIsSeparateFromOrdinaryRelease() {
	InputState state;
	InputService service;
	FLOWUI_CHECK(service.initialize());
	FLOWUI_CHECK(service.registerTarget(1, state));
	auto consume = [&]() {
		FLOWUI_CHECK(service.poll(.01));
		const auto frame = service.frameInput(state, .01);
		FLOWUI_CHECK(frame);
		return *frame;
	};
	FLOWUI_CHECK(state.sink().pointerButton({.device = 10, .pressed = true}));
	FLOWUI_CHECK(consume().mouseDown[0]);
	FLOWUI_CHECK(!service.primaryPointerCanceled(state));
	FLOWUI_CHECK(state.sink().pointerButton({.device = 20, .pressed = true}));
	FLOWUI_CHECK(state.sink().connection({.device = 10, .connected = false}));
	FLOWUI_CHECK(consume().mouseDown[0]);
	FLOWUI_CHECK(!service.primaryPointerCanceled(state));
	FLOWUI_CHECK(state.sink().pointerButton({.device = 20, .pressed = false}));
	FLOWUI_CHECK(!consume().mouseDown[0]);
	FLOWUI_CHECK(!service.primaryPointerCanceled(state));
	FLOWUI_CHECK(state.sink().pointerButton({.device = 10, .pressed = true}));
	FLOWUI_CHECK(consume().mouseDown[0]);
	FLOWUI_CHECK(state.sink().connection({.device = 10, .connected = false}));
	FLOWUI_CHECK(!consume().mouseDown[0]);
	FLOWUI_CHECK(service.primaryPointerCanceled(state));
	FLOWUI_CHECK(!consume().mouseDown[0]);
	FLOWUI_CHECK(!service.primaryPointerCanceled(state));
	FLOWUI_CHECK(state.sink().pointerButton({.device = 10, .pressed = true}));
	FLOWUI_CHECK(consume().mouseDown[0]);
	FLOWUI_CHECK(state.sink().focus({.focused = false}));
	FLOWUI_CHECK(!consume().mouseDown[0]);
	FLOWUI_CHECK(service.primaryPointerCanceled(state));
	FLOWUI_CHECK(state.sink().focus({.focused = true}));
	FLOWUI_CHECK(
		state.sink().pointerButton({.device = 10, .kind = PointerKind::Touch, .pressed = true}));
	FLOWUI_CHECK(consume().mouseDown[0]);
	FLOWUI_CHECK(state.sink().pointerButton(
		{.device = 10, .kind = PointerKind::Touch, .phase = InputPhase::Cancel}));
	FLOWUI_CHECK(!consume().mouseDown[0]);
	FLOWUI_CHECK(service.primaryPointerCanceled(state));
	FLOWUI_CHECK(state.sink().pointerButton({.device = 10, .pressed = true}));
	FLOWUI_CHECK(consume().mouseDown[0]);
	service.resetTarget(1);
	FLOWUI_CHECK(!consume().mouseDown[0]);
	FLOWUI_CHECK(service.primaryPointerCanceled(state));
	FLOWUI_CHECK(state.sink().pointerButton({.device = 10, .pressed = true}));
	FLOWUI_CHECK(consume().mouseDown[0]);
	FLOWUI_CHECK(state.sink().connection({.device = 10, .connected = false}));
	FLOWUI_CHECK(state.sink().pointerButton({.device = 20, .pressed = true}));
	FLOWUI_CHECK(consume().mouseDown[0]);
	FLOWUI_CHECK(service.primaryPointerCanceled(state));
	// Suspension cancels the displayed capture even if release was queued without a frame.
	FLOWUI_CHECK(state.sink().pointerButton({.device = 20, .pressed = false}));
	FLOWUI_CHECK(service.poll(.01));
	service.resetTarget(1);
	FLOWUI_CHECK(!consume().mouseDown[0]);
	FLOWUI_CHECK(service.primaryPointerCanceled(state));
	FLOWUI_CHECK(state.sink().pointerButton({.device = 10, .pressed = true}));
	FLOWUI_CHECK(consume().mouseDown[0]);
	FLOWUI_CHECK(state.sink().pointerButton({.device = 10, .pressed = false}));
	FLOWUI_CHECK(service.poll(.01));
	for (std::size_t queued = 0; queued < state.sink().capacity(); ++queued)
		FLOWUI_CHECK(state.sink().text({.codepoint = U'x'}));
	FLOWUI_CHECK(!state.sink().text({.codepoint = U'y'}));
	FLOWUI_CHECK(!service.poll(.01));
	FLOWUI_CHECK(service.frameInput(state, .01));
	FLOWUI_CHECK(service.primaryPointerCanceled(state));
	service.shutdown();
}

void eventTimeViewportPointerSamples() {
	InputState state;
	InputService service;
	FLOWUI_CHECK(service.initialize());
	FLOWUI_CHECK(service.registerTarget(MainWindowId, state));
	FLOWUI_CHECK(state.sink().pointerMove({.device = 12, .contact = 8, .kind = PointerKind::Touch,
		.x = 9, .y = 23}));
	FLOWUI_CHECK(state.sink().pointerButton({.device = 12, .contact = 8, .kind = PointerKind::Touch,
		.pressed = true}));
	FLOWUI_CHECK(state.sink().pointerMove({.device = 12, .contact = 8, .kind = PointerKind::Touch,
		.x = 42, .y = 61, .inside = false}));
	FLOWUI_CHECK(state.sink().pointerButton({.device = 12, .contact = 8, .kind = PointerKind::Touch}));
	FLOWUI_CHECK(service.frameInput(state, .01));
	const auto events = state.pointerEvents();
	FLOWUI_CHECK(events.size() == 4);
	FLOWUI_CHECK(events[1].kind == PointerObservationKind::Press);
	FLOWUI_CHECK(events[1].pointer.horizontal == 9 && events[1].pointer.vertical == 23);
	FLOWUI_CHECK(events[1].pointer.buttons == 1 && events[1].pointer.inside);
	FLOWUI_CHECK(events[3].kind == PointerObservationKind::Release);
	FLOWUI_CHECK(events[3].pointer.horizontal == 42 && events[3].pointer.vertical == 61);
	FLOWUI_CHECK(events[3].pointer.contact == 8 && events[3].pointer.valid && !events[3].pointer.inside);
	FLOWUI_CHECK(state.pointers().empty());
	FLOWUI_CHECK(service.frameInput(state, .01));
	FLOWUI_CHECK(state.pointerEvents().empty());
	FLOWUI_CHECK(state.sink().pointerButton({.device = 21, .pressed = true}));
	FLOWUI_CHECK(state.sink().pointerButton({.device = 21}));
	FLOWUI_CHECK(service.frameInput(state, .01));
	const auto unpositioned = state.pointerEvents();
	FLOWUI_CHECK(unpositioned.size() == 2);
	FLOWUI_CHECK(!unpositioned.front().pointer.valid && !unpositioned.back().pointer.valid);
	service.shutdown();
}

void viewportPointerPresentationAndCapture() {
	using FlowUi::detail::renderer::resolveViewportCamera;
	using FlowUi::detail::viewport_input::ViewportFrameInput;
	InputState state;
	InputService service;
	FLOWUI_CHECK(service.initialize());
	FLOWUI_CHECK(service.registerTarget(MainWindowId, state));
	std::vector<std::byte> clayMemory(Clay_MinMemorySize());
	const auto arena = Clay_CreateArenaWithCapacityAndMemory(clayMemory.size(), clayMemory.data());
	struct ContextReset {
		Clay_Context* previous;
		~ContextReset() { Clay_SetCurrentContext(previous); }
	} reset{Clay_GetCurrentContext()};
	FLOWUI_CHECK(Clay_Initialize(arena, {220, 100}, {}) != nullptr);
	const auto image = CLAY_ID("viewport-pointer-test");
	const auto overlay = CLAY_ID("viewport-pointer-overlay");
	const auto build = [&](bool blockWithFloatingRoot) {
		Clay_BeginLayout();
		Clay_ElementDeclaration declaration{};
		declaration.layout.sizing = {CLAY_SIZING_FIXED(100), CLAY_SIZING_FIXED(100)};
		CLAY(image, declaration) {}
		if (blockWithFloatingRoot) {
			declaration.floating.attachTo = CLAY_ATTACH_TO_ROOT;
			declaration.floating.pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_CAPTURE;
			declaration.floating.zIndex = 5;
			CLAY(overlay, declaration) {}
		}
		static_cast<void>(Clay_EndLayout(0));
	};
	const auto viewport = ViewportId{1, 1};
	const std::array occurrences{ViewportImageOccurrence{
		.bounds = {0, 0, 100, 100}, .clip = {0, 0, 100, 100}, .occurrence = image.id}};
	const auto lens = FlowUi::test::requireValue(resolveViewportCamera(
		ViewportCamera{.center = {50, 25}}, ViewportWorldYAxis::Down, {100, 50}, 1));
	const auto panned = FlowUi::test::requireValue(resolveViewportCamera(
		ViewportCamera{.center = {150, 25}}, ViewportWorldYAxis::Down, {100, 50}, 2));
	ViewportFrameInput router;
	const auto begin = [&] {
		const auto frame = FlowUi::test::requireValue(service.frameInput(state, .01));
		FLOWUI_CHECK(router.begin(state, 1, 1, false, frame.windowFocused, false, 0));
	};
	FLOWUI_CHECK(state.sink().pointerMove({.x = 32, .y = 40}));
	begin();
	build(false);
	const auto first = FlowUi::test::requireValue(router.stage(viewport, lens, 1, occurrences));
	FLOWUI_CHECK(first.events.empty() && first.pointers.size() == 1);
	FLOWUI_CHECK(!first.pointers[0].presentedPosition);
	FLOWUI_CHECK(first.pointers[0].routedToOccurrence);
	FLOWUI_CHECK(first.pointers[0].candidatePosition->world == Point2D{32, 15});
	router.commit();

	begin();
	build(false);
	const auto stationary = FlowUi::test::requireValue(router.stage(viewport, panned, 2, occurrences));
	FLOWUI_CHECK(stationary.events.empty() && stationary.pointers.size() == 1);
	FLOWUI_CHECK(stationary.pointers[0].presentedPosition->world == Point2D{32, 15});
	FLOWUI_CHECK(stationary.pointers[0].candidatePosition->world == Point2D{132, 15});
	router.discard();

	FLOWUI_CHECK(state.sink().pointerMove({.x = 30, .y = 40}));
	FLOWUI_CHECK(state.sink().pointerButton({.pressed = true}));
	FLOWUI_CHECK(state.sink().pointerMove({.x = 150, .y = 40}));
	FLOWUI_CHECK(state.sink().pointerButton({}));
	begin();
	const auto input = router.input(viewport, image.id);
	FLOWUI_CHECK(input.events.size() == 4);
	FLOWUI_CHECK(input.events[1].kind == ViewportPointerEventKind::Press);
	FLOWUI_CHECK(input.events[1].presentedPosition->inside);
	FLOWUI_CHECK(input.events[1].presentedPosition->world == Point2D{30, 15});
	FLOWUI_CHECK(input.events[3].kind == ViewportPointerEventKind::Release);
	FLOWUI_CHECK(input.events[3].presentedPosition && !input.events[3].presentedPosition->inside);
	FLOWUI_CHECK(input.events[1].sequence < input.events[3].sequence);
	build(true);
	FLOWUI_CHECK(router.stage(viewport, panned, 2, occurrences));
	router.discard();

	FLOWUI_CHECK(state.sink().pointerMove({.x = 30, .y = 40}));
	FLOWUI_CHECK(state.sink().pointerButton({.pressed = true}));
	begin();
	const auto resumed = router.input(viewport, image.id);
	FLOWUI_CHECK(resumed.events.size() == 2);
	FLOWUI_CHECK(resumed.events[1].presentedPosition->configurationRevision == 1);
	FLOWUI_CHECK(resumed.events[1].presentedPosition->world == Point2D{30, 15});
	build(true);
	const auto candidate = FlowUi::test::requireValue(router.stage(viewport, panned, 2, occurrences));
	FLOWUI_CHECK(candidate.pointers.size() == 1);
	FLOWUI_CHECK(candidate.pointers[0].candidatePosition->world == Point2D{130, 15});
	router.commit();

	FLOWUI_CHECK(state.sink().focus({.focused = false}));
	begin();
	const auto canceled = router.input(viewport, image.id);
	FLOWUI_CHECK(canceled.events.size() == 1);
	FLOWUI_CHECK(canceled.events[0].kind == ViewportPointerEventKind::Cancel);
	FLOWUI_CHECK(state.sink().focus({.focused = true}));
	FLOWUI_CHECK(state.sink().pointerMove({.x = 30, .y = 40}));
	FLOWUI_CHECK(state.sink().pointerButton({.pressed = true}));
	begin();
	FLOWUI_CHECK(router.input(viewport, image.id).events.empty());

	build(false);
	FLOWUI_CHECK(router.stage(viewport, panned, 3, occurrences));
	router.commit();
	FLOWUI_CHECK(state.sink().pointerButton({}));
	FLOWUI_CHECK(state.sink().pointerButton({.pressed = true}));
	begin();
	router.commit();
	begin();
	const auto absent = router.input(viewport, image.id);
	FLOWUI_CHECK(absent.events.size() == 1);
	FLOWUI_CHECK(absent.events[0].kind == ViewportPointerEventKind::Cancel);
	FLOWUI_CHECK(absent.events[0].presentedPosition->contentRevision == 3);
	service.shutdown();
}

void viewportPointerNestedClipAndIndependentCapture() {
	using FlowUi::detail::renderer::resolveViewportCamera;
	using namespace FlowUi::detail::viewport_input;
	InputState state;
	InputService service;
	FLOWUI_CHECK(service.initialize());
	FLOWUI_CHECK(service.registerTarget(MainWindowId, state));
	std::vector<std::byte> clayMemory(Clay_MinMemorySize());
	const auto arena = Clay_CreateArenaWithCapacityAndMemory(clayMemory.size(), clayMemory.data());
	struct ContextReset {
		Clay_Context* previous;
		~ContextReset() { Clay_SetCurrentContext(previous); }
	} reset{Clay_GetCurrentContext()};
	FLOWUI_CHECK(Clay_Initialize(arena, {220, 100}, {}) != nullptr);
	const auto image = CLAY_ID("viewport-nested-image");
	const auto outer = CLAY_ID("viewport-outer-clip");
	const auto inner = CLAY_ID("viewport-inner-clip");
	const auto overlay = CLAY_ID("viewport-modal-root");
	const auto build = [&](bool modal) {
		Clay_BeginLayout();
		Clay_ElementDeclaration declaration{};
		declaration.layout.sizing = {CLAY_SIZING_FIXED(70), CLAY_SIZING_FIXED(90)};
		declaration.clip = {.horizontal = true, .vertical = true};
		CLAY(outer, declaration) {
			declaration.layout.sizing = {CLAY_SIZING_FIXED(95), CLAY_SIZING_FIXED(60)};
			CLAY(inner, declaration) {
				declaration.layout.sizing = {CLAY_SIZING_FIXED(100), CLAY_SIZING_FIXED(100)};
				declaration.clip = {};
				CLAY(image, declaration) {}
			}
		}
		declaration.floating.attachTo = CLAY_ATTACH_TO_ROOT;
		declaration.floating.pointerCaptureMode = modal
			? CLAY_POINTER_CAPTURE_MODE_CAPTURE : CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH;
		declaration.floating.zIndex = 5;
		CLAY(overlay, declaration) {}
		static_cast<void>(Clay_EndLayout(0));
	};
	const auto viewport = ViewportId{2, 1};
	const std::array occurrences{ViewportImageOccurrence{
		.bounds = {0, 0, 100, 100}, .clip = {0, 0, 70, 60}, .occurrence = image.id}};
	const auto camera = FlowUi::test::requireValue(resolveViewportCamera(
		ViewportCamera{.center = {50, 50}}, ViewportWorldYAxis::Down, {100, 100}, 1));
	ViewportFrameInput router;
	const auto begin = [&] {
		const auto frame = FlowUi::test::requireValue(service.frameInput(state, .01));
		FLOWUI_CHECK(router.begin(state, 1, 1, false, frame.windowFocused, false, 0));
	};
	begin();
	build(false);
	ClayHitSnapshot hits{};
	std::vector<int32_t> traversal{};
	FLOWUI_CHECK(captureClayHits(hits, traversal));
	const auto imageHit = std::ranges::find(hits.regions, image.id, &ClayHitRegion::occurrence);
	FLOWUI_CHECK(imageHit != hits.regions.end() && imageHit->clipped);
	FLOWUI_CHECK(imageHit->clip.x == 0 && imageHit->clip.y == 0 &&
		imageHit->clip.width == 70 && imageHit->clip.height == 60);
	FLOWUI_CHECK(router.stage(viewport, camera, 1, occurrences));
	router.commit();

	const auto move = [&](InputContactId contact, float x, float y) {
		FLOWUI_CHECK(state.sink().pointerMove({.device = 12, .contact = contact,
			.kind = PointerKind::Touch, .x = x, .y = y}));
	};
	const auto button = [&](InputContactId contact, bool pressed) {
		FLOWUI_CHECK(state.sink().pointerButton({.device = 12, .contact = contact,
			.kind = PointerKind::Touch, .pressed = pressed}));
	};
	move(1, 30, 40);
	button(1, true);
	move(2, 40, 35);
	button(2, true);
	move(3, 80, 56);
	button(3, true);
	move(4, 56, 70);
	button(4, true);
	begin();
	const auto pressed = router.input(viewport, image.id);
	FLOWUI_CHECK(pressed.events.size() == 4);
	FLOWUI_CHECK(pressed.events[1].pointer.contact == 1 && pressed.events[3].pointer.contact == 2);
	FLOWUI_CHECK(pressed.events[1].kind == ViewportPointerEventKind::Press &&
		pressed.events[3].kind == ViewportPointerEventKind::Press);
	build(true);
	FLOWUI_CHECK(router.stage(viewport, camera, 2, occurrences));
	router.commit();

	move(1, 85, 40);
	button(2, false);
	button(1, false);
	move(5, 35, 38);
	button(5, true);
	button(5, false);
	begin();
	const auto released = router.input(viewport, image.id);
	FLOWUI_CHECK(released.events.size() == 3);
	FLOWUI_CHECK(released.events[1].kind == ViewportPointerEventKind::Release &&
		released.events[1].pointer.contact == 2 && released.events[1].presentedPosition->inside);
	FLOWUI_CHECK(released.events[2].kind == ViewportPointerEventKind::Release &&
		released.events[2].pointer.contact == 1 && !released.events[2].presentedPosition->inside);
	begin();
	FLOWUI_CHECK(router.input(viewport, image.id).events.empty());
	service.shutdown();
}

} // namespace

int main() {
	FlowUi::test::Runner runner;
	runner.run("source contributions survive independent release and repeated polls",
			   contributionAndCadence);
	runner.run("ordered edges and focus cancellation", orderedEdgesAndFocus);
	runner.run("bounded Unicode text and ingress overflow cancellation", boundedTextAndOverflow);
	runner.run("per-window reset and logical navigation projection", routeDisableAndNavigation);
	runner.run("virtual pointer survives native refresh and touch capture handles many lifetimes",
			   pointerArbitrationAndContactLifetimes);
	runner.run("agentic replacement uses an independent semantic source",
			   syntheticReplacementKeepsNativeSource);
	runner.run("concurrent workers preserve ordered per-source bounded ingress",
			   concurrentWorkerIngress);
	runner.run("additional translator acquisition rollback and resource shutdown",
			   translatorPackLifecycle);
	runner.run("stable nonmovable target registration grows beyond initial reservation",
			   targetRegistrationGrowsOutsidePolling);
	runner.run("pointer cancellation differs from release and preserves other held sources",
			   cancellationIsSeparateFromOrdinaryRelease);
	runner.run("viewport event-time touch positions survive contact erasure", eventTimeViewportPointerSamples);
	runner.run("viewport input uses the accepted camera, capture and floating hit order",
			   viewportPointerPresentationAndCapture);
	runner.run("viewport input respects nested clips, modal roots and independent touch captures",
			   viewportPointerNestedClipAndIndependentCapture);
	return runner.finish();
}
