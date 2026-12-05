#include "FlowUi/Private/Core/application/AppConstructionBridge.hpp"
#include "FlowUi/Public/Providers/renderer/vulkan/Configuration.hpp"
namespace FlowUi::vulkan {
Result<App> detail::makeApplicationWithOptions(const AppConfig& configuration,
											   const Options& options) noexcept try {
	AppConfig effective = configuration;
	effective.renderer.enableValidation = options.enableValidation;
	effective.renderer.enableDebugUtils = options.enableDebugUtils;
	return ::FlowUi::detail::AppConstructionBridge::create(effective, {options});
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::AppInitialize));
}
} // namespace FlowUi::vulkan
