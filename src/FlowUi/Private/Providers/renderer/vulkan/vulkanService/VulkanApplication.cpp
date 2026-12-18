#include "FlowUi/Public/Providers/renderer/vulkan/Configuration.hpp"

#include "FlowUi/Private/Core/BootStrap/OwnedLaunch.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

namespace FlowUi::vulkan {

RunResult detail::submitVulkanRun(const Options& options, ::FlowUi::detail::SelectedRunAbi,
								  ::FlowUi::detail::RunAdmission&& admission,
								  const AppConfig& configuration,
								  ::FlowUi::detail::WindowBuild&& build,
								  ::FlowUi::detail::AppSetup&& setup) noexcept try {
	return ::FlowUi::detail::submitRunWithRendererOptions(
		std::move(admission), configuration, std::move(build), std::move(setup), {options});
} catch (...) {
	const auto error = ::FlowUi::detail::currentExceptionError(ErrorSite::AppInitialize);
	::FlowUi::detail::reportLaunchError(configuration.errors.observer, error);
	return RunRejected{error};
}

} // namespace FlowUi::vulkan
