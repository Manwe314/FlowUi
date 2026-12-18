#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererNativeGroupTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererReadbackTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererWorkReports.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanGpuTiming.hpp"
#include <vulkan/vulkan.h>

struct VmaAllocator_T;
struct VmaAllocation_T;
namespace FlowUi::detail::renderer {
/** Sole native owner for one independent registered readback submission. */
struct VulkanReadbackGroup final {
	VmaAllocator_T* allocator = nullptr;
	VmaAllocation_T* allocation = nullptr;
	VkDevice device = VK_NULL_HANDLE;
	VkBuffer buffer = VK_NULL_HANDLE;
	VkCommandPool commandPool = VK_NULL_HANDLE;
	VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
	VkFence completion = VK_NULL_HANDLE;
	std::byte* mapped = nullptr;
	uint64_t allocatedBytes = 0, domainIdentity = 0, deviceEpoch = 0;
	VulkanReadbackGroup() noexcept = default;
	~VulkanReadbackGroup() noexcept;
	VulkanReadbackGroup(VulkanReadbackGroup&& other) noexcept;
	VulkanReadbackGroup& operator=(VulkanReadbackGroup&& other) noexcept;
	VulkanReadbackGroup(const VulkanReadbackGroup&) = delete;
	VulkanReadbackGroup& operator=(const VulkanReadbackGroup&) = delete;
	[[nodiscard]] uint64_t graphicsDomainIdentity() const noexcept { return domainIdentity; }
	[[nodiscard]] uint64_t graphicsDeviceEpoch() const noexcept { return deviceEpoch; }
	[[nodiscard]] storage::NativeGroupAllocationFacts nativeAllocationFacts() const noexcept {
		return {allocatedBytes, storage::NativeCostAccuracy::Known};
	}

private:
	void reset() noexcept;
};

struct VulkanReadbackRecord {
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	devSystems::VulkanIndependentGpuQueries gpuQueries{};
#endif
	OwnedCpuImage image{};
	WorkReportReservation reports{};
	storage::NativeObjectGroupHandle<VulkanReadbackGroup> group{};
	storage::SubmissionToken receipt{};
	storage::TextureHandle frozen{};
	ReadbackTicket ticket{};
	FlowUiError error{};
	uint64_t stagingRowStride = 0, reservedBytes = 0;
	uint32_t x = 0, y = 0, mipLevel = 0, arrayLayer = 0;
	WindowId resourceOwner = InvalidWindowId;
	ReadbackState state = ReadbackState::Pending;
	bool submitted = false, accepted = false, proved = false, releaseRequested = false;
};
} // namespace FlowUi::detail::renderer
