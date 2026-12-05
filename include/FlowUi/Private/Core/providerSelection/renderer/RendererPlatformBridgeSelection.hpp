#pragma once

#include "FlowUi/Private/Core/providerSelection/platform/PlatformProviderSelection.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererPlatformBridgeConcept.hpp"
#include "FlowUi/Private/Core/providerSelection/renderer/RendererTypesSelection.hpp"

#if defined(FLOWUI_CONFIG_RENDERER_PLATFORM_BRIDGE_HEADER)
#include FLOWUI_CONFIG_RENDERER_PLATFORM_BRIDGE_HEADER
#else
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanPlatformBridge/VulkanPlatformBridge.hpp"
#endif

namespace FlowUi::detail::renderer {

using ActiveRendererPlatformBridge =
	typename PresentationBridgeFor<ActiveRendererManifest,
								   platform::ActivePlatformProviderService>::Type;
static_assert(RendererPlatformBridgeConcept<ActiveRendererPlatformBridge, ActiveRendererManifest,
											platform::ActivePlatformProviderService>,
			  "The selected renderer/platform pair must supply a complete typed bridge.");

} // namespace FlowUi::detail::renderer
