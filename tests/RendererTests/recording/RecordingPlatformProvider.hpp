#pragma once

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Contracts/platform/PlatformProviderServiceConcept.hpp"
#include "RecordingLifecycleTrace.hpp"
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>
#include <thread>
#include <vector>

namespace FlowUi::test::recording_resources {
namespace platform = ::FlowUi::detail::platform;
class RecordingWindowInput;

/** Independent CPU host runtime with owner-thread validation and one actual event pump. */
class RecordingRuntime final {
public:
	RecordingRuntime() noexcept = default;
	[[nodiscard]] Status initialize(const platform::PlatformConfig&) noexcept {
		if (ready_)
			return unexpectedError(
				makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::WindowBackendInitialize));
		auto candidate = nextIdentity_.load(std::memory_order_relaxed);
		while (candidate != UINT64_MAX) {
			if (nextIdentity_.compare_exchange_weak(candidate, candidate + 1,
													std::memory_order_relaxed))
				break;
		}
		if (candidate == UINT64_MAX || epoch_ == UINT64_MAX)
			return unexpectedError(
				makeError(ErrorCode::IdentitySpaceExhausted, ErrorSite::WindowBackendInitialize));
		identity_ = candidate;
		++epoch_;
		thread_ = std::this_thread::get_id();
		ready_ = true;
		return {};
	}
	[[nodiscard]] Status validate() const noexcept {
		if (!ready_)
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::WindowBackendInitialize));
		if (thread_ != std::this_thread::get_id())
			return unexpectedError(makeError(ErrorCode::WrongThread, ErrorSite::WindowOperation));
		return {};
	}
	[[nodiscard]] Status pollEvents() noexcept;
	void shutdown() noexcept {
		if (!ready_ || !validate() || windowCount_ != 0 || !inputs_.empty())
			return;
		ready_ = false;
		clipboard_.clear();
		thread_ = {};
	}
	[[nodiscard]] bool ready() const noexcept { return ready_; }
	[[nodiscard]] uint64_t identity() const noexcept { return identity_; }
	[[nodiscard]] uint64_t epoch() const noexcept { return epoch_; }
	[[nodiscard]] uint64_t pumpCount() const noexcept { return pumpCount_; }
	[[nodiscard]] size_t liveWindowCount() const noexcept { return windowCount_; }

private:
	friend class RecordingWindow;
	friend class RecordingWindowInput;
	friend class RecordingEventBinding;
	friend class RecordingPlatformProviderService;
	inline static std::atomic<uint64_t> nextIdentity_{1};
	std::vector<RecordingWindowInput*> inputs_;
	std::string clipboard_;
	std::thread::id thread_{};
	uint64_t identity_ = 0;
	uint64_t epoch_ = 0;
	uint64_t pumpCount_ = 0;
	size_t windowCount_ = 0;
	bool ready_ = false;
};

