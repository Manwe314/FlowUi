#pragma once

#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"

#if defined(FLOWUI_RENDERER_TYPES_HEADER)
#include FLOWUI_RENDERER_TYPES_HEADER
#else
#include "FlowUi/Private/Providers/renderer/vulkan/VulkanRendererTypes.hpp"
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
