#pragma once
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#ifndef FLOWUI_INTERNAL_VIEWPORT_MANAGER
#define FLOWUI_INTERNAL_VIEWPORT_MANAGER 1
#define FLOWUI_RESTORE_VIEWPORT_MANAGER_GUARD 1
#endif
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#ifdef FLOWUI_RESTORE_VIEWPORT_MANAGER_GUARD
#undef FLOWUI_INTERNAL_VIEWPORT_MANAGER
#undef FLOWUI_RESTORE_VIEWPORT_MANAGER_GUARD
#endif
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanUiFrameTypes.hpp"
#include <vector>
#include <vulkan/vulkan.h>
struct VulkanUiRenderer;
namespace FlowUi::detail::manager_storage {
struct VulkanViewportImageResource {
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	uint64_t agentic_producer_app_tick = 0;
	uint64_t agentic_producer_window_frame = 0;
	uint64_t agentic_producer_submission_serial = 0;
	uint64_t agentic_content_revision = 0;
	uint64_t agentic_pending_app_tick = 0;
	uint64_t agentic_pending_window_frame = 0;
	uint64_t agentic_pending_revision = 0;
	uint64_t agentic_pending_frame_epoch = 0;
#endif
	storage::ImageHandle image{};
	storage::ImageViewHandle view{};
	VkImage nativeImage = VK_NULL_HANDLE;
	VkImageView nativeView = VK_NULL_HANDLE;
	VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
	VkImageLayout pendingLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	uint64_t pendingFrameEpoch = 0;
	uint64_t contentRevision = 0;
	uint64_t pendingPreservedContentRevision = 0;
	uint32_t width = 0;
	uint32_t height = 0;
	bool initialized = false;
};

/** Independently replaceable command assets; registered storage destruction alone releases the
 * pool. */
struct VulkanViewportCommandGroup {
	VkDevice device = VK_NULL_HANDLE;
	VkCommandPool pool = VK_NULL_HANDLE;
	VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
	uint64_t domainIdentity = 0, deviceEpoch = 0;
	VulkanViewportCommandGroup() noexcept = default;
	~VulkanViewportCommandGroup() noexcept;
	VulkanViewportCommandGroup(VulkanViewportCommandGroup&& other) noexcept;
	VulkanViewportCommandGroup& operator=(VulkanViewportCommandGroup&& other) noexcept;
	VulkanViewportCommandGroup(const VulkanViewportCommandGroup&) = delete;
	VulkanViewportCommandGroup& operator=(const VulkanViewportCommandGroup&) = delete;
	[[nodiscard]] uint64_t graphicsDomainIdentity() const noexcept { return domainIdentity; }
	[[nodiscard]] uint64_t graphicsDeviceEpoch() const noexcept { return deviceEpoch; }

private:
	void reset() noexcept;
};

struct VulkanViewportFrameCommands {
	storage::NativeObjectGroupHandle<VulkanViewportCommandGroup> group{};
	VkCommandPool pool = VK_NULL_HANDLE;
	VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
};

struct VulkanViewportTargetGeneration {
	uint64_t generation = 0;
	std::vector<VulkanViewportImageResource> images{};
	std::vector<VulkanViewportFrameCommands> commands{};
	std::vector<TextureHandle> textures{};
};

#if FLOWUI_CONFIG_DEV_MODE
/* One immutable observation, recorded in its source window's ordinary graphics submission. */
struct VulkanViewportDevCapture {
	VulkanViewportImageResource image{};
	TextureHandle texture{};
	uint64_t source_generation = 0, source_frame = 0, submission = 0;
	uint32_t frame_slot = 0;
	storage::PixelFormat format = storage::PixelFormat::Undefined;
	bool recorded = false;
};
#endif

} // namespace FlowUi::detail::manager_storage
namespace FlowUi::detail::renderer {
struct VulkanViewportTypes {
	using ImageResource = manager_storage::VulkanViewportImageResource;
	using FrameCommands = manager_storage::VulkanViewportFrameCommands;
	using TargetGeneration = manager_storage::VulkanViewportTargetGeneration;
#if FLOWUI_CONFIG_DEV_MODE
	using DevCapture = manager_storage::VulkanViewportDevCapture;
#endif
	using Encoder = ::VulkanUiRenderer;
	using PreparedFrame = ::PreparedUiFrame;
};
} // namespace FlowUi::detail::renderer
