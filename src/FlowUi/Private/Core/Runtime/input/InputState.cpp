#include "FlowUi/Private/Core/Runtime/input/InputState.hpp"
#include <algorithm>
#include <optional>
#include <type_traits>

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#endif

namespace FlowUi::detail::input {
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void InputState::appendDevMemorySamples(devSystems::MemorySampleSink& sink,
									   WindowId window) const noexcept {
	devSystems::DevContainerMemoryAccumulator memory{};
	memory.flags = devSystems::MemorySampleFlag::None;
	accumulateDevMemory(memory);
	devSystems::appendManagerSample(sink, devSystems::memory_sources::kInputWindow.id, memory,
									window);
}

void InputState::accumulateDevMemory(devSystems::DevContainerMemoryAccumulator& memory) const noexcept {
	memory.add(queue_.queuedTextInput_);
	memory.add(ingress_);
	memory.add(pendingEvents_);
	memory.add(frameEvents_);
	memory.add(pendingPointerEvents_);
	memory.add(framePointerEvents_);
	memory.add(framePointers_);
	memory.add(contributions_);
	const auto pending = sink_.devStorage();
	memory.liveBytes += pending.events * sizeof(InputEvent);
	memory.capacityBytes += pending.capacity * sizeof(InputEvent);
	memory.objectCount += pending.events;
	memory.capacityCount += pending.capacity;
	if (syntheticState_) {
		memory.liveBytes += sizeof(InputState);
		memory.capacityBytes += sizeof(InputState);
		++memory.objectCount;
		++memory.capacityCount;
		syntheticState_->accumulateDevMemory(memory);
	}
}
#endif

namespace {
[[nodiscard]] Status overflowStatus(WindowId target) noexcept {
	return unexpectedError(
		makeError(ErrorCode::PlatformInputQueueOverflow, ErrorSite::InputQueueEvent, target));
}
[[nodiscard]] Key navigationKey(NavigationAction action) noexcept {
	switch (action) {
	case NavigationAction::Left:
		return Key::Left;
	case NavigationAction::Right:
		return Key::Right;
	case NavigationAction::Up:
		return Key::Up;
	case NavigationAction::Down:
		return Key::Down;
	case NavigationAction::Next:
	case NavigationAction::Previous:
		return Key::Tab;
	case NavigationAction::Activate:
		return Key::Enter;
	case NavigationAction::Cancel:
		return Key::Escape;
	}
	return Key::Escape;
}
} // namespace

InputState::InputState(std::size_t textCapacity, InputQueueOverflowPolicy overflowPolicy,
					   std::size_t eventCapacity)
	: queue_(textCapacity, overflowPolicy) {
	detail::requireApiSuccess(sink_.initialize(eventCapacity));
	ingress_.reserve(eventCapacity);
	pendingEvents_.reserve(eventCapacity);
	frameEvents_.reserve(eventCapacity);
	pendingPointerEvents_.reserve(eventCapacity);
	framePointerEvents_.reserve(eventCapacity);
	contributions_.reserve(128);
	framePointers_.reserve(contributions_.capacity());
}

bool InputState::keyDown(Key key) const noexcept {
	const auto slot = keySlot(key);
	return slot && queue_.queuedKeysDown_[*slot];
}

InputState::Contribution* InputState::contribution(InputDeviceId device, InputSourceId source,
												   InputContactId contact,
												   PointerKind kind) noexcept {
	const auto found = std::find_if(
		contributions_.begin(), contributions_.end(), [&](const Contribution& candidate) {
			return candidate.device == device && candidate.source == source &&
				   candidate.contact == contact && candidate.kind == kind;
		});
	if (found != contributions_.end())
		return &*found;
	if (contributions_.size() == contributions_.capacity())
		return nullptr;
	Contribution added{};
	added.device = device;
	added.source = source;
	added.contact = contact;
	added.kind = kind;
	if (kind == PointerKind::Touch || kind == PointerKind::Pen)
		added.primary = std::none_of(contributions_.begin(), contributions_.end(),
									 [](const Contribution& candidate) {
										 return (candidate.kind == PointerKind::Touch ||
												 candidate.kind == PointerKind::Pen) &&
												candidate.primary && candidate.buttons[0];
									 });
	contributions_.emplace_back(added);
	return &contributions_.back();
}

void InputState::rebuildProjection() noexcept {
	queue_.clearKeyboardState();
	queue_.clearMouseButtonsState();
	for (const auto& source : contributions_) {
		for (std::size_t keyIndex = 0; keyIndex < source.keys.size(); ++keyIndex)
			if (source.keys[keyIndex])
				queue_.pushKey(static_cast<int>(keyIndex), true);
		if (source.primary)
			for (std::size_t buttonIndex = 0; buttonIndex < source.buttons.size(); ++buttonIndex)
				if (source.buttons[buttonIndex])
					queue_.pushMouseButton(static_cast<int>(buttonIndex), true);
	}
}

void InputState::restorePointerProjection() noexcept {
	restoreProjectionAfterFrame_ = false;
	Contribution* latest = nullptr;
	for (auto& candidate : contributions_) {
		if (candidate.primary && candidate.pointerValid &&
			(!latest || candidate.positionOrder > latest->positionOrder))
			latest = &candidate;
	}
	if (latest) {
		latest->positionOrder = ++positionOrder_;
		queue_.setMousePos(latest->pointerX, latest->pointerY);
	}
	queue_.setPointerInside(latest && latest->pointerInside);
}

void InputState::cancel(InputDeviceId device, InputSourceId source) noexcept {
	if (device == 0 || (device == NativeInputDevice && source == 0))
		blockedNative_ = {};
	const bool canceledPrimaryHeld = std::any_of(
		contributions_.begin(), contributions_.end(), [&](const Contribution& contribution) {
			return contribution.primary && contribution.buttons[0] &&
				   (device == 0 || (contribution.device == device &&
									(source == 0 || contribution.source == source)));
		});
	std::erase_if(contributions_, [&](const Contribution& contribution) {
		return device == 0 ||
			   (contribution.device == device && (source == 0 || contribution.source == source));
	});
	rebuildProjection();
	restorePointerProjection();
	if (canceledPrimaryHeld && std::none_of(contributions_.begin(), contributions_.end(),
											[](const Contribution& contribution) {
												return contribution.primary &&
													   contribution.buttons[0];
											}))
		pendingPrimaryPointerCanceled_ = true;
}

void InputState::setFocus(bool focused) noexcept {
	focused_ = focused;
	queue_.setWindowFocused(focused);
}

void InputState::suspend() noexcept {
	// Preserve only the native keyboard/mouse levels. Other translators cancel their
	// own contributions on resetTarget. The first disabled poll also drains this pump.
	auto held = blockedNative_;
	for (const auto& source : contributions_) {
		if (source.device != NativeInputDevice || source.source != 0 ||
			source.kind != PointerKind::Mouse || source.contact != 0)
			continue;
		for (std::size_t index = 0; index < source.keys.size(); ++index)
			held.keys[index] = held.keys[index] || source.keys[index];
		for (std::size_t index = 0; index < source.buttons.size(); ++index)
			held.buttons[index] = held.buttons[index] || source.buttons[index];
	}
	resetState();
	setFocus(false);
	blockedNative_ = held;
}

void InputState::discardSuspendedInput() noexcept {
	bool overflow = false;
	sink_.take(ingress_, overflow);
	// A lost release cannot keep a control blocked indefinitely.
	if (overflow) {
		blockedNative_ = {};
		ingress_.clear();
		return;
	}
	for (const auto& event : ingress_) {
		if (const auto* key = std::get_if<KeyEvent>(&event)) {
			if (key->device == NativeInputDevice && key->source == 0)
				blockedNative_.keys[*keySlot(key->key)] = key->pressed;
		} else if (const auto* button = std::get_if<PointerButtonEvent>(&event)) {
			if (button->device == NativeInputDevice && button->source == 0 &&
				button->kind == PointerKind::Mouse && button->contact == 0)
				blockedNative_.buttons[static_cast<std::size_t>(button->button)] =
					button->pressed && button->phase != InputPhase::Cancel;
		} else if (const auto* focus = std::get_if<FocusInputEvent>(&event)) {
			if (!focus->focused)
				blockedNative_ = {};
		} else if (const auto* reset = std::get_if<DeviceResetEvent>(&event)) {
			if (reset->device == 0 || (reset->device == NativeInputDevice && reset->source == 0))
				blockedNative_ = {};
		} else if (const auto* connection = std::get_if<DeviceConnectionEvent>(&event)) {
			if (!connection->connected && connection->device == NativeInputDevice &&
				connection->source == 0)
				blockedNative_ = {};
		}
	}
	ingress_.clear();
}

void InputState::reset() noexcept {
	sink_.clear();
	resetState();
}

void InputState::resetState() noexcept {
	pendingPrimaryPointerCanceled_ =
		pendingPrimaryPointerCanceled_ || lastConsumedPrimaryPointerDown_;
	lastConsumedPrimaryPointerDown_ = false;
	cancel();
	if (syntheticState_)
		syntheticState_->reset();
	contributions_.clear();
	ingress_.clear();
	pendingEvents_.clear();
	pendingPointerEvents_.clear();
	if (pendingPointerEvents_.capacity() != 0)
		pendingPointerEvents_.emplace_back(PointerObservation{
			.kind = PointerObservationKind::Cancel, .wholeSource = true});
	frameEvents_.clear();
	framePointerEvents_.clear();
	framePointers_.clear();
	frameSerial_ = 0;
	positionOrder_ = 0;
	syntheticFrameSerial_ = 0;
	syntheticFrame_ = false;
	framePrimaryPointerCanceled_ = false;
	queue_.clearKeyboardState();
	queue_.clearMouseButtonsState();
	queue_.queuedTextInput_.clear();
	queue_.droppedTextInputCount_ = 0;
	queue_.queuedScrollX_ = 0;
	queue_.queuedScrollY_ = 0;
#if FLOWUI_CONFIG_DEV_MODE
	queue_.dev_shortcut_presses.fill(0);
#endif
}

PointerSample InputState::sample(const Contribution& source) noexcept {
	uint8_t buttons = 0;
	for (size_t buttonIndex = 0; buttonIndex < source.buttons.size(); ++buttonIndex)
		if (source.buttons[buttonIndex])
			buttons |= static_cast<uint8_t>(1u << buttonIndex);
	return {.device = source.device,
			.source = source.source,
			.contact = source.contact,
			.horizontal = source.pointerX,
			.vertical = source.pointerY,
			.kind = source.kind,
			.buttons = buttons,
			.inside = source.pointerInside,
			.valid = source.pointerValid};
}

void InputState::replacePendingWithReset() noexcept {
	pendingEvents_.clear();
	pendingPointerEvents_.clear();
	if (pendingEvents_.capacity() != 0)
		pendingEvents_.emplace_back(DeviceResetEvent{.target = target_});
	if (pendingPointerEvents_.capacity() != 0)
		pendingPointerEvents_.emplace_back(PointerObservation{
			.kind = PointerObservationKind::Cancel, .wholeSource = true});
}

Status InputState::accept(InputEvent event) noexcept {
	bool changed = true;
	Status status{};
	std::optional<PointerObservation> observation;
	std::visit(
		[&](auto& value) {
			using Event = std::decay_t<decltype(value)>;
			if (value.target != InvalidWindowId && value.target != target_) {
				status = unexpectedError(makeError(ErrorCode::InvalidWindowId,
												   ErrorSite::InputQueueEvent, value.target));
				return;
			}
			value.target = target_;
			if constexpr (std::is_same_v<Event, FocusInputEvent>) {
				changed = focused_ != value.focused;
				setFocus(value.focused);
				if (!value.focused) {
					cancel();
					observation = PointerObservation{
						.kind = PointerObservationKind::Cancel, .wholeSource = true};
				}
			} else if constexpr (std::is_same_v<Event, DeviceResetEvent>) {
				cancel(value.device, value.source);
				observation = PointerObservation{
					.pointer = {.device = value.device, .source = value.source},
					.kind = PointerObservationKind::Cancel,
					.wholeSource = true};
			} else if constexpr (std::is_same_v<Event, DeviceConnectionEvent>) {
				if (!value.connected) {
					cancel(value.device, value.source);
					observation = PointerObservation{
						.pointer = {.device = value.device, .source = value.source},
						.kind = PointerObservationKind::Cancel,
						.wholeSource = true};
				}
			} else if constexpr (std::is_same_v<Event, TextInputEvent>) {
				if (!focused_) {
					changed = false;
					return;
				}
				queue_.pushChar(value.codepoint);
			} else if constexpr (std::is_same_v<Event, ScrollInputEvent>) {
				if (!focused_) {
					changed = false;
					return;
				}
				queue_.pushScroll(value.x, value.y);
				changed = value.x != 0 || value.y != 0;
				const auto source = std::find_if(
					contributions_.begin(), contributions_.end(), [&](const Contribution& candidate) {
						return candidate.device == value.device && candidate.source == value.source &&
							   candidate.primary && candidate.pointerValid;
					});
				observation = PointerObservation{
					.pointer = source == contributions_.end()
								   ? PointerSample{.device = value.device, .source = value.source}
								   : sample(*source),
					.scrollX = value.x,
					.scrollY = value.y,
					.kind = PointerObservationKind::Scroll};
			} else if constexpr (std::is_same_v<Event, KeyEvent>) {
				if (!focused_ && value.pressed) {
					changed = false;
					return;
				}
				const auto slot = keySlot(value.key);
				if (!slot) {
					status = unexpectedError(
						makeError(ErrorCode::InputRangeInvalid, ErrorSite::InputQueueEvent));
					return;
				}
				if (value.device == NativeInputDevice && value.source == 0 &&
					blockedNative_.keys[*slot]) {
					blockedNative_.keys[*slot] = value.pressed;
					changed = false;
					return;
				}
				auto* source = contribution(value.device, value.source);
				if (!source) {
					status = overflowStatus(target_);
					return;
				}
				changed = source->keys[*slot] != value.pressed;
				source->keys[*slot] = value.pressed;
#if FLOWUI_CONFIG_DEV_MODE
				if (changed && value.pressed)
					queue_.note_dev_shortcut_press(keyCode(value.key), value.modifiers);
#endif
				if (changed)
					rebuildProjection();
			} else if constexpr (std::is_same_v<Event, NavigationInputEvent>) {
				if (!focused_ && value.phase != InputPhase::End &&
					value.phase != InputPhase::Cancel) {
					changed = false;
					return;
				}
				auto* source = contribution(value.device, value.source);
				if (!source) {
					status = overflowStatus(target_);
					return;
				}
				const bool down =
					value.phase == InputPhase::Begin || value.phase == InputPhase::Update;
				const auto slot = static_cast<std::size_t>(navigationKey(value.action));
				changed = source->keys[slot] != down;
				source->keys[slot] = down;
				if (value.action == NavigationAction::Previous)
					source->keys[static_cast<std::size_t>(Key::LeftShift)] = down;
				if (changed)
					rebuildProjection();
			} else if constexpr (std::is_same_v<Event, PointerMoveEvent>) {
				auto* source = contribution(value.device, value.source, value.contact, value.kind);
				if (!source) {
					status = overflowStatus(target_);
					return;
				}
				changed = !source->pointerValid || source->pointerX != value.x ||
						  source->pointerY != value.y || source->pointerInside != value.inside;
				source->pointerX = value.x;
				source->pointerY = value.y;
				source->pointerInside = value.inside;
				source->pointerValid = true;
				observation = PointerObservation{.pointer = sample(*source)};
				const bool anotherContactCaptured =
					std::any_of(contributions_.begin(), contributions_.end(),
								[&](const Contribution& candidate) {
									return &candidate != source && candidate.primary &&
										   candidate.buttons[0] &&
										   (candidate.kind == PointerKind::Touch ||
											candidate.kind == PointerKind::Pen);
								});
				if (source->primary && changed && !anotherContactCaptured) {
					restoreProjectionAfterFrame_ = false;
					source->positionOrder = ++positionOrder_;
					queue_.setMousePos(value.x, value.y);
					queue_.setPointerInside(value.inside);
				}
			} else if constexpr (std::is_same_v<Event, PointerButtonEvent>) {
				if (!focused_ && value.pressed) {
					changed = false;
					return;
				}
				const auto button = static_cast<std::size_t>(value.button);
				if (value.device == NativeInputDevice && value.source == 0 &&
					value.kind == PointerKind::Mouse && value.contact == 0 &&
					blockedNative_.buttons[button]) {
					blockedNative_.buttons[button] =
						value.pressed && value.phase != InputPhase::Cancel;
					changed = false;
					return;
				}
				auto* source = contribution(value.device, value.source, value.contact, value.kind);
				if (!source) {
					status = overflowStatus(target_);
					return;
				}
				const bool pressed = value.pressed && value.phase != InputPhase::Cancel;
				const bool canceledPrimaryHeld = value.phase == InputPhase::Cancel && button == 0 &&
												 source->primary && source->buttons[0];
				if (pressed && !source->buttons[button] &&
					(value.kind == PointerKind::Touch || value.kind == PointerKind::Pen)) {
					source->primary =
						std::none_of(contributions_.begin(), contributions_.end(),
									 [&](const Contribution& candidate) {
										 return &candidate != source && candidate.primary &&
												candidate.buttons[0] &&
												(candidate.kind == PointerKind::Touch ||
												 candidate.kind == PointerKind::Pen);
									 });
				}
				changed = source->buttons[button] != pressed;
				source->buttons[button] = pressed;
				observation = PointerObservation{
					.pointer = sample(*source),
					.kind = value.phase == InputPhase::Cancel ? PointerObservationKind::Cancel
														  : pressed ? PointerObservationKind::Press
																	: PointerObservationKind::Release,
					.button = value.button,
					.primary = source->primary};
				if (!pressed &&
					(value.kind == PointerKind::Touch || value.kind == PointerKind::Pen)) {
					const bool projected = source->pointerValid && source->primary &&
										   source->positionOrder == positionOrder_;
					std::erase_if(contributions_, [&](const Contribution& candidate) {
						return candidate.device == value.device &&
							   candidate.source == value.source &&
							   candidate.contact == value.contact && candidate.kind == value.kind;
					});
					if (value.phase == InputPhase::Cancel) {
						restorePointerProjection();
					} else if (projected) {
						// Keep the final contact coordinates for this frame's release. A
						// retired contact cannot supply hover on subsequent frames.
						queue_.setPointerInside(false);
						restoreProjectionAfterFrame_ = true;
					}
				}
				if (changed)
					rebuildProjection();
				if (canceledPrimaryHeld &&
					std::none_of(contributions_.begin(), contributions_.end(),
								 [](const Contribution& contribution) {
									 return contribution.primary && contribution.buttons[0];
								 }))
					pendingPrimaryPointerCanceled_ = true;
			}
		},
		event);
	const bool trackPointer = observation && (changed || observation->kind == PointerObservationKind::Cancel);
	if (!status || (changed && pendingEvents_.size() == pendingEvents_.capacity()) ||
		(trackPointer && pendingPointerEvents_.size() == pendingPointerEvents_.capacity())) {
		pendingPrimaryPointerCanceled_ =
			pendingPrimaryPointerCanceled_ || lastConsumedPrimaryPointerDown_;
		cancel();
		replacePendingWithReset();
		return status ? overflowStatus(target_) : status;
	}
	if (changed)
		pendingEvents_.emplace_back(std::move(event));
	if (trackPointer)
		pendingPointerEvents_.emplace_back(*observation);
	return {};
}

Status InputState::processPending() noexcept {
	bool overflow = false;
	sink_.take(ingress_, overflow);
	if (overflow) {
		pendingPrimaryPointerCanceled_ =
			pendingPrimaryPointerCanceled_ || lastConsumedPrimaryPointerDown_;
		cancel();
		ingress_.clear();
		replacePendingWithReset();
		return overflowStatus(target_);
	}
	for (const auto& event : ingress_) {
		const auto status = accept(event);
		if (!status) {
			ingress_.clear();
			return status;
		}
	}
	ingress_.clear();
	return {};
}

FrameInput InputState::consume(double deltaSeconds) {
	auto frame = queue_.drain(deltaSeconds);
	if (restoreProjectionAfterFrame_)
		restorePointerProjection();
	lastConsumedPrimaryPointerDown_ = frame.mouseDown[0];
	++frameSerial_;
	syntheticFrame_ = false;
	framePrimaryPointerCanceled_ = pendingPrimaryPointerCanceled_;
	pendingPrimaryPointerCanceled_ = false;
	frameEvents_.clear();
	frameEvents_.swap(pendingEvents_);
	framePointerEvents_.clear();
	framePointerEvents_.swap(pendingPointerEvents_);
	framePointers_.clear();
	for (const auto& source : contributions_) {
		const auto pointer = sample(source);
		if (pointer.valid || pointer.buttons != 0)
			framePointers_.emplace_back(pointer);
	}
	return frame;
}

} // namespace FlowUi::detail::input
