#include "FlowUi/Private/Providers/platform/browser/BrowserPlatformProviderService.hpp"

#include "FlowUi/Private/Core/Service/errorManagement/ErrorReporting.hpp"
#include <array>
#include <emscripten/emscripten.h>
#include <emscripten/threading.h>

namespace FlowUi::detail::platform {
namespace {
[[nodiscard]] Status unavailable(ErrorSite site = ErrorSite::WindowOperation) noexcept {
	return unexpectedError(makeError(ErrorCode::WindowOperationUnsupported, site));
}

[[nodiscard]] Status detached() noexcept {
	return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::WindowOperation));
}

void reportFailure(Status status) noexcept {
	if (!status)
		reportErrorEvent({.error = status.error(), .kind = ErrorEventKind::Reported});
}
} // namespace

// The route exists at a stable address until the page listeners are aborted. DOM events publish
// into the existing bounded InputSink, never directly into managers or the running frame.
extern "C" {
EMSCRIPTEN_KEEPALIVE void flowUiCanvasWake(BrowserEventBinding* route) noexcept {
	route->wake();
}

EMSCRIPTEN_KEEPALIVE void flowUiCanvasFocus(BrowserEventBinding* route) noexcept {
	route->refreshFocus();
}

EMSCRIPTEN_KEEPALIVE void flowUiCanvasKey(BrowserEventBinding* route, int code, int pressed,
										  int modifiers) noexcept {
	if (const auto key = keyFromCode(code))
		route->emit(&InputSink::key, KeyEvent{.key = *key,
											  .pressed = pressed != 0,
											  .modifiers = static_cast<std::uint8_t>(modifiers)});
}

EMSCRIPTEN_KEEPALIVE void flowUiCanvasText(BrowserEventBinding* route, unsigned scalar) noexcept {
	route->emit(&InputSink::text, TextInputEvent{.codepoint = static_cast<char32_t>(scalar)});
}

EMSCRIPTEN_KEEPALIVE void flowUiCanvasPointer(BrowserEventBinding* route, int deviceType,
											  unsigned pointer, float positionX, float positionY,
											  int inside, int button, int transition) noexcept {
	const auto kind = static_cast<PointerKind>(deviceType);
	const InputContactId contact = kind == PointerKind::Mouse ? 0 : pointer;
	route->emit(&InputSink::pointerMove, PointerMoveEvent{.contact = contact,
														  .kind = kind,
														  .x = positionX,
														  .y = positionY,
														  .inside = inside != 0});
	static constexpr std::array buttons{PointerButton::Primary, PointerButton::Middle,
										PointerButton::Secondary, PointerButton::Back,
										PointerButton::Forward};
	if (transition && button >= 0 && static_cast<std::size_t>(button) < buttons.size())
		route->emit(&InputSink::pointerButton,
					PointerButtonEvent{.contact = contact,
									   .kind = kind,
									   .button = buttons[button],
									   .pressed = transition == 1,
									   .phase = transition == 1	  ? InputPhase::Begin
												: transition == 2 ? InputPhase::End
																  : InputPhase::Cancel});
}

EMSCRIPTEN_KEEPALIVE void flowUiCanvasScroll(BrowserEventBinding* route, float horizontal,
											 float vertical) noexcept {
	route->emit(&InputSink::scroll, ScrollInputEvent{.x = horizontal, .y = vertical});
}
}

// clang-format off
EM_JS(int, mountBrowserCanvas, (const char* selector), {
	try {
		const name = UTF8ToString(selector);
		const canvas = document.querySelector(name);
		if (!(canvas instanceof HTMLCanvasElement) || Module['flowUiCanvasHost']) return 0;
		Module['flowUiCanvasHost'] = {
			canvas, name, cursor: canvas.style.cursor, visibility: canvas.style.visibility,
			title: document.title,
			current: () => canvas.isConnected && document.querySelector(name) === canvas,
		};
		return 1;
	} catch (error) {
		return 0;
	}
});

EM_JS(void, unmountBrowserCanvas, (), {
	const host = Module['flowUiCanvasHost'];
	host.canvas.style.cursor = host.cursor;
	host.canvas.style.visibility = host.visibility;
	document.title = host.title;
	delete Module['flowUiCanvasHost'];
});

EM_JS(int, currentBrowserCanvas, (), {
	const host = Module['flowUiCanvasHost'];
	return !!host && host.current();
});

