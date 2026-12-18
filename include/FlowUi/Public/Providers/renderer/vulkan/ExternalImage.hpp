#pragma once

#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"

namespace FlowUi {

/** @addtogroup flowui_viewport_manager
 * @{
 */

/**
 * @brief Read-only state guaranteed until the external owner receives its lease back.
 *
 * Shader reads require SHADER_READ_ONLY_OPTIMAL, SHADER_READ access and a shader
 * stage. Transfer reads require TRANSFER_SRC_OPTIMAL, TRANSFER_READ access and a
 * transfer stage. ALL_COMMANDS covers either use, ALL_GRAPHICS covers shader reads.
 */
struct VulkanExternalImageState {
	/** @brief Layout held unchanged for the duration of the lease. */
	VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	/** @brief Nonzero pipeline stages covering the permitted reads. */
	VkPipelineStageFlags stages = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
	/** @brief Exactly the shader-read or transfer-read access bit. */
	VkAccessFlags access = VK_ACCESS_SHADER_READ_BIT;
	/** @brief Actual graphics queue family. Replace the unset UINT32_MAX before import. */
	uint32_t queueFamily = UINT32_MAX;
	/** @brief Compare the entire boundary, including the queue family. */
	[[nodiscard]] constexpr bool
	operator==(const VulkanExternalImageState&) const noexcept = default;
};
/**
 * @brief Immutable description provided by the external owner for the entire lease.
 *
 * Keep the image, its view, and any sampler alive and unchanged through release().
 * UI color samples must decode to linear RGB premultiplied by alpha.
 */
struct VulkanExternalImageDescription {
	VkImage image = VK_NULL_HANDLE; /**< Non-null external image. */
	VkImageView view = VK_NULL_HANDLE; /**< Non-null image view, also required for transfer imports. */
	VkSampler sampler = VK_NULL_HANDLE; /**< Required for shader reads and optional for transfer reads. */
	VkDevice device = VK_NULL_HANDLE; /**< Logical device borrowed from the same Vulkan domain. */
	PixelExtent extent{}; /**< Nonempty image dimensions in pixels. */
	VkFormat format = VK_FORMAT_UNDEFINED; /**< Defined format of the external image. */
	VulkanExternalImageState state{}; /**< Read-only layout and access promised by the owner. */
	uint64_t graphicsDomainIdentity = 0; /**< Graphics domain from the live interop bundle. */
	uint64_t deviceEpoch = 0; /**< Device generation within that domain. */
};

/**
 * @brief Exclusive lease supplied by the external lifecycle owner.
 *
 * The lease must prevent mutation and reclamation until release(). FlowUi owns
 * the lease object, while the external producer owns the Vulkan handles.
 */
class VulkanExternalImageLease {
public:
	/** @brief Destroy the lease object after the read-only boundary has been returned. */
	virtual ~VulkanExternalImageLease() = default;
	/** @brief Observe the native object covered by this live exclusion/retention authority. */
	[[nodiscard]] virtual VulkanExternalImageDescription description() const noexcept = 0;
	/** @brief Report whether external mutation/reclamation remains excluded. */
	[[nodiscard]] virtual bool exclusionHeld() const noexcept = 0;
	/**
	 * @brief Receive the unchanged boundary exactly once.
	 * Import failure returns it immediately. Successful import holds it until group retirement.
	 */
	virtual void release(VulkanExternalImageState finalState) noexcept = 0;
};

/** @brief Registered read-only image that owns the lease and borrows the Vulkan handles. */
class VulkanBorrowedImageGroup {
public:
	/** @brief Construct an empty group without a lease. */
	VulkanBorrowedImageGroup() noexcept = default;
	/** @brief Return any held lease without destroying external handles. */
	~VulkanBorrowedImageGroup() noexcept;
	/** @brief Transfer the retained lease and clear the source description. */
	VulkanBorrowedImageGroup(VulkanBorrowedImageGroup&&) noexcept;
	/** @brief Return any current lease before taking the source lease. */
	VulkanBorrowedImageGroup& operator=(VulkanBorrowedImageGroup&&) noexcept;
	/** @brief The exclusion lease has a single owner. */
	VulkanBorrowedImageGroup(const VulkanBorrowedImageGroup&) = delete;
	/** @brief Copy assignment cannot duplicate the lease. */
	VulkanBorrowedImageGroup& operator=(const VulkanBorrowedImageGroup&) = delete;
	/** @brief Observe the exact retained read-only native view for admitted producer commands. */
	[[nodiscard]] VulkanExternalImageDescription view() const noexcept { return description_; }
	/** @brief Identify the graphics domain supplied by the lease. */
	[[nodiscard]] uint64_t graphicsDomainIdentity() const noexcept {
		return description_.graphicsDomainIdentity;
	}
	/** @brief Identify the device generation at import. */
	[[nodiscard]] uint64_t graphicsDeviceEpoch() const noexcept { return description_.deviceEpoch; }
	/** @brief Borrowed GPU backing belongs to the external owner and is excluded from this group's own
	 * allocation cost. */
	[[nodiscard]] detail::storage::NativeGroupAllocationFacts
	nativeAllocationFacts() const noexcept {
		return {0, detail::storage::NativeCostAccuracy::Known};
	}
	/** @brief Revalidate exclusion, device epoch, object identity and boundary before granting another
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

/**
 * @brief Import a read-only image for a legacy Vulkan viewport during preparation.
 *
 * Pass a non-null lease on the same logical device and graphics queue family.
 * FlowUi validates the immutable description, domain, epoch and exclusion guarantee.
 * Ownership transfers to storage on success. A rejected non-null lease receives its
 * original state before destruction. Keep external handles live until lease return.
 */
[[nodiscard]] Result<NativeObjectGroupOwner<VulkanBorrowedImageGroup>>
importVulkanImage(NativeResourceAccess& resources, const ViewPortVulkanInterop& domain,
				  std::unique_ptr<VulkanExternalImageLease> lease,
				  NativeGroupScope scope = NativeGroupScope::WindowLocal) noexcept;
/** @} */
} // namespace FlowUi
