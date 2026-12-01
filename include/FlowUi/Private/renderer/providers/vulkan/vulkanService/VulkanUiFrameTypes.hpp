#pragma once
#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/UiRenderTypes.hpp"
#include "FlowUi/Private/storageSystem/StorageTypes.hpp"
#include <span>
#include <vulkan/vulkan.h>

/** Exact descriptor generation retained by the enclosing frame lease. */
struct PreparedUiBinding {
	VkDescriptorSet globalsSet = VK_NULL_HANDLE;
	VkDescriptorSet texturesSet = VK_NULL_HANDLE;
	FlowUi::detail::storage::RendererBindingHandle registration{};
};

struct PreparedUiFrame {
	std::span<const UiRun> runs{};
	std::span<const PreparedUiBinding> bindings{};
	FlowUi::detail::storage::FrameEpoch epoch = 0;
	uint32_t instanceCount = 0;
	uint32_t originatingFrameSlot = 0u;
};