EM_JS(int, measureBrowserCanvas, (float* output, int highDpi), {
	const host = Module['flowUiCanvasHost'];
	if (!host.current()) return 0;
	const canvas = host.canvas;
	const rect = canvas.getBoundingClientRect();
	const ratio = highDpi ? window.devicePixelRatio || 1 : 1;
	const width = Math.round(rect.width * ratio);
	const height = Math.round(rect.height * ratio);
	if (canvas.width !== width) canvas.width = width;
	if (canvas.height !== height) canvas.height = height;
	const base = output >> 2;
	HEAPF32[base] = rect.width;
	HEAPF32[base + 1] = rect.height;
	HEAPF32[base + 2] = canvas.width;
	HEAPF32[base + 3] = canvas.height;
	HEAPF32[base + 4] = ratio;
	HEAPF32[base + 5] = !document.hidden && getComputedStyle(canvas).visibility === 'visible';
	return 1;
});

EM_JS(int, browserCanvasFocused, (), {
	const host = Module['flowUiCanvasHost'];
	return document.hasFocus() &&
		(document.activeElement === host.canvas || document.activeElement === host.editor);
});

EM_JS(void, focusBrowserCanvas, (), {
	const host = Module['flowUiCanvasHost'];
	(host.editor || host.canvas).focus({preventScroll: true});
});

EM_JS(void, showBrowserCanvas, (int visible), {
	Module['flowUiCanvasHost'].canvas.style.visibility = visible ? 'visible' : 'hidden';
});

EM_JS(void, setBrowserCanvasTitle, (const char* text, unsigned length), {
	document.title = length ? UTF8ToString(text, length) : "";
});

EM_JS(void, setBrowserCanvasCursor, (const char* cursor), {
	const style = Module['flowUiCanvasHost'].canvas.style;
	const next = UTF8ToString(cursor);
	if (style.cursor !== next) style.cursor = next;
});

