#include "FlowUi/Public/Core/Service/graphics/Color.hpp"
#include "devSystems/DevApplication.hpp"
#include "devSystems/devInterface/Permanents/Backend/DevInterface.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include <algorithm>
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevPerformanceCapture.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTiming.hpp"

#include "FlowUi/Private/Core/Runtime/access/DevAppAccess.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/StorageBinding.hpp"
#include "FlowUi/Public/Core/Service/windows/ManagedElementWindows.hpp"
#include "FlowUi/Public/Core/Service/managers/ShortcutManager.hpp"
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"
#include "devSystems/devInterface/Permanents/Backend/DevInspectSelection.hpp"
#include "devSystems/devInterface/Permanents/Elements/DevInterface.hpp"

namespace FlowUi::devSystems {
using ::FlowUi::detail::DevAppAccess;

DevInterface::DevInterface() noexcept = default;
DevInterface::~DevInterface() = default;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
bool DevInterface::store_memory_capture(interface_elements::MemoryDataset&& dataset) noexcept try {
	if (!enabled_ || !session_)
		return false;
	auto& state = session_->memory_workbench.analysis;
	const auto previous = std::ranges::find(state.datasets, true,
		&interface_elements::MemoryDataset::agentic_capture);
	dataset.agentic_capture = true;
	if (previous != state.datasets.end()) {
		if (state.next_dataset == UINT64_MAX)
			return false;
		dataset.identity = state.next_dataset++;
		if (state.dataset == previous->identity)
			state.dataset = dataset.identity;
		if (state.baseline_dataset == previous->identity)
			state.baseline_dataset = 0;
		*previous = std::move(dataset);
	} else {
		if (state.datasets.size() >= 4 || state.next_dataset == UINT64_MAX)
			return false;
		dataset.identity = state.next_dataset++;
		state.datasets.emplace_back(std::move(dataset));
	}
	state.last_refresh_ns = 0;
	return true;
} catch (...) {
	return false;
}
#endif
void DevInterface::release_inspection_resources(
	::FlowUi::detail::storage::StorageBinding* storage) noexcept {
	if (session_) {
		if (storage) for (const auto& request : session_->catalogue.viewport_requests)
			for (const auto texture : {request.observation.texture, request.retiring_texture})
				try {
					if (texture)
						storage->system().releaseAnonymousTexture(texture);
				} catch (...) {}
		session_->catalogue.viewport_requests.clear();
		session_->catalogue.frozen_viewport = {};
		session_->catalogue.frozen_viewport_identity = 0;
		session_->catalogue.lease = {};
		session_->catalogue.visible_textures.clear();
	}
}
Status DevInterface::initialize(UiManager& mainUi, const DevToolsConfig& config) {
	session_ = std::make_unique<DevInterfaceState>();
	enabled_ = config.enabled;
	shortcutEnabled_ = config.useShortcutManagerForPanelToggle;
	toggleChord_ = config.panelToggleChord;
	toggle_down_ = mainUi.getCurrentFrameInput()
					   .keyDown[static_cast<size_t>(std::clamp(toggleChord_.key, 0, 348))];
	return attachWindow(mainUi);
}
Status DevInterface::attachWindow(UiManager& ui) {
	if (!enabled_ || !shortcutEnabled_)
		return {};
	const ShortcutTrigger trigger =
		toggleChord_.trigger == DevShortcutTrigger::Release ? ShortcutTrigger::Release
		: toggleChord_.trigger == DevShortcutTrigger::Down	? ShortcutTrigger::Down
															: ShortcutTrigger::Press;
	auto registered = ui.shortcuts().registerShortcut(
		ShortcutChord{.key = toggleChord_.key,
					  .ctrl = toggleChord_.ctrl,
					  .shift = toggleChord_.shift,
					  .alt = toggleChord_.alt,
					  .super = toggleChord_.super,
					  .trigger = trigger},
		ShortcutScope::Global, 1000, [this](ShortcutContext&) { return enabled_; });
	if (!registered)
		return unexpectedError(registered.error());
	return {};
}

Status DevInterface::synchronize(AppService& app, bool sampleShortcuts) {
	if (!enabled_)
		return {};
	if (windowId_ != InvalidWindowId && !app.hasWindow(windowId_)) {
		if (DevAppAccess::hasPendingWindow(app, windowId_))
			return {};
		windowId_ = InvalidWindowId;
		suspendRequested_ = suspended_ = false;
	}
	synchronize_inspect_window(app, *session_, windowId_);
	service_diagnostics(app, *session_,
						windowId_ != InvalidWindowId && !suspended_ &&
							session_->activeTab ==
								static_cast<uint64_t>(DevInterfaceTab::Diagnostics));
	service_changes(app, *session_, windowId_ != InvalidWindowId && !suspended_);
	service_catalogue(app, *session_, windowId_ != InvalidWindowId && !suspended_ &&
		session_->activeTab == static_cast<uint64_t>(DevInterfaceTab::Catalogue));
	auto& capture = FlowUi::ValueOrThrow(devMonitoring(app)).get().performance_capture();
	const auto& progress = capture.status();
	if (progress.generation && progress.generation != session_->capture_metadata_generation) {
		session_->capture_windows = session_->pending_capture_windows.empty()
										? FlowUi::ValueOrThrow(devWindowSnapshot(app))
										: std::move(session_->pending_capture_windows);
		std::erase_if(session_->capture_windows,
					  [&](const auto& window) { return window.id == windowId_; });
		session_->capture_metadata_generation = progress.generation;
	}
	const auto tick = FlowUi::ValueOrThrow(devMonitoring(app)).get().timingReporting().current_app_tick();
	const auto now = FlowUi::ValueOrThrow(devMonitoring(app)).get().timingReporting().current_boundary_ns();
	bool togglePressed = std::exchange(toggleRequested_, false);
	bool startPressed = false;
	if (sampleShortcuts) {
		const bool toggleDown =
			shortcutEnabled_ &&
			FlowUi::ValueOrThrow(DevAppAccess::dev_shortcut_down(app, toggleChord_));
		const bool nativeToggle =
			toggleChord_.trigger == DevShortcutTrigger::Release ? !toggleDown && toggle_down_
			: toggleChord_.trigger == DevShortcutTrigger::Down
				? toggleDown
				: FlowUi::ValueOrThrow(DevAppAccess::dev_shortcut_pressed(app, toggleChord_));
		toggle_down_ = toggleDown;
		togglePressed |= nativeToggle;
		startPressed = !togglePressed && FlowUi::ValueOrThrow(DevAppAccess::dev_shortcut_pressed(
											 app, progress.settings.start_chord));
	}
	const bool captureClose = progress.phase == PerformanceCapturePhase::ClosingInterface;
	if (windowId_ != InvalidWindowId && !suspended_) {
		const bool closing = suspendRequested_ || captureClose ||
							 FlowUi::ValueOrThrow(DevAppAccess::shouldClose(app, windowId_));
		suspendRequested_ = closing || togglePressed;
		// A later toggle while the drain is in progress requests reopening after it finishes.
		togglePressed &= closing;
	}
	if (suspendRequested_) {
		const auto closed = DevAppAccess::set_dev_window_suspended(app, windowId_, true);
		if (!closed || ::FlowUi::detail::isPending(closed)) {
			toggleRequested_ |= togglePressed;
			if (!closed) {
				if (captureClose) {
					capture.request_interface_open(tick, now);
					session_->capture_error = "Could not suspend developer interface.";
				}
				return unexpectedError(closed.error());
			}
			return {};
		}
		suspendRequested_ = false;
		suspended_ = true;
		if (captureClose)
			capture.interface_closed(tick);
	}
	if (suspended_ && FlowUi::ValueOrThrow(DevAppAccess::shouldClose(app, windowId_))) {
		// An explicit close wins for this target. Preserve requests for its replacement.
		toggleRequested_ |= togglePressed;
		return {};
	}
	const bool reopen = capture.take_reopen_request();
	bool open = reopen;
	if (togglePressed) {
		capture.request_interface_open(tick, now);
		open = capture.status().phase != PerformanceCapturePhase::Finalizing;
	}
	if (open) {
		if (reopen || (capture.startup_capture() && windowId_ == InvalidWindowId))
			session_->activeTab = static_cast<uint64_t>(DevInterfaceTab::Performance);
		if (windowId_ != InvalidWindowId) {
			auto resumed = DevAppAccess::set_dev_window_suspended(app, windowId_, false);
			if (!resumed) {
				capture.retry_reopen();
				return unexpectedError(resumed.error());
			}
			if (::FlowUi::detail::isPending(resumed)) {
				toggleRequested_ = true;
				return {};
			}
			suspended_ = false;
		} else {
			WindowConfigOverrides overrides{};
			overrides.title = "FlowUi Developer Interface";
			overrides.width = 1100;
			overrides.height = 720;
			auto created = app.requestWindow(
				overrides, interface_elements::kDevInterface,
				[this, &app](ElementBuilder<interface_elements::DevInterface>& builder, WindowId window) {
					(void)builder.setParameters(interface_elements::DevInterfaceParameters{
						.app = &app,
						.interface_state = session_.get(),
						.interfaceWindowId = window,
						.mainWindowId = app.mainWindowId(),
					});
				});
			if (!created) {
				capture.retry_reopen();
				return unexpectedError(created.error());
			}
			windowId_ = *created;
			suspended_ = false;
		}
	}
	// Input edges are passed once to the controller by the shared polling path.
	if (sampleShortcuts)
		start_requested_ = startPressed && !captureClose;
	return {};
}

} // namespace FlowUi::devSystems
#endif
