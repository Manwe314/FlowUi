#pragma once
#include "FlowUi/Private/Providers/platform/glfw/GlfwEventBinding.hpp"
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
#include "devSystems/devMonitoringAndReporting/memory/DevMemoryProbe.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#endif
#if defined(__APPLE__)
#include <pthread.h>
#endif

namespace FlowUi::detail::platform {
class GlfwWindowState;
/** Borrowed GLFW target: its window state must remain alive until attachment release. */
class GlfwPresentationTarget {
public:
	[[nodiscard]] PresentationTargetIdentity identity() const noexcept { return identity_; }

private:
	friend class GlfwPlatformProviderService;
	const GlfwWindowState* state_ = nullptr;
	PresentationTargetIdentity identity_{};
};

/** Stable native state; reverse destruction detaches callbacks before input/window release. */
class GlfwWindowState {
public:
	GlfwWindowState() noexcept = default;
	GlfwWindowState(const GlfwWindowState&) = delete;
	GlfwWindowState& operator=(const GlfwWindowState&) = delete;

private:
	friend class GlfwPlatformProviderService;
	std::uint64_t generation_ = 0;
	WindowId id_ = InvalidWindowId;
	GlfwWindow window_;
	GlfwWindowInput input_;
	GlfwEventBinding binding_;
};
/** Default complete native coordinator. Core never assembles its focused components. */
class GlfwPlatformProviderService {
public:
	using PlatformRuntime = GlfwRuntime;
	using PlatformWindow = GlfwWindow;
	using PlatformWindowInput = GlfwWindowInput;
	using EventBinding = GlfwEventBinding;
	using WindowState = GlfwWindowState;
	using PresentationTarget = GlfwPresentationTarget;
	static constexpr std::uint32_t contractRevision = platformContractRevision;
	static constexpr bool mayDeferInitialization = false;
	static constexpr bool mayDeferWindowBinding = false;
	static constexpr bool supportsMultipleWindows = true;
	/** GLFW owns the target and needs no external binding. */
	[[nodiscard]] static Status validateOptions(const PlatformOptions&) noexcept { return {}; }
	/** Cocoa event processing and window creation require the process main thread. */
	[[nodiscard]] static Status validateOwnerThread() noexcept {
#if defined(__APPLE__)
		if (pthread_main_np() == 0)
			return unexpectedError(makeError(ErrorCode::WrongThread, ErrorSite::AppRequirePlatformThread));
#endif
		return {};
	}
	GlfwPlatformProviderService() noexcept = default;
	GlfwPlatformProviderService(const GlfwPlatformProviderService&) = delete;
	GlfwPlatformProviderService& operator=(const GlfwPlatformProviderService&) = delete;
	/** Acquire the shared platform runtime. */
	[[nodiscard]] Status initialize(const PlatformConfig& config) noexcept {
		return runtime_.initialize(config);
	}
	/** Pump native events once on the owner thread. */
	[[nodiscard]] Status pollEvents() noexcept { return runtime_.pollEvents(); }
	/** Release the runtime once every window has been shut down. */
	void shutdown() noexcept { runtime_.shutdown(); }
	/** Observe initialized runtime state. */
	[[nodiscard]] bool ready() const noexcept { return runtime_.ready(); }
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** Report the native runtime count without assigning a byte estimate to GLFW's opaque data. */
	void appendDevDomainMemorySamples(devSystems::MemorySampleSink& sink) const noexcept {
		(void)sink.append(devSystems::MemoryValueSample{
			.source = devSystems::memory_sources::kPlatformRuntime.id,
			.objectCount = runtime_.ready() ? 1u : 0u,
			.flags = devSystems::MemorySampleFlag::Incomplete,
			.value_fields = uint16_t(devSystems::MemoryValueField::Objects),
		});
	}
	/** Report native window and cursor owners; their allocator backing is unavailable. */
	void appendDevWindowMemorySamples(const WindowState& state, devSystems::MemorySampleSink& sink,
									  WindowId window) const noexcept {
		(void)sink.append(devSystems::MemoryValueSample{
			.source = devSystems::memory_sources::kPlatformWindow.id,
			.window = window,
			.objectCount = state.input_.devNativeCursorCount() + (state.window_.ready() ? 1u : 0u),
			.flags = devSystems::MemorySampleFlag::Incomplete,
			.value_fields = uint16_t(devSystems::MemoryValueField::Objects),
		});
	}
#endif
	/** Observe a usable native suite belonging to this coordinator. */
	[[nodiscard]] bool windowReady(const WindowState& state) const noexcept {
		return state.window_.owner() == &runtime_ && state.window_.ready() &&
			   state.input_.ready() && state.binding_.attached();
	}
	/** Reject cross-runtime, detached and wrong-thread requests before mutation. */
	[[nodiscard]] Status validateWindowOwner(const WindowState& state) const noexcept {
		if (const auto status = runtime_.validate(); !status)
			return status;
		if (state.window_.owner() != &runtime_)
			return unexpectedError(makeError(state.window_.ready()
												 ? ErrorCode::InternalInvariantBroken
												 : ErrorCode::ObjectNotInitialized,
											 ErrorSite::WindowOperation));
		return state.window_.validate();
	}
	/** Acquire a complete native suite transactionally at its final address. */
	[[nodiscard]] Status initializeWindow(WindowState& state, WindowId target,
										  const WindowConfig& config, InputSink& sink) noexcept {
		if (const auto status = runtime_.validate(); !status)
			return status;
		if (state.window_.ready() || state.input_.ready() || state.binding_.attached())
			return unexpectedError(
				makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::WindowCreate));
		if (target == InvalidWindowId)
			return unexpectedError(makeError(ErrorCode::InvalidWindowId, ErrorSite::WindowCreate));
		if (const auto status = state.window_.initialize(runtime_, config); !status)
			return status;
		if (const auto status = state.input_.initialize(state.window_, config.input); !status) {
			shutdownWindow(state);
			return status;
		}
		if (const auto status = state.binding_.attach(state.window_, state.input_, sink, target);
			!status) {
			shutdownWindow(state);
			return status;
		}
		state.id_ = target;
		++state.generation_;
		return {};
	}
	/** Refresh this window's normalized input without a second native pump. */
	[[nodiscard]] Status refreshInput(WindowState& state) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.input_.refresh();
	}
	/** Stop native deliveries while semantic endpoints are still alive. */
	void quiesceWindow(WindowState& state) noexcept {
		if (!state.window_.ready())
			return;
		if (const auto status = validateWindowOwner(state); !status) {
			report(status);
			return;
		}
		state.binding_.detach();
	}
	/** Release native input and window after external surface destruction. */
	void shutdownWindow(WindowState& state) noexcept {
		if (!state.window_.ready())
			return;
		if (const auto status = validateWindowOwner(state); !status) {
			report(status);
			return;
		}
		quiesceWindow(state);
		state.input_.shutdown();
		state.window_.shutdown();
		++state.generation_;
		state.id_ = InvalidWindowId;
	}
	/** Validate the runtime and owner thread before negotiating a graphics attachment. */
	[[nodiscard]] Status validatePresentationRuntime() const noexcept {
		return runtime_.validate();
	}
	/** Borrow the current typed target; the native host remains owned by WindowState. */
	[[nodiscard]] PresentationTarget presentationTarget(const WindowState& state) const noexcept {
		PresentationTarget target;
		if (!validateWindowOwner(state))
			return target;
		target.state_ = &state;
		target.identity_ = {runtime_.identity(), runtime_.epoch(), state.generation_, state.id_};
		return target;
	}
	/** Reject foreign runtime, replaced target and wrong thread before native access. */
	[[nodiscard]] Status
	validatePresentationTarget(const PresentationTarget& target) const noexcept {
		if (const auto status = runtime_.validate(); !status)
			return status;
		if (!target.state_ || target.identity_.runtime != runtime_.identity() ||
			target.identity_.runtimeEpoch != runtime_.epoch())
			return unexpectedError(
				makeError(ErrorCode::RendererGenerationStale, ErrorSite::WindowSurfaceCreate));
		const auto& state = *target.state_;
		if (state.id_ != target.identity_.window ||
			state.generation_ != target.identity_.generation)
			return unexpectedError(
				makeError(ErrorCode::RendererGenerationStale, ErrorSite::WindowSurfaceCreate));
		return validateWindowOwner(state);
	}
	/** Borrow the typed GLFW integration handle after validating the complete target. */
	[[nodiscard]] Result<GLFWwindow*>
	nativePresentationWindow(const PresentationTarget& target) const noexcept {
		if (const auto status = validatePresentationTarget(target); !status)
			return unexpectedError(status.error());
		return target.state_->window_.native();
	}
	/** Observe host dimensions and DPI recommendation independently. */
	[[nodiscard]] HostTargetSnapshot hostTargetSnapshot(const WindowState& state) const noexcept {
		if (!validateWindowOwner(state))
			return {};
		const auto extent = state.window_.framebufferExtent();
		return {presentationTarget(state).identity(), state.window_.windowExtent(), extent,
				state.window_.contentScale(), extent.drawable()};
	}
	/** Forward requestWindowClose through validated concrete native state. */
	[[nodiscard]] Status requestWindowClose(WindowState& state) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.requestWindowClose();
	}
	/** Forward minimizeWindow through validated concrete native state. */
	[[nodiscard]] Status minimizeWindow(WindowState& state) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.minimizeWindow();
	}
	/** Forward toggleWindowMaximized through validated concrete native state. */
	[[nodiscard]] Status toggleWindowMaximized(WindowState& state) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.toggleWindowMaximized();
	}
	/** Forward toggleWindowFullscreen through validated concrete native state. */
	[[nodiscard]] Status toggleWindowFullscreen(WindowState& state) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.toggleWindowFullscreen();
	}
	/** Forward setTitle through validated concrete native state. */
	[[nodiscard]] Status setTitle(WindowState& state, std::string_view text) {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.setTitle(text);
	}
	/** Forward setInputConfig through validated concrete native state. */
	[[nodiscard]] Status setInputConfig(WindowState& state, const WindowInputConfig& config) {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.input_.setInputConfig(config);
	}
	/** Forward setClipboardText through validated concrete native state. */
	[[nodiscard]] Status setClipboardText(WindowState& state, std::string_view text) {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.input_.setClipboardText(text);
	}
	/** Forward setCursor through validated concrete native state. */
	[[nodiscard]] Status setCursor(WindowState& state, CursorType cursor) {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.input_.setCursor(cursor);
	}
	/** Forward setVisible through validated concrete native state. */
	[[nodiscard]] Status setVisible(WindowState& state, bool visible) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.setVisible(visible);
	}
	/** Forward requestFocus through validated concrete native state. */
	[[nodiscard]] Status requestFocus(WindowState& state) noexcept {
		if (const auto status = validateWindowOwner(state); !status)
			return status;
		return state.window_.requestFocus();
	}
	/** Observe shouldClose for this coordinator's native window. */
	[[nodiscard]] bool shouldClose(const WindowState& state) const noexcept {
		if (!validateWindowOwner(state))
			return true;
		return state.window_.shouldClose();
	}
	/** Observe windowOperationCapabilities for this coordinator's native window. */
	[[nodiscard]] WindowOperationCapabilities
	windowOperationCapabilities(const WindowState& state) const noexcept {
		if (!validateWindowOwner(state))
			return {};
		return state.window_.windowOperationCapabilities();
	}
	/** Observe windowExtent for this coordinator's native window. */
	[[nodiscard]] LogicalExtent2D windowExtent(const WindowState& state) const noexcept {
		if (!validateWindowOwner(state))
			return {};
		return state.window_.windowExtent();
	}
	/** Observe framebufferExtent for this coordinator's native window. */
	[[nodiscard]] PixelExtent framebufferExtent(const WindowState& state) const noexcept {
		if (!validateWindowOwner(state))
			return {};
		return state.window_.framebufferExtent();
	}
	/** Observe inputConfig for this coordinator's native window. */
	[[nodiscard]] WindowInputConfig inputConfig(const WindowState& state) const noexcept {
		if (!validateWindowOwner(state))
			return {};
		return state.input_.inputConfig();
	}
	/** Observe supportsRawMouseMotion for this coordinator's native window. */
	[[nodiscard]] bool supportsRawMouseMotion(const WindowState& state) const noexcept {
		if (!validateWindowOwner(state))
			return false;
		return state.input_.supportsRawMouseMotion();
	}
	/** Observe hasClipboardAccess for this coordinator's native window. */
	[[nodiscard]] bool hasClipboardAccess(const WindowState& state) const noexcept {
		if (!validateWindowOwner(state))
			return false;
		return state.input_.hasClipboardAccess();
	}
	/** Observe isFocused for this coordinator's native window. */
	[[nodiscard]] bool isFocused(const WindowState& state) const noexcept {
		if (!validateWindowOwner(state))
			return false;
		return state.window_.isFocused();
	}
	/** Observe isVisible for this coordinator's native window. */
	[[nodiscard]] bool isVisible(const WindowState& state) const noexcept {
		if (!validateWindowOwner(state))
			return false;
		return state.window_.isVisible();
	}
	/** Observe isMinimized for this coordinator's native window. */
	[[nodiscard]] bool isMinimized(const WindowState& state) const noexcept {
		if (!validateWindowOwner(state))
			return false;
		return state.window_.isMinimized();
	}
	/** Set or clear closure while retaining native resource ownership. */
	void setShouldClose(WindowState& state, bool value) noexcept {
		if (const auto status = validateWindowOwner(state); !status) {
			report(status);
			return;
		}
		state.window_.setShouldClose(value);
	}
	/** Borrow the native interop handle; core must not interpret it. */
	[[nodiscard]] void* nativeHandle(const WindowState& state) const noexcept {
		return validateWindowOwner(state) ? state.window_.native() : nullptr;
	}
	/** Read synchronous clipboard text while retaining failure/empty distinction. */
	[[nodiscard]] Result<std::string> clipboardText(const WindowState& state) const {
		if (const auto status = validateWindowOwner(state); !status)
			return unexpectedError(status.error());
		return state.input_.clipboardText();
	}

private:
	static void report(const Status& status) noexcept {
		reportErrorEvent(ErrorEventView{.error = status.error(), .kind = ErrorEventKind::Reported});
	}
	GlfwRuntime runtime_;
};
} // namespace FlowUi::detail::platform