EM_JS(int, listenToBrowserCanvas, (void* route), {
	const host = Module['flowUiCanvasHost'];
	const canvas = host.canvas;
	try {
		const controller = host.controller = new AbortController();
		const signal = controller.signal;
		const listen = (element, type, callback) =>
			element.addEventListener(type, callback, {signal, passive: false});

		// A real editing host gives the browser ownership of dead keys, Unicode and composition.
		const editor = host.editor = document.createElement('textarea');
		editor.style.cssText = 'position:fixed;left:0;top:0;width:1px;height:1px;opacity:0;pointer-events:none';
		editor.tabIndex = -1;
		editor.spellcheck = false;
		editor.autocomplete = 'off';
		editor.setAttribute('aria-label', 'FlowUi keyboard input');
		document.body.appendChild(editor);
		const focus = () => editor.focus({preventScroll: true});
		const refreshFocus = () => _flowUiCanvasFocus(route);
		listen(canvas, 'focus', focus);
		listen(editor, 'focus', refreshFocus);
		listen(editor, 'blur', refreshFocus);
		listen(window, 'focus', refreshFocus);
		listen(window, 'blur', refreshFocus);

		const held = new Map();
		const pointer = (event, transition, button) => {
			const rect = canvas.getBoundingClientRect();
			const positionX = event.clientX - rect.left;
			const positionY = event.clientY - rect.top;
			const inside = positionX >= 0 && positionX < rect.width && positionY >= 0 && positionY < rect.height;
			const kind = event.pointerType === 'touch' ? 1 : event.pointerType === 'pen' ? 2 : 0;
			_flowUiCanvasPointer(route, kind, event.pointerId, positionX, positionY, inside, button, transition);
		};
		const release = event => {
			held.delete(event.pointerId);
			pointer(event, 2, event.button);
		};
		listen(canvas, 'pointerdown', event => {
			focus();
			event.preventDefault();
			if (event.isTrusted) canvas.setPointerCapture(event.pointerId);
			const pointerId = event.pointerId;
			const previous = held.get(pointerId);
			if (previous && previous.up) release(previous.up);
			const press = {button: event.button, sampled: false, up: null};
			held.set(pointerId, press);
			pointer(event, 1, event.button);
			// Give frame-sampled widgets a chance to see a tap that ends between paints.
			requestAnimationFrame(() => {
				if (signal.aborted || held.get(pointerId) !== press) return;
				press.sampled = true;
				if (press.up) release(press.up);
			});
		});
		listen(canvas, 'pointermove', event => pointer(event, 0, -1));
		listen(canvas, 'pointerleave', event => pointer(event, 0, -1));
		listen(canvas, 'pointerup', event => {
			const press = held.get(event.pointerId);
			if (press && !press.sampled) press.up = event;
			else release(event);
		});
		const cancel = event => {
			const press = held.get(event.pointerId);
			if (!press || press.up) return;
			held.delete(event.pointerId);
			pointer(event, 3, press.button);
		};
		listen(canvas, 'pointercancel', cancel);
		listen(canvas, 'lostpointercapture', cancel);
		listen(canvas, 'contextmenu', event => event.preventDefault());
		listen(canvas, 'wheel', event => {
			if (event.ctrlKey) return;
			event.preventDefault();
			pointer(event, 0, -1);
			// Core applies 20 logical pixels per scroll unit.
			const units = event.deltaMode === 1 ? 1 : event.deltaMode === 2 ? canvas.clientHeight / 20 : 1 / 20;
			_flowUiCanvasScroll(route, -event.deltaX * units, -event.deltaY * units);
		});

		// Public Key encodings are stable. Physical codes are independent of committed text.
		const keys = {
			Space:32, Quote:39, Comma:44, Minus:45, Period:46, Slash:47, Semicolon:59, Equal:61,
			BracketLeft:91, Backslash:92, BracketRight:93, Backquote:96, IntlBackslash:161,
			Escape:256, Enter:257, Tab:258, Backspace:259, Insert:260, Delete:261,
			ArrowRight:262, ArrowLeft:263, ArrowDown:264, ArrowUp:265,
			PageUp:266, PageDown:267, Home:268, End:269, CapsLock:280, ScrollLock:281,
			NumLock:282, PrintScreen:283, Pause:284, NumpadDecimal:330, NumpadDivide:331,
			NumpadMultiply:332, NumpadSubtract:333, NumpadAdd:334, NumpadEnter:335, NumpadEqual:336,
			ShiftLeft:340, ControlLeft:341, AltLeft:342, MetaLeft:343,
			ShiftRight:344, ControlRight:345, AltRight:346, MetaRight:347, ContextMenu:348,
		};
		for (let letter = 65; letter <= 90; ++letter) keys['Key' + String.fromCharCode(letter)] = letter;
		for (let digit = 0; digit < 10; ++digit) {
			keys['Digit' + digit] = 48 + digit;
			keys['Numpad' + digit] = 320 + digit;
		}
		for (let index = 1; index <= 25; ++index) keys['F' + index] = 289 + index;
		const key = event => {
			if (event.isComposing) return;
			const code = keys[event.code];
			if (!code) return;
			if (code === 257 || code === 258 || code === 335) event.preventDefault();
			if (event.repeat) return;
			const modifiers = event.ctrlKey | (event.shiftKey << 1) | (event.altKey << 2) | (event.metaKey << 3);
			_flowUiCanvasKey(route, code, event.type === 'keydown', modifiers);
		};
		listen(editor, 'keydown', key);
		listen(editor, 'keyup', key);
		const commit = () => {
			const text = editor.value;
			editor.value = "";
			for (const character of text) _flowUiCanvasText(route, character.codePointAt(0));
		};
		listen(editor, 'input', event => { if (!event.isComposing) commit(); });
		listen(editor, 'compositionend', commit);

		const wake = () => { if (!signal.aborted) _flowUiCanvasWake(route); };
		host.resize = new ResizeObserver(wake);
		host.resize.observe(canvas);
		listen(document, 'visibilitychange', wake);
		listen(window, 'resize', wake);
		focus();
		return 1;
	} catch (error) {
		return 0;
	}
});

EM_JS(void, stopListeningToBrowserCanvas, (), {
	const host = Module['flowUiCanvasHost'];
	if (host.controller) host.controller.abort();
	if (host.resize) host.resize.disconnect();
	if (host.editor) host.editor.remove();
	delete host.controller;
	delete host.resize;
	delete host.editor;
});
// clang-format on

Status BrowserRuntime::initialize(const PlatformConfig& config) noexcept {
	if (ready())
		return unexpectedError(
			makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::WindowBackendInitialize));
	if (auto status = BrowserPlatformProviderService::validateOwnerThread(); !status)
		return status;
	if (auto status = BrowserPlatformProviderService::validateOptions(config.options); !status)
		return status;
	options_ = &config.options;
	return {};
}

Status BrowserRuntime::validate() const noexcept {
	return ready() ? BrowserPlatformProviderService::validateOwnerThread() : detached();
}