/** A real CPU-host window model; extents, visibility and close requests remain observable. */
class RecordingWindow final {
public:
	RecordingWindow() noexcept = default;
	~RecordingWindow() noexcept { shutdown(); }
	RecordingWindow(const RecordingWindow&) = delete;
	RecordingWindow& operator=(const RecordingWindow&) = delete;
	[[nodiscard]] Status initialize(RecordingRuntime& runtime,
									const WindowConfig& config) noexcept {
		if (const auto status = runtime.validate(); !status)
			return status;
		if (runtime_)
			return unexpectedError(
				makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::WindowCreate));
		if (config.width <= 0 || config.height <= 0)
			return unexpectedError(
				makeError(ErrorCode::InvalidWindowConfiguration, ErrorSite::WindowCreate));
		try {
			title_ = config.title;
		} catch (...) {
			return unexpectedError(
				::FlowUi::detail::currentExceptionError(ErrorSite::WindowCreate));
		}
		runtime_ = &runtime;
		logical_ = {static_cast<float>(config.width), static_cast<float>(config.height)};
		drawable_ = {static_cast<uint32_t>(config.width), static_cast<uint32_t>(config.height)};
		windowed_ = logical_;
		maximized_ = false;
		fullscreen_ = false;
		close_ = false;
		visible_ = true;
		focused_ = true;
		++runtime.windowCount_;
		if (config.maximized)
			return toggleWindowMaximized();
		if (config.fullscreen)
			return toggleWindowFullscreen();
		return {};
	}
	void shutdown() noexcept {
		if (!runtime_)
			return;
		if (!runtime_->validate())
			return;
		--runtime_->windowCount_;
		runtime_ = nullptr;
		logical_ = {};
		drawable_ = {};
		visible_ = focused_ = minimized_ = false;
		close_ = true;
	}
	[[nodiscard]] bool ready() const noexcept { return runtime_ && runtime_->ready(); }
	[[nodiscard]] Status validate() const noexcept {
		return runtime_ ? runtime_->validate()
						: Status(unexpectedError(makeError(ErrorCode::ObjectNotInitialized,
														   ErrorSite::WindowOperation)));
	}
	[[nodiscard]] const RecordingRuntime* owner() const noexcept { return runtime_; }
	[[nodiscard]] bool shouldClose() const noexcept { return !ready() || close_; }
	void setShouldClose(bool close) noexcept {
		if (validate())
			close_ = close;
	}
	[[nodiscard]] WindowOperationCapabilities windowOperationCapabilities() const noexcept {
		return ready() ? WindowOperationCapabilities{true, true, true, true}
					   : WindowOperationCapabilities{};
	}
	[[nodiscard]] Status requestWindowClose() noexcept {
		if (const auto status = validate(); !status)
			return status;
		close_ = true;
		return {};
	}
	[[nodiscard]] Status minimizeWindow() noexcept {
		if (const auto status = validate(); !status)
			return status;
		minimized_ = true;
		focused_ = false;
		return {};
	}
	[[nodiscard]] Status toggleWindowMaximized() noexcept {
		if (const auto status = validate(); !status)
			return status;
		if (!maximized_) {
			windowed_ = logical_;
			logical_ = {1920, 1080};
		} else
			logical_ = windowed_;
		maximized_ = !maximized_;
		minimized_ = false;
		drawable_ = {static_cast<uint32_t>(logical_.width * scale_.x),
					 static_cast<uint32_t>(logical_.height * scale_.y)};
		return {};
	}
	[[nodiscard]] Status toggleWindowFullscreen() noexcept {
		if (const auto status = validate(); !status)
			return status;
		if (!fullscreen_) {
			windowed_ = logical_;
			logical_ = {1920, 1080};
		} else
			logical_ = windowed_;
		fullscreen_ = !fullscreen_;
		minimized_ = false;
		drawable_ = {static_cast<uint32_t>(logical_.width * scale_.x),
					 static_cast<uint32_t>(logical_.height * scale_.y)};
		return {};
	}
	[[nodiscard]] LogicalExtent2D windowExtent() const noexcept { return logical_; }
	[[nodiscard]] PixelExtent framebufferExtent() const noexcept {
		return minimized_ ? PixelExtent{} : drawable_;
	}
	[[nodiscard]] Point2D contentScale() const noexcept { return scale_; }
	[[nodiscard]] Status setTitle(std::string_view title) noexcept {
		if (const auto status = validate(); !status)
			return status;
		try {
			title_.assign(title);
			return {};
		} catch (...) {
			return unexpectedError(
				::FlowUi::detail::currentExceptionError(ErrorSite::WindowOperation));
		}
	}
	[[nodiscard]] Status setVisible(bool visible) noexcept {
		if (const auto status = validate(); !status)
			return status;
		visible_ = visible;
		if (!visible)
			focused_ = false;
		return {};
	}
	[[nodiscard]] Status requestFocus() noexcept {
		if (const auto status = validate(); !status)
			return status;
		visible_ = focused_ = true;
		minimized_ = false;
		return {};
	}
	[[nodiscard]] bool isFocused() const noexcept { return ready() && focused_; }
	[[nodiscard]] bool isVisible() const noexcept { return ready() && visible_; }
	[[nodiscard]] bool isMinimized() const noexcept { return ready() && minimized_; }
	[[nodiscard]] Status resize(LogicalExtent2D logical, PixelExtent drawable,
								Point2D scale) noexcept {
		if (const auto status = validate(); !status)
			return status;
		if (!std::isfinite(logical.width) || !std::isfinite(logical.height) || logical.width <= 0 ||
			logical.height <= 0 || !std::isfinite(scale.x) || !std::isfinite(scale.y) ||
			scale.x <= 0 || scale.y <= 0)
			return unexpectedError(
				makeError(ErrorCode::InvalidWindowConfiguration, ErrorSite::WindowOperation));
		logical_ = logical;
		drawable_ = drawable;
		scale_ = scale;
		return {};
	}

