#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include <memory>
#include <utility>
#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/DevToolsConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"
#include "FlowUi/Public/Core/Service/managers/types/ShortcutTypes.hpp"

namespace FlowUi {
class AppService;
class UiManager;
namespace detail::storage {
class StorageBinding;
}
}

namespace FlowUi::devSystems {
struct DevInterfaceState;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
namespace interface_elements {
struct MemoryDataset;
}
#endif

/* Owns the dedicated developer-interface window and its toggle shortcut. */
class DevInterface {
public:
	DevInterface() noexcept;
	~DevInterface();

	DevInterface(const DevInterface&) = delete;
	DevInterface& operator=(const DevInterface&) = delete;
	DevInterface(DevInterface&&) = delete;
	DevInterface& operator=(DevInterface&&) = delete;

	[[nodiscard]] Status initialize(UiManager& mainUi, const DevToolsConfig& config);
	/* Reserve the panel chord in each window shortcut dispatcher. */
	[[nodiscard]] Status attachWindow(UiManager& ui);
	/** Advance the retained developer window, sampling shortcut edges once per owner turn. */
	[[nodiscard]] Status synchronize(AppService& app, bool sampleShortcuts);
	/* Release borrowed backend inspection leases before App destroys its storage system. */
	void release_inspection_resources(::FlowUi::detail::storage::StorageBinding* storage) noexcept;
	/* Queue a manual toggle for the next platform safe point. */
	void request_toggle() noexcept { toggleRequested_ = true; }
	/* Consume one post-arm native press edge. */
	[[nodiscard]] bool take_start_request() noexcept {
		return std::exchange(start_requested_, false);
	}

	/* True while the retained developer window is suspended without UI dispatch. */
	[[nodiscard]] bool suspended() const noexcept { return suspended_; }
	[[nodiscard]] WindowId windowId() const noexcept { return windowId_; }
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
	/** Offer the exported memory interval in the existing saved-dataset selector. */
	[[nodiscard]] bool store_memory_capture(interface_elements::MemoryDataset&& dataset) noexcept;
#endif

private:
	std::unique_ptr<DevInterfaceState> session_{};
	bool start_requested_ = false;
	bool suspendRequested_ = false;
	bool suspended_ = false, toggle_down_ = false;
	bool enabled_ = false;
	bool shortcutEnabled_ = false;
	bool toggleRequested_ = false;
	DevShortcutChord toggleChord_{};
	WindowId windowId_ = InvalidWindowId;
};

} // namespace FlowUi::devSystems

#endif
