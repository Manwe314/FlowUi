#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_PROVIDER_RENDERER_CUSTOM
#include FLOWUI_CONFIG_PROVIDER_RENDERER_FORWARD_HEADER
#else
#include "FlowUi/Private/Providers/renderer/vulkan/VulkanRendererFwd.hpp"
#endif
