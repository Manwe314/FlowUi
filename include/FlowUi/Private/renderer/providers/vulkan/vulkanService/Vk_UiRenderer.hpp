#pragma once

#include "FlowUi/Private/renderer/RenderPacket.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/UiRenderTypes.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/VulkanUiFrameTypes.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/vulkanStorageBridge/VulkanRendererResourceCache.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>
#include <vector>

#include <vulkan/vulkan.h>

#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Private/storageSystem/StorageSystemSelection.hpp"
#include "FlowUi/Public/BuildConfig.hpp"
#include "FlowUi/Public/configurationStructs/ResourceConfig.hpp"
#include "FlowUi/Public/configurationStructs/UiConfig.hpp"
#include "FlowUi/Public/configurationStructs/VulkanConfig.hpp"
#include "FlowUi/Public/errorManagement/Result.hpp"
#include "FlowUi/Public/identificationTypes/WindowId.hpp"

namespace FlowUi {
#if FLOW_UI_DEV_MODE
namespace devSystems {
class DevTimingRecorder;
class MemorySampleSink;
struct GpuTimingCommandContext;
} // namespace devSystems
#endif
} // namespace FlowUi

struct SharedUiByteResources {
	mutable FlowUi::detail::renderer::VulkanRendererResourceCache rendererCache{};
	FlowUi::detail::storage::BufferHandle quadBuffer{};
	FlowUi::detail::storage::ImageHandle placeholderFontImage{};
	FlowUi::detail::storage::ImageViewHandle placeholderFontView{};
	FlowUi::detail::storage::ImageHandle placeholderUiImage{};
	FlowUi::detail::storage::ImageViewHandle placeholderUiView{};
	FlowUi::detail::storage::SamplerHandle linearSampler{};
	FlowUi::detail::storage::SamplerHandle missing_texture_sampler{};

	VkBuffer nativeQuadBuffer = VK_NULL_HANDLE;
	VkImageView nativePlaceholderFontView = VK_NULL_HANDLE;
	VkImageView nativePlaceholderUiView = VK_NULL_HANDLE;
	VkSampler nativeLinearSampler = VK_NULL_HANDLE;
};

namespace FlowUi::detail {

[[nodiscard]] Result<float>
resolve_primitive_coverage_width_scale(const PrimitiveAntialiasingConfig& config) noexcept;

/** Validate arbitrary semantic views completely before packing the private Vulkan shader ABI. */
[[nodiscard]] Status encodeUiPacket(const render::RenderPacket& packet,
									std::span<const storage::BindingHotRecord> textureBindings,
									std::span<UiInstance> instances, std::span<UiRun> runs,
									uint32_t* runCount = nullptr) noexcept;
[[nodiscard]] uint64_t growUiInstanceCapacity(uint64_t currentBytes, uint64_t requiredBytes,
											  uint64_t initialBytes);

} // namespace FlowUi::detail

void initSharedUiByteResources(FlowUi::detail::storage::ActiveStorageSystem& storage,
							   SharedUiByteResources& resources);
void destroySharedUiByteResources(FlowUi::detail::storage::ActiveStorageSystem& storage,
								  SharedUiByteResources& resources) noexcept;

struct VulkanUiRenderer {
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
	void appendDevMemorySamples(FlowUi::devSystems::MemorySampleSink& sink,
								const PreparedUiFrame* prepared = nullptr) const noexcept;
#endif
	struct UiFrameResources {
		FlowUi::detail::storage::BufferHandle instanceBuffer{};
		FlowUi::detail::storage::NativeBufferView nativeBuffer{};
		uint64_t capacityBytes = 0;
	};

	struct Pipelines {
		VkPipelineLayout layout = VK_NULL_HANDLE;
		VkPipeline solid = VK_NULL_HANDLE;
		VkPipeline msdf = VK_NULL_HANDLE;
		VkPipeline textured = VK_NULL_HANDLE;
	};

	struct Descriptors {
		VkDescriptorSetLayout set0 = VK_NULL_HANDLE;
		VkDescriptorSetLayout set1 = VK_NULL_HANDLE;
		VkDescriptorPool pool = VK_NULL_HANDLE;
		std::vector<VkDescriptorSet> globalsSets{};
		std::vector<VkDescriptorSet> texturesSets{};
	};

