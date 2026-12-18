#pragma once

#include <vector>
#include <vulkan/vulkan.h>

#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/VulkanConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/WindowConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
namespace FlowUi::devSystems { class DevTimingRecorder; }
#endif

struct Swapchain {
	Swapchain() = default;
	Swapchain(const Swapchain&) = delete;
	Swapchain& operator=(const Swapchain&) = delete;
	Swapchain(Swapchain&& other) noexcept;
	Swapchain& operator=(Swapchain&& other) noexcept;
	VkSwapchainKHR swapchain = VK_NULL_HANDLE;
	VkFormat format = VK_FORMAT_UNDEFINED;
	VkPresentModeKHR present_mode = VK_PRESENT_MODE_FIFO_KHR;
	VkColorSpaceKHR colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
	VkExtent2D extent{};

	std::vector<VkImage> images;
	std::vector<VkImageView> views;

	void create(const FlowUi::WindowConfig& windowConfig, const FlowUi::VulkanConfig& vulkanConfig,
				VulkanContext& vk, VkSurfaceKHR surface, VkExtent2D preferredExtent = {},
				VkSwapchainKHR oldSwapchain = VK_NULL_HANDLE);
	void destroy(VulkanContext& vk);
};

struct SwapchainGeneration {
	SwapchainGeneration() = default;
	SwapchainGeneration(const SwapchainGeneration&) = delete;
	SwapchainGeneration& operator=(const SwapchainGeneration&) = delete;
	SwapchainGeneration(SwapchainGeneration&& other) noexcept;
	SwapchainGeneration& operator=(SwapchainGeneration&& other) noexcept;

	Swapchain swapchain{};
	std::vector<VkImageLayout> layouts{};
	std::vector<VkFence> imageInFlight{};
	std::vector<VkSemaphore> renderFinished{};
	std::vector<VkFence> presentComplete{};
	std::vector<uint8_t> presentPending{};
	uint64_t lastPresentId = 0;
	/** Highest present ID proven complete while this swapchain was still live. */
	uint64_t lastCompletedPresentId = 0;
	FlowUi::detail::storage::SubmissionSerial lastGraphicsUse = 0;
	uint64_t targetGeneration = 0;
	/** Unwaitable or uncertain presentation requires compatibility retirement. */
	bool presentIdleRequired = false;
	/** Sticky compatibility mechanism use, including lost-device lifetime disposal. */
	bool compatibilityRetirementUsed = false;
	/** Compatibility retirement covered every request; do not retry an ID after retirement. */
	bool presentationRetired = false;

	void create(const FlowUi::WindowConfig& windowConfig, const FlowUi::VulkanConfig& vulkanConfig,
				VulkanContext& vk, VkSurfaceKHR surface, VkExtent2D preferredExtent = {},
				VkSwapchainKHR oldSwapchain = VK_NULL_HANDLE);
	/** Retire presentation using fences, present IDs, or the legacy device-idle fallback. */
	[[nodiscard]] VkResult waitForPresentCompletion(VulkanContext& vk
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		, FlowUi::devSystems::DevTimingRecorder* recorder = nullptr,
		FlowUi::WindowId window = FlowUi::InvalidWindowId
#endif
		) noexcept;
	void destroy(VulkanContext& vk);
};
