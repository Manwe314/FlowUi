#pragma once

#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"

#if defined(FLOWUI_CONFIG_CUSTOM_RENDERER) && FLOWUI_CONFIG_CUSTOM_RENDERER
#include FLOWUI_CONFIG_RENDERER_FORWARD_HEADER
#else
#include "FlowUi/Private/Providers/renderer/vulkan/VulkanRendererFwd.hpp"
#endif
