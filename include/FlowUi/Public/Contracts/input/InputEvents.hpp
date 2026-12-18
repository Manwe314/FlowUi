#pragma once

#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"
#include "FlowUi/Public/Contracts/input/Key.hpp"
#include <cstdint>
#include <variant>

namespace FlowUi {

/** @brief Stable device identity. Assign distinct nonzero IDs to additional devices.
 * Reserve NativeInputDevice for the platform. A DeviceResetEvent with ID zero
 * cancels every device on its target window. */
using InputDeviceId = std::uint64_t;
/** @brief Distinguish independent producers that share a device identity. */
using InputSourceId = std::uint64_t;
/** @brief Stable contact identity for a touch/pen lifetime. */
using InputContactId = std::uint64_t;
/** Reserved device ID for native keyboard and pointer input. */
inline constexpr InputDeviceId NativeInputDevice = 1;

/** @brief Pointer family used with the device, source and contact to identify a pointer. */
enum class PointerKind : std::uint8_t {
	Mouse, /**< Mouse pointer. */
	Touch, /**< Finger contact. */
	Pen, /**< Stylus contact. */
	Virtual /**< Synthetic pointer from a translator. */
};
/** @brief Button slots in FrameInput. Keep the same button and pointer identity
 * from press until release or cancellation. */
enum class PointerButton : std::uint8_t {
	Primary, /**< Primary activation, slot 0. */
	Secondary, /**< Secondary action, slot 1. */
	Middle, /**< Middle button, slot 2. */
	Back, /**< Back button, slot 3. */
	Forward /**< Forward button, slot 4. */
};
/** @brief Lifetime of one action or contact from the same source.
 * Navigation holds the projected key on Begin and Update. For pointer buttons,
 * the pressed flag supplies the transition unless the phase is Cancel. */
enum class InputPhase : std::uint8_t {
	Begin, /**< Start a new action or contact. */
	Update, /**< Continue the current action or contact. */
	End, /**< Finish normally. */
	Cancel /**< Abandon the action or contact without a normal release. */
};
/** @brief Navigation intents projected into the source's FrameInput key state.
 * End and Cancel clear the projected keys. NavigationAction::Cancel itself
 * means Escape and has its own phases. */
enum class NavigationAction : std::uint8_t {
	Left, /**< Left arrow. */
	Right, /**< Right arrow. */
	Up, /**< Up arrow. */
	Down, /**< Down arrow. */
	Next, /**< Tab for forward traversal. */
	Previous, /**< Left Shift and Tab for backward traversal. */
	Activate, /**< Enter to accept. */
	Cancel /**< Escape to dismiss. */
};

/** @brief A physical key transition. Modifiers use Ctrl=1, Shift=2, Alt=4, Super=8. */
struct KeyEvent {
	/** Stable producer device identity; NativeInputDevice denotes the native keyboard/mouse. */
	InputDeviceId device = NativeInputDevice;
	/** Semantic target window; use a live routed destination. */
	WindowId target = InvalidWindowId;
	/** Independent producer identity within the device; preserve it across matching events. */
	InputSourceId source = 0;
	/** Supported semantic key, independent of the external SDK encoding. */
	Key key = Key::Space;
	/** True for press, false for release. */
	bool pressed = false;
	/** Modifier mask: Control=1, Shift=2, Alt=4, Super=8; no other bits are accepted. */
	std::uint8_t modifiers = 0;
};
/** @brief Committed Unicode scalar value; never synthesized from physical key codes. */
struct TextInputEvent {
	/** Stable producer device identity; NativeInputDevice denotes the native keyboard/mouse. */
	InputDeviceId device = NativeInputDevice;
	/** Semantic target window; use a live routed destination. */
	WindowId target = InvalidWindowId;
	/** Independent producer identity within the device; preserve it across matching events. */
	InputSourceId source = 0;
	/** Committed Unicode scalar; surrogate codepoints and values above 0x10ffff are rejected. */
	char32_t codepoint = U'\0';
};
/** @brief Window-space pointer coordinates. The runtime converts to layout space once. */
struct PointerMoveEvent {
	/** Stable producer device identity; NativeInputDevice denotes the native keyboard/mouse. */
	InputDeviceId device = NativeInputDevice;
	/** Semantic target window; use a live routed destination. */
	WindowId target = InvalidWindowId;
	/** Independent producer identity within the device; preserve it across matching events. */
	InputSourceId source = 0;
	/** Stable touch/pen contact identity for its complete lifetime. */
	InputContactId contact = 0;
	/** Pointer family; additional virtual devices need not impersonate a mouse. */
	PointerKind kind = PointerKind::Mouse;
	/** Finite horizontal coordinate in window space. */
	float x = 0.0f;
	/** Finite vertical coordinate in window space. */
	float y = 0.0f;
	/** Whether this pointer is inside the destination window. */
	bool inside = true;
};
/** @brief Button transition for one pointer. Preserve device, source, kind and contact.
 * Touch and pen capture routes the contact to its original target through release
 * or cancellation. A normal release can retain final coordinates for the frame.
 * Cancellation ends capture without activating a release action. */
struct PointerButtonEvent {
	/** Stable producer device identity; NativeInputDevice denotes the native keyboard/mouse. */
	InputDeviceId device = NativeInputDevice;
	/** Semantic target window; use a live routed destination. */
	WindowId target = InvalidWindowId;
	/** Independent producer identity within the device; preserve it across matching events. */
	InputSourceId source = 0;
	/** Stable touch/pen contact identity for its complete lifetime. */
	InputContactId contact = 0;
	/** Pointer family; additional virtual devices need not impersonate a mouse. */
	PointerKind kind = PointerKind::Mouse;
	/** One of Primary, Secondary, Middle, Back or Forward. */
	PointerButton button = PointerButton::Primary;
	/** True for press, false for release. */
	bool pressed = false;
	/** Begin, Update, End or Cancel for the same contact/action lifetime. */
	InputPhase phase = InputPhase::Update;
};
/** @brief Scroll magnitude in native window input units. */
struct ScrollInputEvent {
	/** Stable producer device identity; NativeInputDevice denotes the native keyboard/mouse. */
	InputDeviceId device = NativeInputDevice;
	/** Semantic target window; use a live routed destination. */
	WindowId target = InvalidWindowId;
	/** Independent producer identity within the device; preserve it across matching events. */
	InputSourceId source = 0;
	/** Finite horizontal scroll delta in native window input units. */
	float x = 0.0f;
	/** Finite vertical scroll delta in native window input units. */
	float y = 0.0f;
};
/** @brief Observed host focus; losing focus cancels held contributions. */
struct FocusInputEvent {
	/** Semantic target window; use a live routed destination. */
	WindowId target = InvalidWindowId;
	/** Observed native focus; loss of focus cancels held input when consumed. */
	bool focused = true;
};
/** @brief Device cancellation/disconnection; zero device clears all contributions on the target. */
struct DeviceResetEvent {
	/** Device to cancel. Zero cancels all devices and sources on the target. */
	InputDeviceId device = 0;
	/** Semantic target window; use a live routed destination. */
	WindowId target = InvalidWindowId;
	/** For a nonzero device, zero resets all its sources. Otherwise select one source. */
	InputSourceId source = 0;
};
/** @brief Connection notification; disconnection also cancels the device's held input. */
struct DeviceConnectionEvent {
	/** Stable producer device identity; NativeInputDevice denotes the native keyboard/mouse. */
	InputDeviceId device = NativeInputDevice;
	/** Semantic target window; use a live routed destination. */
	WindowId target = InvalidWindowId;
	/** Independent producer identity within the device; preserve it across matching events. */
	InputSourceId source = 0;
	/** Observed device connection; disconnection cancels its held input when consumed. */
	bool connected = true;
};
/** @brief Logical action with an explicit lifetime and optional analog magnitude. */
struct NavigationInputEvent {
	/** Stable producer device identity; NativeInputDevice denotes the native keyboard/mouse. */
	InputDeviceId device = NativeInputDevice;
	/** Semantic target window; use a live routed destination. */
	WindowId target = InvalidWindowId;
	/** Independent producer identity within the device; preserve it across matching events. */
	InputSourceId source = 0;
	/** Semantic navigation intent projected to compatibility input. */
	NavigationAction action = NavigationAction::Activate;
	/** Begin, Update, End or Cancel for the same contact/action lifetime. */
	InputPhase phase = InputPhase::Begin;
	/** Finite analog magnitude associated with the logical action. */
	float magnitude = 1.0f;
};
/** @brief Ordered, allocation-free event value. Additional contacts remain visible in this stream. */
using InputEvent =
	std::variant<KeyEvent, TextInputEvent, PointerMoveEvent, PointerButtonEvent, ScrollInputEvent,
				 FocusInputEvent, DeviceResetEvent, DeviceConnectionEvent, NavigationInputEvent>;

} // namespace FlowUi
