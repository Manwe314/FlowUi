#define VMA_IMPLEMENTATION
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/Vma.hpp"

#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp"

void VulkanContext::destroy() {
	if (device != VK_NULL_HANDLE) {
		if (allocator) {
			vmaDestroyAllocator(allocator);
			allocator = nullptr;
		}
		vkDestroyDevice(device, nullptr);
		device = VK_NULL_HANDLE;
	}
	if (instance != VK_NULL_HANDLE) {
		if (debugMessenger != VK_NULL_HANDLE) {
			const auto destroyMessenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
				vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
			if (destroyMessenger)
				destroyMessenger(instance, debugMessenger, nullptr);
			debugMessenger = VK_NULL_HANDLE;
		}
		vkDestroyInstance(instance, nullptr);
		instance = VK_NULL_HANDLE;
	}
	phys = VK_NULL_HANDLE;
	graphicsQFamily = UINT32_MAX;
	presentQFamily = UINT32_MAX;
	graphicsQ = VK_NULL_HANDLE;
	presentQ = VK_NULL_HANDLE;
}
