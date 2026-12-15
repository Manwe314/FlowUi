#pragma once

#include <string>

namespace FlowUi {
/** A single page-owned canvas. The host sets its CSS dimensions before calling run(). */
struct BrowserPlatformOptions final {
	/** CSS selector for the focusable canvas used for both presentation and input. */
	std::string canvasSelector = "#canvas";
};
} // namespace FlowUi