private:
	friend class RecordingWindowInput;
	friend class RecordingEventBinding;
	friend class RecordingPlatformProviderService;
	std::string title_;
	RecordingRuntime* runtime_ = nullptr;
	LogicalExtent2D logical_{};
	LogicalExtent2D windowed_{};
	PixelExtent drawable_{};
	Point2D scale_{1, 1};
	bool close_ = false, visible_ = false, focused_ = false, minimized_ = false;
	bool maximized_ = false, fullscreen_ = false;
};

/** Per-window event ingress with owned pending values and a shared CPU-host clipboard. */
class RecordingWindowInput final {
public:
	RecordingWindowInput() noexcept = default;
	~RecordingWindowInput() noexcept { shutdown(); }
	[[nodiscard]] Status initialize(RecordingWindow& window,
									const WindowInputConfig& config) noexcept {
		if (window_)
			return unexpectedError(
				makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::WindowPollInput));
		if (const auto status = window.validate(); !status)
			return status;
		if (static_cast<uint8_t>(config.cursorMode) > static_cast<uint8_t>(CursorMode::Disabled))
			return unexpectedError(
				makeError(ErrorCode::InputRangeInvalid, ErrorSite::WindowPollInput));
		try {
			pending_.reserve(4096);
		} catch (...) {
			return unexpectedError(
				::FlowUi::detail::currentExceptionError(ErrorSite::WindowPollInput));
		}
		window_ = &window;
		config_ = config;
		return {};
	}
	void shutdown() noexcept {
		pending_.clear();
		sink_ = nullptr;
		target_ = InvalidWindowId;
		window_ = nullptr;
	}
	[[nodiscard]] bool ready() const noexcept { return window_ && window_->ready(); }
	[[nodiscard]] const RecordingWindow* window() const noexcept { return window_; }
	[[nodiscard]] Status refresh() noexcept {
		if (!ready())
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::WindowPollInput));
		if (const auto status = window_->validate(); !status)
			return status;
		if (!sink_)
			return pending_.empty()
					   ? Status{}
					   : Status(unexpectedError(makeError(ErrorCode::ObjectNotInitialized,
														  ErrorSite::WindowPollInput)));
		size_t delivered = 0;
		while (delivered < pending_.size()) {
			const auto status = std::visit(
				[this](const auto& event) noexcept -> Status {
					using Event = std::decay_t<decltype(event)>;
					if constexpr (std::same_as<Event, KeyEvent>)
						return sink_->key(event);
					else if constexpr (std::same_as<Event, TextInputEvent>)
						return sink_->text(event);
					else if constexpr (std::same_as<Event, PointerMoveEvent>)
						return sink_->pointerMove(event);
					else if constexpr (std::same_as<Event, PointerButtonEvent>)
						return sink_->pointerButton(event);
					else if constexpr (std::same_as<Event, ScrollInputEvent>)
						return sink_->scroll(event);
					else if constexpr (std::same_as<Event, FocusInputEvent>)
						return sink_->focus(event);
					else if constexpr (std::same_as<Event, DeviceResetEvent>)
						return sink_->reset(event);
					else if constexpr (std::same_as<Event, DeviceConnectionEvent>)
						return sink_->connection(event);
					else
						return sink_->navigation(event);
				},
				pending_[delivered]);
			if (!status) {
				pending_.erase(pending_.begin(), pending_.begin() + delivered);
				return status;
			}
			++delivered;
		}
		pending_.clear();
		return {};
	}
	void reset() noexcept {
		pending_.clear();
		if (sink_ && pending_.capacity() != 0)
			pending_.emplace_back(DeviceResetEvent{.target = target_});
	}
	[[nodiscard]] Status setInputConfig(const WindowInputConfig& config) noexcept {
		if (!ready())
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::WindowPollInput));
		if (static_cast<uint8_t>(config.cursorMode) > static_cast<uint8_t>(CursorMode::Disabled))
			return unexpectedError(
				makeError(ErrorCode::InputRangeInvalid, ErrorSite::WindowPollInput));
		config_ = config;
		return {};
	}
	[[nodiscard]] WindowInputConfig inputConfig() const noexcept { return config_; }
	[[nodiscard]] bool supportsRawMouseMotion() const noexcept { return ready(); }
	[[nodiscard]] Status setCursor(CursorType cursor) noexcept {
		if (!ready())
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::WindowSetCursor));
		if (static_cast<uint8_t>(cursor) > static_cast<uint8_t>(CursorType::Custom))
			return unexpectedError(
				makeError(ErrorCode::InputRangeInvalid, ErrorSite::WindowSetCursor));
		cursor_ = cursor;
		return {};
	}
	[[nodiscard]] Status setClipboardText(std::string_view text) noexcept {
		if (!ready())
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::WindowReadClipboard));
		try {
			window_->runtime_->clipboard_.assign(text);
			return {};
		} catch (...) {
			return unexpectedError(
				::FlowUi::detail::currentExceptionError(ErrorSite::WindowReadClipboard));
		}
	}
	[[nodiscard]] Result<std::string> clipboardText() const noexcept {
		if (!ready())
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::WindowReadClipboard));
		try {
			return window_->runtime_->clipboard_;
		} catch (...) {
			return unexpectedError(
				::FlowUi::detail::currentExceptionError(ErrorSite::WindowReadClipboard));
		}
	}
	[[nodiscard]] bool hasClipboardAccess() const noexcept { return ready(); }
	[[nodiscard]] Status queue(InputEvent event) noexcept {
		if (!sink_ || !ready())
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::WindowPollInput));
		if (const auto status = window_->validate(); !status)
			return status;
		bool foreign = false;
		std::visit(
			[&](auto& value) noexcept {
				foreign = value.target != InvalidWindowId && value.target != target_;
				value.target = target_;
			},
			event);
		if (foreign)
			return unexpectedError(
				makeError(ErrorCode::InvalidWindowId, ErrorSite::WindowPollInput));
		if (pending_.size() == pending_.capacity())
			return unexpectedError(
				makeError(ErrorCode::PlatformInputQueueOverflow, ErrorSite::WindowPollInput));
		pending_.emplace_back(std::move(event));
		return {};
	}

