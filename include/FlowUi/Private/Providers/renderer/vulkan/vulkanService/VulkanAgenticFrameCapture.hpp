#pragma once

/** @file
 * @brief Public AgenticFrameCapture declarations for optional development services.
 */

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_AGENTIC_WORKFLOW

#include "FlowUi/Private/Core/BootStrap/providerSelection/storage/StorageSystemSelection.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ResourceKey.hpp"
#include "devSystems/devAgenticWorkflow/frameCapture/AgenticFrameCaptureTypes.hpp"

#include <cstdint>
#include <string_view>
#include <vulkan/vulkan.h>

struct VulkanContext;
namespace FlowUi {
class ViewPortManager;
}

namespace FlowUi::devSystems::agentic::frame_capture {

/** Reserve transfer-source resource support before windows/viewports are created. No I/O occurs. */
[[nodiscard]] Status configure_resources(VulkanContext& context, bool enabled) noexcept;
/** Return explicit resource enablement; this never reads the process environment. */
[[nodiscard]] bool requested(const VulkanContext& context) noexcept;
/** Whether this surface permits copying swapchain images. */
[[nodiscard]] bool supports_surface(const VulkanContext& context, VkSurfaceKHR surface) noexcept;
/** Whether a supported RGB conversion and transfer-source feature exist. */
[[nodiscard]] bool supports_format(const VulkanContext& context, VkFormat format) noexcept;
/** Select one authoritative App frame after retiring the reused slot's previous fence. */
[[nodiscard]] Status begin_frame(VulkanContext& context, std::uint64_t window_id,
								 std::uint32_t frame_slot,
								 const AgenticFrameCaptureRequest& request) noexcept;
/** Prepare a registered staging destination and declare its use before the accounting lease seals.
 */
[[nodiscard]] Status prepareSource(VulkanContext& context,
								   ::FlowUi::detail::storage::ActiveStorageSystem& storage,
								   const ::FlowUi::detail::storage::FrameToken& frame,
								   VkExtent2D extent, VkFormat format, std::string_view source,
								   ResourceKey viewportKey = {},
								   VkColorSpaceKHR color_space = VK_COLOR_SPACE_MAX_ENUM_KHR,
								   TextureHandle source_texture = {}) noexcept;
/** Prepare all requested sources selected by the already-planned window/viewport attempt. */
[[nodiscard]] Status prepareFrame(VulkanContext& context,
								  ::FlowUi::detail::storage::ActiveStorageSystem& storage,
								  const ::FlowUi::detail::storage::FrameToken& frame,
								  ViewPortManager& viewports, VkExtent2D window_extent,
								  VkFormat window_format, VkColorSpaceKHR color_space,
								  VkSurfaceKHR window_surface) noexcept;
/** Record an admitted numeric selector into its prepared destination and restore the layout.
 * Borrowed labels are consumed during preparation; recording never compares their bytes. No
 * allocation,
 * registration, submission, wait, or publication occurs after the frame lease seals. */
[[nodiscard]] Status record(VulkanContext& context, VkCommandBuffer command_buffer, VkImage image,
							VkExtent2D extent, VkFormat format, VkImageLayout layout,
							std::uint64_t window_id, std::uint32_t frame_slot,
							std::string_view source, ResourceKey viewportKey = {},
							VkColorSpaceKHR color_space = VK_COLOR_SPACE_MAX_ENUM_KHR,
							const AgenticImageProducerStamp& producer = {}) noexcept;
/** Retain recorded buffers before native submission can escape. This grants no accepted
 * provenance; cancellation preserves the buffers until a proven drain or device-loss cleanup.
 */
void quarantine_frame(VulkanContext& context, std::uint64_t window_id,
					  std::uint32_t frame_slot) noexcept;
/** Replace provisional quarantine with the actual committed successful queue submission.
 * Only this transition grants accepted submission/provenance to selected producer images.
 */
void mark_submitted(VulkanContext& context, std::uint64_t window_id, std::uint32_t frame_slot,
					std::uint64_t submission_serial, std::uint64_t device_id,
					std::uint64_t queue_id) noexcept;
/** After proven fence completion or domain drain, convert accepted readback to owned CPU
 * bytes. Quarantined/unsubmitted work is discarded without publishing successful evidence.
 */
void complete_slot(VulkanContext& context, std::uint64_t window_id,
				   std::uint32_t frame_slot) noexcept;
/** Discard proven unsubmitted records; submitted/quarantined buffers retain native ownership. */
void cancel_frame(VulkanContext& context, std::uint64_t window_id,
				  std::uint32_t frame_slot) noexcept;
/** Complete and release a closed window after its GPU work has drained. */
void release_window(VulkanContext& context, std::uint64_t window_id) noexcept;
/** Complete and release every readback before the allocator is destroyed, after GPU drain. */
void release_device(VulkanContext& context) noexcept;
/** Discard untrusted readback after device loss or failed drain; performs no image conversion. */
void discard_device(VulkanContext& context) noexcept;
/** Return retained GPU readback bytes for explicit service memory/quality accounting. */
[[nodiscard]] std::uint64_t pending_bytes(const VulkanContext& context) noexcept;
/** Observe retained capture metadata and prepared CPU image backing without allocating. */
[[nodiscard]] ::FlowUi::detail::storage::NativeGroupMetadataFacts
metadataMemoryFacts(const VulkanContext& context) noexcept;
/** Return failed allocations/conversions/queue admissions, without recursive error reporting. */
[[nodiscard]] std::uint64_t failure_count(const VulkanContext& context) noexcept;

} // namespace FlowUi::devSystems::agentic::frame_capture

#endif