Status BrowserRuntime::pollEvents() noexcept {
	if (auto status = validate(); !status)
		return status;
	// Input is already queued. Sample size and zoom together, before Core admits the next frame.
	return canvas_ ? canvas_->measure() : Status{};
}

void BrowserRuntime::shutdown() noexcept {
	if (canvas_)
		canvas_->shutdown();
	options_ = nullptr;
}

Status BrowserWindow::initialize(BrowserRuntime& runtime, const WindowConfig& config) noexcept {
	if (ready() || runtime.canvas_)
		return unexpectedError(
			makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::WindowCreate));
	if (auto status = runtime.validate(); !status)
		return status;
	if (!mountBrowserCanvas(runtime.options_->canvasSelector.c_str()))
		return unexpectedError(makeError(ErrorCode::WindowCreationFailed, ErrorSite::WindowCreate));
	owner_ = &runtime;
	runtime.canvas_ = this;
	closing_ = false;
	highDpi_ = config.highDPI;
	if (auto status = measure(); !status) {
		shutdown();
		return status;
	}
	return setTitle(config.title);
}

void BrowserWindow::shutdown() noexcept {
	if (!owner_)
		return;
	unmountBrowserCanvas();
	owner_->canvas_ = nullptr;
	owner_ = nullptr;
	visible_ = false;
	drawable_ = {};
	logical_ = {};
}

Status BrowserWindow::validate() const noexcept {
	return owner_ && owner_->canvas_ == this ? owner_->validate() : detached();
}

Status BrowserWindow::measure() noexcept {
	std::array<float, 6> measurements{};
	if (!measureBrowserCanvas(measurements.data(), highDpi_))
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::WindowSurfaceCreate));
	logical_ = {measurements[0], measurements[1]};
	drawable_ = {static_cast<std::uint32_t>(measurements[2]),
				 static_cast<std::uint32_t>(measurements[3])};
	scale_ = {measurements[4], measurements[4]};
	visible_ = measurements[5] != 0;
	return {};
}

Status BrowserWindow::requestWindowClose() noexcept {
	if (auto status = validate(); !status)
		return status;
	closing_ = true;
	return {};
}

Status BrowserWindow::minimizeWindow() noexcept {
	return unavailable();
}
Status BrowserWindow::toggleWindowMaximized() noexcept {
	return unavailable();
}
Status BrowserWindow::toggleWindowFullscreen() noexcept {
	return unavailable();
}

Status BrowserWindow::setTitle(std::string_view text) noexcept {
	if (auto status = validate(); !status)
		return status;
	setBrowserCanvasTitle(text.data(), text.size());
	return {};
}

Status BrowserWindow::setVisible(bool visible) noexcept {
	if (auto status = validate(); !status)
		return status;
	showBrowserCanvas(visible);
	return measure();
}

Status BrowserWindow::requestFocus() noexcept {
	if (auto status = validate(); !status)
		return status;
	focusBrowserCanvas();
	return {};
}

bool BrowserWindow::isFocused() const noexcept {
	return ready() && browserCanvasFocused();
}

Status BrowserWindowInput::initialize(BrowserWindow& window,
									  const WindowInputConfig& config) noexcept {
	if (ready())
		return unexpectedError(
			makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::WindowPollInput));
	if (auto status = window.validate(); !status)
		return status;
	window_ = &window;
	if (auto status = setInputConfig(config); !status) {
		shutdown();
		return status;
	}
	return {};
}

void BrowserWindowInput::shutdown() noexcept {
	reset();
	sink_ = nullptr;
	window_ = nullptr;
	target_ = InvalidWindowId;
	cursor_ = CursorType::Default;
	focused_ = false;
}

void BrowserWindowInput::reset() noexcept {
	if (sink_)
		reportFailure(sink_->reset({.device = NativeInputDevice, .target = target_}));
}

Status BrowserWindowInput::refresh() noexcept {
	if (!window_)
		return detached();
	const bool focused = window_->isFocused();
	if (sink_ && focused != focused_) {
		if (auto status = sink_->focus({.target = target_, .focused = focused}); !status)
			return status;
		focused_ = focused;
	}
	return {};
}

Status BrowserWindowInput::setInputConfig(const WindowInputConfig& config) noexcept {
	if (!window_)
		return detached();
	if (config.cursorMode == CursorMode::Disabled || config.rawMouseMotion || config.lockKeyMods)
		return unavailable(ErrorSite::WindowPollInput);
	config_ = config;
	return setCursor(cursor_);
}

