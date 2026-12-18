#pragma once

#include <vector>
#include <vulkan/vulkan.h>

#include "FlowUi/Private/Contracts/renderer/RendererWorkReports.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanGpuTiming.hpp"
#endif

struct FrameVk {
	struct Frame {
		VkCommandPool pool = VK_NULL_HANDLE;
		VkCommandBuffer cmd = VK_NULL_HANDLE;
		VkSemaphore imageAvailable = VK_NULL_HANDLE;
		VkFence inFlight = VK_NULL_HANDLE;
		VkFence imageAcquired = VK_NULL_HANDLE;
		FlowUi::detail::storage::SubmissionToken storageSubmission{};
		FlowUi::detail::renderer::WorkReportReservation workReports{};
		FlowUi::detail::renderer::WorkReport workReport{};
		bool submissionPending = false;
		bool acquisitionPending = false;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		FlowUi::devSystems::GpuTimingFrameSlot gpuTiming{};
#endif
	};

	std::vector<Frame> frames;
	uint32_t currentFrame = 0;

	void create(uint32_t framesInFlight, VulkanContext& vk);
	void destroy(VulkanContext& vk);

	Frame& getCurrentFrame() { return frames[currentFrame]; }
	void advance() { currentFrame = (currentFrame + 1) % (uint32_t)frames.size(); }
};
