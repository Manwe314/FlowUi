#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererResourceAllocationConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererStorageTypes.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/VulkanGraphicsTypes.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"

struct VulkanContext;

namespace FlowUi::detail::renderer {

/** Native resource mechanics borrowing the renderer's existing device and allocator.
 * No method submits work, waits for graphics, or chooses retirement eligibility.
 */
class VulkanResourceOps final {
public:
	using GraphicsTypes = VulkanGraphicsTypes;
	static constexpr std::uint32_t contractRevision = rendererResourceAllocationContractRevision;
	/** Borrow roots that outlive this object and every returned registered payload. */
	explicit VulkanResourceOps(VulkanContext& context) noexcept;
	/** Whether the selected resource domain has live allocation roots. */
	[[nodiscard]] bool ready() const noexcept;
	/** Stable logical graphics-root identity; no native pointer is packed into it. */
	[[nodiscard]] uint64_t domainIdentity() const noexcept { return domainIdentity_; }
	[[nodiscard]] uint64_t deviceEpoch() const noexcept { return 1; }
	/** Encode a transfer candidate without submission, waiting or publication. */
	[[nodiscard]] Result<VulkanTransferPayload>
	prepareTransfer(const storage::UploadRequest& request, std::span<const std::byte> bytes,
					VulkanBufferPayload* buffer, VulkanImagePayload* image) noexcept;
	/** Commit accepted same-lane layout progression; readiness requires separate completion proof.
	 */
	void completeTransfer(VulkanImagePayload& image) const noexcept;
	/** Allocate a buffer candidate with complete rollback ownership. */
	[[nodiscard]] Result<VulkanBufferPayload>
	createBuffer(const storage::BufferDesc& desc) noexcept;
	/** Allocate an image candidate with complete rollback ownership. */
	[[nodiscard]] Result<VulkanImagePayload> createImage(const storage::ImageDesc& desc) noexcept;
	/** Allocate a typed image view; storage separately retains the parent image. */
	[[nodiscard]] Result<VulkanImageViewPayload>
	createImageView(const VulkanImagePayload& image, const storage::ImageDesc& imageDesc,
					const storage::ImageViewDesc& desc) noexcept;
	/** Allocate a sampler candidate; equivalent-sampler caching belongs to storage. */
	[[nodiscard]] Result<VulkanSamplerPayload>
	createSampler(const storage::SamplerDesc& desc) noexcept;
	/** Borrow mapped host memory; an empty span means direct mapping is unavailable. */
	[[nodiscard]] std::span<std::byte> mappedBytes(VulkanBufferPayload& buffer) const noexcept;
	/** Copy host bytes and flush the corresponding allocation range. */
	[[nodiscard]] Status commitWrite(VulkanBufferPayload& buffer, std::uint64_t offset,
									 std::span<const std::byte> bytes) const noexcept;
	/** Publish writes already made through mappedBytes. */
	[[nodiscard]] Status flushWrite(VulkanBufferPayload& buffer, std::uint64_t offset,
									std::uint64_t byteCount) const noexcept;
	/** Flush a pinned write borrow without borrowing a relocatable registry element. */
	[[nodiscard]] Status flushWrite(VulkanBufferView buffer, std::uint64_t offset,
									std::uint64_t byteCount) const noexcept;
	/** Return the selected native resource identity without packing it into a neutral integer. */
	[[nodiscard]] VkBuffer bufferHandle(const VulkanBufferPayload& buffer) const noexcept {
		return nativeView(buffer).buffer;
	}
	[[nodiscard]] VkImage imageHandle(const VulkanImagePayload& image) const noexcept {
		return nativeView(image).image;
	}
	/** Borrow native views within the caller's storage read/use lease. */
	[[nodiscard]] VulkanBufferView nativeView(const VulkanBufferPayload& buffer) const noexcept;
	[[nodiscard]] VulkanImageView nativeView(const VulkanImagePayload& image) const noexcept;
	[[nodiscard]] VkImageView nativeView(const VulkanImageViewPayload& view) const noexcept;
	[[nodiscard]] VkSampler nativeView(const VulkanSamplerPayload& sampler) const noexcept;
	/** Commit accepted image access state; recording alone must not call this. */
	void commitImageLayout(VulkanImagePayload& image, VkImageLayout layout) const noexcept;
	void commitImageAccess(VulkanImagePayload& image, VkImageLayout layout) const noexcept {
		commitImageLayout(image, layout);
	}
	/** Observe actual allocated bytes and native memory attribution. */
	[[nodiscard]] VulkanAllocationFacts
	allocationFacts(const VulkanBufferPayload& buffer) const noexcept;
	[[nodiscard]] VulkanAllocationFacts
	allocationFacts(const VulkanImagePayload& image) const noexcept;
	[[nodiscard]] VulkanAllocationFacts
	allocationFacts(const VulkanTransferPayload& transfer) const noexcept;
	/** Release a storage-eligible owner exactly once. */
	void destroy(VulkanBufferPayload& buffer) const noexcept;
	void destroy(VulkanImagePayload& image) const noexcept;
	void destroy(VulkanImageViewPayload& view) const noexcept;
	void destroy(VulkanSamplerPayload& sampler) const noexcept;
	/** Observe memory-type heap attribution without exporting an SDK structure to storage. */
	[[nodiscard]] VulkanMemoryProperties memoryProperties() const noexcept;

private:
	VulkanContext& context_;
	const uint64_t domainIdentity_;
};

} // namespace FlowUi::detail::renderer