private:
	friend class RecordingEventBinding;
	friend class RecordingPlatformProviderService;
	std::vector<InputEvent> pending_;
	RecordingWindow* window_ = nullptr;
	InputSink* sink_ = nullptr;
	WindowInputConfig config_{};
	WindowId target_ = InvalidWindowId;
	CursorType cursor_ = CursorType::Default;
};

/** Owns one actual connection from a CPU-host input source into the application ingress. */
class RecordingEventBinding final {
public:
	RecordingEventBinding() noexcept = default;
	~RecordingEventBinding() noexcept { detach(); }
	[[nodiscard]] Status attach(RecordingWindow& window, RecordingWindowInput& input,
								InputSink& sink, WindowId target) noexcept {
		if (input_ || input.sink_ || target == InvalidWindowId || input.window() != &window)
			return unexpectedError(
				makeError(ErrorCode::InvalidWindowId, ErrorSite::WindowPollInput));
		if (const auto status = window.validate(); !status)
			return status;
		try {
			window.runtime_->inputs_.emplace_back(&input);
		} catch (...) {
			return unexpectedError(
				::FlowUi::detail::currentExceptionError(ErrorSite::WindowPollInput));
		}
		input_ = &input;
		input.sink_ = &sink;
		input.target_ = target;
		return {};
	}
	void detach() noexcept {
		if (!input_)
			return;
		if (input_->window_ && input_->window_->runtime_)
			std::erase(input_->window_->runtime_->inputs_, input_);
		input_->sink_ = nullptr;
		input_->target_ = InvalidWindowId;
		input_->pending_.clear();
		input_ = nullptr;
	}
	[[nodiscard]] bool attached() const noexcept { return input_ != nullptr; }

private:
	RecordingWindowInput* input_ = nullptr;
};

inline Status RecordingRuntime::pollEvents() noexcept {
	if (const auto status = validate(); !status)
		return status;
	++pumpCount_;
	for (auto* input : inputs_)
		if (const auto status = input->refresh(); !status)
			return status;
	return {};
}

