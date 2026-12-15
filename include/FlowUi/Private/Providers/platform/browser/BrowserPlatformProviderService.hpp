#pragma once

#include "FlowUi/Private/Contracts/application/RuntimeNotifier.hpp"
#include "FlowUi/Private/Contracts/platform/PlatformProviderServiceConcept.hpp"

namespace FlowUi::detail::platform {
class BrowserWindow;

/** Main-thread host. The DOM publishes into InputSink between turns. */
class BrowserRuntime final {
public:
	[[nodiscard]] Status initialize(const PlatformConfig& config) noexcept;
	[[nodiscard]] Status pollEvents() noexcept;
	void shutdown() noexcept;
	[[nodiscard]] Status validate() const noexcept;
	[[nodiscard]] bool ready() const noexcept { return options_ != nullptr; }

private:
	friend class BrowserPlatformProviderService;
	friend class BrowserWindow;
	const PlatformOptions* options_ = nullptr;
	BrowserWindow* canvas_ = nullptr;
};

/** One logical window over a borrowed canvas, with measured CSS and backing pixel extents. */
class BrowserWindow final {
public:
	BrowserWindow() noexcept = default;
	~BrowserWindow() noexcept { shutdown(); }
	BrowserWindow(const BrowserWindow&) = delete;
	BrowserWindow& operator=(const BrowserWindow&) = delete;

