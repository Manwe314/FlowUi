#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_PROVIDER_RENDERER_CUSTOM
#include FLOWUI_CONFIG_PROVIDER_RENDERER_HEADER
#else
#include "FlowUi/Private/Providers/renderer/vulkan/VulkanRendererTypes.hpp"
#endif

namespace FlowUi::detail::renderer {

#if FLOWUI_CONFIG_PROVIDER_RENDERER_CUSTOM
using ActiveRendererManifest = FLOWUI_CONFIG_PROVIDER_RENDERER_TYPE;
#else
using ActiveRendererManifest = VulkanRendererManifest;
#endif
using ActiveGraphicsTypes = ActiveRendererManifest::GraphicsTypes;
using ActiveResourceOps = ActiveRendererManifest::ResourceOps;

} // namespace FlowUi::detail::renderer
