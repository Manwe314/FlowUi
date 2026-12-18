#pragma once

#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererTypesSelection.hpp"

#if !FLOWUI_CONFIG_PROVIDER_RENDERER_CUSTOM
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanViewportTypes.hpp"
#endif

namespace FlowUi::detail::renderer {
using ActiveViewportTypes = typename ActiveRendererManifest::ViewportTypes;
}
