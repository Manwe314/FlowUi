#pragma once

#include "FlowUi/Private/Contracts/application/RunAdmission.hpp"
#include "FlowUi/Public/Core/Service/AppService.hpp"
#include "FlowUi/Public/Core/BootStrap/RendererBuildInfo.hpp"
#include "FlowUi/Public/Core/BootStrap/RunResult.hpp"

namespace FlowUi {
namespace detail {

[[nodiscard]] RunResult submitRun(SelectedRunAbi, RunAdmission&& admission, const AppConfig& config,
								  WindowBuild&& build, AppSetup&& setup) noexcept;

/** Check compatibility before reading config. Reserve before running a user-defined copy. */
template <std::uint64_t identity, class Submit, class Build, class... Setup>
[[nodiscard]] RunResult retainAndSubmit(const AppConfig& config, Submit submit, Build&& build,
										Setup&&... setup) noexcept {
	static_assert(identity == FLOWUI_CONFIG_ABI_ID);
	if (!FLOWUI_CONFIG_HEADER_COMPATIBLE || FLOWUI_CONFIG_ABI_SYMBOL() != identity)
		return RunRejected{
			makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppInitialize)};

	auto admission = reserveManagedLaunch();
	if (!admission)
		return RunRejected{admission.error()};
	auto retained =
		retainAppCallback<WindowBuild>(std::forward<Build>(build), ErrorSite::AppConstruct);
	if (!retained) {
		reportLaunchError(config.errors.observer, retained.error());
		return RunRejected{retained.error()};
	}
	if constexpr (sizeof...(Setup) == 0) {
		return submit(SelectedRunAbi{}, std::move(*admission), config, std::move(*retained),
					  AppSetup{});
	} else {
		auto retainedSetup =
			retainAppCallback<AppSetup>(std::forward<Setup>(setup)..., ErrorSite::AppConstruct);
		if (!retainedSetup) {
			reportLaunchError(config.errors.observer, retainedSetup.error());
			return RunRejected{retainedSetup.error()};
		}
		return submit(SelectedRunAbi{}, std::move(*admission), config, std::move(*retained),
					  std::move(*retainedSetup));
	}
}

} // namespace detail

/** @addtogroup flowui_app
 * @{
 */

/**
 * @brief Launch a managed application on the calling thread.
 *
 * The builder receives ready application services and its window's UiManager on each
 * admitted frame. A builder may return void or Status. An eligible lvalue is copied and
 * an rvalue is moved. Borrowed captures, observer contexts and streams must outlive retirement.
 *
 * Only one managed run can be active. The native blocking driver returns after
 * teardown. The browser driver returns control to the host before startup. The
 * host must keep delivering callbacks through shutdown, including after a
 * successful stop request.
 *
 * @return RunRejected before acceptance, RunCompleted after blocking retirement or
 * RunAccepted before callback-driven startup. See RunResult for host lifetime requirements.
 */
template <class Build, std::uint64_t identity = FLOWUI_CONFIG_ABI_ID>
	requires detail::AppCallback<Build, AppService&, UiManager&>
[[nodiscard]] RunResult run(const AppConfig& config, Build&& build) noexcept {
	return detail::retainAndSubmit<identity>(config, detail::submitRun, std::forward<Build>(build));
}

/**
 * @brief Launch with once-only ready setup.
 *
 * Setup runs on the owner thread after startup resources are ready and before the
 * first visible builder. Its captures remain alive through retirement. Setup may
 * return void or Status and can request orderly stop before the first frame.
 * @return The same RunResult alternatives and lifetime contract as the two-argument overload.
 */
template <class Build, class Setup, std::uint64_t identity = FLOWUI_CONFIG_ABI_ID>
	requires detail::AppCallback<Build, AppService&, UiManager&> &&
			 detail::AppCallback<Setup, AppService&>
[[nodiscard]] RunResult run(const AppConfig& config, Build&& build, Setup&& setup) noexcept {
	return detail::retainAndSubmit<identity>(config, detail::submitRun, std::forward<Build>(build),
											 std::forward<Setup>(setup));
}

/** @} */
} // namespace FlowUi
