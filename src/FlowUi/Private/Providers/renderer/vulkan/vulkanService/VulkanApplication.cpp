#include "FlowUi/Public/Providers/renderer/vulkan/Configuration.hpp"

#include "FlowUi/Private/Core/application/OwnedLaunch.hpp"
#include "FlowUi/Private/Core/errorManagement/ApiBoundary.hpp"

namespace FlowUi::vulkan {

Status detail::submitVulkanRun(const AppConfig& configuration, const Options& options,
							   ::FlowUi::detail::WindowBuild build,
							   ::FlowUi::detail::AppSetup setup) noexcept try {
	AppConfig effective = configuration;
	effective.renderer.enableValidation = options.enableValidation;
	effective.renderer.enableDebugUtils = options.enableDebugUtils;
	return ::FlowUi::detail::submitRunWithRendererOptions(effective, std::move(build),
														  std::move(setup), {options});
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::AppInitialize));
}

} // namespace FlowUi::vulkan
