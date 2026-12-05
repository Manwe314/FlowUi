#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vulkan/vulkan.h>

struct VmaAllocator_T;
struct VmaAllocation_T;

namespace FlowUi::detail::renderer {

class VulkanResourceOps;

/** Native allocation facts, charged once by the registered resource owner. */
struct VulkanAllocationFacts {
	std::uint64_t allocatedBytes = 0;
	std::uint32_t memoryTypeIndex = UINT32_MAX;
	bool hostCoherent = false;
};

/** Native heap attribution for diagnostic snapshots; UINT32_MAX means unavailable. */
struct VulkanMemoryProperties {
	std::array<std::uint32_t, VK_MAX_MEMORY_TYPES> heapIndices{};
	std::uint32_t memoryTypeCount = 0;
};

/** Move-only buffer owner; storage controls when eligible owners are released. */
class VulkanBufferPayload final {
public:
	VulkanBufferPayload() noexcept = default;
	~VulkanBufferPayload() noexcept;
	VulkanBufferPayload(VulkanBufferPayload&& other) noexcept;
	VulkanBufferPayload& operator=(VulkanBufferPayload&& other) noexcept;
	VulkanBufferPayload(const VulkanBufferPayload&) = delete;
	VulkanBufferPayload& operator=(const VulkanBufferPayload&) = delete;

private:
	friend class VulkanResourceOps;
	void reset() noexcept;
	VmaAllocator_T* allocator_ = nullptr;
	VmaAllocation_T* allocation_ = nullptr;
	VkBuffer buffer_ = VK_NULL_HANDLE;
	std::byte* mapped_ = nullptr;
	std::uint64_t size_ = 0;
	VulkanAllocationFacts facts_{};
};

/** Move-only image owner, including its accepted native access state. */
class VulkanImagePayload final {
public:
	VulkanImagePayload() noexcept = default;
	~VulkanImagePayload() noexcept;
	VulkanImagePayload(VulkanImagePayload&& other) noexcept;
	VulkanImagePayload& operator=(VulkanImagePayload&& other) noexcept;
	VulkanImagePayload(const VulkanImagePayload&) = delete;
	VulkanImagePayload& operator=(const VulkanImagePayload&) = delete;

private:
	friend class VulkanResourceOps;
	void reset() noexcept;
	VmaAllocator_T* allocator_ = nullptr;
	VmaAllocation_T* allocation_ = nullptr;
	VkImage image_ = VK_NULL_HANDLE;
	VulkanAllocationFacts facts_{};
	VkImageLayout layout_ = VK_IMAGE_LAYOUT_UNDEFINED;
	VkImageAspectFlags aspectMask_ = VK_IMAGE_ASPECT_COLOR_BIT;
};

/** Move-only image-view owner; its parent dependency remains registered in storage. */
class VulkanImageViewPayload final {
public:
	VulkanImageViewPayload() noexcept = default;
	~VulkanImageViewPayload() noexcept;
	VulkanImageViewPayload(VulkanImageViewPayload&& other) noexcept;
	VulkanImageViewPayload& operator=(VulkanImageViewPayload&& other) noexcept;
	VulkanImageViewPayload(const VulkanImageViewPayload&) = delete;
	VulkanImageViewPayload& operator=(const VulkanImageViewPayload&) = delete;

private:
	friend class VulkanResourceOps;
	void reset() noexcept;
	VkDevice device_ = VK_NULL_HANDLE;
	VkImageView view_ = VK_NULL_HANDLE;
};

/** Move-only sampler owner, independently cached and retired by storage. */
class VulkanSamplerPayload final {
public:
	VulkanSamplerPayload() noexcept = default;
	~VulkanSamplerPayload() noexcept;
	VulkanSamplerPayload(VulkanSamplerPayload&& other) noexcept;
	VulkanSamplerPayload& operator=(VulkanSamplerPayload&& other) noexcept;
	VulkanSamplerPayload(const VulkanSamplerPayload&) = delete;
	VulkanSamplerPayload& operator=(const VulkanSamplerPayload&) = delete;

private:
	friend class VulkanResourceOps;
	void reset() noexcept;
	VkDevice device_ = VK_NULL_HANDLE;
	VkSampler sampler_ = VK_NULL_HANDLE;
};

/** Borrowed native buffer; the granting storage lease must remain live. */
struct VulkanBufferView {
	VmaAllocator_T* allocator = nullptr;
	VmaAllocation_T* allocation = nullptr;
	VkBuffer buffer = VK_NULL_HANDLE;
	std::uint64_t size = 0;
	bool hostCoherent = false;
};

/** Borrowed native image and its accepted layout. */
struct VulkanImageView {
	VkImage image = VK_NULL_HANDLE;
	VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
};

/** Prepared native transfer owner. Recording does not imply queue acceptance. */
class VulkanTransferPayload final {
public:
	VulkanTransferPayload() noexcept = default;
	~VulkanTransferPayload() noexcept;
	VulkanTransferPayload(VulkanTransferPayload&& other) noexcept;
	VulkanTransferPayload& operator=(VulkanTransferPayload&& other) noexcept;
	VulkanTransferPayload(const VulkanTransferPayload&) = delete;
	VulkanTransferPayload& operator=(const VulkanTransferPayload&) = delete;
	/** Borrow recorded commands; only the renderer submission authority executes them. */
	[[nodiscard]] VkCommandBuffer commandBuffer() const noexcept { return commandBuffer_; }

private:
	friend class VulkanResourceOps;
	void reset() noexcept;
	VulkanBufferPayload staging_{};
	VkDevice device_ = VK_NULL_HANDLE;
	VkCommandPool commandPool_ = VK_NULL_HANDLE;
	VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
};

/** Exact native resource family used by Vulkan resource operations. */
struct VulkanGraphicsTypes {
	static constexpr bool supportsDirectMappedWrites = true;
	using TransferPayload = VulkanTransferPayload;
	using BufferHandle = VkBuffer;
	using ImageHandle = VkImage;
	using DescriptorSetLayout = VkDescriptorSetLayout;
	using PipelineLayout = VkPipelineLayout;
	using Pipeline = VkPipeline;
	using DescriptorPool = VkDescriptorPool;
	using DescriptorSet = VkDescriptorSet;
	using BufferPayload = VulkanBufferPayload;
	using ImagePayload = VulkanImagePayload;
	using ImageViewPayload = VulkanImageViewPayload;
	using SamplerPayload = VulkanSamplerPayload;
	using BufferView = VulkanBufferView;
	using ImageView = VulkanImageView;
	using ImageAccessState = VkImageLayout;
	using ImageViewView = VkImageView;
	using SamplerView = VkSampler;
	using AllocationFacts = VulkanAllocationFacts;
};

} // namespace FlowUi::detail::renderer
