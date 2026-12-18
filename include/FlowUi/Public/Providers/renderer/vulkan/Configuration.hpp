#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if !FLOWUI_CONFIG_RENDERER_VULKAN
#error "FlowUi Vulkan configuration requires the Vulkan-selected renderer package."
#else

#include "FlowUi/Private/Providers/renderer/vulkan/VulkanOptions.hpp"
#include "FlowUi/Public/Core/BootStrap/Run.hpp"

namespace FlowUi::vulkan {
namespace detail {
[[nodiscard]] RunResult submitVulkanRun(const Options& options, ::FlowUi::detail::SelectedRunAbi,
										::FlowUi::detail::RunAdmission&& admission,
										const AppConfig& configuration,
										::FlowUi::detail::WindowBuild&& build,
										::FlowUi::detail::AppSetup&& setup) noexcept;
}

/**
 * @brief Launch with typed Vulkan requirements, even when viewport interop is disabled.
 *
 * The launch copies Options, including every extension name, before run() returns.
 * Use VK_TRUE or VK_FALSE for core feature fields and exact, nonempty Vulkan
 * extension names without embedded nulls. Device selection requires all requested
 * features and extensions. Validation and debug utilities are requested only when
 * both Options and RendererConfig enable the corresponding switch.
 * @return See RunResult for the three launch outcomes and host lifetime requirements.
 */
template <class Build, std::uint64_t identity = FLOWUI_CONFIG_ABI_ID>
	requires ::FlowUi::detail::AppCallback<Build, AppService&, UiManager&>
[[nodiscard]] RunResult run(const AppConfig& configuration, const Options& options,
							Build&& build) noexcept {
	return ::FlowUi::detail::retainAndSubmit<identity>(
		configuration, std::bind_front(detail::submitVulkanRun, std::cref(options)),
		std::forward<Build>(build));
}

/**
 * @brief Launch with the same Vulkan requirements and one ready setup callback.
 *
 * The launch copies the feature and extension requirements. Setup runs after
 * startup and before the first window build.
 * @return See RunResult for the three launch outcomes and host lifetime requirements.
 */
template <class Build, class Setup, std::uint64_t identity = FLOWUI_CONFIG_ABI_ID>
	requires ::FlowUi::detail::AppCallback<Build, AppService&, UiManager&> &&
			 ::FlowUi::detail::AppCallback<Setup, AppService&>
[[nodiscard]] RunResult run(const AppConfig& configuration, const Options& options, Build&& build,
							Setup&& setup) noexcept {
	return ::FlowUi::detail::retainAndSubmit<identity>(
		configuration, std::bind_front(detail::submitVulkanRun, std::cref(options)),
		std::forward<Build>(build), std::forward<Setup>(setup));
}

} // namespace FlowUi::vulkan
#endif
