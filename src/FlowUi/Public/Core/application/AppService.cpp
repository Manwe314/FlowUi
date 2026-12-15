#include "FlowUi/Public/Core/application/AppService.hpp"

#include "FlowUi/Private/Core/application/AppRuntime.hpp"

namespace FlowUi {

AppService::ManagerAccess<const ResourceRoot> AppService::resources() const noexcept try {
	const auto& state = std::as_const(runtime_).requireReadyState();
	if (!state.resourceLayout.application)
		return unexpectedError(makeError(ErrorCode::ResourceNotFound, ErrorSite::AppAccessResources));
	return std::cref(*state.resourceLayout.application);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessResources));
}

Result<std::reference_wrapper<FontManager>> AppService::fonts() noexcept try {
	auto& state = runtime_.requireReadyState();
	return std::ref(state.fonts);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessFonts));
}

Result<std::reference_wrapper<const FontManager>> AppService::fonts() const noexcept try {
	auto& state = std::as_const(runtime_).requireReadyState();
	return std::cref(state.fonts);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessFonts));
}

Result<std::reference_wrapper<ImageManager>> AppService::images() noexcept try {
	auto& state = runtime_.requireReadyState();
	return std::ref(state.imageManager);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessImages));
}

Result<std::reference_wrapper<const ImageManager>> AppService::images() const noexcept try {
	auto& state = std::as_const(runtime_).requireReadyState();
	return std::cref(state.imageManager);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessImages));
}

Result<std::reference_wrapper<ThemeManager>> AppService::themes() noexcept try {
	auto& state = runtime_.requireReadyState();
	return std::ref(state.themeManager);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessThemes));
}

Result<std::reference_wrapper<const ThemeManager>> AppService::themes() const noexcept try {
	auto& state = std::as_const(runtime_).requireReadyState();
	return std::cref(state.themeManager);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessThemes));
}

Result<std::reference_wrapper<ElementManager>> AppService::elements() noexcept try {
	auto& state = runtime_.requireReadyState();
	return std::ref(state.elementManager);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessElements));
}

Result<std::reference_wrapper<const ElementManager>> AppService::elements() const noexcept try {
	auto& state = std::as_const(runtime_).requireReadyState();
	return std::cref(state.elementManager);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessElements));
}

Result<std::reference_wrapper<ActionManager>> AppService::actions() noexcept try {
	auto& state = runtime_.requireReadyState();
	return std::ref(state.actionManager);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessActions));
}

Result<std::reference_wrapper<const ActionManager>> AppService::actions() const noexcept try {
	auto& state = std::as_const(runtime_).requireReadyState();
	return std::cref(state.actionManager);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessActions));
}

#if FLOWUI_INCLUDE_ICON_MANAGER

Result<std::reference_wrapper<IconManager>> AppService::icons() noexcept try {
	auto& state = runtime_.requireReadyState();
	return std::ref(state.icons);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessIcons));
}

Result<std::reference_wrapper<const IconManager>> AppService::icons() const noexcept try {
	auto& state = std::as_const(runtime_).requireReadyState();
	return std::cref(state.icons);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessIcons));
}

#endif

Result<std::reference_wrapper<ViewPortManager>> AppService::viewPorts(WindowId id) noexcept try {
	auto& state = runtime_.requireReadyState();
	return std::ref(state.requireWindow(id).viewPorts);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessViewports));
}

Result<std::reference_wrapper<const ViewPortManager>> AppService::viewPorts(WindowId id) const noexcept try {
	auto& state = std::as_const(runtime_).requireReadyState();
	return std::cref(state.requireWindow(id).viewPorts);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessViewports));
}

Result<WindowInputConfig> AppService::windowInputConfig(WindowId id) const noexcept try {
	auto& state = std::as_const(runtime_).requireReadyState();
	const AppWindow& window = state.requireWindow(id);
	return state.platformService.inputConfig(window.platformState);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Result<bool> AppService::supportsRawMouseMotion(WindowId id) const noexcept try {
	auto& state = std::as_const(runtime_).requireReadyState();
	const AppWindow& window = state.requireWindow(id);
	return state.platformService.supportsRawMouseMotion(window.platformState);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Status AppService::setClipboardText(WindowId id, std::string_view text) noexcept try {
	auto& state = runtime_.requireReadyState();
	AppWindow& window = state.requireWindow(id);
	if (!state.platformService.hasClipboardAccess(window.platformState))
		return unexpectedError(makeError(ErrorCode::WindowOperationUnsupported,
										 ErrorSite::AppAccessWindow, id));
	return state.platformService.setClipboardText(window.platformState, text);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::WindowWriteClipboard));
}

Result<std::string> AppService::clipboardText(WindowId id) const noexcept try {
	auto& state = std::as_const(runtime_).requireReadyState();
	const AppWindow& window = state.requireWindow(id);
	if (!state.platformService.hasClipboardAccess(window.platformState))
		return unexpectedError(makeError(ErrorCode::WindowOperationUnsupported,
										 ErrorSite::AppAccessWindow, id));
	return state.platformService.clipboardText(window.platformState);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::WindowReadClipboard));
}

