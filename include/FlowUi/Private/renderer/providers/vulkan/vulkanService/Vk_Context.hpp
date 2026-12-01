#pragma once

#include "FlowUi/Private/renderer/providers/vulkan/VulkanOptions.hpp"
#include "FlowUi/Private/utility/EnumFlags.hpp"

#include <cstddef>
#include <vector>
#include <vulkan/vulkan.h>

#include "FlowUi/Public/configurationStructs/AppConfig.hpp"

#ifndef VK_EXT_swapchain_maintenance1
#define VK_EXT_swapchain_maintenance1 1
#define VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME "VK_EXT_swapchain_maintenance1"
#define VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT \
	static_cast<VkStructureType>(1000275000)
#define VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT static_cast<VkStructureType>(1000275001)
typedef struct VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT {
	VkStructureType sType;
	void* pNext;
	VkBool32 swapchainMaintenance1;
} VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT;
typedef struct VkSwapchainPresentFenceInfoEXT {
	VkStructureType sType;
	const void* pNext;
	uint32_t swapchainCount;
	const VkFence* pFences;
} VkSwapchainPresentFenceInfoEXT;
#endif

#ifdef VK_KHR_present_id
// Both official C structures have an identical sType/pNext/count/pointer ABI prefix.
static_assert(offsetof(VkSwapchainPresentFenceInfoEXT, swapchainCount) ==
			  offsetof(VkPresentIdKHR, swapchainCount));
static_assert(offsetof(VkSwapchainPresentFenceInfoEXT, pFences) ==
			  offsetof(VkPresentIdKHR, pPresentIds));
#endif

struct VmaAllocator_T;

enum class WsiRetirementMode : uint8_t {
	LegacyDeviceIdle = 0,
	PresentFence,
	PresentWait,
};

struct VulkanContext {
	VulkanContext() noexcept = default;
	VulkanContext(const VulkanContext&) = delete;
	VulkanContext& operator=(const VulkanContext&) = delete;
	VulkanContext(VulkanContext&&) = delete;
	VulkanContext& operator=(VulkanContext&&) = delete;
	FlowUi::vulkan::Options options{};
	/** Borrow the selected service's atomic-only loss latch; callbacks never enter storage. */
	void* nativeLossOwner = nullptr;
	void (*nativeLossObserver)(void*) noexcept = nullptr;
	/** Notify only an authoritative native device-loss result, without publishing lifecycle work.
	 */
	void observeNativeResult(VkResult result) const noexcept {
		if (result == VK_ERROR_DEVICE_LOST && nativeLossObserver)
			nativeLossObserver(nativeLossOwner);
	}

	void createInstance(const FlowUi::AppConfig& config,
						const std::vector<const char*>& requiredExts);

	void pickPhysicalDevice(const FlowUi::AppConfig& config, VkSurfaceKHR mainSurface);
	void createDevice(const FlowUi::AppConfig& config);
	[[nodiscard]] bool supportsPresentation(VkSurfaceKHR surface) const noexcept;
	[[nodiscard]] bool supportsExactPresentCompletion() const noexcept {
		// Present-ID waits cannot retire every presentation-engine rejection path.
		return wsiRetirementMode == WsiRetirementMode::PresentFence;
	}
	[[nodiscard]] VkResult waitForPresent(VkSwapchainKHR swapchain, uint64_t presentId,
										  uint64_t timeout) const noexcept;

	void destroy();
	VkInstance instance = VK_NULL_HANDLE;
	VkDebugUtilsMessengerEXT debugMessenger = VK_NULL_HANDLE;

	VkPhysicalDevice phys = VK_NULL_HANDLE;
	VkDevice device = VK_NULL_HANDLE;
	VmaAllocator_T* allocator = nullptr;
	VkQueue graphicsQ = VK_NULL_HANDLE;
	VkQueue presentQ = VK_NULL_HANDLE;
	VkPhysicalDeviceFeatures enabledCoreFeatures{};
	VkQueueFlags graphicsQueueFlags = 0;
	bool dynamicRenderingEnabled = false;
	bool presentationEnabled = false;
	bool sampledImageArrayNonUniformIndexingEnabled = false;
	PFN_vkWaitForPresentKHR waitForPresentKHR = nullptr;
	PFN_vkGetCalibratedTimestampsEXT getCalibratedTimestampsEXT = nullptr;

	uint32_t graphicsQFamily = UINT32_MAX;
	uint32_t presentQFamily = UINT32_MAX;
	WsiRetirementMode wsiRetirementMode = WsiRetirementMode::LegacyDeviceIdle;
	enum class Flag : std::uint8_t {
		surface_maintenance_enabled = 1u << 0u,
		dev_gpu_timing_requested = 1u << 1u,
		dev_gpu_memory_requested = 1u << 2u,
		memory_budget_enabled = 1u << 3u,
		synchronization2_enabled = 1u << 4u,
		calibrated_timestamps_enabled = 1u << 5u,
	};
	FlowUi::detail::EnumFlags<Flag> flags{Flag::dev_gpu_timing_requested,
										  Flag::dev_gpu_memory_requested};
};
