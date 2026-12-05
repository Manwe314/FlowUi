#pragma once
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/UiRenderTypes.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include <span>
#include <vulkan/vulkan.h>

/** Exact sampled endpoint and independent globals selection retained by the enclosing frame lease.
 */
struct PreparedUiBinding {
	VkDescriptorSet globalsSet = VK_NULL_HANDLE;
	VkDescriptorSet texturesSet = VK_NULL_HANDLE;
	FlowUi::detail::storage::RendererBindingHandle registration{};
};

/** One current native resolution per semantic declaration; duplicate declarations retain rows. */
struct PreparedPacketResource {
	uint32_t colorDescriptorIndex = 0u;
	uint32_t atlasBindingBundleIndex = 0u;
};

struct PreparedUiFrame {
	std::span<const UiRun> runs{};
	std::span<const PreparedUiBinding> bindings{};
	FlowUi::detail::storage::FrameEpoch epoch = 0;
	uint32_t instanceCount = 0;
	uint32_t originatingFrameSlot = 0u;
	FlowUi::detail::storage::FrameScope originatingScope =
		FlowUi::detail::storage::FrameScope::WindowFrame;
};
