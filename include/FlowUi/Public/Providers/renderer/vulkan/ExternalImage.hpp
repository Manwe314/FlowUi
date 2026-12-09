#pragma once

#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"

namespace FlowUi {

/** Read-only boundary promised while an external producer's exclusive borrow is retained. */
struct VulkanExternalImageState {
	VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	VkPipelineStageFlags stages = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
	VkAccessFlags access = VK_ACCESS_SHADER_READ_BIT;
	uint32_t queueFamily = UINT32_MAX;
	[[nodiscard]] constexpr bool
	operator==(const VulkanExternalImageState&) const noexcept = default;
};
/** Exact immutable image/view description supplied by the real external lifecycle owner.
 * Color images used for UI sampling must decode to linear RGB premultiplied by alpha. */
struct VulkanExternalImageDescription {
	VkImage image = VK_NULL_HANDLE;
	VkImageView view = VK_NULL_HANDLE;
	VkSampler sampler = VK_NULL_HANDLE;
	VkDevice device = VK_NULL_HANDLE;
	PixelExtent extent{};
	VkFormat format = VK_FORMAT_UNDEFINED;
	VulkanExternalImageState state{};
	uint64_t graphicsDomainIdentity = 0;
	uint64_t deviceEpoch = 0;
};

/** An owned external retention/exclusion authority. Raw same-device handles alone cannot be
 * imported. */
class VulkanExternalImageLease {
public:
	virtual ~VulkanExternalImageLease() = default;
	/** Observe the native object covered by this live exclusion/retention authority. */
	[[nodiscard]] virtual VulkanExternalImageDescription description() const noexcept = 0;
	/** Report whether external mutation/reclamation remains excluded. */
	[[nodiscard]] virtual bool exclusionHeld() const noexcept = 0;
	/** Return the unchanged read-only boundary exactly once, after all accepted uses complete. */
	virtual void release(VulkanExternalImageState finalState) noexcept = 0;
};

/** Registered borrowed image; destruction releases its external authority without destroying native
 * handles. */
class VulkanBorrowedImageGroup {
public:
	VulkanBorrowedImageGroup() noexcept = default;
	~VulkanBorrowedImageGroup() noexcept;
	VulkanBorrowedImageGroup(VulkanBorrowedImageGroup&&) noexcept;
	VulkanBorrowedImageGroup& operator=(VulkanBorrowedImageGroup&&) noexcept;
	VulkanBorrowedImageGroup(const VulkanBorrowedImageGroup&) = delete;
	VulkanBorrowedImageGroup& operator=(const VulkanBorrowedImageGroup&) = delete;
	/** Observe the exact retained read-only native view for admitted producer commands. */
	[[nodiscard]] VulkanExternalImageDescription view() const noexcept { return description_; }
	[[nodiscard]] uint64_t graphicsDomainIdentity() const noexcept {
		return description_.graphicsDomainIdentity;
	}
	[[nodiscard]] uint64_t graphicsDeviceEpoch() const noexcept { return description_.deviceEpoch; }
	/** Borrowed GPU backing belongs to the external owner and is excluded from this group's own
	 * allocation cost. */
	[[nodiscard]] detail::storage::NativeGroupAllocationFacts
	nativeAllocationFacts() const noexcept {
		return {0, detail::storage::NativeCostAccuracy::Known};
	}
	/** Revalidate exclusion, device epoch, object identity and boundary before granting another
	 * borrow. */
	[[nodiscard]] Status validateBorrow() const noexcept;

private:
	friend Result<NativeObjectGroupOwner<VulkanBorrowedImageGroup>>
	importVulkanImage(NativeResourceAccess&, const ViewPortVulkanInterop&,
					  std::unique_ptr<VulkanExternalImageLease>, NativeGroupScope) noexcept;
	void releaseBorrow() noexcept;
	std::unique_ptr<VulkanExternalImageLease> lease_{};
	VulkanExternalImageDescription description_{};
};

/** Import an owned read-only exclusion/retention lease for a legacy Vulkan viewport callback into
 * the selected same-device, same-queue
 * domain. Shader sampling and transfer reads are supported; writes and cross-device/queue ownership
 * are rejected. Success transfers the lease to storage; failure returns the original boundary and
 * releases the candidate.
 */
[[nodiscard]] Result<NativeObjectGroupOwner<VulkanBorrowedImageGroup>>
importVulkanImage(NativeResourceAccess& resources, const ViewPortVulkanInterop& domain,
				  std::unique_ptr<VulkanExternalImageLease> lease,
				  NativeGroupScope scope = NativeGroupScope::WindowLocal) noexcept;
} // namespace FlowUi