class RecordingPlatformProviderService;
/** Stable CPU host suite owned by an application window. */
class RecordingWindowState final {
public:
	RecordingWindowState() noexcept = default;
	RecordingWindowState(const RecordingWindowState&) = delete;
	RecordingWindowState& operator=(const RecordingWindowState&) = delete;
	/** Model unavailable access separately from a checked failure after admission. */
	enum class ClipboardMode { Available, Unsupported, Failing };
	ClipboardMode clipboardMode = ClipboardMode::Available;
	mutable unsigned clipboardReads = 0;
	/** Suspension can retain the dimensions and identity of the last usable target. */
	bool targetAvailable = true;
    /** Queue a native-independent input event through this host's real input pipeline. */
	[[nodiscard]] Status queueInputForTest(InputEvent event) noexcept {
		return input_.queue(std::move(event));
	}
	/** Model an external hide or show, independent of the renderer's drawable extent. */
	[[nodiscard]] Status setVisibleForTest(bool visible) noexcept {
		return window_.setVisible(visible);
	}
	/** Restore native focus and visibility without injecting a separate focus event. */
	[[nodiscard]] Status restoreForTest() noexcept { return window_.requestFocus(); }
	/** Update the drawable and window extents observed by normal frame refresh. */
	[[nodiscard]] Status resizeForTest(LogicalExtent2D logical, PixelExtent drawable,
									  Point2D scale) noexcept {
		return window_.resize(logical, drawable, scale);
	}
	[[nodiscard]] size_t liveHostWindowCount() const noexcept {
		return window_.owner() ? window_.owner()->liveWindowCount() : 0;
	}

private:
	friend class RecordingPlatformProviderService;
	uint64_t generation_ = 0;
	WindowId id_ = InvalidWindowId;
	RecordingWindow window_;
	RecordingWindowInput input_;
	RecordingEventBinding binding_;
};
/** Borrowed target identity; no universal native-handle representation is involved. */
class RecordingPresentationTarget final {
public:
	[[nodiscard]] platform::PresentationTargetIdentity identity() const noexcept {
		return identity_;
	}

private:
	friend class RecordingPlatformProviderService;
	const RecordingWindowState* state_ = nullptr;
	platform::PresentationTargetIdentity identity_{};
};