	[[nodiscard]] Status initialize(BrowserRuntime& runtime, const WindowConfig& config) noexcept;
	void shutdown() noexcept;
	[[nodiscard]] bool ready() const noexcept { return owner_ != nullptr; }
	[[nodiscard]] Status validate() const noexcept;
	[[nodiscard]] const BrowserRuntime* owner() const noexcept { return owner_; }
	[[nodiscard]] bool shouldClose() const noexcept { return closing_; }
	void setShouldClose(bool close) noexcept { closing_ = close; }
	[[nodiscard]] WindowOperationCapabilities windowOperationCapabilities() const noexcept {
		return {.close_window = true};
	}
	[[nodiscard]] Status requestWindowClose() noexcept;
	[[nodiscard]] Status minimizeWindow() noexcept;
	[[nodiscard]] Status toggleWindowMaximized() noexcept;
	[[nodiscard]] Status toggleWindowFullscreen() noexcept;
	[[nodiscard]] LogicalExtent2D windowExtent() const noexcept { return logical_; }
	[[nodiscard]] PixelExtent framebufferExtent() const noexcept { return drawable_; }
	[[nodiscard]] Point2D contentScale() const noexcept { return scale_; }
	[[nodiscard]] Status setTitle(std::string_view text) noexcept;
	[[nodiscard]] Status setVisible(bool visible) noexcept;
	[[nodiscard]] Status requestFocus() noexcept;
	[[nodiscard]] bool isFocused() const noexcept;
	[[nodiscard]] bool isVisible() const noexcept { return visible_; }
	[[nodiscard]] bool isMinimized() const noexcept { return !visible_ || !drawable_.drawable(); }

private:
	friend class BrowserRuntime;
	[[nodiscard]] Status measure() noexcept;
	LogicalExtent2D logical_{};
	PixelExtent drawable_{};
	Point2D scale_{};
	BrowserRuntime* owner_ = nullptr;
	bool highDpi_ = true;
	bool closing_ = false;
	bool visible_ = false;
};

/** The browser has no synchronous clipboard or unaccelerated mouse access. */
class BrowserWindowInput final {
public:
	[[nodiscard]] Status initialize(BrowserWindow& window,
									const WindowInputConfig& config) noexcept;
	void shutdown() noexcept;
	[[nodiscard]] bool ready() const noexcept { return window_ != nullptr; }
	[[nodiscard]] const BrowserWindow* window() const noexcept { return window_; }
	[[nodiscard]] Status refresh() noexcept;
	void reset() noexcept;
	[[nodiscard]] Status setInputConfig(const WindowInputConfig& config) noexcept;
	[[nodiscard]] WindowInputConfig inputConfig() const noexcept { return config_; }
	[[nodiscard]] bool supportsRawMouseMotion() const noexcept { return false; }
	[[nodiscard]] Status setCursor(CursorType cursor) noexcept;
	[[nodiscard]] Status setClipboardText(std::string_view) noexcept;
	[[nodiscard]] Result<std::string> clipboardText() const noexcept;
	[[nodiscard]] bool hasClipboardAccess() const noexcept { return false; }

private:
	friend class BrowserEventBinding;
	BrowserWindow* window_ = nullptr;
	InputSink* sink_ = nullptr;
	WindowId target_ = InvalidWindowId;
	WindowInputConfig config_{};
	CursorType cursor_ = CursorType::Default;
	bool focused_ = false;
};

/** A stable callback route. Detach aborts all event listeners before releasing the sink. */
class BrowserEventBinding final {
public:
	BrowserEventBinding() noexcept = default;
	~BrowserEventBinding() noexcept { detach(); }
	BrowserEventBinding(const BrowserEventBinding&) = delete;
	BrowserEventBinding& operator=(const BrowserEventBinding&) = delete;
	[[nodiscard]] Status attach(BrowserWindow& window, BrowserWindowInput& input, InputSink& sink,
								WindowId target) noexcept;
	void detach() noexcept;
	[[nodiscard]] bool attached() const noexcept { return input_ != nullptr; }
	void installNotifier(RuntimeNotifier notifier) noexcept { notifier_ = notifier; }
	void wake() const noexcept { notifier_.requestMaintenance(); }
	void refreshFocus() noexcept;
	template <class Event>
	void emit(Status (InputSink::*send)(const Event&) noexcept, Event event) noexcept {
		if (!attached())
			return;
		event.target = input_->target_;
		publish((input_->sink_->*send)(event));
	}

private:
	void publish(Status status) const noexcept;
	RuntimeNotifier notifier_{};
	BrowserWindowInput* input_ = nullptr;
};

struct BrowserWindowState final {
	BrowserWindow window;
	BrowserWindowInput input;
	BrowserEventBinding binding;
};

/** Borrowed selector for the renderer. Validate the identity before using the selector. */
class BrowserPresentationTarget final {
public:
	[[nodiscard]] PresentationTargetIdentity identity() const noexcept { return identity_; }
	[[nodiscard]] const char* canvasSelector() const noexcept { return selector_; }

private:
	friend class BrowserPlatformProviderService;
	PresentationTargetIdentity identity_{};
	const char* selector_ = nullptr;
};

/** Single-canvas coordinator. Startup completes in the first turn when the canvas exists. */
class BrowserPlatformProviderService final {
public:
	using PlatformRuntime = BrowserRuntime;
	using PlatformWindow = BrowserWindow;
	using PlatformWindowInput = BrowserWindowInput;
	using EventBinding = BrowserEventBinding;
	using WindowState = BrowserWindowState;
	using PresentationTarget = BrowserPresentationTarget;
	static constexpr std::uint32_t contractRevision = platformContractRevision;
	static constexpr bool mayDeferInitialization = true;
	static constexpr bool mayDeferWindowBinding = true;
	static constexpr bool supportsMultipleWindows = false;

	BrowserPlatformProviderService() noexcept = default;
	BrowserPlatformProviderService(const BrowserPlatformProviderService&) = delete;
	BrowserPlatformProviderService& operator=(const BrowserPlatformProviderService&) = delete;

