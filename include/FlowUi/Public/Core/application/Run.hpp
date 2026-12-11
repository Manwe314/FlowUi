#pragma once

#include "FlowUi/Public/Core/application/AppService.hpp"
#include "FlowUi/Public/Core/application/RendererBuildInfo.hpp"

namespace FlowUi {
namespace detail {

/** Check the generated package compatibility data in the caller's translation unit. */
[[nodiscard]] inline Status verifyRunConfiguration() noexcept {
	if (!FLOWUI_HEADER_CONFIGURATION_COMPATIBLE ||
		FLOWUI_RENDERER_ABI_SYMBOL() != FLOWUI_RENDERER_ABI_ID)
		return unexpectedError(
			makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppInitialize));
	return {};
}

[[nodiscard]] Status submitRun(const AppConfig& config, WindowBuild build, AppSetup setup) noexcept;

} // namespace detail

/** @addtogroup flowui_app
 * @{
 */

/**
 * @brief Run a managed application on the calling thread.
 *
 * The builder is retained and receives the ready application services and its window's
 * UiManager on each admitted frame. Native run returns after all admitted work is retired.
 * A builder may return void or Status. An eligible lvalue is copied and an rvalue is moved.
 *
 * @par Example
 * @code{.cpp}
 * const auto status = FlowUi::run(configuration, [](FlowUi::AppService&, FlowUi::UiManager& ui) {
 *     compose(ui);
 * });
 * @endcode
 */
template <class Build>
	requires detail::AppCallback<Build, AppService&, UiManager&>
[[nodiscard]] Status run(const AppConfig& config, Build&& build) noexcept {
	const auto compatible = detail::verifyRunConfiguration();
	if (!compatible)
		return compatible;
	auto retained = detail::retainAppCallback<detail::WindowBuild>(
		std::forward<Build>(build), ErrorSite::AppConstruct);
	if (!retained)
		return unexpectedError(retained.error());
	return detail::submitRun(config, std::move(*retained), {});
}

/**
 * @brief Run a managed application with once-only ready setup.
 *
 * Setup runs on the owner thread after startup resources are ready and before the
 * first visible builder. Its captures remain alive through retirement. Setup may
 * return void or Status and can request orderly stop before the first frame.
 */
template <class Build, class Setup>
	requires detail::AppCallback<Build, AppService&, UiManager&> &&
			 detail::AppCallback<Setup, AppService&>
[[nodiscard]] Status run(const AppConfig& config, Build&& build, Setup&& setup) noexcept {
	const auto compatible = detail::verifyRunConfiguration();
	if (!compatible)
		return compatible;
	auto retained = detail::retainAppCallback<detail::WindowBuild>(
		std::forward<Build>(build), ErrorSite::AppConstruct);
	if (!retained)
		return unexpectedError(retained.error());
	auto retainedSetup = detail::retainAppCallback<detail::AppSetup>(
		std::forward<Setup>(setup), ErrorSite::AppConstruct);
	if (!retainedSetup)
		return unexpectedError(retainedSetup.error());
	return detail::submitRun(config, std::move(*retained), std::move(*retainedSetup));
}

/** @} */
} // namespace FlowUi