Result<std::pair<int, int>> AppService::windowSize(WindowId id) const noexcept try {
	auto& state = std::as_const(runtime_).requireReadyState();
	const AppWindow& window = state.requireWindow(id);
	const LogicalExtent2D extent = state.platformService.windowExtent(window.platformState);
	return std::pair{static_cast<int>(extent.width), static_cast<int>(extent.height)};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Result<std::pair<int, int>> AppService::framebufferSize(WindowId id) const noexcept try {
	auto& state = std::as_const(runtime_).requireReadyState();
	const AppWindow& window = state.requireWindow(id);
	const PixelExtent extent = state.platformService.framebufferExtent(window.platformState);
	return std::pair{static_cast<int>(extent.width), static_cast<int>(extent.height)};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Result<RendererDiagnosticsSnapshot> AppService::rendererDiagnostics() const noexcept try {
	auto& state = std::as_const(runtime_).requireReadyState();
	auto result = state.rendererDiagnostics;
	result.lost = result.lost || state.rendererService.runtimeSnapshot().state ==
									  detail::renderer::RendererDomainState::Lost;
	return result;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

AppService::ManagerAccess<ShortcutManager> AppService::shortcuts(WindowId id) noexcept try {
	return std::ref(runtime_.requireReadyState().requireWindow(id).ui.shortcuts());
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

AppService::ManagerAccess<const ShortcutManager> AppService::shortcuts(WindowId id) const noexcept try {
	return std::cref(std::as_const(runtime_).requireReadyState().requireWindow(id).ui.shortcuts());
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

WindowId AppService::mainWindowId() const noexcept {
	if (!runtime_.checkOwnerThread() || !runtime_.servicesReady_)
		return InvalidWindowId;
	return runtime_.state_->mainWindowId;
}

bool AppService::hasWindow(WindowId id) const noexcept {
	if (!runtime_.checkOwnerThread() || !runtime_.servicesReady_)
		return false;
	const auto& windows = runtime_.state_->windows;
	const auto found = windows.find(id);
	return found != windows.end() && found->second->phase != AppWindow::Phase::Initializing &&
		   found->second->phase != AppWindow::Phase::Closing &&
		   found->second->phase != AppWindow::Phase::Stopped;
}

bool AppService::supportsMultipleWindows() const noexcept {
	return detail::platform::ActivePlatformProviderService::supportsMultipleWindows &&
		   runtime_.checkOwnerThread().has_value() && runtime_.servicesReady_;
}

Result<WindowOperationCapabilities> AppService::windowOperationCapabilities(WindowId id) const noexcept try {
	return std::as_const(runtime_).requireReadyState().window_operation_capabilities(id);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Result<WindowId> AppService::enqueueWindow(const WindowConfig& config, detail::WindowBuild build) noexcept try {
	(void)runtime_.requireReadyState();
	return runtime_.enqueueWindow(config, std::move(build));
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppCreateWindow));
}

Result<WindowId> AppService::enqueueWindow(
	const WindowConfigOverrides& overrides, detail::WindowBuild build) noexcept try {
	const auto& state = runtime_.requireReadyState();
	const auto main = state.windows.find(state.mainWindowId);
	auto config = mergeWindowConfig(main == state.windows.end() ? state.config.window : main->second->config.native,
									overrides);
	if (!overrides.title)
		config.title += " - Window " + std::to_string(state.nextWindowId);
	return runtime_.enqueueWindow(std::move(config), std::move(build));
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppCreateWindow));
}

Status AppService::requestWindowClose(WindowId id) noexcept try {
	return runtime_.requestWindowClose(id);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Status AppService::requestStop() noexcept {
	return runtime_.requestStop();
}

Status AppService::minimizeWindow(WindowId id) noexcept try {
	auto& state = runtime_.requireReadyState();
	return state.request_window_operation(id, detail::AppRuntime::RuntimeState::NativeWindowOperation::Minimize);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Status AppService::toggleWindowMaximized(WindowId id) noexcept try {
	auto& state = runtime_.requireReadyState();
	return state.request_window_operation(id, detail::AppRuntime::RuntimeState::NativeWindowOperation::MaximizeRestore);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Status AppService::toggleWindowFullscreen(WindowId id) noexcept try {
	auto& state = runtime_.requireReadyState();
	return state.request_window_operation(id, detail::AppRuntime::RuntimeState::NativeWindowOperation::Fullscreen);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Status AppService::setWindowTitle(WindowId id, std::string_view title) noexcept try {
	auto& state = runtime_.requireReadyState();
	(void)state.requireWindow(id);
	std::string ownedTitle(title);
	using Operation = detail::AppRuntime::RuntimeState::NativeWindowOperation;
	if (state.activeWindowFrame != InvalidWindowId) {
		state.pending_window_operations.push_back({id, Operation::Title, std::move(ownedTitle)});
		return {};
	}
	return state.execute_window_operation(id, Operation::Title, std::move(ownedTitle));
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::WindowSetTitle));
}

Status AppService::setWindowInputConfig(WindowId id, const WindowInputConfig& config) noexcept try {
	auto& state = runtime_.requireReadyState();
	(void)state.requireWindow(id);
	if (config.cursorMode > CursorMode::Disabled)
		return unexpectedError(makeError(ErrorCode::InvalidWindowConfiguration, ErrorSite::AppAccessWindow, id));
	using Operation = detail::AppRuntime::RuntimeState::NativeWindowOperation;
	if (state.activeWindowFrame != InvalidWindowId) {
		state.pending_window_operations.push_back({id, Operation::Input, {}, config});
		return {};
	}
	return state.execute_window_operation(id, Operation::Input, {}, config);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

void AppService::reportError(FlowUiError error) const noexcept {
	if (runtime_.checkOwnerThread() && runtime_.servicesReady_)
		detail::reportErrorEvent({.error = error, .kind = ErrorEventKind::Reported});
}

} // namespace FlowUi