	[[nodiscard]] static Status validateOptions(const PlatformOptions& options) noexcept;
	[[nodiscard]] static Status validateOwnerThread() noexcept;
	void installNotifier(RuntimeNotifier notifier) noexcept;
	[[nodiscard]] StepResult<true> initialize(const PlatformConfig& config) noexcept;
	[[nodiscard]] Status pollEvents() noexcept { return runtime_.pollEvents(); }
	void shutdown() noexcept;
	[[nodiscard]] bool ready() const noexcept { return runtime_.ready(); }
	[[nodiscard]] bool windowReady(const WindowState& state) const noexcept;
	[[nodiscard]] Status validateWindowOwner(const WindowState& state) const noexcept;
	/** A DOM target has no native handle for the runtime verification helper. */
	[[nodiscard]] Result<void*> nativeHandle(const WindowState& state) const noexcept {
		if (auto status = validateWindowOwner(state); !status)
			return unexpectedError(status.error());
		return unexpectedError(
			makeError(ErrorCode::UnsupportedBuildFeature, ErrorSite::WindowOperation));
	}
	[[nodiscard]] StepResult<true> initializeWindow(WindowState& state, WindowId target,
													const WindowConfig& config,
													InputSink& sink) noexcept;
	[[nodiscard]] Status refreshInput(WindowState& state) noexcept;
	void quiesceWindow(WindowState& state) noexcept;
	void shutdownWindow(WindowState& state) noexcept;
	[[nodiscard]] PresentationTarget presentationTarget(const WindowState& state) const noexcept;
	[[nodiscard]] HostTargetSnapshot hostTargetSnapshot(const WindowState& state) const noexcept;
	[[nodiscard]] Status
	validatePresentationTarget(const PresentationTarget& target) const noexcept;
	[[nodiscard]] bool shouldClose(const WindowState& state) const noexcept {
		return active_ != &state || state.window.shouldClose();
	}
	void setShouldClose(WindowState& state, bool close) noexcept {
		if (active_ == &state)
			state.window.setShouldClose(close);
	}
	[[nodiscard]] WindowOperationCapabilities
	windowOperationCapabilities(const WindowState& state) const noexcept {
		return active_ == &state ? state.window.windowOperationCapabilities()
								 : WindowOperationCapabilities{};
	}
	[[nodiscard]] Status requestWindowClose(WindowState& state) noexcept;
	[[nodiscard]] Status minimizeWindow(WindowState& state) noexcept;
	[[nodiscard]] Status toggleWindowMaximized(WindowState& state) noexcept;
	[[nodiscard]] Status toggleWindowFullscreen(WindowState& state) noexcept;
	[[nodiscard]] LogicalExtent2D windowExtent(const WindowState& state) const noexcept {
		return active_ == &state ? state.window.windowExtent() : LogicalExtent2D{};
	}
	[[nodiscard]] PixelExtent framebufferExtent(const WindowState& state) const noexcept {
		return active_ == &state ? state.window.framebufferExtent() : PixelExtent{};
	}
	[[nodiscard]] Status setTitle(WindowState& state, std::string_view text) noexcept;
	[[nodiscard]] Status setInputConfig(WindowState& state,
										const WindowInputConfig& config) noexcept;
	[[nodiscard]] WindowInputConfig inputConfig(const WindowState& state) const noexcept {
		return active_ == &state ? state.input.inputConfig() : WindowInputConfig{};
	}
	[[nodiscard]] bool supportsRawMouseMotion(const WindowState& state) const noexcept {
		return active_ == &state && state.input.supportsRawMouseMotion();
	}
	[[nodiscard]] Status setClipboardText(WindowState& state, std::string_view text) noexcept;
	[[nodiscard]] Result<std::string> clipboardText(const WindowState& state) const noexcept;
	[[nodiscard]] bool hasClipboardAccess(const WindowState& state) const noexcept {
		return active_ == &state && state.input.hasClipboardAccess();
	}
	[[nodiscard]] Status setCursor(WindowState& state, CursorType cursor) noexcept;
	[[nodiscard]] Status setVisible(WindowState& state, bool visible) noexcept;
	[[nodiscard]] Status requestFocus(WindowState& state) noexcept;
	[[nodiscard]] bool isFocused(const WindowState& state) const noexcept {
		return active_ == &state && state.window.isFocused();
	}
	[[nodiscard]] bool isVisible(const WindowState& state) const noexcept {
		return active_ == &state && state.window.isVisible();
	}
	[[nodiscard]] bool isMinimized(const WindowState& state) const noexcept {
		return active_ != &state || state.window.isMinimized();
	}

private:
	PresentationTarget target_{};
	RuntimeNotifier notifier_{};
	BrowserRuntime runtime_{};
	WindowState* active_ = nullptr;
};
} // namespace FlowUi::detail::platform
