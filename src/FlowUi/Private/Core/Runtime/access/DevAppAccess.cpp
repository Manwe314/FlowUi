#include "FlowUi/Private/Core/Runtime/access/DevAppAccess.hpp"

#if FLOWUI_CONFIG_DEV_MODE
#include "FlowUi/Private/Core/Runtime/AppRuntime.hpp"
#include "devSystems/DevApplication.hpp"

namespace FlowUi::detail {

auto& DevAppAccess::requireState(AppService& app) {
	return app.runtime_.requireReadyState();
}

const auto& DevAppAccess::requireState(const AppService& app) {
	return app.runtime_.requireReadyState();
}

bool DevAppAccess::hasPendingWindow(const AppService& app, WindowId window) noexcept {
	return app.runtime_.hasPendingWindow(window);
}

Result<bool> DevAppAccess::shouldClose(const AppService& app, WindowId id) noexcept try {
	const auto& runtime = requireState(app);
	const auto found = runtime.windows.find(id);
	if (found != runtime.windows.end() && found->second &&
		(runtime.rendererService.runtimeSnapshot().state ==
			 detail::renderer::RendererDomainState::Lost ||
		 found->second->phase == AppWindow::Phase::Stopped ||
		 found->second->phase == AppWindow::Phase::Closing))
		return true;
	const auto& window = runtime.requireWindow(id);
	// A hidden panel has already acknowledged its host close. An explicit application
	// close still retires it, so a later toggle must open a new panel.
	if (window.dev_suspended)
		return window.closeRequested;
	return runtime.platformService.shouldClose(window.platformState);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

namespace {
template <bool mayDefer, class Runtime>
[[nodiscard]] StepResult<mayDefer> progressSuspension(Runtime& runtime, AppWindow& window,
													  bool suspended) {
	if (suspended && !window.dev_suspended) {
		runtime.suspendInput(window);
		// Owner ticks start at one. Zero during suspension means that the drain already
		// finished and only a failed visibility change may need to be retried.
		if (!window.dev_suspending || window.dev_drain_tick != 0) {
			if constexpr (mayDefer) {
				if (window.dev_suspending && window.dev_drain_tick == runtime.appTick)
					return RuntimeStep::Pending;
			}
			window.dev_suspending = true;
			window.dev_drain_tick = runtime.appTick;
			const bool pending =
				app_runtime::pendingOperation([&] { return runtime.drainWindowGraphics(window); });
			if constexpr (mayDefer) {
				if (pending) {
					runtime.pendingMaintenance = true;
					return RuntimeStep::Pending;
				}
			}
			window.dev_drain_tick = 0;
		}
	}
	runtime.platformService.setShouldClose(window.platformState, false);
	app_runtime::requireSuccess(
		runtime.platformService.setVisible(window.platformState, !suspended));
	if (!suspended)
		app_runtime::requireSuccess(runtime.platformService.requestFocus(window.platformState));
	// A resumed panel rejoins routing after the next native pump, like a restored host.
	window.dev_suspended = suspended;
	window.dev_suspending = false;
	return app_runtime::completedStep<mayDefer>();
}
} // namespace

DevAppAccess::SuspensionResult DevAppAccess::set_dev_window_suspended(AppService& app,
																	  WindowId windowId,
																	  bool suspended) noexcept try {
	auto& runtime = requireState(app);
	runtime.requireQuiescent();
	return progressSuspension<renderer::ActiveRendererManifest::mayDeferWindowDrain>(
		runtime, runtime.requireWindow(windowId), suspended);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Result<bool> DevAppAccess::dev_shortcut_pressed(const AppService& app,
												const DevShortcutChord& chord) noexcept try {
	const auto& runtime = requireState(app);
	if (chord.key < 32 || chord.key >= 349)
		return false;
	const auto modifiers =
		(chord.ctrl ? 1 : 0) | (chord.shift ? 2 : 0) | (chord.alt ? 4 : 0) | (chord.super ? 8 : 0);
	for (const auto& [windowId, window] : runtime.windows)
		if (!window->dev_suspended &&
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
			!(runtime.agentic_service &&
			  detail::requireApiValue(
				  runtime.agentic_service->interaction_controls_window(windowId))) &&
#endif
			(window->inputState.queue().dev_shortcut_presses[static_cast<size_t>(chord.key)] &
			 (1u << modifiers)))
			return true;
	return false;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Result<bool> DevAppAccess::dev_shortcut_down(const AppService& app,
											 const DevShortcutChord& chord) noexcept try {
	const auto& runtime = requireState(app);
	if (chord.key < 32 || chord.key >= 349)
		return false;
	for (const auto& [windowId, window] : runtime.windows) {
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		if (runtime.agentic_service &&
			detail::requireApiValue(runtime.agentic_service->interaction_controls_window(windowId)))
			continue;
#endif
		if (window->dev_suspended)
			continue;
		if (!runtime.platformService.isFocused(window->platformState))
			continue;
		const auto down = [&](int key) noexcept {
			const auto semanticKey = keyFromCode(key);
			return semanticKey && runtime.inputService.keyDown(window->inputState, *semanticKey);
		};
		if (down(chord.key) &&
			(down(keyCode(Key::LeftControl)) || down(keyCode(Key::RightControl))) == chord.ctrl &&
			(down(keyCode(Key::LeftShift)) || down(keyCode(Key::RightShift))) == chord.shift &&
			(down(keyCode(Key::LeftAlt)) || down(keyCode(Key::RightAlt))) == chord.alt &&
			(down(keyCode(Key::LeftSuper)) || down(keyCode(Key::RightSuper))) == chord.super)
			return true;
	}
	return false;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Status DevAppAccess::advance_dev_capture(AppService& app) noexcept try {
	auto& runtime = requireState(app);
	auto synchronized = runtime.devInterface.synchronize(app, true);
	if (!synchronized)
		return synchronized;
	auto& capture = runtime.devMonitoring.performance_capture();
	const auto tick = runtime.appTick;
	if (capture.status().phase == devSystems::PerformanceCapturePhase::ClosingInterface &&
		(runtime.devInterface.windowId() == InvalidWindowId || runtime.devInterface.suspended()))
		capture.interface_closed(tick);
	const auto& settings = capture.status().settings;
	if (settings.end_mode == devSystems::PerformanceCaptureEndMode::BudgetEvent &&
		settings.budget_window && !runtime.windows.contains(settings.budget_window))
		capture.fail_capture(tick, runtime.devMonitoring.timingReporting().current_boundary_ns());
	const auto progress = capture.status();
	uint64_t pending = 0;
	std::optional<FlowUiError> observationFailure;
	const bool collectTimings = progress.phase == devSystems::PerformanceCapturePhase::Finalizing;
	bool completeReadbacks = false;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	completeReadbacks = runtime.agentic_service != nullptr;
#endif
	if (collectTimings || completeReadbacks) {
		for (auto& [windowId, window] : runtime.windows) {
			auto observed = runtime.rendererService.progressObservations(
				window->graphics, windowId, runtime.devMonitoring.gpuTiming(),
				progress.first_app_tick, progress.end_app_tick_exclusive, collectTimings,
				completeReadbacks);
			if (!observed) {
				if (!observationFailure)
					observationFailure = observed.error();
				continue;
			}
			pending += *observed;
		}
	}
	if (collectTimings || observationFailure) {
		pending += runtime.devMonitoring.timing().pending_scope_count(
			progress.first_app_tick, progress.end_app_tick_exclusive);
		runtime.devMonitoring.timingReporting().consumeThrough(tick);
	}
	if (observationFailure)
		capture.fail_capture(tick, runtime.devMonitoring.timingReporting().current_boundary_ns());
	capture.advance_tick(tick, runtime.devMonitoring.timingReporting().current_boundary_ns(),
						 app.hasWindow(runtime.devInterface.windowId()) &&
							 !runtime.devInterface.suspended(),
						 runtime.devInterface.take_start_request(), pending);
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	if (runtime.agentic_service) {
		runtime.dispatch_flags.set_flag(AppRuntime::RuntimeState::DispatchFlag::advancing_agentic,
										true);
		const auto readbacks = runtime.rendererService.readbackSnapshot();
		runtime.agentic_service->advance_safe_point(
			{tick, runtime.devMonitoring.timingReporting().current_boundary_ns(),
			 readbacks.pendingBytes, readbacks.failureCount,
			 observationFailure.value_or(FlowUiError{})});
		runtime.dispatch_flags.set_flag(AppRuntime::RuntimeState::DispatchFlag::advancing_agentic,
										false);
	}
#endif
	if (capture.status().phase == devSystems::PerformanceCapturePhase::Sealed) {
		const auto synchronizedAgain = runtime.devInterface.synchronize(app, false);
		if (!synchronizedAgain && !observationFailure)
			return synchronizedAgain;
	}
	if (observationFailure)
		return unexpectedError(*observationFailure);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

#if FLOWUI_CONFIG_DEV_ERROR_LEVEL >= 2

Result<bool> DevAppAccess::visitRendererEvents(
	const AppService& app, uint64_t firstAppTick, uint64_t endAppTickExclusive, void* state,
	bool (*visit)(void*, uint64_t, const detail::renderer::RuntimeEvent&)) noexcept try {
	const auto& owner = app.runtime_;
	if (const auto thread = owner.checkOwnerThread(); !thread)
		return unexpectedError(thread.error());
	// Agentic shutdown can seal a partial capture after facade admission closes.
	if (!owner.state_)
		return unexpectedError(makeError(ErrorCode::AppUnavailable, ErrorSite::RendererProgress));
	const auto& runtime = *owner.state_;
	const auto& evidence = runtime.rendererEventEvidence;
	for (size_t offset = 0; offset < evidence.size(); ++offset) {
		const auto& delivered = evidence[(runtime.rendererEvidenceHead + offset) % evidence.size()];
		if (delivered.deliveryTick >= firstAppTick &&
			delivered.deliveryTick < endAppTickExclusive &&
			!visit(state, delivered.deliveryTick, delivered.event))
			return false;
	}
	return !runtime.rendererEvidenceMissingThroughTick ||
		   *runtime.rendererEvidenceMissingThroughTick < firstAppTick;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::RendererProgress));
}

#endif

} // namespace FlowUi::detail

namespace FlowUi::devSystems {

using ::FlowUi::detail::DevAppAccess;

Result<std::reference_wrapper<UiManager>> devUi(AppService& app, WindowId window) noexcept try {
	return std::ref(DevAppAccess::requireState(app).requireWindow(window).ui);
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessUi));
}

Result<std::reference_wrapper<const UiManager>> devUi(const AppService& app,
													  WindowId window) noexcept try {
	return std::cref(DevAppAccess::requireState(app).requireWindow(window).ui);
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessUi));
}

