#pragma once
#include "FlowUi/Private/Contracts/platform/PlatformTypes.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include <concepts>
#include <type_traits>
namespace FlowUi::detail::platform {
/** Native runtime acquisition, single-pump and owner-thread contract. */
template <class Runtime>
concept PlatformRuntimeConcept =
	std::is_nothrow_default_constructible_v<Runtime> && std::is_nothrow_destructible_v<Runtime> &&
	requires(Runtime& runtime, const Runtime& observed, const PlatformConfig& config) {
		{ runtime.initialize(config) } -> std::same_as<Status>;
		{ runtime.pollEvents() } -> std::same_as<Status>;
		{ runtime.shutdown() } noexcept -> std::same_as<void>;
		{ observed.validate() } noexcept -> std::same_as<Status>;
		{ observed.ready() } noexcept -> std::same_as<bool>;
	};
} // namespace FlowUi::detail::platform
