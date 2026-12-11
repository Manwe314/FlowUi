#pragma once

#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"

#if !FLOWUI_RENDERER_VULKAN
#error "FlowUi Vulkan configuration requires the Vulkan-selected renderer package."
#else

#include "FlowUi/Private/Providers/renderer/vulkan/VulkanOptions.hpp"
#include "FlowUi/Public/Core/application/Run.hpp"

namespace FlowUi::vulkan {
namespace detail {
[[nodiscard]] Status submitVulkanRun(const AppConfig& configuration, const Options& options,
									 ::FlowUi::detail::WindowBuild build,
									 ::FlowUi::detail::AppSetup setup) noexcept;
}

/**
 * @brief Run a managed application using typed Vulkan startup requirements.
 *
 * The options are used during graphics initialization even when viewport interop is disabled.
 * @return The terminal application status after native cleanup, or a launch error.
 */
template <class Build>
	requires ::FlowUi::detail::AppCallback<Build, AppService&, UiManager&>
[[nodiscard]] Status run(const AppConfig& configuration, const Options& options,
						 Build&& build) noexcept {
	const auto compatible = ::FlowUi::detail::verifyRunConfiguration();
	if (!compatible)
		return compatible;
	auto retained = ::FlowUi::detail::retainAppCallback<::FlowUi::detail::WindowBuild>(
		std::forward<Build>(build), ErrorSite::AppConstruct);
	if (!retained)
		return unexpectedError(retained.error());
	return detail::submitVulkanRun(configuration, options, std::move(*retained), {});
}

/**
 * @brief Run a managed application with typed startup requirements and one ready setup callback.
 *
 * The setup callback runs after startup and before the first window build.
 * @return The terminal application status after native cleanup, or a launch error.
 */
template <class Build, class Setup>
	requires ::FlowUi::detail::AppCallback<Build, AppService&, UiManager&> &&
			 ::FlowUi::detail::AppCallback<Setup, AppService&>
[[nodiscard]] Status run(const AppConfig& configuration, const Options& options, Build&& build,
						 Setup&& setup) noexcept {
	const auto compatible = ::FlowUi::detail::verifyRunConfiguration();
	if (!compatible)
		return compatible;
	auto retained = ::FlowUi::detail::retainAppCallback<::FlowUi::detail::WindowBuild>(
		std::forward<Build>(build), ErrorSite::AppConstruct);
	if (!retained)
		return unexpectedError(retained.error());
	auto retainedSetup = ::FlowUi::detail::retainAppCallback<::FlowUi::detail::AppSetup>(
		std::forward<Setup>(setup), ErrorSite::AppConstruct);
	if (!retainedSetup)
		return unexpectedError(retainedSetup.error());
	return detail::submitVulkanRun(configuration, options, std::move(*retained),
								   std::move(*retainedSetup));
}

} // namespace FlowUi::vulkan
#endif
