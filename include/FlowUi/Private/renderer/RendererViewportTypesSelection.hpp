#pragma once

#include "FlowUi/Private/renderer/RendererTypesSelection.hpp"

#if !FLOWUI_CONFIG_CUSTOM_RENDERER
#include "FlowUi/Private/renderer/providers/vulkan/vulkanViewPort/VulkanViewportTypes.hpp"
#endif

namespace FlowUi::detail::renderer {
using ActiveViewportTypes = typename ActiveRendererManifest::ViewportTypes;
}
