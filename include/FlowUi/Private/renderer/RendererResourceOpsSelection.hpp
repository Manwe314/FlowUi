#pragma once

#include "FlowUi/Private/renderer/RendererTypesSelection.hpp"

#if defined(FLOWUI_RENDERER_RESOURCE_OPS_HEADER)
#include FLOWUI_RENDERER_RESOURCE_OPS_HEADER
#else
#include "FlowUi/Private/renderer/providers/vulkan/vulkanStorageBridge/VulkanResourceOps.hpp"
#endif
