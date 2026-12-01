#pragma once

#include "FlowUi/Public/BuildConfig.hpp"

#if defined(FLOWUI_CONFIG_CUSTOM_RENDERER) && FLOWUI_CONFIG_CUSTOM_RENDERER
#include FLOWUI_CONFIG_RENDERER_FORWARD_HEADER
#else
#include "FlowUi/Private/renderer/providers/vulkan/VulkanRendererFwd.hpp"
#endif