#if FLOWUI_CONFIG_AGENTIC_WORKFLOW

Result<std::reference_wrapper<devSystems::agentic::AgenticWorkflowService>>
agentic_workflow(AppService& app) noexcept try {
	auto& runtime = DevAppAccess::requireState(app);
	if (!runtime.agentic_service)
		return unexpectedError(makeError(ErrorCode::AppUnavailable, ErrorSite::AppAccessWindow));
	return std::ref(*runtime.agentic_service);
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Result<std::reference_wrapper<const devSystems::agentic::AgenticWorkflowService>>
agentic_workflow(const AppService& app) noexcept try {
	const auto& runtime = DevAppAccess::requireState(app);
	if (!runtime.agentic_service)
		return unexpectedError(makeError(ErrorCode::AppUnavailable, ErrorSite::AppAccessWindow));
	return std::cref(*runtime.agentic_service);
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

#endif

void request_dev_interface_toggle(AppService& app) noexcept try {
	auto& runtime = DevAppAccess::requireState(app);
	runtime.devInterface.request_toggle();
} catch (...) {
	app.reportError(::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Status request_dev_performance_capture(
	AppService& app, const devSystems::PerformanceCaptureSettings& settings) noexcept try {
	auto& runtime = DevAppAccess::requireState(app);
	const auto& toggle = runtime.config.dev.panelToggleChord;
	const auto& start = settings.start_chord;
	if (settings.start_mode == devSystems::PerformanceCaptureStartMode::Shortcut &&
		start.key == toggle.key && start.ctrl == toggle.ctrl && start.shift == toggle.shift &&
		start.alt == toggle.alt && start.super == toggle.super)
		return unexpectedError(makeError(ErrorCode::ShortcutInvalid, ErrorSite::ShortcutRegister));
	if (settings.end_mode == devSystems::PerformanceCaptureEndMode::BudgetEvent &&
		settings.budget_window &&
		(!runtime.windows.contains(settings.budget_window) ||
		 settings.budget_window == runtime.devInterface.windowId()))
		return unexpectedError(
			makeError(ErrorCode::InvalidWindowConfiguration, ErrorSite::AppAccessWindow));
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	if (runtime.agentic_service &&
		::FlowUi::detail::requireApiValue(runtime.agentic_service->capture_lease_active()))
		return unexpectedError(makeError(ErrorCode::AgenticBusy, ErrorSite::AgenticCapture));
#endif
	return runtime.devMonitoring.performance_capture().request_capture(settings);
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Result<std::reference_wrapper<devSystems::DevMonitoringAndReporting>>
devMonitoring(AppService& app) noexcept try {
	auto& runtime = DevAppAccess::requireState(app);
	return std::ref(runtime.devMonitoring);
} catch (...) {
	return unexpectedError(
		::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessDevMonitoring));
}

Result<std::reference_wrapper<const devSystems::DevMonitoringAndReporting>>
devMonitoring(const AppService& app) noexcept try {
	const auto& runtime = DevAppAccess::requireState(app);
	return std::cref(runtime.devMonitoring);
} catch (...) {
	return unexpectedError(
		::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessDevMonitoring));
}

Result<std::reference_wrapper<devSystems::DevTooling>> devTooling(AppService& app) noexcept try {
	auto& runtime = DevAppAccess::requireState(app);
	return std::ref(runtime.devTooling);
} catch (...) {
	return unexpectedError(
		::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessDevMonitoring));
}

Result<std::reference_wrapper<const devSystems::DevTooling>>
devTooling(const AppService& app) noexcept try {
	const auto& runtime = DevAppAccess::requireState(app);
	return std::cref(runtime.devTooling);
} catch (...) {
	return unexpectedError(
		::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessDevMonitoring));
}

Result<std::vector<DevWindowInfo>> devWindowSnapshot(const AppService& app) noexcept try {
	const auto& runtime = DevAppAccess::requireState(app);
	std::vector<DevWindowInfo> result;
	result.reserve(runtime.windows.size());
	for (const auto& [id, window] : runtime.windows) {
		if (!window)
			continue;
		result.push_back(DevWindowInfo{
			.id = id,
			.title = window->config.native.title,
			.framesInFlight = window->config.renderer.framesInFlight,
			.actual_present_mode = runtime.rendererService.presentationMode(window->graphics),
			.layout_dpi = window->config.ui.dpi,
			.font_scale = window->config.ui.fontScale,
		});
	}
	std::ranges::sort(result, {}, &DevWindowInfo::id);
	return result;
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Result<std::vector<DevViewportInfo>> devViewportSnapshot(const AppService& app,
														 WindowId id) noexcept try {
	const auto& runtime = DevAppAccess::requireState(app);
	std::vector<DevViewportInfo> result;
	const auto found = runtime.windows.find(id);
	if (found == runtime.windows.end() || !found->second)
		return unexpectedError(
			makeError(ErrorCode::InvalidWindowId, ErrorSite::AppAccessWindow, id));
	const auto visited = found->second->viewPorts.visitDevViewports(
		&result, [](void* target, const ViewPortManager::DevViewportView& view) {
			static_cast<std::vector<DevViewportInfo>*>(target)->emplace_back(
				DevViewportInfo{.selector = view.selector,
								.key = std::string(view.key),
								.capture_texture = view.capture_texture,
								.generation = view.generation,
								.captured_frame = view.captured_frame,
								.captured_generation = view.captured_generation,
								.captured_submission = view.captured_submission,
								.width = view.width,
								.height = view.height,
								.format = view.format,
								.captured_width = view.captured_width,
								.captured_height = view.captured_height,
								.captured_format = view.captured_format,
								.has_callback = view.has_callback,
								.clear_every_frame = view.clear_every_frame,
								.capture_supported = view.capture_supported,
								.capture_pending = view.capture_pending,
								.capture_failed = view.capture_failed});
			return true;
		});
	if (!visited)
		return unexpectedError(visited.error());
	std::ranges::sort(result, {}, &DevViewportInfo::key);
	return result;
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Status request_dev_viewport_capture(AppService& app, WindowId window, ResourceKey key) noexcept
	try {
	auto& runtime = DevAppAccess::requireState(app);
	const auto found = runtime.windows.find(window);
	if (found == runtime.windows.end() || !found->second)
		return unexpectedError(makeError(ErrorCode::ViewportNotFound, ErrorSite::ViewportPrepare));
	return found->second->viewPorts.request_dev_capture(key);
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

void release_dev_viewport_capture(AppService& app, WindowId window, ResourceKey key) noexcept try {
	auto& runtime = DevAppAccess::requireState(app);
	const auto found = runtime.windows.find(window);
	if (found != runtime.windows.end() && found->second)
		found->second->viewPorts.release_dev_capture(key);
} catch (...) {
	app.reportError(::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Result<TextureHandle> retain_dev_viewport_capture(AppService& app, WindowId window, ResourceKey key,
												  TextureHandle expectedCapture) noexcept try {
	auto& runtime = DevAppAccess::requireState(app);
	const auto found = runtime.windows.find(window);
	if (found == runtime.windows.end() || !found->second)
		return unexpectedError(makeError(ErrorCode::ViewportNotFound, ErrorSite::ViewportPublish));
	return found->second->viewPorts.retain_dev_capture(key, expectedCapture);
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Status release_dev_viewport_capture_texture(AppService& app, TextureHandle texture) noexcept try {
	auto& runtime = DevAppAccess::requireState(app);
	if (!runtime.storageSystem)
		return unexpectedError(makeError(ErrorCode::AppUnavailable, ErrorSite::ViewportPublish));
	try {
		runtime.storageSystem->releaseAnonymousTexture(texture);
		return {};
	} catch (const FlowUiException& exception) {
		return unexpectedError(exception.error());
	} catch (...) {
		return unexpectedError(makeError(ErrorCode::AllocationFailed, ErrorSite::ViewportPublish));
	}
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

devSystems::DevUiReplaySource devUiReplaySource(AppService& app, WindowId id) noexcept try {
	auto& runtime = DevAppAccess::requireState(app);
	const auto found = runtime.windows.find(id);
	if (found == runtime.windows.end() || !found->second)
		return {};
	auto& window = *found->second;
	return devSystems::DevUiReplaySource{
		.publication = window.devReplayPacket.publication,
		.sourceRootBounds = window.devReplayPacket.sourceRootBounds,
		.requestKey = window.devReplayPacket.requestKey,
		.captureSerial = window.devReplayPacket.captureSerial,
	};
} catch (...) {
	return {};
}

Status requestDevUiReplay(AppService& app, WindowId id, uint64_t requestKey,
						  std::span<const uint32_t> clayCommandIds,
						  Clay_BoundingBox sourceRootBounds) noexcept try {
	auto& runtime = DevAppAccess::requireState(app);
	const auto found = runtime.windows.find(id);
	if (found == runtime.windows.end() || !found->second)
		return unexpectedError(
			makeError(ErrorCode::InvalidWindowId, ErrorSite::AppAccessWindow, id));
	auto& window = *found->second;
	window.devReplayCandidate.clearCommands();
	window.devReplayCandidatePending = false;
	if (clayCommandIds.empty() || requestKey == 0u) {
		window.devReplayRequest = {};
		window.devReplayPacket.clearCommands();
		window.devReplayPacket.requestKey = 0u;
		return {};
	}
	window.devReplayRequest.rootCommandId = clayCommandIds.front();
	window.devReplayRequest.commandIds.assign(clayCommandIds.begin(), clayCommandIds.end());
	std::ranges::sort(window.devReplayRequest.commandIds);
	const auto uniqueEnd = std::unique(window.devReplayRequest.commandIds.begin(),
									   window.devReplayRequest.commandIds.end());
	window.devReplayRequest.commandIds.erase(uniqueEnd, window.devReplayRequest.commandIds.end());
	window.devReplayRequest.sourceRootBounds = sourceRootBounds;
	window.devReplayRequest.key = requestKey;
	return {};
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

} // namespace FlowUi::devSystems
#endif
