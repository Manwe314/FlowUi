#pragma once

#include <concepts>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

namespace FlowUi {

class AppService;
class UiManager;

namespace detail {

#if FLOWUI_CONFIG_STD_MOVE_ONLY_FUNCTION
template <class Signature>
using OwnedCallback = std::move_only_function<Signature>;
#else
/** Fallback for libraries missing the C++23 owning wrapper. Only mutable, unqualified
 * signatures are used by managed launch. Allocation occurs inside retainAppCallback. */
template <class Signature>
class OwnedCallback;

template <class Return, class... Args>
class OwnedCallback<Return(Args...)> {
	struct Invocation {
		virtual ~Invocation() = default;
		virtual Return invoke(Args... arguments) = 0;
	};

	template <class Callable>
	struct Target final : Invocation {
		Callable callable;
		explicit Target(Callable value) : callable(std::move(value)) {}
		Return invoke(Args... arguments) override {
			return std::invoke(callable, std::forward<Args>(arguments)...);
		}
	};

	std::unique_ptr<Invocation> target_;

public:
	OwnedCallback() noexcept = default;
	template <class Callable>
		requires(!std::same_as<std::remove_cvref_t<Callable>, OwnedCallback> &&
				 std::is_invocable_r_v<Return, std::decay_t<Callable>&, Args...>)
	OwnedCallback(Callable&& callback)
		: target_(
			  std::make_unique<Target<std::decay_t<Callable>>>(std::forward<Callable>(callback))) {}

	[[nodiscard]] explicit operator bool() const noexcept { return bool(target_); }
	Return operator()(Args... arguments) {
		if (!target_)
			throw std::bad_function_call();
		return target_->invoke(std::forward<Args>(arguments)...);
	}
};
#endif

/** A retained callback callable as a mutable lvalue and returning void or Status. */
template <class Callback, class... Arguments>
concept AppCallback =
	std::constructible_from<std::decay_t<Callback>, Callback&&> &&
	std::invocable<std::decay_t<Callback>&, Arguments...> &&
	(std::same_as<std::invoke_result_t<std::decay_t<Callback>&, Arguments...>, void> ||
	 std::same_as<std::invoke_result_t<std::decay_t<Callback>&, Arguments...>, Status>);

/** Erased builder owned by the launch or its window record. */
using WindowBuild = OwnedCallback<Status(AppService&, UiManager&)>;
/** Erased setup callback owned for the duration of the launch. */
using AppSetup = OwnedCallback<Status(AppService&)>;

template <class Callable>
inline constexpr bool isAppCallableWrapper = false;
template <class Signature>
inline constexpr bool isAppCallableWrapper<std::function<Signature>> = true;
template <class Signature>
inline constexpr bool isAppCallableWrapper<OwnedCallback<Signature>> = true;

/** Own the callback and normalize its result at the application boundary. */
template <class Slot, class Callback>
[[nodiscard]] Result<Slot> retainAppCallback(Callback&& callback, ErrorSite site) noexcept {
	using Stored = std::decay_t<Callback>;
	return catchResult<Result<Slot>>(site, [&]() -> Result<Slot> {
		if constexpr (std::is_pointer_v<Stored> || isAppCallableWrapper<Stored>) {
			if (!callback)
				return unexpectedError(makeError(
					site == ErrorSite::AppCreateWindow ? ErrorCode::InvalidWindowConfiguration
													  : ErrorCode::AppUnavailable,
					site));
		}
		return Slot{[stored = Stored(std::forward<Callback>(callback))](auto&&... arguments) mutable -> Status {
			if constexpr (std::same_as<std::invoke_result_t<Stored&, decltype(arguments)...>, void>) {
				std::invoke(stored, std::forward<decltype(arguments)>(arguments)...);
				return {};
			} else {
				return std::invoke(stored, std::forward<decltype(arguments)>(arguments)...);
			}
		}};
	});
}

} // namespace detail
} // namespace FlowUi
