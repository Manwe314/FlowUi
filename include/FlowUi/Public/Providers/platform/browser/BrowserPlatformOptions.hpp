#pragma once

#include <string>

namespace FlowUi {
/** @brief Select the page-owned browser canvas used for input and presentation.
 * Set its CSS dimensions before calling run(). The default selector is `#canvas`.
 * @ingroup flowui_config
 */
struct BrowserPlatformOptions final {
	/** CSS selector for the focusable canvas used for both presentation and input. */
	std::string canvasSelector = "#canvas";
};
} // namespace FlowUi
