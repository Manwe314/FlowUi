#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace FlowUi {

/** @brief Physical key identities used by FrameInput and shortcut chords.
 *
 * Providers translate native events into these stable slots. Gaps, including zero,
 * are reserved. Use keyFromCode() when importing integers. A key position carries
 * no committed character or keyboard layout. Read TextInputEvent for Unicode text. */
enum class Key : std::uint16_t {
	Space = 32, /**< Space key. */
	Apostrophe = 39, /**< Apostrophe key. */
	Comma = 44, /**< Comma key. */
	Minus = 45, /**< Main minus key. */
	Period = 46, /**< Period key. */
	Slash = 47, /**< Slash key. */
	Digit0 = 48, /**< Number row 0. */
	Digit1 = 49, /**< Number row 1. */
	Digit2 = 50, /**< Number row 2. */
	Digit3 = 51, /**< Number row 3. */
	Digit4 = 52, /**< Number row 4. */
	Digit5 = 53, /**< Number row 5. */
	Digit6 = 54, /**< Number row 6. */
	Digit7 = 55, /**< Number row 7. */
	Digit8 = 56, /**< Number row 8. */
	Digit9 = 57, /**< Number row 9. */
	Semicolon = 59, /**< Semicolon key. */
	Equal = 61, /**< Main equals key. */
	A = 65, /**< A key. */
	B = 66, /**< B key. */
	C = 67, /**< C key. */
	D = 68, /**< D key. */
	E = 69, /**< E key. */
	F = 70, /**< F key. */
	G = 71, /**< G key. */
	H = 72, /**< H key. */
	I = 73, /**< I key. */
	J = 74, /**< J key. */
	K = 75, /**< K key. */
	L = 76, /**< L key. */
	M = 77, /**< M key. */
	N = 78, /**< N key. */
	O = 79, /**< O key. */
	P = 80, /**< P key. */
	Q = 81, /**< Q key. */
	R = 82, /**< R key. */
	S = 83, /**< S key. */
	T = 84, /**< T key. */
	U = 85, /**< U key. */
	V = 86, /**< V key. */
	W = 87, /**< W key. */
	X = 88, /**< X key. */
	Y = 89, /**< Y key. */
	Z = 90, /**< Z key. */
	LeftBracket = 91, /**< Left Bracket key. */
	Backslash = 92, /**< Backslash key. */
	RightBracket = 93, /**< Right Bracket key. */
	GraveAccent = 96, /**< Grave Accent key. */
	World1 = 161, /**< First non-US key position, when reported by the provider. */
	World2 = 162, /**< Second non-US key position, when reported by the provider. */
	Escape = 256, /**< Escape key. */
	Enter = 257, /**< Main Return or Enter key. */
	Tab = 258, /**< Tab key. */
	Backspace = 259, /**< Backspace key. */
	Insert = 260, /**< Insert key. */
	Delete = 261, /**< Delete key. */
	Right = 262, /**< Right arrow. */
	Left = 263, /**< Left arrow. */
	Down = 264, /**< Down arrow. */
	Up = 265, /**< Up arrow. */
	PageUp = 266, /**< Page Up key. */
	PageDown = 267, /**< Page Down key. */
	Home = 268, /**< Home key. */
	End = 269, /**< End key. */
	CapsLock = 280, /**< Caps Lock key. */
	ScrollLock = 281, /**< Scroll Lock key. */
	NumLock = 282, /**< Num Lock key. */
	PrintScreen = 283, /**< Print Screen key. */
	Pause = 284, /**< Pause key. */
	F1 = 290, /**< Function key F1. */
	F2 = 291, /**< Function key F2. */
	F3 = 292, /**< Function key F3. */
	F4 = 293, /**< Function key F4. */
	F5 = 294, /**< Function key F5. */
	F6 = 295, /**< Function key F6. */
	F7 = 296, /**< Function key F7. */
	F8 = 297, /**< Function key F8. */
	F9 = 298, /**< Function key F9. */
	F10 = 299, /**< Function key F10. */
	F11 = 300, /**< Function key F11. */
	F12 = 301, /**< Function key F12. */
	F13 = 302, /**< Function key F13. */
	F14 = 303, /**< Function key F14. */
	F15 = 304, /**< Function key F15. */
	F16 = 305, /**< Function key F16. */
	F17 = 306, /**< Function key F17. */
	F18 = 307, /**< Function key F18. */
	F19 = 308, /**< Function key F19. */
	F20 = 309, /**< Function key F20. */
	F21 = 310, /**< Function key F21. */
	F22 = 311, /**< Function key F22. */
	F23 = 312, /**< Function key F23. */
	F24 = 313, /**< Function key F24. */
	F25 = 314, /**< Function key F25. */
	Keypad0 = 320, /**< Numeric keypad 0. */
	Keypad1 = 321, /**< Numeric keypad 1. */
	Keypad2 = 322, /**< Numeric keypad 2. */
	Keypad3 = 323, /**< Numeric keypad 3. */
	Keypad4 = 324, /**< Numeric keypad 4. */
	Keypad5 = 325, /**< Numeric keypad 5. */
	Keypad6 = 326, /**< Numeric keypad 6. */
	Keypad7 = 327, /**< Numeric keypad 7. */
	Keypad8 = 328, /**< Numeric keypad 8. */
	Keypad9 = 329, /**< Numeric keypad 9. */
	KeypadDecimal = 330, /**< Keypad decimal separator. */
	KeypadDivide = 331, /**< Keypad division. */
	KeypadMultiply = 332, /**< Keypad multiplication. */
	KeypadSubtract = 333, /**< Keypad minus. */
	KeypadAdd = 334, /**< Keypad plus. */
	KeypadEnter = 335, /**< Keypad Enter, distinct from the main Return key. */
	KeypadEqual = 336, /**< Keypad equals key. */
	LeftShift = 340, /**< Left Shift modifier. */
	LeftControl = 341, /**< Left Control modifier. */
	LeftAlt = 342, /**< Left Alt or Option modifier. */
	LeftSuper = 343, /**< Left system modifier (Command or Windows). */
	RightShift = 344, /**< Right Shift modifier. */
	RightControl = 345, /**< Right Control modifier. */
	RightAlt = 346, /**< Right Alt or Option modifier. */
	RightSuper = 347, /**< Right system modifier (Command or Windows). */
	Menu = 348, /**< Application context menu key. */
};