Status BrowserWindowInput::setCursor(CursorType cursor) noexcept {
	if (!window_)
		return detached();
	static constexpr std::array cursors{"default",	   "default",	"text",		   "crosshair",
										"pointer",	   "ew-resize", "ns-resize",   "nwse-resize",
										"nesw-resize", "move",		"not-allowed", "wait",
										"progress",	   "grab",		"grabbing",	   "default"};
	const auto index = static_cast<std::size_t>(cursor);
	if (index >= cursors.size())
		return unavailable(ErrorSite::WindowSetCursor);
	cursor_ = cursor;
	setBrowserCanvasCursor(config_.cursorMode == CursorMode::Hidden ? "none" : cursors[index]);
	return {};
}

Status BrowserWindowInput::setClipboardText(std::string_view) noexcept {
	return unavailable(ErrorSite::WindowWriteClipboard);
}

Result<std::string> BrowserWindowInput::clipboardText() const noexcept {
	return unexpectedError(
		makeError(ErrorCode::WindowOperationUnsupported, ErrorSite::WindowReadClipboard));
}

Status BrowserEventBinding::attach(BrowserWindow& window, BrowserWindowInput& input,
								   InputSink& sink, WindowId target) noexcept {
	if (attached() || input.sink_)
		return unexpectedError(
			makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::WindowPollInput));
	if (input.window() != &window || target == InvalidWindowId)
		return unexpectedError(makeError(ErrorCode::InvalidWindowId, ErrorSite::WindowPollInput));
	if (auto status = window.validate(); !status)
		return status;
	input_ = &input;
	input_->sink_ = &sink;
	input_->target_ = target;
	input_->focused_ = !window.isFocused();
	if (!listenToBrowserCanvas(this)) {
		detach();
		return unexpectedError(
			makeError(ErrorCode::WindowOperationFailed, ErrorSite::WindowPollInput));
	}
	return input.refresh();
}

void BrowserEventBinding::detach() noexcept {
	if (!input_)
		return;
	input_->sink_ = nullptr;
	input_->target_ = InvalidWindowId;
	input_ = nullptr;
	stopListeningToBrowserCanvas();
	notifier_ = {};
}

void BrowserEventBinding::refreshFocus() noexcept {
	if (input_)
		publish(input_->refresh());
}

void BrowserEventBinding::publish(Status status) const noexcept {
	reportFailure(status);
	wake();
}

Status BrowserPlatformProviderService::validateOptions(const PlatformOptions& options) noexcept {
	if (options.canvasSelector.empty() || options.canvasSelector.find('\0') != std::string::npos)
		return unexpectedError(
			makeError(ErrorCode::InvalidWindowConfiguration, ErrorSite::WindowBackendInitialize));
	return {};
}

Status BrowserPlatformProviderService::validateOwnerThread() noexcept {
	if (!emscripten_is_main_browser_thread())
		return unexpectedError(
			makeError(ErrorCode::WrongThread, ErrorSite::AppRequirePlatformThread));
	return {};
}

void BrowserPlatformProviderService::installNotifier(RuntimeNotifier notifier) noexcept {
	notifier_ = notifier;
	if (active_)
		active_->binding.installNotifier(notifier);
}

StepResult<true> BrowserPlatformProviderService::initialize(const PlatformConfig& config) noexcept {
	if (auto status = runtime_.initialize(config); !status)
		return unexpectedError(status.error());
	static std::uint64_t nextRuntime = 1;
	auto& identity = target_.identity_;
	if (!identity.runtime)
		identity.runtime = nextRuntime++;
	++identity.runtimeEpoch;
	return RuntimeStep::Ready;
}

void BrowserPlatformProviderService::shutdown() noexcept {
	if (active_)
		shutdownWindow(*active_);
	notifier_ = {};
	runtime_.shutdown();
}

bool BrowserPlatformProviderService::windowReady(const WindowState& state) const noexcept {
	return active_ == &state && state.window.ready() && state.input.ready() &&
		   state.binding.attached();
}

Status
BrowserPlatformProviderService::validateWindowOwner(const WindowState& state) const noexcept {
	return active_ == &state && state.window.owner() == &runtime_ ? state.window.validate()
																  : detached();
}

