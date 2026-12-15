#pragma once

#include "FlowUi/Private/Core/application/AppRuntime.hpp"

#include <functional>
#include <utility>

namespace FlowUi::detail {

/** In-tree runtime evidence and lifecycle control for verification fixtures. */
struct RuntimeTestAccess {
	using FrameObserver = ::FlowUi::detail::OwnedCallback<Status(AppService&, WindowId)>;

	/** Install window-qualified layout and successful presentation observations in ready setup. */
	[[nodiscard]] static Status setFrameObservers(AppService& service, FrameObserver afterLayout,
												  FrameObserver afterPresent) noexcept {
		auto& owner = runtime(service);
		if (const auto status = owner.checkOwnerThread(); !status)
			return status;
		if (!owner.servicesReady_ || owner.stopRequested_ ||
			owner.phase_ != AppRuntime::Phase::Starting)
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::AppInitialize));
		owner.afterLayout_ = std::move(afterLayout);
		owner.afterPresent_ = std::move(afterPresent);
		return {};
	}

	/** Borrow a live host handle on the bound owner thread for native integration. */
	[[nodiscard]] static Result<void*> nativeWindow(AppService& service, WindowId id) noexcept {
		auto& owner = runtime(service);
		if (const auto status = owner.checkOwnerThread(); !status)
			return unexpectedError(status.error());
		auto* window = record(owner, id);
		if (!window)
			return unexpectedError(
				makeError(ErrorCode::InvalidWindowId, ErrorSite::WindowOperation));
		return owner.state_->platformService.nativeHandle(window->platformState);
	}

	/** Observe the same concrete runtime that the managed facade borrows. */
	[[nodiscard]] static AppRuntime& runtime(AppService& service) noexcept {
		return service.runtime_;
	}

	/** Borrow the stable facade without publishing it through the managed API. */
	[[nodiscard]] static AppService& service(AppRuntime& owner) noexcept { return owner.service_; }

	/** Observe whether provider-bearing state has been constructed. */
	[[nodiscard]] static bool hasState(const AppRuntime& owner) noexcept {
		return owner.state_.has_value();
	}

	/** Borrow the selected renderer for provider-specific verification evidence. */
	[[nodiscard]] static renderer::ActiveRendererService& renderer(AppRuntime& owner) noexcept {
		return owner.state_->rendererService;
	}

	/** Borrow active storage for verifying transfer progress without visible windows. */
	[[nodiscard]] static storage::ActiveStorageSystem& storageSystem(AppRuntime& owner) noexcept {
		return *owner.state_->storageSystem;
	}

	/** Stop at a native startup checkpoint without a ready callback. */
	static void setStartupCheckpoint(AppRuntime& owner,
									 void (*checkpoint)(AppRuntime&, bool) noexcept) noexcept {
		owner.startupCheckpoint_ = checkpoint;
	}

	/** Inject a provider-side fault after accepted ownership has transferred to Core. */
	static void setBeforePresent(AppRuntime& owner,
								 void (*checkpoint)(AppRuntime&, WindowId) noexcept) noexcept {
		owner.beforePresent_ = checkpoint;
	}

	/** Survey the copied startup configuration and backing storage before attaching. */
	[[nodiscard]] static const auto& launch(const AppRuntime& owner) noexcept {
		return owner.launch_;
	}

	/** Borrow a published window record while its runtime is held by the test. */
	[[nodiscard]] static AppWindow* record(AppRuntime& owner, WindowId id) noexcept {
		if (!owner.state_)
			return nullptr;
		const auto found = owner.state_->windows.find(id);
		return found == owner.state_->windows.end() ? nullptr : found->second.get();
	}

	/** Model the passage of a scheduled frame retry deadline without a timed sleep. */
	static void expireFrameRetry(AppRuntime& owner, WindowId id) noexcept {
		if (auto* window = record(owner, id))
			window->frameRetryAt = {};
	}

	/** Observe the provider's recorded event-pump count when that fixture supplies one. */
	template <class Platform = platform::ActivePlatformProviderService>
		requires requires(const Platform& provider) { provider.eventPumpCount(); }
	[[nodiscard]] static uint64_t eventPumpCount(const AppRuntime& owner) noexcept {
		if (!owner.state_)
			return 0;
		const Platform& provider = owner.state_->platformService;
		return provider.eventPumpCount();
	}
};

} // namespace FlowUi::detail
