#include "Desktop.hpp"

#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>
#include <cstdlib>
#include <memory>
#include <string_view>

namespace verification::editor {
namespace {
struct Desktop {
	std::unique_ptr<Display, decltype(&XCloseDisplay)> display{XOpenDisplay(nullptr),
															   XCloseDisplay};
	Window window = None;

	[[nodiscard]] bool focus() {
		if (!display)
			return false;
		auto* connection = display.get();
		auto root = DefaultRootWindow(connection);
		Window parent;
		Window* children = nullptr;
		unsigned count = 0;
		if (!XQueryTree(connection, root, &root, &parent, &children, &count))
			return false;
		for (unsigned index = 0; index < count; ++index) {
			char* title = nullptr;
			if (XFetchName(connection, children[index], &title) && title) {
				const bool match = std::string_view(title) == "FlowUi verification editor";
				XFree(title);
				if (match) {
					if (window != None) {
						XFree(children);
						return false;
					}
					window = children[index];
				}
			}
		}
		XFree(children);
		if (window == None)
			return false;
		XRaiseWindow(connection, window);
		XSetInputFocus(connection, window, RevertToParent, CurrentTime);
		Window focused;
		int revert;
		XGetInputFocus(connection, &focused, &revert);
		return focused == window;
	}

	[[nodiscard]] bool key(KeySym symbol, bool down) const {
		auto* connection = display.get();
		auto code = XKeysymToKeycode(connection, symbol);
		return code && XTestFakeKeyEvent(connection, code, down, 0);
	}

	[[nodiscard]] bool chord(KeySym modifier, KeySym letter) {
		if (!key(modifier, true))
			return false;
		const bool typed = key(letter, true) && key(letter, false);
		return key(modifier, false) && typed;
	}
};
} // namespace

bool desktopAvailable() noexcept {
	auto* allowed = std::getenv("FLOWUI_EDITOR_ISOLATED_DISPLAY");
	if (!allowed || std::string_view(allowed) != "1")
		return false;
	Desktop desktop;
	int eventBase, errorBase, major, minor;
	return desktop.display &&
		   XTestQueryExtension(desktop.display.get(), &eventBase, &errorBase, &major, &minor);
}

bool Input::click(int horizontal, int vertical, unsigned button) const {
	Desktop desktop;
	if (!desktop.focus() || !app.windowSize(app.mainWindowId()))
		return false;
	auto* connection = desktop.display.get();
	Window child;
	int rootX, rootY;
	return XTranslateCoordinates(connection, desktop.window, DefaultRootWindow(connection),
								 horizontal, vertical, &rootX, &rootY, &child) &&
		   XTestFakeMotionEvent(connection, DefaultScreen(connection), rootX, rootY, 0) &&
		   XTestFakeButtonEvent(connection, button, true, 0) &&
		   XTestFakeButtonEvent(connection, button, false, 0) && XSync(connection, False);
}

bool Input::selectAll() const {
	Desktop desktop;
	return desktop.focus() && desktop.key(XK_Control_L, true) && desktop.key(XK_a, true) &&
		   XSync(desktop.display.get(), False);
}

bool Input::releaseKeys() const {
	Desktop desktop;
	return desktop.display && desktop.key(XK_a, false) && desktop.key(XK_Control_L, false) &&
		   XSync(desktop.display.get(), False);
}

bool Input::typeTitle() const {
	Desktop desktop;
	if (!desktop.focus() || !desktop.chord(XK_Shift_L, XK_z))
		return false;
	for (const auto letter : {XK_u, XK_l, XK_u})
		if (!desktop.key(letter, true) || !desktop.key(letter, false))
			return false;
	return XSync(desktop.display.get(), False);
}
} // namespace verification::editor
