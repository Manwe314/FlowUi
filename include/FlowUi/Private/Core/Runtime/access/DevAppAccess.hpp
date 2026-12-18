#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE
#include <cstdint>

#include "FlowUi/Private/Contracts/application/StepResult.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererTypesSelection.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"

namespace FlowUi {
class AppService;
struct DevShortcutChord;

namespace detail {
#if FLOWUI_CONFIG_DEV_ERROR_LEVEL >= 2
namespace renderer {
struct RuntimeEvent;
}
#endif

/** Runtime access for development safe points and checked developer operations. */
struct DevAppAccess {
	[[nodiscard]] static auto& requireState(AppService& app);
	[[nodiscard]] static const auto& requireState(const AppService& app);

	[[nodiscard]] static Status advance_dev_capture(AppService& app) noexcept;
	using SuspensionResult = StepResult<renderer::ActiveRendererManifest::mayDeferWindowDrain>;
	/** Preserve the visible developer window and its input until the drain has completed. */
	[[nodiscard]] static SuspensionResult set_dev_window_suspended(AppService& app, WindowId window,
																   bool suspended) noexcept;
	[[nodiscard]] static Result<bool> dev_shortcut_pressed(const AppService& app,
														   const DevShortcutChord& chord) noexcept;
	[[nodiscard]] static Result<bool> dev_shortcut_down(const AppService& app,
														const DevShortcutChord& chord) noexcept;
	[[nodiscard]] static Result<bool> shouldClose(const AppService& app, WindowId window) noexcept;
	[[nodiscard]] static bool hasPendingWindow(const AppService& app, WindowId window) noexcept;
#if FLOWUI_CONFIG_DEV_ERROR_LEVEL >= 2
	/** Visit a bounded delivery-tick slice. False means some matching evidence was unavailable. */
	[[nodiscard]] static Result<bool>
	visitRendererEvents(const AppService& app, uint64_t firstAppTick, uint64_t endAppTickExclusive,
						void* state,
						bool (*visit)(void*, uint64_t, const renderer::RuntimeEvent&)) noexcept;
#endif
};

} // namespace detail
} // namespace FlowUi
#endif
