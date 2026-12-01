#pragma once

#include "FlowUi/Public/BuildConfig.hpp"

#if defined(FLOWUI_RENDERER_TYPES_HEADER)
#include FLOWUI_RENDERER_TYPES_HEADER
#else
#include "FlowUi/Private/renderer/providers/vulkan/VulkanRendererTypes.hpp"
#endif

namespace FlowUi::detail::renderer {

#if defined(FLOWUI_RENDERER_MANIFEST_TYPE)
using ActiveRendererManifest = FLOWUI_RENDERER_MANIFEST_TYPE;
#else
using ActiveRendererManifest = VulkanRendererManifest;
#endif
using ActiveGraphicsTypes = ActiveRendererManifest::GraphicsTypes;
using ActiveResourceOps = ActiveRendererManifest::ResourceOps;

} // namespace FlowUi::detail::renderer
