#pragma once

#include "FlowUi/Private/Contracts/renderer/RenderPacket.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/UiRenderTypes.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanUiFrameTypes.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/VulkanRendererResourceCache.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>
#include <vector>

#include <vulkan/vulkan.h>

#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/storage/StorageSystemSelection.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/ResourceConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/UiConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/VulkanConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"

namespace FlowUi {
#if FLOWUI_CONFIG_DEV_MODE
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

[[nodiscard]] uint64_t growUiInstanceCapacity(uint64_t currentBytes, uint64_t requiredBytes,
											  uint64_t initialBytes);

} // namespace FlowUi::detail

void initSharedUiByteResources(FlowUi::detail::storage::ActiveStorageSystem& storage,
							   SharedUiByteResources& resources);
void destroySharedUiByteResources(FlowUi::detail::storage::ActiveStorageSystem& storage,
								  SharedUiByteResources& resources) noexcept;

struct VulkanUiRenderer {
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	void appendDevMemorySamples(FlowUi::devSystems::MemorySampleSink& sink,
								const PreparedUiFrame* prepared = nullptr) const noexcept;
#endif
	struct UiFrameResources {
		FlowUi::detail::storage::NativeObjectGroupHandle<
			FlowUi::detail::renderer::VulkanInstanceBindingGroup>
			globalsGroup{};
		FlowUi::detail::storage::NativeBufferView nativeBuffer{};
		uint64_t capacityBytes = 0u;
		FlowUi::detail::storage::FrameEpoch preparedEpoch = 0u;
		FlowUi::detail::storage::BufferHandle instanceBuffer{};
		VkDescriptorSet globalsSet = VK_NULL_HANDLE;
	};

	/** Native provisioning and reuse facts, independent of optional DevSystems instrumentation.
	 * Live counts mean allocated and not physically destroyed; retired counts are their
	 * creator-released subset. Read snapshots at an orchestration checkpoint.
	 */
	struct BindingCacheCounters {
		std::array<uint64_t, 2> globalsHitsByScope{}, globalsMissesByScope{};
		std::array<uint64_t, 2> sampledHitsByScope{}, sampledMissesByScope{};
		uint64_t graphicsDomainIdentity = 0u, deviceEpoch = 0u, producerGeneration = 0u;
		uint64_t encoderIdentity = 0u, lastFrameEpoch = 0u;
		uint64_t snapshotSequence = 0u;
		uint64_t globalsHits = 0u, globalsMisses = 0u;
		uint64_t sampledHits = 0u, sampledMisses = 0u;
		uint64_t globalsPoolsCreated = 0u, sampledPoolsCreated = 0u;
		uint64_t globalsSetsAllocated = 0u, sampledSetsAllocated = 0u;
		uint64_t globalsPoolsDestroyed = 0u, sampledPoolsDestroyed = 0u;
		uint64_t globalsSetsDestroyed = 0u, sampledSetsDestroyed = 0u;
		uint64_t globalsPoolsLive = 0u, sampledPoolsLive = 0u;
		uint64_t globalsSetsLive = 0u, sampledSetsLive = 0u;
		uint64_t globalsPoolsRetired = 0u, sampledPoolsRetired = 0u;
		uint64_t globalsSetsRetired = 0u, sampledSetsRetired = 0u;
		uint64_t globalsBufferChanges = 0u, sampledViewMisses = 0u, sampledSamplerMisses = 0u;
		uint64_t sampledScopeMisses = 0u, sampledColdMisses = 0u, sampledPoisonMisses = 0u;
		uint64_t unsafeReuseRejections = 0u, capacityRejections = 0u;
		uint64_t descriptorWrites = 0u, descriptorWritesAvoided = 0u;
		uint64_t descriptorAcknowledgements = 0u, descriptorBindCommands = 0u;
		uint64_t cacheEvictions = 0u, poisonedEntries = 0u;
		uint64_t resourceTablesResolved = 0u, sharedResourceTableReuses = 0u;
		uint64_t resourceDeclarationsResolved = 0u;
		FlowUi::WindowId window = FlowUi::InvalidWindowId;
		uint32_t lastFrameSlot = 0u;
		FlowUi::detail::storage::FrameScope lastScope =
			FlowUi::detail::storage::FrameScope::WindowFrame;
		bool lifetimeConsistent = true;
	};
	struct ColorDescriptorStamp {
		VkImageView view = VK_NULL_HANDLE;
		VkSampler sampler = VK_NULL_HANDLE;
		bool acknowledged = false;
	};
	struct SampledCacheEntry {
		FlowUi::detail::storage::NativeObjectGroupHandle<
			FlowUi::detail::renderer::VulkanSampledBindingGroup>
			group{};
		std::vector<ColorDescriptorStamp> stamps{};
		FlowUi::detail::storage::ImageViewHandle atlasView{};
		FlowUi::detail::storage::SamplerHandle atlasSampler{};
		FlowUi::detail::storage::RendererBindingHandle endpoint{};
		uint64_t lastUse = 0u;
		FlowUi::detail::storage::FrameEpoch selectedEpoch = 0u;
		FlowUi::detail::storage::FrameScope scope =
			FlowUi::detail::storage::FrameScope::WindowFrame;
		bool primary = false;
		bool poisoned = false;
	};
	/** Deterministic private fault sites; never used to establish native completion. */
	enum class BindingFailurePoint : uint8_t {
		None,
		BeforePool,
		BeforeAdoption,
		BeforeEndpoint,
		BeforeAcknowledgement
	};
	mutable BindingCacheCounters bindingCacheCounters_{};
	FlowUi::detail::storage::NativeObjectGroupHandle<
		FlowUi::detail::renderer::VulkanBindingTelemetryGroup>
		bindingTelemetryHandle_{};
	const FlowUi::detail::renderer::VulkanBindingTelemetryGroup* bindingTelemetry_ = nullptr;
	uint64_t cacheGeneration_ = 0u;
	BindingFailurePoint bindingFailurePoint_ = BindingFailurePoint::None;
	uint32_t bindingFailureCountdown_ = 0u;
	uint32_t maxSampledEntries_ = 32u;
	std::vector<SampledCacheEntry> sampledEntries_{};
	std::vector<FlowUi::TextureHandle> colorTexturesScratch_{};
	uint64_t cacheUseSequence_ = 0u;
	/** Copy private counters without retaining renderer/native pointers. */
	[[nodiscard]] BindingCacheCounters bindingCacheSnapshot() const noexcept;
	/** Inject one failure at the named publication boundary. */
	void setBindingFailurePoint(BindingFailurePoint point) noexcept {
		bindingFailurePoint_ = point;
	}
	/** Inject one failure after the given number of publication checkpoints. */
	void setBindingFailureCountdown(uint32_t count) noexcept { bindingFailureCountdown_ = count; }

