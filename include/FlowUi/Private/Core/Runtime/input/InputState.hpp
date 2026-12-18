#pragma once

#include "FlowUi/Private/Core/Runtime/input/InputQueue.hpp"
#include "FlowUi/Public/Contracts/input/InputSink.hpp"
#include <array>
#include <bitset>
#include <memory>
#include <span>
#include <vector>

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
namespace FlowUi::devSystems {
class MemorySampleSink;
struct DevContainerMemoryAccumulator;
}
#endif

namespace FlowUi::detail::input {

/** Snapshot of one semantic pointer in window coordinates. */
struct PointerSample {
	InputDeviceId device = 0;
	InputSourceId source = 0;
	InputContactId contact = 0;
	float horizontal = 0;
	float vertical = 0;
	PointerKind kind = PointerKind::Mouse;
	uint8_t buttons = 0;
	bool inside = false;
	bool valid = false;
};

enum class PointerObservationKind : uint8_t { Move, Press, Release, Scroll, Cancel };

/** Position and button state at the event, before a contact can be erased. */
struct PointerObservation {
	PointerSample pointer{};
	float scrollX = 0;
	float scrollY = 0;
	PointerObservationKind kind = PointerObservationKind::Move;
	PointerButton button = PointerButton::Primary;
	bool wholeSource = false;
	/** Secondary touch contacts remain available to viewports only. */
	bool primary = true;
};

/** Stable per-window semantic state. Native bindings borrow its sink until quiescence. */
class InputState final {
public:
	explicit InputState(
		std::size_t textCapacity = 4096,
		InputQueueOverflowPolicy overflowPolicy = InputQueueOverflowPolicy::DropNewest,
		std::size_t eventCapacity = 4096);
	InputState(const InputState&) = delete;
	InputState& operator=(const InputState&) = delete;
	/** Bound native event destination. */
	[[nodiscard]] InputSink& sink() noexcept { return sink_; }
	/** Compatibility accumulator, including independent development press-edge state. */
	[[nodiscard]] InputQueue& queue() noexcept { return queue_; }
	[[nodiscard]] const InputQueue& queue() const noexcept { return queue_; }
	/** Read-only ordered frame batch, valid until next frameInput/reset/unregister. */
	[[nodiscard]] std::span<const InputEvent> events() const noexcept {
		return syntheticFrame_ && syntheticState_ ? syntheticState_->events()
												  : std::span<const InputEvent>(frameEvents_);
	}
	/** Accepted semantic pointer observations in source order for the selected input stream. */
	[[nodiscard]] std::span<const PointerObservation> pointerEvents() const noexcept {
		return syntheticFrame_ && syntheticState_ ? syntheticState_->pointerEvents()
												  : std::span<const PointerObservation>(framePointerEvents_);
	}
	/** Current normalized pointers after the selected input batch was consumed. */
	[[nodiscard]] std::span<const PointerSample> pointers() const noexcept {
		return syntheticFrame_ && syntheticState_ ? syntheticState_->pointers()
												  : std::span<const PointerSample>(framePointers_);
	}
	/** Whether the selected pointer stream is the independent synthetic stream. */
	[[nodiscard]] bool syntheticFrame() const noexcept { return syntheticFrame_; }
	/** Observe normalized held state without consuming an event batch. */
	[[nodiscard]] bool keyDown(Key key) const noexcept;
	/** Current host focus after processing the latest native input. */
	[[nodiscard]] bool focused() const noexcept { return focused_; }
	/** Whether the consumed frame cancelled its primary gesture instead of releasing normally. */
	[[nodiscard]] bool primaryPointerCanceled() const noexcept {
		return syntheticFrame_ && syntheticState_ ? syntheticState_->primaryPointerCanceled()
												  : framePrimaryPointerCanceled_;
	}
	/** Process native ingress; duplicate sampled states create no extra edges. */
	[[nodiscard]] Status processPending() noexcept;
	/** Cancel all held sources and discard unconsumed batches/ingress. */
	void reset() noexcept;
	/** Identify the final stable AppWindow address's semantic destination. */
	void bindTarget(WindowId target) noexcept { target_ = target; }
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** Sample owned route, pointer and input event backing on the platform thread. */
	void appendDevMemorySamples(devSystems::MemorySampleSink& sink, WindowId window) const noexcept;
#endif

private:
	friend class InputService;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	void accumulateDevMemory(devSystems::DevContainerMemoryAccumulator& memory) const noexcept;
#endif
	struct Contribution {
		std::array<bool, FrameInput::kKeyboardKeyCount> keys{};
		std::array<bool, FrameInput::kMouseButtonCount> buttons{};
		InputDeviceId device = 0;
		InputSourceId source = 0;
		InputContactId contact = 0;
		std::uint64_t positionOrder = 0;
		float pointerX = 0;
		float pointerY = 0;
		PointerKind kind = PointerKind::Mouse;
		bool primary = true;
		bool pointerInside = false;
		bool pointerValid = false;
	};
	/** Native controls crossing a suspension boundary need an up before a new down. */
	struct NativeHolds {
		std::bitset<FrameInput::kKeyboardKeyCount> keys;
		std::bitset<FrameInput::kMouseButtonCount> buttons;
	};
	[[nodiscard]] Contribution* contribution(InputDeviceId device, InputSourceId source,
											 InputContactId contact = 0,
											 PointerKind kind = PointerKind::Mouse) noexcept;
	[[nodiscard]] Status accept(InputEvent event) noexcept;
	[[nodiscard]] static PointerSample sample(const Contribution& source) noexcept;
	void replacePendingWithReset() noexcept;
	void setFocus(bool focused) noexcept;
	void suspend() noexcept;
	void discardSuspendedInput() noexcept;
	void resetState() noexcept;
	void restorePointerProjection() noexcept;
	void cancel(InputDeviceId device = 0, InputSourceId source = 0) noexcept;
	void rebuildProjection() noexcept;
	[[nodiscard]] FrameInput consume(double deltaSeconds);

	InputQueue queue_;
	InputSink sink_;
	NativeHolds blockedNative_{};
	std::vector<InputEvent> ingress_;
	std::vector<InputEvent> pendingEvents_;
	std::vector<InputEvent> frameEvents_;
	std::vector<PointerObservation> pendingPointerEvents_;
	std::vector<PointerObservation> framePointerEvents_;
	std::vector<PointerSample> framePointers_;
	std::vector<Contribution> contributions_;
	std::unique_ptr<InputState> syntheticState_;
	WindowId target_ = InvalidWindowId;
	std::uint64_t frameSerial_ = 0;
	std::uint64_t syntheticFrameSerial_ = 0;
	std::uint64_t positionOrder_ = 0;
	bool focused_ = true;
	bool syntheticFrame_ = false;
	bool restoreProjectionAfterFrame_ = false;
	bool pendingPrimaryPointerCanceled_ = false;
	bool framePrimaryPointerCanceled_ = false;
	bool lastConsumedPrimaryPointerDown_ = false;
};

} // namespace FlowUi::detail::input
