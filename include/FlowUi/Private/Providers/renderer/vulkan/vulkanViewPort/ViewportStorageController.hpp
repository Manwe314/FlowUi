#pragma once
#include "FlowUi/Private/Core/Service/managers/viewports/ViewportRegistry.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_UiRenderer.hpp"
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#endif
#include <thread>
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
#if FLOWUI_CONFIG_DEV_MODE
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

	/** Negotiate the actual composable Vulkan color allocation. */
	[[nodiscard]] Result<renderer::ViewportOutputConfiguration>
	negotiateViewport(VkFormat format, VkImageUsageFlags outputUsage) const noexcept;
	/** Check whether this window can take new raw Vulkan viewports. */
	[[nodiscard]] bool nativeViewportsAvailable() const noexcept;
	/** Release the selected encoder while registered children retain accepted uses. */
	void destroyEncoder(ViewportRecord& record);
	void prepareEncoder(ViewportRecord& record, VulkanUiRenderer& source);
	void prepareNativeInputs(ViewportRecord& record, const storage::FrameToken& frame);
	void prepareNativeInputs(ViewportRecord& record, const storage::FrameToken& frame,
							 const FontFrameView& fonts, ImageManager& images);
	[[nodiscard]] Status reserveNativeUses(const storage::FrameToken& frame) noexcept;
	void prepareTargetCommands(ViewportRecord& record, const storage::FrameToken& frame);
	/** Validate and freeze registered ranges before sealing; native barriers use this immutable
	 * journal. */
	void admitNativeAccesses(ViewportRecord& record, const storage::FrameToken& frame);
	void recordNativeAccessBarriers(const ViewportRecord& record, VkCommandBuffer commands,
									bool before) const noexcept;
	void commitNativeAccesses(uint64_t frameEpoch) noexcept;
	void cancelNativeAccesses(uint64_t frameEpoch) noexcept;
	/** Commit provider-local work state after the renderer's storage submission is accepted. */
	void commitViewportWork(uint64_t frameEpoch) noexcept { commitNativeAccesses(frameEpoch); }
	/** Discard provider-local work state after the renderer proves cancellation. */
	void cancelViewportWork(uint64_t frameEpoch) noexcept { cancelNativeAccesses(frameEpoch); }
	[[nodiscard]] bool nativeStagesSupported(VkPipelineStageFlags stages) const noexcept;
	void encodeCommon(ViewportRecord& record, const storage::FrameToken& frame);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	/** Use the application recorder while preparing this window's viewports. */
	void bindTimingRecorder(devSystems::DevTimingRecorder* recorder) noexcept {
		timingRecorder_ = recorder;
	}
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** Account for native access journals and their per-attempt scratch. */
	void appendProviderMemory(devSystems::DevContainerMemoryAccumulator& memory) const noexcept {
		memory.add(acceptedNativeAccesses_);
		memory.add(pendingNativeAccesses_);
		memory.add(nativeAttemptProducers_);
	}
#endif
	VulkanContext* vk = nullptr;
	ViewPortVulkanInterop interop{};
	const std::thread::id owningThread = std::this_thread::get_id();

private:
	struct NativeAccessEntry {
		VulkanNativeResourceAccess access{};
		ViewportId producer{};
	};
	std::vector<NativeAccessEntry> acceptedNativeAccesses_{}, pendingNativeAccesses_{};
	std::vector<ViewportId> nativeAttemptProducers_{};
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	devSystems::DevTimingRecorder* timingRecorder_ = nullptr;
#endif
	uint64_t pendingNativeEpoch_ = 0;
	[[nodiscard]] std::vector<ViewportFrameCommands> createCommands() const;
	void destroyCommands(std::vector<ViewportFrameCommands>& commands) const noexcept;
	[[nodiscard]] ViewportImageResource createImage(uint32_t width, uint32_t height,
													VkFormat format,
													storage::ImageUsage extraUsage) const;
	void destroyImages(std::vector<ViewportImageResource>& images) const noexcept;
};

} // namespace FlowUi::detail::manager_storage
