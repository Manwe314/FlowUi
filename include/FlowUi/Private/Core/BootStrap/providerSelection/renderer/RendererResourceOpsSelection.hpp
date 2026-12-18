#pragma once

#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererTypesSelection.hpp"

#if FLOWUI_CONFIG_PROVIDER_RENDERER_CUSTOM
#include FLOWUI_CONFIG_PROVIDER_RENDERER_RESOURCE_OPS_HEADER
#else
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/VulkanResourceOps.hpp"
#endif
