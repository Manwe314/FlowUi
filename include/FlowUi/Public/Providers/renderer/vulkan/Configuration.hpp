#pragma once
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#if !FLOWUI_RENDERER_VULKAN
#error "FlowUi Vulkan configuration requires the Vulkan-selected renderer package."
#else
#include "FlowUi/Private/Providers/renderer/vulkan/VulkanOptions.hpp"
#include "FlowUi/Public/Core/application/App.hpp"
namespace FlowUi::vulkan {
/** Construct using native startup requirements even when viewport/resource interop is disabled. */
namespace detail {
[[nodiscard]] Result<App> makeApplicationWithOptions(const AppConfig& configuration,
													 const Options& options) noexcept;
}
[[nodiscard]] inline Result<App> makeApplication(const AppConfig& configuration,
												 const Options& options) noexcept {
	if (!FLOWUI_HEADER_CONFIGURATION_COMPATIBLE ||
		::FlowUi::detail::FLOWUI_RENDERER_ABI_SYMBOL() != FLOWUI_RENDERER_ABI_ID)
		return unexpectedError(
			makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppInitialize));
	return detail::makeApplicationWithOptions(configuration, options);
}
} // namespace FlowUi::vulkan
#endif
