#pragma once

#include "FlowUi/Private/Core/providerSelection/renderer/RendererTypesSelection.hpp"

#if !FLOWUI_CONFIG_CUSTOM_RENDERER
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanViewportTypes.hpp"
#endif

namespace FlowUi::detail::renderer {
using ActiveViewportTypes = typename ActiveRendererManifest::ViewportTypes;
}
