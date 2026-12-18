#pragma once

#include <array>
#include <vector>

#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"
#include "FlowUi/Public/Core/Runtime/input/InputTypes.hpp"

namespace FlowUi::detail {

struct InputQueue {
	explicit InputQueue(
		std::size_t textCapacity = 4096,
		InputQueueOverflowPolicy overflowPolicy = InputQueueOverflowPolicy::DropNewest);

	void pushChar(char32_t c) noexcept;
	void pushKey(int key, bool down) noexcept;
#if FLOWUI_CONFIG_DEV_MODE
	/* Preserve native press edges, including a press/release between two polls. */
	void note_dev_shortcut_press(int key, uint8_t modifiers) noexcept {
		if (key >= 0 && static_cast<size_t>(key) < dev_shortcut_presses.size() && modifiers < 16)
			dev_shortcut_presses[static_cast<size_t>(key)] |=
				static_cast<uint16_t>(1u << modifiers);
	}
	std::array<uint16_t, FrameInput::kKeyboardKeyCount> dev_shortcut_presses{};
#endif
	void pushMouseButton(int mouseButton, bool down) noexcept;
	void pushScroll(float dx, float dy) noexcept;
	void setMousePos(float x, float y) noexcept;
	/* Update native pointer presence independently of stale cursor coordinates. */
	void setPointerInside(bool inside) noexcept { pointer_inside_ = inside; }
	[[nodiscard]] bool pointerInside() const noexcept { return pointer_inside_; }
	/* Preserve native focus independently of pointer presence. */
	void setWindowFocused(bool focused) noexcept { window_focused_ = focused; }
	void clearKeyboardState() noexcept;
	void clearMouseButtonsState() noexcept;
	[[nodiscard]] std::uint64_t takeDroppedTextInputCount() noexcept;

	FrameInput drain(double dt);
	std::vector<char32_t> queuedTextInput_;
	std::size_t textCapacity_ = 0;
	std::uint64_t droppedTextInputCount_ = 0;
	InputQueueOverflowPolicy overflowPolicy_ = InputQueueOverflowPolicy::DropNewest;
	float latestMouseX_ = 0.0f;
	float latestMouseY_ = 0.0f;
	float queuedScrollX_ = 0.0f;
	float queuedScrollY_ = 0.0f;
	std::array<bool, FrameInput::kKeyboardKeyCount> queuedKeysDown_{};

private:
	bool pointer_inside_ = false;
	bool window_focused_ = true;
	std::array<bool, FrameInput::kMouseButtonCount> queuedMouseButtonsDown_{};
};

} // namespace FlowUi::detail