/** @brief Return the shortcut and frame slot number without validating the key. */
[[nodiscard]] constexpr int keyCode(Key key) noexcept {
	return static_cast<int>(key);
}

/** @brief Decode a FlowUi key code, returning std::nullopt for every unassigned value. */
[[nodiscard]] constexpr std::optional<Key> keyFromCode(int code) noexcept {
	switch (code) {
	case 32:
		return Key::Space;
	case 39:
		return Key::Apostrophe;
	case 44:
		return Key::Comma;
	case 45:
		return Key::Minus;
	case 46:
		return Key::Period;
	case 47:
		return Key::Slash;
	case 48:
		return Key::Digit0;
	case 49:
		return Key::Digit1;
	case 50:
		return Key::Digit2;
	case 51:
		return Key::Digit3;
	case 52:
		return Key::Digit4;
	case 53:
		return Key::Digit5;
	case 54:
		return Key::Digit6;
	case 55:
		return Key::Digit7;
	case 56:
		return Key::Digit8;
	case 57:
		return Key::Digit9;
	case 59:
		return Key::Semicolon;
	case 61:
		return Key::Equal;
	case 65:
		return Key::A;
	case 66:
		return Key::B;
	case 67:
		return Key::C;
	case 68:
		return Key::D;
	case 69:
		return Key::E;
	case 70:
		return Key::F;
	case 71:
		return Key::G;
	case 72:
		return Key::H;
	case 73:
		return Key::I;
	case 74:
		return Key::J;
	case 75:
		return Key::K;
	case 76:
		return Key::L;
	case 77:
		return Key::M;
	case 78:
		return Key::N;
	case 79:
		return Key::O;
	case 80:
		return Key::P;
	case 81:
		return Key::Q;
	case 82:
		return Key::R;
	case 83:
		return Key::S;
	case 84:
		return Key::T;
	case 85:
		return Key::U;
	case 86:
		return Key::V;
	case 87:
		return Key::W;
	case 88:
		return Key::X;
	case 89:
		return Key::Y;
	case 90:
		return Key::Z;
	case 91:
		return Key::LeftBracket;
	case 92:
		return Key::Backslash;
	case 93:
		return Key::RightBracket;
	case 96:
		return Key::GraveAccent;
	case 161:
		return Key::World1;
	case 162:
		return Key::World2;
	case 256:
		return Key::Escape;
	case 257:
		return Key::Enter;
	case 258:
		return Key::Tab;
	case 259:
		return Key::Backspace;
	case 260:
		return Key::Insert;
	case 261:
		return Key::Delete;
	case 262:
		return Key::Right;
	case 263:
		return Key::Left;
	case 264:
		return Key::Down;
	case 265:
		return Key::Up;
	case 266:
		return Key::PageUp;
	case 267:
		return Key::PageDown;
	case 268:
		return Key::Home;
	case 269:
		return Key::End;
	case 280:
		return Key::CapsLock;
	case 281:
		return Key::ScrollLock;
	case 282:
		return Key::NumLock;
	case 283:
		return Key::PrintScreen;
	case 284:
		return Key::Pause;
	case 290:
		return Key::F1;
	case 291:
		return Key::F2;
	case 292:
		return Key::F3;
	case 293:
		return Key::F4;
	case 294:
		return Key::F5;
	case 295:
		return Key::F6;
	case 296:
		return Key::F7;
	case 297:
		return Key::F8;
	case 298:
		return Key::F9;
	case 299:
		return Key::F10;
	case 300:
		return Key::F11;
	case 301:
		return Key::F12;
	case 302:
		return Key::F13;
	case 303:
		return Key::F14;
	case 304:
		return Key::F15;
	case 305:
		return Key::F16;
	case 306:
		return Key::F17;
	case 307:
		return Key::F18;
	case 308:
		return Key::F19;
	case 309:
		return Key::F20;
	case 310:
		return Key::F21;
	case 311:
		return Key::F22;
	case 312:
		return Key::F23;
	case 313:
		return Key::F24;
	case 314:
		return Key::F25;
	case 320:
		return Key::Keypad0;
	case 321:
		return Key::Keypad1;
	case 322:
		return Key::Keypad2;
	case 323:
		return Key::Keypad3;
	case 324:
		return Key::Keypad4;
	case 325:
		return Key::Keypad5;
	case 326:
		return Key::Keypad6;
	case 327:
		return Key::Keypad7;
	case 328:
		return Key::Keypad8;
	case 329:
		return Key::Keypad9;
	case 330:
		return Key::KeypadDecimal;
	case 331:
		return Key::KeypadDivide;
	case 332:
		return Key::KeypadMultiply;
	case 333:
		return Key::KeypadSubtract;
	case 334:
		return Key::KeypadAdd;
	case 335:
		return Key::KeypadEnter;
	case 336:
		return Key::KeypadEqual;
	case 340:
		return Key::LeftShift;
	case 341:
		return Key::LeftControl;
	case 342:
		return Key::LeftAlt;
	case 343:
		return Key::LeftSuper;
	case 344:
		return Key::RightShift;
	case 345:
		return Key::RightControl;
	case 346:
		return Key::RightAlt;
	case 347:
		return Key::RightSuper;
	case 348:
		return Key::Menu;
	default:
		return std::nullopt;
	}
}

/** @brief Return a valid frame array index or std::nullopt for an unnamed key. */
[[nodiscard]] constexpr std::optional<std::size_t> keySlot(Key key) noexcept {
	return keyFromCode(keyCode(key)) ? std::optional<std::size_t>(static_cast<std::size_t>(key))
									 : std::nullopt;
}

} // namespace FlowUi
