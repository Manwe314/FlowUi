#pragma once

#include <array>
#include <span>
#include <string_view>

namespace verification::editor {

/** Ordered user work, version 1. Expectations and host bindings are deliberately separate. */
enum class Gesture {
	activate,
	select,
	focus,
	selectAll,
	type,
	sort,
	scrollAway,
	reveal,
	open,
	erase,
	preview,
	close,
	save,
	cancel,
	allowSave,
	drag,
	suspend,
	restore,
	freshDrag,
	move,
	release
};
[[nodiscard]] constexpr std::string_view gestureName(Gesture action) noexcept {
	constexpr std::array names{"activate",
							   "select 42",
							   "focus title",
							   "select all",
							   "replace title with Zulu",
							   "sort ascending",
							   "scroll down",
							   "scroll up",
							   "open menu 42",
							   "click Delete 43",
							   "open preview",
							   "close preview",
							   "save",
							   "cancel",
							   "restore save service",
							   "press splitter",
							   "lose focus",
							   "restore preview",
							   "fresh press",
							   "move splitter",
							   "release splitter"};
	return names[static_cast<std::size_t>(action)];
}
using enum Gesture;
inline constexpr std::array smokeActions{activate, select, focus, selectAll, type};
inline constexpr std::array reorderActions{select,	   focus,  selectAll, type, sort,
										   scrollAway, reveal, open,	  erase};
inline constexpr std::array dismissActions{select, open, erase};
inline constexpr std::array activateActions{select, erase};
inline constexpr std::array saveActions{select, focus,	selectAll, type,  preview, close,
										save,	cancel, allowSave, close, save};
inline constexpr std::array restoreActions{select,	preview,   drag, suspend,
										   restore, freshDrag, move, release};
inline constexpr std::array installedActions{select, focus, selectAll, type, preview, close, save};

struct Journey {
	std::string_view name;
	std::span<const Gesture> actions;
	unsigned records;
};

inline constexpr std::array journeys{
	Journey{"editor.smoke", smokeActions, 2},
	Journey{"editor.reorder", reorderActions, 1000},
	Journey{"editor.popup.dismiss", dismissActions, 2},
	Journey{"editor.popup.activate", activateActions, 2},
	Journey{"editor.save-retry", saveActions, 2},
	Journey{"editor.restore", restoreActions, 2},
	Journey{"editor.installed", installedActions, 2},
};
} // namespace verification::editor
