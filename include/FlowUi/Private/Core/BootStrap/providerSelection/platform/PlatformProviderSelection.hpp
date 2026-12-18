#pragma once
#include "FlowUi/Private/Contracts/platform/PlatformProviderServiceConcept.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_PROVIDER_PLATFORM_CUSTOM
#include FLOWUI_CONFIG_PROVIDER_PLATFORM_HEADER
#else
#include "FlowUi/Private/Providers/platform/glfw/GlfwPlatformProviderService.hpp"
#endif
namespace FlowUi::detail::platform {
#if FLOWUI_CONFIG_PROVIDER_PLATFORM_CUSTOM
using ActivePlatformProviderService = FLOWUI_CONFIG_PROVIDER_PLATFORM_TYPE;
#else
using ActivePlatformProviderService = GlfwPlatformProviderService;
#endif
static_assert(PlatformProviderServiceConcept<ActivePlatformProviderService>,
			  "Selected platform provider must satisfy the complete graphics-neutral "
			  "PlatformProviderServiceConcept");
/** Operation bits in the platform ABI policy word for this contract revision. */
template <class Service>
[[nodiscard]] consteval std::uint32_t platformOperationPolicy() noexcept {
	return (std::uint32_t{Service::mayDeferInitialization} << 0u) |
		   (std::uint32_t{Service::mayDeferWindowBinding} << 1u) |
		   (std::uint32_t{Service::supportsMultipleWindows} << 2u);
}
static_assert(platformOperationPolicy<ActivePlatformProviderService>() ==
				  FLOWUI_CONFIG_PROVIDER_PLATFORM_POLICY,
			  "Selected platform operation policy disagrees with its CMake registration.");

} // namespace FlowUi::detail::platform