/** Complete no-native coordinator, selected by the whole-library recording build. */
class RecordingPlatformProviderService final {
public:
	using PlatformRuntime = RecordingRuntime;
	using PlatformWindow = RecordingWindow;
	using PlatformWindowInput = RecordingWindowInput;
	using EventBinding = RecordingEventBinding;
	using WindowState = RecordingWindowState;
	using PresentationTarget = RecordingPresentationTarget;
	static constexpr uint32_t contractRevision = platform::platformContractRevision;
	static constexpr bool mayDeferInitialization = false;
	static constexpr bool mayDeferWindowBinding = false;
	static constexpr bool supportsMultipleWindows = true;
	[[nodiscard]] static Status validateOptions(const PlatformOptions&) noexcept { return {}; }
	[[nodiscard]] static Status validateOwnerThread() noexcept { return {}; }
	RecordingPlatformProviderService() noexcept = default;
	[[nodiscard]] Status initialize(const platform::PlatformConfig& config) noexcept {
		return runtime_.initialize(config);
	}
	[[nodiscard]] Status pollEvents() noexcept { return runtime_.pollEvents(); }
	void shutdown() noexcept { runtime_.shutdown(); }
	[[nodiscard]] bool ready() const noexcept { return runtime_.ready(); }
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** Report actual retained CPU host runtime backing. */
	void appendDevDomainMemorySamples(devSystems::MemorySampleSink& sink) const noexcept {
		devSystems::DevContainerMemoryAccumulator memory{};
		memory.add(runtime_.inputs_);
		memory.add(runtime_.clipboard_);
		devSystems::appendManagerSample(sink, devSystems::memory_sources::kPlatformRuntime.id, memory);
	}
	/** Report the title and pending ingress owned by one simulated host window. */
	void appendDevWindowMemorySamples(const WindowState& state, devSystems::MemorySampleSink& sink,
									  WindowId window) const noexcept {
		devSystems::DevContainerMemoryAccumulator memory{};
		memory.add(state.window_.title_);
		memory.add(state.input_.pending_);
		devSystems::appendManagerSample(sink, devSystems::memory_sources::kPlatformWindow.id, memory,
										window);
	}
#endif
	[[nodiscard]] bool windowReady(const WindowState& state) const noexcept {
		return state.window_.owner() == &runtime_ && state.window_.ready() &&
			   state.input_.ready() && state.binding_.attached();
	}
	[[nodiscard]] Status validateWindowOwner(const WindowState& state) const noexcept {
		if (const auto status = runtime_.validate(); !status)
			return status;
		if (state.window_.owner() != &runtime_)
			return unexpectedError(
				makeError(ErrorCode::RendererGenerationStale, ErrorSite::WindowOperation));
		return state.window_.validate();
	}
	[[nodiscard]] Status initializeWindow(WindowState& state, WindowId id,
										  const WindowConfig& config, InputSink& sink) noexcept {
		if (const auto status = runtime_.validate(); !status)
			return status;
		if (id == InvalidWindowId || state.window_.ready())
			return unexpectedError(makeError(ErrorCode::InvalidWindowId, ErrorSite::WindowCreate));
		if (const auto status = state.window_.initialize(runtime_, config); !status)
			return status;
		if (const auto status = state.input_.initialize(state.window_, config.input); !status) {
			state.window_.shutdown();
			return status;
		}
		if (const auto status = state.binding_.attach(state.window_, state.input_, sink, id);
			!status) {
			state.input_.shutdown();
			state.window_.shutdown();
			return status;
		}
		state.id_ = id;
		++state.generation_;
		return {};
	}
	void quiesceWindow(WindowState& state) noexcept {
		if (validateWindowOwner(state))
			state.binding_.detach();
	}
	void shutdownWindow(WindowState& state) noexcept {
		if (!state.window_.ready() || !validateWindowOwner(state))
			return;
		state.binding_.detach();
		state.input_.shutdown();
		recordLifecycleEvent({.window = state.id_, .kind = LifecycleEventKind::HostReleased});
		state.window_.shutdown();
		state.id_ = InvalidWindowId;
		++state.generation_;
	}
	[[nodiscard]] PresentationTarget presentationTarget(const WindowState& state) const noexcept {
		PresentationTarget target;
		if (validateWindowOwner(state)) {
			target.state_ = &state;
			target.identity_ = {runtime_.identity(), runtime_.epoch(), state.generation_,
								state.id_};
		}
		return target;
	}
	[[nodiscard]] Status
	validatePresentationTarget(const PresentationTarget& target) const noexcept {
		if (const auto status = runtime_.validate(); !status)
			return status;
		if (!target.state_ || target.identity_.runtime != runtime_.identity() ||
			target.identity_.runtimeEpoch != runtime_.epoch() ||
			target.state_->generation_ != target.identity_.generation ||
			target.state_->id_ != target.identity_.window)
			return unexpectedError(
				makeError(ErrorCode::RendererGenerationStale, ErrorSite::WindowSurfaceCreate));
		return validateWindowOwner(*target.state_);
	}
	[[nodiscard]] platform::HostTargetSnapshot
	hostTargetSnapshot(const WindowState& state) const noexcept {
		if (!validateWindowOwner(state))
			return {};
		const auto drawable = state.window_.framebufferExtent();
		return {presentationTarget(state).identity(), state.window_.windowExtent(), drawable,
				state.window_.contentScale(), state.targetAvailable && drawable.drawable()};
	}
	[[nodiscard]] platform::HostTargetSnapshot
	targetSnapshot(const PresentationTarget& target) const noexcept {
		return validatePresentationTarget(target) ? hostTargetSnapshot(*target.state_)
												  : platform::HostTargetSnapshot{};
	}
	[[nodiscard]] Status refreshInput(WindowState& state) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.input_.refresh();
	}
	[[nodiscard]] Status queueInput(WindowState& state, InputEvent event) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.input_.queue(std::move(event));
	}
	[[nodiscard]] Status resize(WindowState& state, LogicalExtent2D logical, PixelExtent pixels,
								Point2D scale = {1, 1}) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.resize(logical, pixels, scale);
	}
	[[nodiscard]] uint64_t eventPumpCount() const noexcept { return runtime_.pumpCount(); }
	[[nodiscard]] Status requestWindowClose(WindowState& state) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.requestWindowClose();
	}
	[[nodiscard]] Status minimizeWindow(WindowState& state) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.minimizeWindow();
	}
	[[nodiscard]] Status toggleWindowMaximized(WindowState& state) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.toggleWindowMaximized();
	}
	[[nodiscard]] Status toggleWindowFullscreen(WindowState& state) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.toggleWindowFullscreen();
	}
	[[nodiscard]] Status requestFocus(WindowState& state) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.requestFocus();
	}
	[[nodiscard]] Status setTitle(WindowState& state, std::string_view text) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.setTitle(text);
	}
	[[nodiscard]] Status setInputConfig(WindowState& state,
										const WindowInputConfig& config) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.input_.setInputConfig(config);
	}
	[[nodiscard]] Status setClipboardText(WindowState& state, std::string_view text) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		if (state.clipboardMode != WindowState::ClipboardMode::Available)
			return unexpectedError(makeError(ErrorCode::WindowOperationUnsupported,
											 ErrorSite::WindowWriteClipboard, state.id_));
		return state.input_.setClipboardText(text);
	}
	[[nodiscard]] Status setCursor(WindowState& state, CursorType cursor) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.input_.setCursor(cursor);
	}
	[[nodiscard]] Status setVisible(WindowState& state, bool visible) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.setVisible(visible);
	}
	[[nodiscard]] bool shouldClose(const WindowState& state) const noexcept {
		return validateWindowOwner(state) ? state.window_.shouldClose() : true;
	}
	[[nodiscard]] WindowOperationCapabilities
	windowOperationCapabilities(const WindowState& state) const noexcept {
		return validateWindowOwner(state) ? state.window_.windowOperationCapabilities()
										  : WindowOperationCapabilities{};
	}
	[[nodiscard]] LogicalExtent2D windowExtent(const WindowState& state) const noexcept {
		return validateWindowOwner(state) ? state.window_.windowExtent() : LogicalExtent2D{};
	}
	[[nodiscard]] PixelExtent framebufferExtent(const WindowState& state) const noexcept {
		return validateWindowOwner(state) ? state.window_.framebufferExtent() : PixelExtent{};
	}
	[[nodiscard]] WindowInputConfig inputConfig(const WindowState& state) const noexcept {
		return validateWindowOwner(state) ? state.input_.inputConfig() : WindowInputConfig{};
	}
	[[nodiscard]] bool supportsRawMouseMotion(const WindowState& state) const noexcept {
		return validateWindowOwner(state) ? state.input_.supportsRawMouseMotion() : false;
	}
	[[nodiscard]] bool hasClipboardAccess(const WindowState& state) const noexcept {
		return validateWindowOwner(state) &&
			   state.clipboardMode != WindowState::ClipboardMode::Unsupported &&
			   state.input_.hasClipboardAccess();
	}
	[[nodiscard]] bool isFocused(const WindowState& state) const noexcept {
		return validateWindowOwner(state) ? state.window_.isFocused() : false;
	}
	[[nodiscard]] bool isVisible(const WindowState& state) const noexcept {
		return validateWindowOwner(state) ? state.window_.isVisible() : false;
	}
	[[nodiscard]] bool isMinimized(const WindowState& state) const noexcept {
		return validateWindowOwner(state) ? state.window_.isMinimized() : false;
	}
	void setShouldClose(WindowState& state, bool close) noexcept {
		if (validateWindowOwner(state))
			state.window_.setShouldClose(close);
	}
	[[nodiscard]] Result<std::string> clipboardText(const WindowState& state) const noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return unexpectedError(status.error());
		++state.clipboardReads;
		if (state.clipboardMode != WindowState::ClipboardMode::Available)
			return unexpectedError(makeError(ErrorCode::WindowOperationUnsupported,
											 ErrorSite::WindowReadClipboard, state.id_));
		return state.input_.clipboardText();
	}
	[[nodiscard]] void* nativeHandle(const WindowState& state) const noexcept {
		return validateWindowOwner(state) ? const_cast<WindowState*>(&state) : nullptr;
	}

private:
	RecordingRuntime runtime_;
};

static_assert(platform::PlatformRuntimeConcept<RecordingRuntime>);
static_assert(platform::PlatformWindowConcept<RecordingWindow, RecordingRuntime>);
static_assert(platform::PlatformWindowInputConcept<RecordingWindowInput, RecordingWindow>);
static_assert(
	platform::EventBindingConcept<RecordingEventBinding, RecordingWindow, RecordingWindowInput>);
static_assert(platform::PlatformProviderServiceConcept<RecordingPlatformProviderService>);

} // namespace FlowUi::test::recording_resources
