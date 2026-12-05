#pragma once
#include "FlowUi/Private/Core/managers/viewports/ViewportRegistry.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_UiRenderer.hpp"
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#include <vulkan/vulkan.h>
struct VulkanContext;
namespace FlowUi::detail::manager_storage {
class ViewportStorageController : public ViewportRegistry {
public:
	ViewportStorageController(storage::ActiveStorageSystem& storageSystem, VulkanContext& context,
							  WindowId owningWindow, uint32_t frameCount);
	~ViewportStorageController() noexcept;

	[[nodiscard]] ViewportTargetGeneration
	buildTargets(uint32_t width, uint32_t height, storage::PixelFormat format,
				 storage::ImageUsage extraUsage = storage::ImageUsage::None);
	void discardUnpublished(ViewportTargetGeneration&& generation) noexcept;
	void reserveRetirement();
	void retireTargets(ViewportTargetGeneration&& generation);
	void collectRetired();
#if FLOW_UI_DEV_MODE
	[[nodiscard]] bool supports_dev_capture(storage::PixelFormat format) const noexcept;
	[[nodiscard]] ViewportDevCapture create_dev_capture(uint32_t width, uint32_t height,
														storage::PixelFormat format);
	/* Queue retirement without allocation; returns false when the bounded retirement queue is
	 * full. */
	[[nodiscard]] bool retire_dev_capture(ViewportDevCapture& capture) noexcept;
	void discard_dev_capture(ViewportDevCapture& capture) noexcept;
	void collect_dev_captures() noexcept;
	[[nodiscard]] uint64_t dev_capture_bytes() const noexcept;
#endif

	/** Translate and validate selected native options into neutral output requirements. */
	[[nodiscard]] Result<renderer::ViewportOutputConfiguration>
	viewportConfiguration(const NativeViewportCreateInfo* info) const noexcept;
	/** Release the selected encoder while registered children retain accepted uses. */
	void destroyEncoder(ViewportRecord& record);
	void prepareEncoder(ViewportRecord& record, VulkanUiRenderer& source);
	void prepareNativeInputs(ViewportRecord& record, const storage::FrameToken& frame);
	void prepareTargetCommands(ViewportRecord& record, const storage::FrameToken& frame);
	/** Validate and freeze registered ranges before sealing; native barriers use this immutable
	 * journal. */
	void admitNativeAccesses(ViewportRecord& record, const storage::FrameToken& frame);
	void recordNativeAccessBarriers(const ViewportRecord& record, VkCommandBuffer commands,
									bool before) const noexcept;
	void commitNativeAccesses(uint64_t frameEpoch) noexcept;
	void cancelNativeAccesses(uint64_t frameEpoch) noexcept;
	[[nodiscard]] bool nativeStagesSupported(VkPipelineStageFlags stages) const noexcept;
	void encodeCommon(ViewportRecord& record, const storage::FrameToken& frame);
	VulkanContext* vk = nullptr;
	ViewPortVulkanInterop interop{};

private:
	struct NativeAccessEntry {
		VulkanNativeResourceAccess access{};
		ViewportId producer{};
	};
	std::vector<NativeAccessEntry> acceptedNativeAccesses_{}, pendingNativeAccesses_{};
	uint64_t pendingNativeEpoch_ = 0;
	[[nodiscard]] std::vector<ViewportFrameCommands> createCommands() const;
	void destroyCommands(std::vector<ViewportFrameCommands>& commands) const noexcept;
	[[nodiscard]] ViewportImageResource createImage(uint32_t width, uint32_t height,
													VkFormat format,
													storage::ImageUsage extraUsage) const;
	void destroyImages(std::vector<ViewportImageResource>& images) const noexcept;
};

} // namespace FlowUi::detail::manager_storage