	FlowUi::detail::storage::NativeObjectGroupHandle<FlowUi::detail::renderer::VulkanLayoutGroup>
		layoutHandle_{};
	FlowUi::detail::storage::NativeObjectGroupHandle<FlowUi::detail::renderer::VulkanPipelineGroup>
		pipelineBundleHandle_{};
	FlowUi::detail::storage::NativeObjectGroupHandle<FlowUi::detail::renderer::VulkanBindingGroup>
		bindingGroupHandle_{};
	FlowUi::detail::storage::RendererBindingHandle descriptorBundleHandle_{};
	const FlowUi::detail::renderer::VulkanLayoutGroup* nativeLayout_ = nullptr;
	const FlowUi::detail::renderer::VulkanPipelineGroup* nativePipelineBundle_ = nullptr;
	const FlowUi::detail::renderer::VulkanBindingGroup* nativeDescriptors_ = nullptr;

	Pipelines pipelines_{};
	Descriptors descriptors_{};

	std::vector<UiFrameResources> frameResources_{};
	const SharedUiByteResources* sharedByteResources_ = nullptr;
	FlowUi::detail::storage::ActiveStorageSystem* storage_ = nullptr;
	FlowUi::WindowId windowId_ = FlowUi::InvalidWindowId;
	uint64_t initialInstanceBytes_ = 1024u * 1024u;
	bool allowInstanceGrowth_ = true;

	FlowUi::ResourceConfig resources_{};
	VkFormat targetFormat_ = VK_FORMAT_UNDEFINED;
	uint32_t maxUiImageDescriptors_ = 256;
	uint32_t frameResourceCount_ = 1u;
	float primitive_coverage_width_scale_ = 1.0f;
	bool offscreenTarget_ = false;
	FlowUi::detail::storage::ImageViewHandle boundAtlasView_{};
	FlowUi::detail::storage::SamplerHandle boundAtlasSampler_{};
	FlowUi::detail::storage::TextureHandle boundAtlasTexture_{};
	uint32_t boundAtlasTextureRevision_ = 0;
	bool bindingResourcesDirty_ = true;

	void init(const FlowUi::VulkanConfig& vulkanConfig, const FlowUi::UiConfig& uiConfig,
			  VulkanContext& vk, VkFormat swapFormat,
			  FlowUi::detail::storage::ActiveStorageSystem& storage, FlowUi::WindowId windowId,
			  const SharedUiByteResources& sharedResources, uint64_t initialInstanceBytes,
			  uint32_t textureDescriptorCapacity, bool allowInstanceGrowth,
			  const FlowUi::ResourceConfig& resources = {}, bool offscreenTarget = false);
	/** Allocate registered per-target encoding backing, sharing immutable pipelines and UI
	 * resources. */
	void initCommonTarget(VulkanContext& context, const VulkanUiRenderer& source);
	void destroy(VulkanContext& vk, FlowUi::detail::storage::ActiveStorageSystem& storage,
				 FlowUi::detail::storage::SubmissionSerial lastUse = 0);
	void onSwapchainFormatChanged(VulkanContext& vk, VkFormat newFormat,
								  FlowUi::detail::storage::SubmissionSerial lastUse = 0);
	void applyTextureBindings(VkDevice device, uint32_t frameSlot,
							  const FlowUi::detail::storage::PreparedTextureBindings& prepared,
							  VkDescriptorSet targetSet = VK_NULL_HANDLE);
	/** Resolve semantic resources and encode ordered layers before sealing the frame. */
	[[nodiscard]] PreparedUiFrame
	prepareFrame(VulkanContext& context, FlowUi::detail::storage::ActiveStorageSystem& storage,
				 const FlowUi::detail::storage::FrameToken& frame,
				 const FlowUi::detail::render::PacketTarget& expectedTarget,
				 FlowUi::detail::render::RenderInput input
#if FLOW_UI_DEV_MODE
				 ,
				 FlowUi::devSystems::DevTimingRecorder* timingRecorder = nullptr
#endif
	);

	void recordPreparedFrame(VulkanContext& vk, VkCommandBuffer cmd, VkExtent2D extent,
							 VkImageView targetView, uint32_t frameIndex,
							 const PreparedUiFrame& prepared
#if FLOW_UI_DEV_MODE
							 ,
							 FlowUi::devSystems::DevTimingRecorder* timingRecorder = nullptr,
							 FlowUi::devSystems::GpuTimingCommandContext* gpuTiming = nullptr
#endif
	);

#if FLOW_UI_DEV_MODE
	[[nodiscard]] VkFormat devReplayTargetFormat() const noexcept;
	[[nodiscard]] VkDescriptorSetLayout devReplayGlobalsLayout() const noexcept;
	void recordExternalReplay(VkCommandBuffer commandBuffer, VkExtent2D targetExtent,
							  VkDescriptorSet globalsSet,
							  std::span<const PreparedUiBinding> replayBindings,
							  std::span<const UiRun> replayRuns) const;
#endif
};