StepResult<true> BrowserPlatformProviderService::initializeWindow(WindowState& state,
																  WindowId target,
																  const WindowConfig& config,
																  InputSink& sink) noexcept {
	if (target == InvalidWindowId)
		return unexpectedError(makeError(ErrorCode::InvalidWindowId, ErrorSite::WindowCreate));
	if (active_ || state.input.ready() || state.binding.attached())
		return unexpectedError(
			makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::WindowCreate));
	if (auto status = state.window.initialize(runtime_, config); !status)
		return unexpectedError(status.error());
	active_ = &state;
	state.binding.installNotifier(notifier_);
	if (auto status = state.input.initialize(state.window, config.input); !status) {
		shutdownWindow(state);
		return unexpectedError(status.error());
	}
	if (auto status = state.binding.attach(state.window, state.input, sink, target); !status) {
		shutdownWindow(state);
		return unexpectedError(status.error());
	}
	target_.identity_.window = target;
	++target_.identity_.generation;
	target_.selector_ = runtime_.options_->canvasSelector.c_str();
	return RuntimeStep::Ready;
}

void BrowserPlatformProviderService::quiesceWindow(WindowState& state) noexcept {
	if (active_ == &state)
		state.binding.detach();
}

void BrowserPlatformProviderService::shutdownWindow(WindowState& state) noexcept {
	if (active_ != &state)
		return;
	quiesceWindow(state);
	state.input.shutdown();
	state.window.shutdown();
	active_ = nullptr;
	target_.identity_.window = InvalidWindowId;
	target_.selector_ = nullptr;
}

BrowserPresentationTarget
BrowserPlatformProviderService::presentationTarget(const WindowState& state) const noexcept {
	return validateWindowOwner(state) ? target_ : PresentationTarget{};
}

HostTargetSnapshot
BrowserPlatformProviderService::hostTargetSnapshot(const WindowState& state) const noexcept {
	if (!validateWindowOwner(state))
		return {};
	return {target_.identity(), state.window.windowExtent(), state.window.framebufferExtent(),
			state.window.contentScale(), !state.window.isMinimized()};
}

Status BrowserPlatformProviderService::validatePresentationTarget(
	const PresentationTarget& target) const noexcept {
	if (auto status = runtime_.validate(); !status)
		return status;
	if (!active_ || target.identity() != target_.identity() || !currentBrowserCanvas())
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::WindowSurfaceCreate));
	return {};
}

Status BrowserPlatformProviderService::refreshInput(WindowState& state) noexcept {
	return active_ == &state ? state.input.refresh() : detached();
}

Status BrowserPlatformProviderService::requestWindowClose(WindowState& state) noexcept {
	return active_ == &state ? state.window.requestWindowClose() : detached();
}

Status BrowserPlatformProviderService::minimizeWindow(WindowState& state) noexcept {
	return active_ == &state ? state.window.minimizeWindow() : detached();
}

Status BrowserPlatformProviderService::toggleWindowMaximized(WindowState& state) noexcept {
	return active_ == &state ? state.window.toggleWindowMaximized() : detached();
}

Status BrowserPlatformProviderService::toggleWindowFullscreen(WindowState& state) noexcept {
	return active_ == &state ? state.window.toggleWindowFullscreen() : detached();
}

Status BrowserPlatformProviderService::setTitle(WindowState& state,
												std::string_view text) noexcept {
	return active_ == &state ? state.window.setTitle(text) : detached();
}

Status BrowserPlatformProviderService::setInputConfig(WindowState& state,
													  const WindowInputConfig& config) noexcept {
	return active_ == &state ? state.input.setInputConfig(config) : detached();
}

Status BrowserPlatformProviderService::setClipboardText(WindowState& state,
														std::string_view text) noexcept {
	return active_ == &state ? state.input.setClipboardText(text) : detached();
}

Result<std::string>
BrowserPlatformProviderService::clipboardText(const WindowState& state) const noexcept {
	if (auto status = validateWindowOwner(state); !status)
		return unexpectedError(status.error());
	return state.input.clipboardText();
}

Status BrowserPlatformProviderService::setCursor(WindowState& state, CursorType cursor) noexcept {
	return active_ == &state ? state.input.setCursor(cursor) : detached();
}

Status BrowserPlatformProviderService::setVisible(WindowState& state, bool visible) noexcept {
	return active_ == &state ? state.window.setVisible(visible) : detached();
}

Status BrowserPlatformProviderService::requestFocus(WindowState& state) noexcept {
	return active_ == &state ? state.window.requestFocus() : detached();
}
} // namespace FlowUi::detail::platform
