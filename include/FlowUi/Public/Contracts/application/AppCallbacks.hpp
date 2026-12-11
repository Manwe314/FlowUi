#pragma once

#include <concepts>
#include <functional>
#include <type_traits>
#include <utility>

#include "FlowUi/Private/Core/errorManagement/ApiBoundary.hpp"

namespace FlowUi {

class AppService;
class UiManager;

namespace detail {

/** A retained callback callable as a mutable lvalue and returning void or Status. */
template <class Callback, class... Arguments>
concept AppCallback =
	std::constructible_from<std::decay_t<Callback>, Callback&&> &&
	std::invocable<std::decay_t<Callback>&, Arguments...> &&
	(std::same_as<std::invoke_result_t<std::decay_t<Callback>&, Arguments...>, void> ||
	 std::same_as<std::invoke_result_t<std::decay_t<Callback>&, Arguments...>, Status>);

/** Erased builder owned by the launch or its window record. */
using WindowBuild = std::move_only_function<Status(AppService&, UiManager&)>;
/** Erased setup callback owned for the duration of the launch. */
using AppSetup = std::move_only_function<Status(AppService&)>;

template <class Callable>
inline constexpr bool isAppCallableWrapper = false;
template <class Signature>
inline constexpr bool isAppCallableWrapper<std::function<Signature>> = true;
template <class Signature>
inline constexpr bool isAppCallableWrapper<std::move_only_function<Signature>> = true;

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