	struct Pipelines {
		VkPipelineLayout layout = VK_NULL_HANDLE;
		VkPipeline solid = VK_NULL_HANDLE;
		VkPipeline msdf = VK_NULL_HANDLE;
		VkPipeline textured = VK_NULL_HANDLE;
	};

	struct Descriptors {
		VkDescriptorSetLayout set0 = VK_NULL_HANDLE;
		VkDescriptorSetLayout set1 = VK_NULL_HANDLE;
	};

	FlowUi::detail::storage::NativeObjectGroupHandle<FlowUi::detail::renderer::VulkanLayoutGroup>
		layoutHandle_{};
	FlowUi::detail::storage::NativeObjectGroupHandle<FlowUi::detail::renderer::VulkanPipelineGroup>
		pipelineBundleHandle_{};
	FlowUi::detail::storage::NativeObjectGroupHandle<
		FlowUi::detail::renderer::VulkanSampledBindingGroup>
		bindingGroupHandle_{};
	FlowUi::detail::storage::RendererBindingHandle descriptorBundleHandle_{};
	const FlowUi::detail::renderer::VulkanLayoutGroup* nativeLayout_ = nullptr;
	const FlowUi::detail::renderer::VulkanPipelineGroup* nativePipelineBundle_ = nullptr;
	const FlowUi::detail::renderer::VulkanSampledBindingGroup* nativeDescriptors_ = nullptr;

	Pipelines pipelines_{};
	Descriptors descriptors_{};

	std::vector<UiFrameResources> frameResources_{};
	std::vector<UiFrameResources> offscreenFrameResources_{};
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
#if FLOWUI_CONFIG_DEV_MODE
				 ,
				 FlowUi::devSystems::DevTimingRecorder* timingRecorder = nullptr
#endif
	);

	void recordPreparedFrame(VulkanContext& vk, VkCommandBuffer cmd, VkExtent2D extent,
							 VkImageView targetView, uint32_t frameIndex,
							 const PreparedUiFrame& prepared
#if FLOWUI_CONFIG_DEV_MODE
							 ,
							 FlowUi::devSystems::DevTimingRecorder* timingRecorder = nullptr,
							 FlowUi::devSystems::GpuTimingCommandContext* gpuTiming = nullptr
#endif
	);

#if FLOWUI_CONFIG_DEV_MODE
	[[nodiscard]] VkFormat devReplayTargetFormat() const noexcept;
	[[nodiscard]] VkDescriptorSetLayout devReplayGlobalsLayout() const noexcept;
	void recordExternalReplay(VkCommandBuffer commandBuffer, VkExtent2D targetExtent,
							  VkDescriptorSet globalsSet,
							  std::span<const PreparedUiBinding> replayBindings,
							  std::span<const UiRun> replayRuns) const;
#endif
};
