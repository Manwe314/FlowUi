#include "FlowUi/Private/Core/renderPreparation/CommonViewportCompiler.hpp"
#include "FlowUi/Private/Core/managers/viewports/NativeResourceAccessFactory.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererCompletionProof.hpp"
#if FLOWUI_VIEWPORT_INTEROP
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#endif
#include "FlowUi/Private/Core/managers/viewports/ViewportManagerAccess.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_UiRenderer.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/Vma.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/ViewportStorageController.hpp"
#include "FlowUi/Private/Core/managers/fonts/FontCatalogController.hpp"
#if FLOWUI_INCLUDE_ICON_MANAGER
#include "FlowUi/Private/Core/managers/icons/IconManagerAccess.hpp"
#endif
#include "FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.hpp"
#include "FlowUi/Private/Core/managers/storage/StorageBinding.hpp"
#if FLOWUI_VIEWPORT_INTEROP
#include "FlowUi/Public/Providers/renderer/vulkan/ExternalImage.hpp"
#endif
#include "FlowUi/Public/Core/managers/ImageManager.hpp"
#include "HeadlessVulkanFixture.hpp"
#include "TestHarness.hpp"
#if FLOW_UI_DEV_MODE
#include "devSystems/devTooling/catalogue/DevCatalogues.hpp"
#include "devSystems/devInterface/Inspect/Workbench/DevPreviewViewPortRendering.hpp"
#include "FlowUi/Private/Contracts/renderer/RetainedRenderPacket.hpp"
#if FLOWUI_DEV_MEMORY_LEVEL >= 2
#include "devSystems/devMonitoringAndReporting/memory/DevMemoryProbe.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#endif
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <new>
#include <vector>

namespace viewportAllocationProbe {
thread_local bool rejectAllocations = false;
}

void* operator new(std::size_t size) {
	if (viewportAllocationProbe::rejectAllocations)
		throw std::bad_alloc{};
	if (void* memory = std::malloc(size == 0 ? 1 : size))
		return memory;
	throw std::bad_alloc{};
}
void* operator new[](std::size_t size) {
	return ::operator new(size);
}
void operator delete(void* memory) noexcept {
	std::free(memory);
}
void operator delete[](void* memory) noexcept {
	std::free(memory);
}
void operator delete(void* memory, std::size_t) noexcept {
	std::free(memory);
}
void operator delete[](void* memory, std::size_t) noexcept {
	std::free(memory);
}

namespace {
using namespace FlowUi;
namespace storage = FlowUi::detail::storage;
namespace renderer = FlowUi::detail::renderer;
namespace render = FlowUi::detail::render;
constexpr PixelExtent extent{32, 32};
using Pixel = std::array<uint8_t, 4>;

#if FLOWUI_VIEWPORT_INTEROP
struct IntermediateGroup {
	renderer::VulkanImagePayload image{};
	VkImage nativeImage = VK_NULL_HANDLE;
	uint64_t domain = 0, epoch = 0, allocatedBytes = 0;
	int* destructions = nullptr;
	IntermediateGroup() noexcept = default;
	~IntermediateGroup() noexcept {
		if (nativeImage && destructions)
			++*destructions;
	}
	IntermediateGroup(const IntermediateGroup&) = delete;
	IntermediateGroup& operator=(const IntermediateGroup&) = delete;
	IntermediateGroup(IntermediateGroup&& other) noexcept
		: image(std::move(other.image)),
		  nativeImage(std::exchange(other.nativeImage, VK_NULL_HANDLE)), domain(other.domain),
		  epoch(other.epoch), allocatedBytes(other.allocatedBytes),
		  destructions(other.destructions) {}
	IntermediateGroup& operator=(IntermediateGroup&& other) noexcept {
		if (this != &other) {
			if (nativeImage && destructions)
				++*destructions;
			image = std::move(other.image);
			nativeImage = std::exchange(other.nativeImage, VK_NULL_HANDLE);
			domain = other.domain;
			epoch = other.epoch;
			allocatedBytes = other.allocatedBytes;
			destructions = other.destructions;
		}
		return *this;
	}
	[[nodiscard]] uint64_t graphicsDomainIdentity() const noexcept { return domain; }
	[[nodiscard]] uint64_t graphicsDeviceEpoch() const noexcept { return epoch; }
	[[nodiscard]] storage::NativeGroupAllocationFacts nativeAllocationFacts() const noexcept {
		return {allocatedBytes, storage::NativeCostAccuracy::Known};
	}
};

class CopyProducer {
public:
	CopyProducer(renderer::VulkanResourceOps& operations, int& releases, int& destructions,
				 NativeViewportReleaseReason& reason) noexcept
		: operations_(&operations), releases_(&releases), destructions_(&destructions),
		  reason_(&reason) {}
	[[nodiscard]] Status prepare(VulkanViewportPreparationContext& context) noexcept {
		if (!context.vulkan)
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare));
		auto candidate =
			operations_->createImage({.width = context.metrics.pixelExtent.width,
									  .height = context.metrics.pixelExtent.height,
									  .format = storage::PixelFormat::Rgba8Unorm,
									  .usage = storage::ImageUsage::TransferSource |
											   storage::ImageUsage::TransferDestination,
									  .memory = storage::MemoryPreference::DeviceLocal,
									  .access = storage::AccessMode::GpuWrite});
		if (!candidate)
			return unexpectedError(candidate.error());
		IntermediateGroup group{};
		group.image = std::move(*candidate);
		group.nativeImage = operations_->imageHandle(group.image);
		group.domain = context.vulkan->graphicsDomainIdentity;
		group.epoch = context.vulkan->deviceEpoch;
		group.allocatedBytes = operations_->allocationFacts(group.image).allocatedBytes;
		group.destructions = destructions_;
		auto registered = context.resources.adopt(std::move(group));
		if (!registered)
			return unexpectedError(registered.error());
		group_ = std::move(*registered);
		prepared_ = context.resources.group(group_.handle());
		uses_[0] = storage::useOf(group_.handle());
		accesses_[0] = {
			.owner = uses_[0],
			.image = prepared_ ? prepared_->nativeImage : VK_NULL_HANDLE,
			.subresources = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
			.initialState = {VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_IMAGE_LAYOUT_UNDEFINED},
			.recordingState = {VK_PIPELINE_STAGE_TRANSFER_BIT,
							   VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT,
							   VK_IMAGE_LAYOUT_GENERAL},
			.finalState = {VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
						   VK_IMAGE_LAYOUT_GENERAL},
			.kind = VulkanNativeResourceKind::Image,
			.mode = VulkanNativeAccessMode::ReadWrite};
		return prepared_ ? Status{}
						 : unexpectedError(makeError(ErrorCode::ResourceHandleInvalid,
													 ErrorSite::ViewportPrepare));
	}
	[[nodiscard]] std::span<const NativeResourceUse> describeUses() const noexcept { return uses_; }
	[[nodiscard]] std::span<const VulkanNativeResourceAccess> describeAccesses() const noexcept {
		return accesses_;
	}
	[[nodiscard]] Result<VulkanViewportPassResult>
	record(VulkanSeparatePassContext& context) noexcept {
		if (!prepared_)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportRecord));
		const auto barrier = [&](VkImage image, VkImageLayout previous, VkImageLayout next,
								 VkAccessFlags sourceAccess, VkAccessFlags destinationAccess,
								 VkPipelineStageFlags sourceStage,
								 VkPipelineStageFlags destinationStage) noexcept {
			VkImageMemoryBarrier dependency{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
			dependency.srcAccessMask = sourceAccess;
			dependency.dstAccessMask = destinationAccess;
			dependency.oldLayout = previous;
			dependency.newLayout = next;
			dependency.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			dependency.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			dependency.image = image;
			dependency.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
			vkCmdPipelineBarrier(context.commandBuffer, sourceStage, destinationStage, 0, 0,
								 nullptr, 0, nullptr, 1, &dependency);
		};
		const VkClearColorValue color{{0.25f, 0.5f, 0.75f, 1}};
		const VkImageSubresourceRange subresource{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		vkCmdClearColorImage(context.commandBuffer, prepared_->nativeImage, VK_IMAGE_LAYOUT_GENERAL,
							 &color, 1, &subresource);
		barrier(prepared_->nativeImage, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
				VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
		barrier(context.outputImage, context.initialLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
		VkImageCopy copy{};
		copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		copy.extent = {context.extent.width, context.extent.height, 1};
		vkCmdCopyImage(context.commandBuffer, prepared_->nativeImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
					   context.outputImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
		barrier(prepared_->nativeImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
				VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
		return VulkanViewportPassResult{.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
										.finalStages = VK_PIPELINE_STAGE_TRANSFER_BIT,
										.finalAccess = VK_ACCESS_TRANSFER_WRITE_BIT};
	}
	void release(NativeViewportReleaseReason reason) noexcept {
		++*releases_;
		*reason_ = reason;
	}

	private:
	NativeObjectGroupOwner<IntermediateGroup> group_{};
	std::array<NativeResourceUse, 1> uses_{};
	std::array<VulkanNativeResourceAccess, 1> accesses_{};
	const IntermediateGroup* prepared_ = nullptr;
	renderer::VulkanResourceOps* operations_;
	int* releases_;
	int* destructions_;
	NativeViewportReleaseReason* reason_;
};
static_assert(renderer::NativeViewportProducerConcept<CopyProducer, VulkanViewportApiTypes>);

struct ExternalLeaseObservation {
	int releases = 0;
	int destructions = 0;
	VulkanExternalImageState returned{};
};
class ExternalLease final : public VulkanExternalImageLease {
public:
	ExternalLease(renderer::VulkanImagePayload image, renderer::VulkanImageViewPayload view,
				  VulkanExternalImageDescription description,
				  ExternalLeaseObservation& observation) noexcept
		: image_(std::move(image)), view_(std::move(view)), description_(description),
		  observation_(&observation) {}
	~ExternalLease() override { ++observation_->destructions; }
	[[nodiscard]] VulkanExternalImageDescription description() const noexcept override {
		return description_;
	}
	[[nodiscard]] bool exclusionHeld() const noexcept override { return true; }
	void release(VulkanExternalImageState state) noexcept override {
		++observation_->releases;
		observation_->returned = state;
	}

private:
	renderer::VulkanImagePayload image_{};
	renderer::VulkanImageViewPayload view_{};
	VulkanExternalImageDescription description_{};
	ExternalLeaseObservation* observation_;
};

#endif

class Scene {
public:
	explicit Scene(FlowUi::test::HeadlessVulkanFixture& fixture, uint32_t frameCount = 1,
				   uint64_t initialInstanceBytes = 4096u)
		: fixture_(fixture), context_(fixture.context()), frameCount_(frameCount),
		  storage_(fixture.resourceOps()) {
		try {
			fixture.configureStorage(storage_);
			storage::StorageConfig config{};
			config.framesInFlight = frameCount;
			storage_.initialize(config);
			storage_.registerWindow(MainWindowId,
									storage::WindowStorageDesc{.framesInFlight = frameCount,
															   .initialTextureBindings = 8,
															   .maxTextureBindings = 256});
			initSharedUiByteResources(storage_, shared_);
			storage_.flushUploads();
			const auto fallback =
				storage_.publishTexture({.domain = storage::ResourceDomain::Internal,
										 .name = storage_.intern("test.common.viewport.fallback")},
										{.imageView = shared_.placeholderUiView,
										 .sampler = shared_.missing_texture_sampler,
										 .sourceWidth = 1,
										 .sourceHeight = 1});
			storage_.setFallbackTexture(fallback);
			RendererConfig graphics{};
			graphics.framesInFlight = frameCount;
			base_.init(graphics, {}, context_, VK_FORMAT_R8G8B8A8_UNORM, storage_, MainWindowId,
					   shared_, initialInstanceBytes, 256, true);
			common_.initCommonTarget(context_, base_);
			commonImage_ = createTarget(storage::PixelFormat::Rgba8Srgb);
			commonView_ =
				storage_.createImageView(commonImage_, {.format = storage::PixelFormat::Rgba8Srgb});
			finalImage_ = createTarget();
			finalView_ =
				storage_.createImageView(finalImage_, {.format = storage::PixelFormat::Rgba8Unorm});
			nearestSampler_ =
				storage_.acquireSampler({.minFilter = storage::FilterMode::Nearest,
										 .magFilter = storage::FilterMode::Nearest,
										 .addressU = storage::AddressMode::ClampToEdge,
										 .addressV = storage::AddressMode::ClampToEdge});
			texture_ = storage_.createAnonymousTexture({.imageView = commonView_,
														.sampler = nearestSampler_,
														.sourceWidth = 32,
														.sourceHeight = 32});
			VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
			bufferInfo.size = extent.width * extent.height * sizeof(Pixel) * 2;
			bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
			VmaAllocationCreateInfo allocationInfo{};
			allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
			allocationInfo.flags =
				VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;
			VmaAllocationInfo allocation{};
			FLOWUI_CHECK(vmaCreateBuffer(context_.allocator, &bufferInfo, &allocationInfo,
										 &readback_, &readbackAllocation_,
										 &allocation) == VK_SUCCESS);
			mapped_ = allocation.pMappedData;
			VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
			poolInfo.queueFamilyIndex = context_.graphicsQFamily;
			FLOWUI_CHECK(vkCreateCommandPool(context_.device, &poolInfo, nullptr, &pool_) ==
						 VK_SUCCESS);
			VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
			allocate.commandPool = pool_;
			allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
			allocate.commandBufferCount = 1;
			FLOWUI_CHECK(vkAllocateCommandBuffers(context_.device, &allocate, &commands_) ==
						 VK_SUCCESS);
			VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
			FLOWUI_CHECK(vkCreateFence(context_.device, &fenceInfo, nullptr, &fence_) ==
						 VK_SUCCESS);
		} catch (...) {
			cleanup();
			throw;
		}
	}
	~Scene() { cleanup(); }

	[[nodiscard]] PreparedUiFrame preparePacket(VulkanUiRenderer& encoder,
												const storage::FrameToken& frame,
												const render::FinalizedRenderPacket& packet,
												uint64_t publicationRevision) {
		const render::PacketTarget target{frame.domainIdentity, frame.window, frame.epoch,
										  publicationRevision, extent};
		return encoder.prepareFrame(context_, storage_, frame, target, {{&packet, 1u}});
	}

	[[nodiscard]] std::span<const TextureHandle>
	prepareCommon(ViewPortManager& manager, const storage::FrameToken& frame,
				  const detail::manager_storage::FontFrameView& fonts, ImageManager& images,
				  IconManager* icons) {
		auto* registry = renderer::ViewportManagerAccess::registry(manager);
		for (auto* selected : registry->recordOrder)
			if (!selected->state.native &&
				selected->flags.has_flag(
					detail::manager_storage::ViewportRecordFlag::referenced_this_frame))
				registry->prepareEncoder(*selected, base_);
		return renderer::ViewportManagerAccess::prepareCommon(manager, frame, fonts, images, icons);
	}

	void run() {
		const auto frame = storage_.beginFrame(MainWindowId, {.frameSlot = 0, .frameNumber = 1});
		renderer::CommonViewportCompiler compiler{16, 4};
		auto callback = renderer::OwnedCommonViewportCallback::create(
			[](CommonViewportContext& context) noexcept -> Status {
				const std::array<ViewportCommand, 3> commands{
					ViewportRectangle{.bounds = {0, 0, 16, 16}, .colorRgba8 = 0x800000ffu},
					ViewportRectangle{.bounds = {8, 0, 16, 16}, .colorRgba8 = 0x8000ff00u},
					ViewportRectangle{.bounds = {0, 20, 12, 12}, .colorRgba8 = 0xffff0000u}};
				return context.draw(commands);
			});
		const auto packet = FlowUi::test::requireValue(
			compiler.prepare(callback, {.pixelExtent = extent}, {}, frame.domainIdentity,
							 frame.window, frame.epoch, 0));
		const std::array<TextureHandle, 1> sampled{texture_};
		const auto bindings = storage_.prepareTextureBindings(frame, sampled);
		base_.applyTextureBindings(context_.device, 0, bindings);
		storage_.acknowledgeTextureBindings(frame, bindings.dirtyBindings);
		const auto commonBindings =
			storage_.prepareTextureBindings(frame, sampled, common_.descriptorBundleHandle_);
		common_.applyTextureBindings(context_.device, 0, commonBindings);
		storage_.acknowledgeTextureBindings(frame, commonBindings.dirtyBindings,
											common_.descriptorBundleHandle_);
		const detail::manager_storage::FontFrameView fonts{};
		const auto commonPrepared = preparePacket(common_, frame, packet, 0);
		// Probe nearest inside texel 8: an exact 8.0 threshold depends on raster-interpolation
		// rounding. Linear deliberately probes the continuous halfway blend of texels 7 and 8.
		const std::array<render::RenderPrimitive, 3> image{
			{{.bounds = {0, 0, 16, 32},
			  .uv = {-0.75f / 32, 0, 31.25f / 32, 1},
			  .colorRgba8 = 0xffffffffu,
			  .resourceIndex = 0,
			  .kind = render::PrimitiveKind::Image,
			  .samplingFilter = render::SamplingFilter::NearestClamp},
			 {.bounds = {16, 0, 16, 32},
			  .uv = {-1.0f / 32, 0, 31.0f / 32, 1},
			  .colorRgba8 = 0xffffffffu,
			  .resourceIndex = 0,
			  .kind = render::PrimitiveKind::Image,
			  .samplingFilter = render::SamplingFilter::LinearClamp},
			 {.bounds = {20, 20, 12, 12},
			  .uv = {4.5f / 32, 24.5f / 32, 4.5f / 32, 24.5f / 32},
			  .colorRgba8 = 0xffffffffu,
			  .resourceIndex = 0,
			  .kind = render::PrimitiveKind::Image,
			  .samplingFilter = render::SamplingFilter::NearestClamp}}};
		const std::array<render::ClipInterval, 1> ranges{
			{{.clip = {0, 0, 32, 32}, .firstPrimitive = 0, .primitiveCount = 3}}};
		const std::array<render::PacketResource, 1> resources{{{.texture = texture_}}};
		const render::RenderPacket composition{.primitives = image,
											   .clipIntervals = ranges,
											   .resources = resources,
											   .domainIdentity = frame.domainIdentity,
											   .window = frame.window,
											   .frameEpoch = frame.epoch,
											   .targetExtent = extent};
		std::array<uint32_t, 2> validationIndices{};
		const auto finalPrepared = preparePacket(
			base_, frame,
			FlowUi::test::requireValue(render::admitRenderPacket(composition, validationIndices)), 0);
		storage_.trackUse(frame, finalImage_);
		const auto lease = storage_.sealFrame(frame);
		auto reservation = FlowUi::test::requireValue(storage_.reserveSubmission(lease));
		const auto receipt = reservation.submission();
		VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
		FLOWUI_CHECK(vkBeginCommandBuffer(commands_, &begin) == VK_SUCCESS);
		const auto commonNative = storage_.nativeImage(commonImage_).nativeImage;
		const auto finalNative = storage_.nativeImage(finalImage_).nativeImage;
		clear(commonNative, storage_.nativeImageView(commonView_).nativeImageView);
		common_.recordPreparedFrame(context_, commands_, {32, 32},
									storage_.nativeImageView(commonView_).nativeImageView, 0,
									commonPrepared);
		barrier(commonNative, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
				VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
				VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
				VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
		clear(finalNative, storage_.nativeImageView(finalView_).nativeImageView);
		base_.recordPreparedFrame(context_, commands_, {32, 32},
								  storage_.nativeImageView(finalView_).nativeImageView, 0,
								  finalPrepared);
		barrier(commonNative, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_READ_BIT,
				VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT);
		barrier(finalNative, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
				VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT);
		for (size_t target = 0; target < 2; ++target) {
			VkBufferImageCopy copy{};
			copy.bufferOffset = target * extent.width * extent.height * sizeof(Pixel);
			copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
			copy.imageExtent = {32, 32, 1};
			vkCmdCopyImageToBuffer(commands_, target == 0 ? commonNative : finalNative,
								   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_, 1, &copy);
		}
		VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
		host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
		vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
							 0, 1, &host, 0, nullptr, 0, nullptr);
		FLOWUI_CHECK(vkEndCommandBuffer(commands_) == VK_SUCCESS);
		VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
		submit.commandBufferCount = 1;
		submit.pCommandBuffers = &commands_;
		const auto submitted = vkQueueSubmit(context_.graphicsQ, 1, &submit, fence_);
		if (submitted != VK_SUCCESS) {
			storage_.quarantineSubmission(std::move(reservation));
			FLOWUI_CHECK(submitted == VK_SUCCESS);
		}
		FLOWUI_CHECK(storage_.commitSubmission(std::move(reservation), receipt));
		FLOWUI_CHECK(vkWaitForFences(context_.device, 1, &fence_, VK_TRUE, UINT64_MAX) ==
					 VK_SUCCESS);
		storage_.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
		FLOWUI_CHECK(vmaInvalidateAllocation(context_.allocator, readbackAllocation_, 0,
											 VK_WHOLE_SIZE) == VK_SUCCESS);
		const auto* pixels = static_cast<const Pixel*>(mapped_);
		check(pixels[4 * extent.width + 4], {188, 0, 0, 128});
		check(pixels[4 * extent.width + 12], {137, 188, 0, 192});
		check(pixels[24 * extent.width + 24], {0, 0, 0, 0});
		check(pixels[24 * extent.width + 4], {0, 0, 255, 255});
		const auto* composed = pixels + extent.width * extent.height;
		check(composed[4 * extent.width + 1], {128, 0, 0, 128});
		check(composed[4 * extent.width + 4], {64, 128, 0, 192}, 3);
		check(composed[4 * extent.width + 20], {96, 64, 0, 160}, 3);
		check(composed[24 * extent.width + 24], {0, 0, 255, 255});
		storage_.collect();
	}
	void runTypedVisualCoverage() {
		const auto sample = createBindingTexture(false, {0, 0, 255, 255});
		const auto atlas = createBindingTexture(true, {255, 255, 255, 255});
		std::array<Pixel, 16> stripes{};
		std::fill_n(stripes.begin(), 8, Pixel{0, 0, 255, 255});
		std::fill_n(stripes.begin() + 8, 8, Pixel{255, 0, 0, 255});
		uploadBindingTexture(sample, stripes);
		std::fill_n(stripes.begin(), 8, Pixel{255, 255, 255, 255});
		std::fill_n(stripes.begin() + 8, 8, Pixel{0, 0, 0, 255});
		uploadBindingTexture(atlas, stripes);
		const auto frame = storage_.beginFrame(MainWindowId, {.frameSlot = 0, .frameNumber = 1});
		renderer::CommonViewportCompiler compiler{7, 2};
		struct FixtureState {
			renderer::CommonViewportCompiler& compiler;
			TextureRef texture;
		} state{compiler, {.handle = sample.texture, .sourceWidth = 4, .sourceHeight = 4}};
		const renderer::CommonViewportResolvers resolvers{.state = &state,
			.atlasTexture = atlas.texture,
			.texture = [](void* opaque, const TextureRef& reference) noexcept -> Result<ViewportImageUse> {
				auto& fixture = *static_cast<FixtureState*>(opaque);
				return renderer::CommonViewportAccess::imageUse(reference, fixture.compiler.attemptIdentity());
			},
			.glyph = [](void*, const PositionedGlyph&, uint32_t color) noexcept -> Result<render::RenderPrimitive> {
				return render::RenderPrimitive{.colorRgba8 = color, .distanceRange = 4,
					.kind = render::PrimitiveKind::Glyph};
			}};
		const renderer::CommonViewportInvocation callback{&state,
			[](void* opaque, ViewportContext& context, renderer::ViewportPrimitiveSink sink) noexcept -> Status {
				const auto& fixture = *static_cast<FixtureState*>(opaque);
				const auto use = context.resources().useTexture(fixture.texture);
				if (!use)
					return unexpectedError(use.error());
				auto subrectangle = fixture.texture;
				subrectangle.uv1y = 0.5f;
				subrectangle.sourceHeight = 2;
				const auto cropped = context.resources().useTexture(subrectangle);
				if (!cropped)
					return unexpectedError(cropped.error());
				const auto glyph = context.resources().useGlyph({});
				if (!glyph)
					return unexpectedError(glyph.error());
				const std::array<ViewportPrimitive, 7> leaves{
					ViewportSolid{.placement = {.bounds = {0, 0, 12, 12}, .space = ViewportSpace::SurfacePixels},
						.cornerRadii = {.topLeft = 12}, .borderWidths = {.left = 10},
						.fillRgba8 = 0xff0000ffu, .borderRgba8 = 0x8000ff00u},
					ViewportTexturedSolid{.image = *cropped,
						.placement = {.bounds = {16, 0, 12, 12}, .space = ViewportSpace::SurfacePixels},
						.cornerRadii = {.topLeft = 10}, .fit = TextureFitMode::Contain},
					ViewportSolid{.placement = {.bounds = {0, 18, 12, 12}, .space = ViewportSpace::SurfacePixels},
						.borderWidths = {.left = 8, .right = 8}, .fillRgba8 = 0,
						.borderRgba8 = 0x8000ff00u},
					ViewportTexturedSolid{.image = *use,
						.placement = {.bounds = {16, 18, 3, 3}, .space = ViewportSpace::SurfacePixels},
						.cornerRadii = {.topLeft = 3}, .sampling = ViewportSampling::NearestClamp,
						.fit = TextureFitMode::None},
					ViewportTexturedSolid{.image = *use, .placement = {.bounds = {4, -9, 6, 7}},
						.sampling = ViewportSampling::NearestClamp},
					ViewportTexturedSolid{.image = *use, .placement = {.bounds = {10, -9, 6, 7}},
						.sampling = ViewportSampling::LinearClamp},
					ViewportGlyph{.placement = {.bounds = {4, -16, 8, 7}}, .glyph = *glyph}};
				return sink(leaves);
			}};
		const auto camera = FlowUi::test::requireValue(
			renderer::resolveViewportCamera({}, ViewportWorldYAxis::Up, extent));
		const auto compile = [&]() noexcept {
			return compiler.prepare(callback, {.pixelExtent = extent}, resolvers, camera, {},
				frame.domainIdentity, frame.window, frame.epoch, 0);
		};
		const auto warm = FlowUi::test::requireValue(compile());
		const auto reservedBytes = compiler.capacityBytes();
		const auto* warmPrimitives = warm.view().primitives.data();
		const auto preparedPacket = [&]() noexcept {
			struct AllocationGuard {
				AllocationGuard() noexcept { viewportAllocationProbe::rejectAllocations = true; }
				~AllocationGuard() noexcept { viewportAllocationProbe::rejectAllocations = false; }
			} guard;
			return compile();
		}();
		const auto packet = FlowUi::test::requireValue(preparedPacket);
		FLOWUI_CHECK(packet.view().primitives.data() == warmPrimitives && compiler.capacityBytes() == reservedBytes);
		const auto prepared = preparePacket(base_, frame, packet, 0);
		submitBindingFrame(frame, prepared, {127, 128, 0, 255}, {0, 0, 255, 255});
		const auto* pixels = static_cast<const Pixel*>(mapped_);
		check(pixels[8 * extent.width + 8], {127, 128, 0, 255}, 0);
		check(pixels[8 * extent.width + 11], {255, 0, 0, 255}, 0);
		check(pixels[0], {0, 0, 0, 0}, 0);
		check(pixels[3 * extent.width + 16], {0, 0, 0, 0}, 0);
		check(pixels[extent.width + 20], {0, 0, 0, 0}, 0);
		// Overlapping inside borders cover the shared area once, with premultiplied green.
		check(pixels[25 * extent.width + 6], {0, 128, 0, 128}, 0);
		// None uses source pixels, then clips and masks against the smaller destination.
		check(pixels[19 * extent.width + 15], {0, 0, 0, 0}, 0);
		FLOWUI_CHECK(pixels[18 * extent.width + 16][3] < 128);
		check(pixels[19 * extent.width + 17], {255, 0, 0, 255}, 0);
		// World Y-up moves the leaves without flipping an asymmetric image or glyph.
		check(pixels[18 * extent.width + 22], {0, 0, 255, 255}, 0);
		check(pixels[24 * extent.width + 22], {255, 0, 0, 255}, 0);
		check(pixels[21 * extent.width + 28], {128, 0, 128, 255}, 2);
		check(pixels[25 * extent.width + 22], {255, 255, 255, 255}, 0);
		check(pixels[31 * extent.width + 22], {0, 0, 0, 0}, 0);
		releaseBindingTexture(atlas);
		releaseBindingTexture(sample);
	}
#if FLOW_UI_DEV_MODE
	void runTypedPreviewReplayParity() {
		const auto color = createBindingTexture(false, {0, 0, 255, 255});
		const auto atlas = createBindingTexture(true, {255, 255, 255, 255});
		const auto source = std::make_shared<render::RetainedRenderPacket>();
		source->primitives = {
			{.bounds = {8, 18, 12, 10}, .cornerRadii = {2, 1, 0, 1}, .colorRgba8 = 0xc00000ffu},
			{.bounds = {8, 18, 12, 10}, .cornerRadii = {2, 1, 0, 1}, .borderWidths = {1, 0, 1, 0},
			 .colorRgba8 = 0x8000ffffu, .border = true},
			{.bounds = {9, 20, 7, 5}, .uv = {0.25f, 0, 0.75f, 1}, .colorRgba8 = 0xc0ffffffu,
			 .resourceIndex = 0, .kind = render::PrimitiveKind::Image, .tintEnabled = true},
			{.bounds = {14, 21, 2, 4}, .colorRgba8 = 0xffffffffu, .resourceIndex = 1,
			 .distanceRange = 4, .kind = render::PrimitiveKind::Glyph}};
		source->clipIntervals = {{.clip = {9.5f, 19.5f, 10, 9}, .primitiveCount = 4}};
		source->resources = {{.texture = color.texture}, {.texture = atlas.texture,
			.role = render::PacketResourceRole::GlyphDistanceFieldAtlas}};
		source->packet = {.domainIdentity = storage_.storageDomainIdentity(), .window = MainWindowId,
			.frameEpoch = 1, .targetExtent = {65535, 65535}};
		std::array<uint32_t, 4> validationIndices{};
		FLOWUI_CHECK(source->finalize(validationIndices));

		// Freeze the previous replay's expected 1.5x translation around the 32x32 center.
		auto translatedShapes = source->primitives;
		translatedShapes[0].bounds = translatedShapes[1].bounds = {13, 13, 18, 15};
		translatedShapes[0].cornerRadii = translatedShapes[1].cornerRadii = {3, 1.5f, 0, 1.5f};
		translatedShapes[1].borderWidths = {1.5f, 0, 1.5f, 0};
		translatedShapes[2].bounds = {14.5f, 16, 10.5f, 7.5f};
		translatedShapes[3].bounds = {22, 17.5f, 3, 6};
		const std::array translatedClips{render::ClipInterval{
			.clip = {15.25f, 15.25f, 15, 13.5f}, .primitiveCount = 4}};
		auto legacyPacket = source->packet;
		legacyPacket.primitives = translatedShapes;
		legacyPacket.clipIntervals = translatedClips;
		legacyPacket.targetExtent = extent;
		auto legacy = renderer::OwnedCommonViewportCallback::create(
			[&](CommonViewportContext& context) noexcept -> Status {
				const std::array<ViewportCommand, 6> grid{
					ViewportRectangle{.bounds = {1, 0, 1, 32}, .colorRgba8 = 0x703b3426u},
					ViewportRectangle{.bounds = {16, 0, 1.5f, 32}, .colorRgba8 = 0xffd88832u},
					ViewportRectangle{.bounds = {31, 0, 1, 32}, .colorRgba8 = 0x703b3426u},
					ViewportRectangle{.bounds = {0, 1, 32, 1}, .colorRgba8 = 0x703b3426u},
					ViewportRectangle{.bounds = {0, 16, 32, 1.5f}, .colorRgba8 = 0xffd88832u},
					ViewportRectangle{.bounds = {0, 31, 32, 1}, .colorRgba8 = 0x703b3426u}};
				const auto drawn = context.draw(grid);
				return drawn ? renderer::CommonViewportAccess::appendFrozenPacket(context, legacyPacket) : drawn;
			});
		devSystems::DevPreviewViewPortRenderer preview;
		struct ReplayInvocation {
			devSystems::DevPreviewViewPortRenderer& renderer;
			devSystems::DevPreviewViewportPayload payload;
		} invocation{preview, {.replay = {.publication = source, .sourceRootBounds = {10, 20, 18, 18}}}};
		const renderer::CommonViewportInvocation typed{&invocation,
			[](void* state, ViewportContext& context, renderer::ViewportPrimitiveSink sink) noexcept -> Status {
				auto& replay = *static_cast<ReplayInvocation*>(state);
				const auto prepared = replay.renderer.prepare(context, replay.payload);
				return prepared ? sink(*prepared) : Status{unexpectedError(prepared.error())};
			}};
		renderer::CommonViewportCompiler compiler{32, 4};
		const renderer::CommonViewportResolvers resolvers{.state = &compiler,
			.texture = [](void* state, const TextureRef& reference) noexcept -> Result<ViewportImageUse> {
				const auto& context = *static_cast<renderer::CommonViewportCompiler*>(state);
				return renderer::CommonViewportAccess::imageUse(reference, context.attemptIdentity());
			}};
		const auto camera = FlowUi::test::requireValue(
			renderer::resolveViewportCamera({.zoom = 1.5f}, ViewportWorldYAxis::Down, extent));
		std::array<Pixel, extent.width * extent.height> reference{};
		for (uint32_t attempt = 0; attempt < 2; ++attempt) {
			const auto frame = storage_.beginFrame(MainWindowId, {.frameSlot = 0, .frameNumber = attempt + 1});
			const ViewportMetrics metrics{.pixelExtent = extent};
			const auto packet = FlowUi::test::requireValue(attempt == 0
				? compiler.prepare(legacy, metrics, resolvers, frame.domainIdentity, frame.window, frame.epoch, 0)
				: compiler.prepare(typed, metrics, resolvers, camera, {}, frame.domainIdentity, frame.window, frame.epoch, 0));
			const std::array overlay{render::RenderPrimitive{.bounds = {18, 18, 4, 4}, .colorRgba8 = 0xff00ff00u}};
			const std::array overlayClips{render::ClipInterval{.clip = {0, 0, 32, 32}, .primitiveCount = 1}};
			const render::PacketTarget target{frame.domainIdentity, frame.window, frame.epoch, 0, extent};
			const auto sidecar = FlowUi::test::requireValue(render::admitRenderPacket({.primitives = overlay,
				.clipIntervals = overlayClips, .domainIdentity = frame.domainIdentity, .window = frame.window,
				.frameEpoch = frame.epoch, .targetExtent = extent}, validationIndices));
			const std::array layers{packet, sidecar};
			const auto prepared = base_.prepareFrame(context_, storage_, frame, target, {layers});
			submitBindingFrame(frame, prepared, {}, {});
			const auto* pixels = static_cast<const Pixel*>(mapped_);
			if (attempt == 0)
				std::copy_n(pixels, reference.size(), reference.begin());
			else
				FLOWUI_CHECK(std::equal(reference.begin(), reference.end(), pixels));
			check(pixels[19 * extent.width + 19], {0, 255, 0, 255}, 0);
			check(pixels[20 * extent.width + 23], {255, 255, 255, 255}, 0);
		}
		releaseBindingTexture(atlas);
		releaseBindingTexture(color);
	}
#endif
#if FLOWUI_VIEWPORT_INTEROP
	void runNative(bool raw) {
		int releases = 0, destructions = 0;
		int inPassRecordings = 0;
		vulkan::NativeUseReceipt rawUse;
		TextureHandle observedPublication{};
		bool tryForeignNativeInput = raw;
		struct ScratchImage {
			VulkanContext& context;
			VkImage image = VK_NULL_HANDLE;
			VkImageView view = VK_NULL_HANDLE;
			VmaAllocation allocation = nullptr;
			~ScratchImage() noexcept {
				if (view)
					vkDestroyImageView(context.device, view, nullptr);
				if (image)
					vmaDestroyImage(context.allocator, image, allocation);
			}
		} scratch{context_};
		NativeViewportReleaseReason reason = NativeViewportReleaseReason::RegistrationFailed;
		struct ManagedViewports {
			ViewPortManager manager{};
			storage::StorageBinding binding{};
			VulkanContext& context;
			ManagedViewports(storage::FlowStorageSystem& storageSystem, VulkanContext& device)
				: context(device) {
				binding.bind(storageSystem);
				renderer::ViewportManagerAccess::initialize(
					manager, binding, context, MainWindowId, 1,
					MissingVisualPolicy::UseFallbackTexture);
			}
			~ManagedViewports() { renderer::ViewportManagerAccess::destroy(manager, context); }
		} viewports(storage_, context_);
		const VulkanViewportCreateInfo settings{
			.mode = VulkanViewportMode::SeparatePass,
			.outputUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
						   VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
		if (raw) {
			FLOWUI_CHECK(viewports.manager.capabilities().nativeViewports);
			const auto roots = FlowUi::test::requireValue(vulkan::getNativeResources(viewports.manager));
			FLOWUI_CHECK(roots.get().device == context_.device);
			const VkImageCreateInfo image{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
				.imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM,
				.extent = {extent.width, extent.height, 1}, .mipLevels = 1, .arrayLayers = 1,
				.samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
				.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
			const VmaAllocationCreateInfo allocation{.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
			FLOWUI_CHECK(vmaCreateImage(roots.get().allocator, &image, &allocation, &scratch.image,
				&scratch.allocation, nullptr) == VK_SUCCESS);
			const VkImageViewCreateInfo view{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
				.image = scratch.image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = image.format,
				.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
			FLOWUI_CHECK(vkCreateImageView(roots.get().device, &view, nullptr, &scratch.view) == VK_SUCCESS);
			const vulkan::VulkanNativeViewportSettings rawSettings{
				.mode = vulkan::VulkanViewportMode::SeparatePass,
				.outputContents = vulkan::OutputContents::Discard,
				.initialAccess = vulkan::OutputAccess::TransferDestination,
				.outputUsage = settings.outputUsage};
			FLOWUI_CHECK(vulkan::createNativeViewport(viewports.manager, "native-copy", {}, rawSettings,
				[&](const vulkan::RawViewportContext& viewport) noexcept -> Result<vulkan::OutputBoundary> {
					if (const auto retained = context_.nativeViewportUses.retain(viewport.useReceipt); !retained)
						return unexpectedError(retained.error());
					rawUse = viewport.useReceipt;
					const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
						VkImageMemoryBarrier scratchBarrier{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
							.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
							.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
							.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
							.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
							.image = scratch.image, .subresourceRange = range};
						vkCmdPipelineBarrier(viewport.commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
							VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &scratchBarrier);
						const VkRenderingAttachmentInfo color{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
							.imageView = scratch.view, .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
							.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
							.clearValue = {.color = {{0.25f, 0.5f, 0.75f, 1}}}};
						const VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
							.renderArea = {.extent = viewport.target.extent}, .layerCount = 1,
							.colorAttachmentCount = 1, .pColorAttachments = &color};
						vkCmdBeginRendering(viewport.commandBuffer, &rendering);
						vkCmdEndRendering(viewport.commandBuffer);
						scratchBarrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
						scratchBarrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
						scratchBarrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
						scratchBarrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
						vkCmdPipelineBarrier(viewport.commandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
							VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &scratchBarrier);
						const VkImageCopy copy{.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
							.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
							.extent = {viewport.target.extent.width, viewport.target.extent.height, 1}};
						vkCmdCopyImage(viewport.commandBuffer, scratch.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
							viewport.outputImage, viewport.initialLayout, 1, &copy);
					return vulkan::OutputBoundary{.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
						.finalStages = VK_PIPELINE_STAGE_TRANSFER_BIT,
						.finalAccess = VK_ACCESS_TRANSFER_WRITE_BIT};
				}));
		} else {
			FLOWUI_CHECK(vulkan::createLegacyNativeViewport(viewports.manager, "native-copy", settings,
				std::make_unique<CopyProducer>(fixture_.resourceOps(), releases, destructions, reason)));
		}
		const auto* sourceFacade =
			FlowUi::test::requireValue(viewports.manager.getViewPort("native-copy"));
		const std::array inputSources{sourceFacade->imageSource()};
		FLOWUI_CHECK(vulkan::createNativeViewport(viewports.manager,
			ResourceKey{"native-inpass"}, {.inputs = {inputSources}}, {},
			[source = inputSources.front(), &tryForeignNativeInput](vulkan::PrepareContext& context) noexcept
				-> Result<vulkan::SampledImage> {
				if (tryForeignNativeInput) {
					auto foreign = source;
					++foreign.storageDomainIdentity;
					const auto result = context.sampledViewport(foreign);
					if (result)
						return unexpectedError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportPrepare));
					// An ignored required borrow failure still rejects preparation before recording.
					return vulkan::SampledImage{};
				}
				return context.sampledViewport(source);
			},
			[&](const vulkan::InPassContext& context, const vulkan::SampledImage& image) noexcept -> Status {
				++inPassRecordings;
				if (!image.view || !image.sampler || image.extent != extent)
					return unexpectedError(makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportRecord));
				observedPublication = image.publication;
				VkClearAttachment attachment{};
				attachment.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				attachment.clearValue.color = {{0.125f, 0.875f, 0.25f, 1}};
				const VkClearRect rectangle{
					.rect = {.extent = context.target.extent}, .baseArrayLayer = 0, .layerCount = 1};
				vkCmdClearAttachments(context.commandBuffer, 1, &attachment, 1, &rectangle);
				return {};
			}));
		const auto ticket = FlowUi::test::requireValue(
			viewports.manager.requestProduction(sourceFacade->imageSource(), extent));
		const auto* inPass =
			FlowUi::test::requireValue(viewports.manager.getViewPort("native-inpass"));
		const auto inPassSource = inPass->imageSource();
		const auto undeclaredTexture = sourceFacade->textureRef();
		bool tryUndeclared = true;
		size_t commonInvocations = 0;
		auto sampleNative = [&](ViewportContext& viewport, const std::monostate&) noexcept
			-> Result<std::span<const ViewportPrimitive>> {
			++commonInvocations;
			const auto sampled = tryUndeclared ? viewport.resources().useTexture(undeclaredTexture)
				: viewport.resources().useViewport(inPassSource);
			if (!sampled)
				return std::span<const ViewportPrimitive>{};
			const auto appended = viewport.buffer().image({.image = *sampled, .placement = {
				.bounds = {0, 0, 32, 32}, .space = ViewportSpace::SurfacePixels}});
			if (!appended)
				return unexpectedError(appended.error());
			return viewport.buffer().finish();
		};
		constexpr ResourceKey typedKey{"typed-native-consumer"};
		FLOWUI_CHECK(viewports.manager.registerCommon(
			CommonViewportDefinition<std::monostate, decltype(sampleNative)>{
				.settings = {.inputs = {std::span(&inPassSource, 1)}, .fixedPixelExtent = extent,
					.sizingPolicy = ViewportSizingPolicy::FixedPixels},
				.key = typedKey, .render = std::move(sampleNative)}));
		const auto inPassTicket = FlowUi::test::requireValue(
			viewports.manager.requestProduction(inPassSource, extent));
		FLOWUI_CHECK(FlowUi::test::requireValue(viewports.manager.pollProduction(ticket)).state ==
					 ViewportProductionState::Pending);
		TextureRef consumerTexture{};
		Clay_RenderCommand consumerImage{};
		consumerImage.commandType = CLAY_RENDER_COMMAND_TYPE_IMAGE;
		consumerImage.boundingBox = {0, 0, 32, 32};
		consumerImage.renderData.image.imageData = &consumerTexture;
		Clay_RenderCommandArray commands{.capacity = 1, .length = 1, .internalArray = &consumerImage};
		const auto prepareTargets = [&](uint64_t frameNumber) {
			const auto frame = storage_.beginJob(MainWindowId, {.frameSlot = 0, .frameNumber = frameNumber});
			renderer::ViewportManagerAccess::beginFrame(viewports.manager, context_, 0);
			consumerTexture = FlowUi::test::requireValue(viewports.manager.getTexture(typedKey));
			renderer::ViewportManagerAccess::prepareTargets(viewports.manager, commands, 1, 1);
			return frame;
		};
		const detail::manager_storage::FontFrameView fonts{};
		ImageManager unusedImages{};
		const auto rejectedFrame = prepareTargets(1);
		ErrorCode undeclaredFailure = ErrorCode::None;
		try {
			static_cast<void>(prepareCommon(viewports.manager, rejectedFrame, fonts, unusedImages, nullptr));
		} catch (const FlowUiException& failure) {
			undeclaredFailure = failure.error().code;
		}
		renderer::ViewportManagerAccess::cancel(viewports.manager, rejectedFrame.epoch);
		storage_.cancelFrame(rejectedFrame);
		context_.nativeViewportUses.discard(rejectedFrame);
		FLOWUI_CHECK(undeclaredFailure == (raw ? ErrorCode::ResourceHandleInvalid :
			ErrorCode::ViewportConfigurationInvalid));
		FLOWUI_CHECK(commonInvocations == (raw ? 0u : 1u) && inPassRecordings == 0);
		tryForeignNativeInput = false;
		tryUndeclared = false;
		const auto frame = prepareTargets(2);
		FLOWUI_CHECK(frame.scope == storage::FrameScope::OffscreenJob);
		const auto output = FlowUi::test::requireValue(viewports.manager.getTexture("native-copy"));
		const auto declared = prepareCommon(viewports.manager, frame, fonts, unusedImages, nullptr);
		const auto inPassTexture =
			FlowUi::test::requireValue(viewports.manager.getTexture("native-inpass"));
		FLOWUI_CHECK(commonInvocations == (raw ? 1u : 2u) && declared.size() == 1 &&
			declared.front() == inPassTexture.handle);
		auto* registry = renderer::ViewportManagerAccess::registry(viewports.manager);
		const auto& consumer = registry->records.at(typedKey.value);
		const auto& native = registry->records.at(ResourceKey{"native-inpass"}.value);
		const auto orderedConsumer = std::ranges::find(registry->recordOrder, &consumer);
		const auto orderedNative = std::ranges::find(registry->recordOrder, &native);
		FLOWUI_CHECK(orderedConsumer != registry->recordOrder.end() && orderedNative < orderedConsumer);
		FLOWUI_CHECK(consumer.commonPacket && consumer.commonPacket->view().resources.size() == 1 &&
			consumer.commonPacket->view().resources.front().texture == inPassTexture.handle);
		const std::array<TextureHandle, 3> sampled{output.handle, inPassTexture.handle, consumerTexture.handle};
		const auto bindings = storage_.prepareTextureBindings(frame, sampled);
		base_.applyTextureBindings(context_.device, 0, bindings);
		storage_.acknowledgeTextureBindings(frame, bindings.dirtyBindings);
		renderer::ViewportManagerAccess::encodeCommon(viewports.manager, frame);
		const std::array<render::RenderPrimitive, 1> compositionPrimitives{
			{{.bounds = {0, 0, 32, 32},
			  .colorRgba8 = 0xffffffffu,
			  .resourceIndex = 0,
			  .kind = render::PrimitiveKind::Image}}};
		const std::array<render::ClipInterval, 1> compositionRanges{
			{{.clip = {0, 0, 32, 32}, .firstPrimitive = 0, .primitiveCount = 1}}};
		const std::array<render::PacketResource, 1> compositionResources{
			{{.texture = consumerTexture.handle}}};
		const render::RenderPacket composition{.primitives = compositionPrimitives,
											   .clipIntervals = compositionRanges,
											   .resources = compositionResources,
											   .domainIdentity = frame.domainIdentity,
											   .window = frame.window,
											   .frameEpoch = frame.epoch,
											   .targetExtent = extent};
		std::array<uint32_t, 2> validationIndices{};
		const auto composed = preparePacket(
			base_, frame,
			FlowUi::test::requireValue(render::admitRenderPacket(composition, validationIndices)), 0);
		storage_.trackUse(frame, finalImage_);
		const auto lease = storage_.sealJob(frame);
		auto reservation = FlowUi::test::requireValue(storage_.reserveSubmission(lease));
		const auto receipt = reservation.submission();
		VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
		FLOWUI_CHECK(vkBeginCommandBuffer(commands_, &begin) == VK_SUCCESS);
		renderer::ViewportManagerAccess::record(viewports.manager, context_, commands_, 0
#if FLOW_UI_DEV_MODE
												,
												nullptr, nullptr
#endif
		);
		FLOWUI_CHECK(inPassRecordings == 1 && observedPublication == output.handle);
		const auto finalNative = storage_.nativeImage(finalImage_).nativeImage;
		clear(finalNative, storage_.nativeImageView(finalView_).nativeImageView);
		base_.recordPreparedFrame(context_, commands_, {32, 32},
								  storage_.nativeImageView(finalView_).nativeImageView, 0,
								  composed);
		barrier(finalNative, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
				VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT);
		const auto inPassCommands =
			registry->records.at(ResourceKey{"native-inpass"}.value).active.commands[0].group;
		const auto source =
			registry->records.at(ResourceKey{"native-copy"}.value).active.images[0].nativeImage;
		barrier(source, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_READ_BIT,
				VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT);
		VkBufferImageCopy copy{};
		copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		copy.imageExtent = {32, 32, 1};
		vkCmdCopyImageToBuffer(commands_, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_,
							   1, &copy);
		copy.bufferOffset = extent.width * extent.height * sizeof(Pixel);
		vkCmdCopyImageToBuffer(commands_, finalNative, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
							   readback_, 1, &copy);
		VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
		host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
		vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
							 0, 1, &host, 0, nullptr, 0, nullptr);
		FLOWUI_CHECK(vkEndCommandBuffer(commands_) == VK_SUCCESS);
		VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
		submit.commandBufferCount = 1;
		submit.pCommandBuffers = &commands_;
		FLOWUI_CHECK(vkQueueSubmit(context_.graphicsQ, 1, &submit, fence_) == VK_SUCCESS);
		FLOWUI_CHECK(storage_.commitSubmission(std::move(reservation), receipt));
		context_.nativeViewportUses.accept(frame, receipt);
		renderer::ViewportManagerAccess::commit(viewports.manager, frame.epoch);
		renderer::ViewportManagerAccess::commitProduction(viewports.manager, frame.epoch, receipt);
		const auto accepted = FlowUi::test::requireValue(viewports.manager.pollProduction(ticket));
		FLOWUI_CHECK(accepted.state == ViewportProductionState::Accepted);
		FLOWUI_CHECK(accepted.extent == extent && accepted.contentRevision == 1 &&
					 accepted.submissionSerial == receipt.serial);
		FLOWUI_CHECK(viewports.manager.remove(typedKey));
		FLOWUI_CHECK(viewports.manager.remove("native-copy"));
		FLOWUI_CHECK(viewports.manager.remove("native-inpass"));
		FLOWUI_CHECK(storage_.nativeGroupRegistrationAlive(storage::useOf(inPassCommands)));
		FLOWUI_CHECK(releases == (raw ? 0 : 1));
		if (raw) {
			const auto use = FlowUi::test::requireValue(context_.nativeViewportUses.poll(rawUse));
			FLOWUI_CHECK(use.state == vulkan::NativeUseState::Accepted && use.offscreen);
			FLOWUI_CHECK(use.submissionSerial == receipt.serial);
		} else {
			FLOWUI_CHECK(reason == NativeViewportReleaseReason::Removed);
		}
		FLOWUI_CHECK(destructions == 0);
		FLOWUI_CHECK(vkWaitForFences(context_.device, 1, &fence_, VK_TRUE, UINT64_MAX) ==
					 VK_SUCCESS);
		storage_.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
		context_.nativeViewportUses.complete(receipt);
		if (raw) {
			FLOWUI_CHECK(FlowUi::test::requireValue(context_.nativeViewportUses.poll(rawUse)).retired());
			FLOWUI_CHECK(context_.nativeViewportUses.release(rawUse));
		}
		FLOWUI_CHECK(FlowUi::test::requireValue(viewports.manager.pollProduction(ticket)).state ==
					 ViewportProductionState::Completed);
		FLOWUI_CHECK(viewports.manager.releaseProduction(ticket));
		FLOWUI_CHECK(!viewports.manager.pollProduction(ticket));
		FLOWUI_CHECK(
			FlowUi::test::requireValue(viewports.manager.pollProduction(inPassTicket)).state ==
			ViewportProductionState::Completed);
		FLOWUI_CHECK(viewports.manager.releaseProduction(inPassTicket));
		storage_.collect();
		FLOWUI_CHECK(destructions == (raw ? 0 : 2));
		FLOWUI_CHECK(!storage_.nativeGroupRegistrationAlive(storage::useOf(inPassCommands)));
		FLOWUI_CHECK(vmaInvalidateAllocation(context_.allocator, readbackAllocation_, 0,
											 VK_WHOLE_SIZE) == VK_SUCCESS);
		const auto* pixels = static_cast<const Pixel*>(mapped_);
		check(pixels[4 * extent.width + 4], {64, 128, 191, 255});
		check(pixels[24 * extent.width + 24], {64, 128, 191, 255});
		const auto* inPassPixels = pixels + extent.width * extent.height;
		check(inPassPixels[4 * extent.width + 4], {32, 223, 64, 255});
		check(inPassPixels[24 * extent.width + 24], {32, 223, 64, 255});
	}
#endif
	void runResourceAdmission() {
		storage::StorageBinding binding{};
		binding.bind(storage_);
		ViewPortManager manager{};
		renderer::ViewportManagerAccess::initialize(manager, binding, context_, MainWindowId, 1,
													MissingVisualPolicy::UseFallbackTexture);
		struct ManagerCleanup {
			ViewPortManager& manager;
			VulkanContext& context;
			~ManagerCleanup() { renderer::ViewportManagerAccess::destroy(manager, context); }
		} managerCleanup{manager, context_};
		const std::array<ViewportTransform, 4> unsupportedTransforms{
			ViewportTransform{.xy = 0.25f}, ViewportTransform{.yx = 0.25f},
			ViewportTransform{.xx = -1}, ViewportTransform{.yy = -1}};
		for (const auto& transform : unsupportedTransforms) {
			const auto rejected =
				manager.create("unsupported-transform", {.view = {.worldToLogical = transform}});
			FLOWUI_CHECK(!rejected);
			FLOWUI_CHECK(rejected.error().code == ErrorCode::ViewportConfigurationInvalid);
			FLOWUI_CHECK(!FlowUi::test::requireValue(manager.contains("unsupported-transform")));
		}
        const auto invalidSelector = manager.create(ResourceKey{});
		FLOWUI_CHECK(!invalidSelector &&
					 invalidSelector.error().code == ErrorCode::InvalidResourceKey);
		constexpr ResourceKey commonKey{"common-a"};
		const auto wrongDomain = manager.create(commonKey.withDomain(ResourceDomain::Image));
		FLOWUI_CHECK(!wrongDomain && wrongDomain.error().code == ErrorCode::ResourceKindMismatch);
		const auto foreignWindow = manager.contains(commonKey.inWindow(MainWindowId + 1));
		FLOWUI_CHECK(!foreignWindow &&
					 foreignWindow.error().code == ErrorCode::ResourceWindowMismatch);
		FLOWUI_CHECK(manager.create(
            ResourceKey::fromName(std::string{"common-a"}), {},
			[value = std::make_unique<int>(7)](CommonViewportContext&) noexcept -> Status {
				return *value == 7 ? Status{}
								   : unexpectedError(makeError(ErrorCode::ViewportRecordingFailed,
															   ErrorSite::ViewportPrepare));
			}));
		auto* commonA = FlowUi::test::requireValue(manager.getViewPort("common-a"));
		FLOWUI_CHECK(commonA->hasPrepareCallback());
        FLOWUI_CHECK(commonA->getKey().value == commonKey.value);
		FLOWUI_CHECK(commonA->getKey().window == MainWindowId);
		FLOWUI_CHECK(commonA->getKey().domain == ResourceDomain::Viewport);
#if FLOW_UI_DEV_MODE
		FLOWUI_CHECK(commonA->getKey().debugName == "common-a");
#endif
		const auto previousMetrics = commonA->metrics();
		for (const auto& transform : unsupportedTransforms) {
			const auto rejected = commonA->setView({.worldToLogical = transform});
			FLOWUI_CHECK(!rejected);
			FLOWUI_CHECK(rejected.error().code == ErrorCode::ViewportConfigurationInvalid);
			FLOWUI_CHECK(commonA->metrics().revision == previousMetrics.revision);
		}
		FLOWUI_CHECK(commonA->setView({.worldToLogical = {.xx = 2, .yy = 2, .tx = 3}}));
		FLOWUI_CHECK(commonA->metrics().view.worldToLogical.xx == 2);
		FLOWUI_CHECK(commonA->setView({}));
		const auto oldSource = commonA->imageSource();
		FLOWUI_CHECK(manager.create("common-b", {.inputs = {std::span(&oldSource, 1)}},
									[](CommonViewportContext&) noexcept -> Status { return {}; }));
		auto* commonB = FlowUi::test::requireValue(manager.getViewPort("common-b"));
		const auto secondSource = commonB->imageSource();
		const auto undeclaredTexture = commonB->textureRef();
		FLOWUI_CHECK(commonA->setPrepareCallback(
			[undeclaredTexture](CommonViewportContext& context) noexcept -> Status {
				static_cast<void>(context.resources().useTexture(undeclaredTexture));
				return {};
			}));
		const auto undeclaredTicket =
			FlowUi::test::requireValue(manager.requestProduction(oldSource, extent));
		const auto rejectedFrame =
			storage_.beginJob(MainWindowId, {.frameSlot = 0, .frameNumber = 1});
		Clay_RenderCommandArray noUi{};
		renderer::ViewportManagerAccess::prepareTargets(manager, noUi, 1, 1);
		bool undeclaredRejected = false;
		try {
			const detail::manager_storage::FontFrameView fonts{};
			ImageManager images{};
			static_cast<void>(prepareCommon(manager, rejectedFrame, fonts, images, nullptr));
		} catch (const FlowUiException& failure) {
			undeclaredRejected = failure.error().code == ErrorCode::ViewportConfigurationInvalid;
		}
		FLOWUI_CHECK(undeclaredRejected);
		renderer::ViewportManagerAccess::cancel(manager, rejectedFrame.epoch);
		storage_.cancelFrame(rejectedFrame);
		FLOWUI_CHECK(manager.releaseProduction(undeclaredTicket));
		FLOWUI_CHECK(!commonA->setInputs({std::span(&secondSource, 1)}));
		FLOWUI_CHECK(!commonA->setInputs({std::span(&oldSource, 1)}));
		auto foreign = oldSource;
		++foreign.storageDomainIdentity;
		FLOWUI_CHECK(!commonB->setInputs({std::span(&foreign, 1)}));
		FLOWUI_CHECK(commonB->setInputs({}));
		FLOWUI_CHECK(commonA->setInputs({std::span(&secondSource, 1)}));
		FLOWUI_CHECK(!commonB->setInputs({std::span(&oldSource, 1)}));
		FLOWUI_CHECK(commonA->clearPrepareCallback());
		FLOWUI_CHECK(!commonA->hasPrepareCallback());
		FLOWUI_CHECK(manager.remove("common-a"));
		FLOWUI_CHECK(manager.create("common-a"));
		commonA = FlowUi::test::requireValue(manager.getViewPort("common-a"));
		FLOWUI_CHECK(commonA->imageSource().producer.index == oldSource.producer.index);
		FLOWUI_CHECK(commonA->imageSource().producer.generation != oldSource.producer.generation);
		FLOWUI_CHECK(!manager.requestProduction(oldSource, extent));
		const auto canceled =
			FlowUi::test::requireValue(manager.requestProduction(commonA->imageSource(), extent));
		FLOWUI_CHECK(manager.cancelProduction(canceled));
		FLOWUI_CHECK(FlowUi::test::requireValue(manager.pollProduction(canceled)).state ==
					 ViewportProductionState::Canceled);
		FLOWUI_CHECK(manager.releaseProduction(canceled));
		FLOWUI_CHECK(manager.remove("common-b"));
		FLOWUI_CHECK(manager.remove("common-a"));
#if FLOW_UI_DEV_MODE
		struct UnknownPrivateCost {
			std::unique_ptr<int> object;
		};
		const auto unknown = FlowUi::test::requireValue(storage_.adoptNativeGroup(
			UnknownPrivateCost{std::make_unique<int>(7)}, {}, MainWindowId,
			storage_.intern("viewport.unknown.native.cost")));
		devSystems::tooling::DevCatalogues catalogues{};
		catalogues.bindManagers(&binding, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
		const auto observations = catalogues.queryNativeGroups();
		const auto unknownCost =
			std::find_if(observations.begin(), observations.end(), [](const auto& entry) noexcept {
				return entry.debugName == "viewport.unknown.native.cost";
			});
		FLOWUI_CHECK(unknownCost != observations.end());
		FLOWUI_CHECK(unknownCost->costAccuracy ==
					 devSystems::tooling::DevNativeCostAccuracy::Unavailable);
		FLOWUI_CHECK(!catalogues.queryFailed(devSystems::tooling::DevCatalogueQuery::NativeGroups));
		storage_.releaseNativeGroup(unknown);
		storage_.collect();
#endif
#if FLOWUI_VIEWPORT_INTEROP
		auto image = FlowUi::test::requireValue(
			fixture_.resourceOps().createImage({.width = 32,
												.height = 32,
												.format = storage::PixelFormat::Rgba8Unorm,
												.usage = storage::ImageUsage::TransferSource |
														 storage::ImageUsage::TransferDestination,
												.memory = storage::MemoryPreference::DeviceLocal,
												.access = storage::AccessMode::GpuWrite}));
		IntermediateGroup candidate{};
		candidate.nativeImage = fixture_.resourceOps().imageHandle(image);
		candidate.image = std::move(image);
		candidate.allocatedBytes =
			fixture_.resourceOps().allocationFacts(candidate.image).allocatedBytes;
		candidate.domain = fixture_.resourceOps().domainIdentity();
		candidate.epoch = fixture_.resourceOps().deviceEpoch();
		const auto owner = FlowUi::test::requireValue(
			storage_.adoptNativeGroup(std::move(candidate), {}, MainWindowId));
		struct OwnerCleanup {
			storage::FlowStorageSystem& storage;
			NativeObjectGroupHandle<IntermediateGroup> handle;
			~OwnerCleanup() {
				storage.releaseNativeGroup(handle);
				storage.collect();
			}
		} ownerCleanup{storage_, owner};
		const auto* group = storage_.nativeGroup(owner);
		FLOWUI_CHECK(group);

		const VulkanNativeResourceAccess write{
			.owner = storage::useOf(owner),
			.image = group->nativeImage,
			.subresources = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
			.initialState = {VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_IMAGE_LAYOUT_UNDEFINED},
			.recordingState = {VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
							   VK_IMAGE_LAYOUT_GENERAL},
			.finalState = {VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
						   VK_IMAGE_LAYOUT_GENERAL},
			.kind = VulkanNativeResourceKind::Image,
			.mode = VulkanNativeAccessMode::Write};
		auto next = write;
		next.initialState = write.finalState;
		const auto callback = [](const ViewPortRenderContext&) noexcept -> Status { return {}; };
		FLOWUI_CHECK(FlowUi::vulkan::createLegacyNativeViewport(manager,
			ResourceKey{"writer"}, {.resourceAccesses = std::span(&write, 1)}, callback));
		FLOWUI_CHECK(FlowUi::vulkan::createLegacyNativeViewport(manager,
			ResourceKey{"unordered"}, {.resourceAccesses = std::span(&next, 1)}, callback));
		auto* registry = renderer::ViewportManagerAccess::registry(manager);
		const auto frame = storage_.beginJob(MainWindowId, {.frameSlot = 0, .frameNumber = 2});
		registry->prepareNativeInputs(registry->records.at(ResourceKey{"writer"}.value), frame);
		bool rejected = false;
		try {
			registry->prepareNativeInputs(registry->records.at(ResourceKey{"unordered"}.value),
										  frame);
		} catch (const FlowUiException& failure) {
			rejected = failure.error().code == ErrorCode::ViewportConfigurationInvalid;
		}
		FLOWUI_CHECK(rejected);
		renderer::ViewportManagerAccess::cancel(manager, frame.epoch);
		storage_.cancelFrame(frame);
		FLOWUI_CHECK(manager.remove("unordered"));
		const auto* writer = FlowUi::test::requireValue(manager.getViewPort("writer"));
		const auto input = writer->imageSource();
		FLOWUI_CHECK(FlowUi::vulkan::createLegacyNativeViewport(manager,
			ResourceKey{"ordered"},
			{.common = {.inputs = {std::span(&input, 1)}}, .resourceAccesses = std::span(&next, 1)},
			callback));
		const auto secondFrame =
			storage_.beginJob(MainWindowId, {.frameSlot = 0, .frameNumber = 3});
		registry->prepareNativeInputs(registry->records.at(ResourceKey{"writer"}.value),
									  secondFrame);
		registry->prepareNativeInputs(registry->records.at(ResourceKey{"ordered"}.value),
									  secondFrame);
		renderer::ViewportManagerAccess::cancel(manager, secondFrame.epoch);
		storage_.cancelFrame(secondFrame);
#endif
	}
#if FLOWUI_VIEWPORT_INTEROP
	void runExternalImageLease() {
		auto& observation = externalObservation_;
		auto& operations = fixture_.resourceOps();
		const storage::ImageDesc description{.width = 32,
											 .height = 32,
											 .format = storage::PixelFormat::Rgba8Unorm,
											 .usage = storage::ImageUsage::Sampled |
													  storage::ImageUsage::TransferSource |
													  storage::ImageUsage::TransferDestination,
											 .memory = storage::MemoryPreference::DeviceLocal,
											 .access = storage::AccessMode::GpuWrite};
		auto image = FlowUi::test::requireValue(operations.createImage(description));
		auto view = FlowUi::test::requireValue(operations.createImageView(
			image, description, {.format = storage::PixelFormat::Rgba8Unorm}));
		const auto nativeImage = operations.imageHandle(image);
		const auto nativeView = operations.nativeView(view);
		VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
		FLOWUI_CHECK(vkBeginCommandBuffer(commands_, &begin) == VK_SUCCESS);
		barrier(nativeImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
				VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT);
		const VkImageSubresourceRange subresource{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		const VkClearColorValue color{{.2f, .3f, .4f, 1}};
		vkCmdClearColorImage(commands_, nativeImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color,
							 1, &subresource);
		barrier(nativeImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
				VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT);
		FLOWUI_CHECK(vkEndCommandBuffer(commands_) == VK_SUCCESS);
		VkSubmitInfo externalInitialization{VK_STRUCTURE_TYPE_SUBMIT_INFO};
		externalInitialization.commandBufferCount = 1;
		externalInitialization.pCommandBuffers = &commands_;
		FLOWUI_CHECK(vkQueueSubmit(context_.graphicsQ, 1, &externalInitialization, fence_) ==
					 VK_SUCCESS);
		FLOWUI_CHECK(vkWaitForFences(context_.device, 1, &fence_, VK_TRUE, UINT64_MAX) ==
					 VK_SUCCESS);
		FLOWUI_CHECK(vkResetFences(context_.device, 1, &fence_) == VK_SUCCESS);
		FLOWUI_CHECK(vkResetCommandPool(context_.device, pool_, 0) == VK_SUCCESS);
		const VulkanExternalImageState boundary{
			VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT,
			VK_ACCESS_TRANSFER_READ_BIT, context_.graphicsQFamily};
		const VulkanExternalImageDescription importedDescription{
			.image = nativeImage,
			.view = nativeView,
			.device = context_.device,
			.extent = extent,
			.format = VK_FORMAT_R8G8B8A8_UNORM,
			.state = boundary,
			.graphicsDomainIdentity = operations.domainIdentity(),
			.deviceEpoch = operations.deviceEpoch()};
		const ViewPortVulkanInterop roots{.device = context_.device,
										  .graphicsQueueFamily = context_.graphicsQFamily,
										  .graphicsDomainIdentity = operations.domainIdentity(),
										  .deviceEpoch = operations.deviceEpoch()};
		const auto frame = storage_.beginJob(MainWindowId, {.frameSlot = 0, .frameNumber = 1});
		auto resources = renderer::NativeResourceAccessFactory::create(storage_, frame);
		auto authority = std::make_unique<ExternalLease>(std::move(image), std::move(view),
														 importedDescription, observation);
		auto imported =
			FlowUi::test::requireValue(importVulkanImage(resources, roots, std::move(authority)));
		FLOWUI_CHECK(resources.group(imported.handle()));
		const auto lease = storage_.sealJob(frame);
		auto reservation = FlowUi::test::requireValue(storage_.reserveSubmission(lease));
		const auto receipt = reservation.submission();
		FLOWUI_CHECK(imported.reset());
		FLOWUI_CHECK(observation.releases == 0 && observation.destructions == 0);
		FLOWUI_CHECK(vkBeginCommandBuffer(commands_, &begin) == VK_SUCCESS);
		VkBufferImageCopy copy{};
		copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		copy.imageExtent = {32, 32, 1};
		vkCmdCopyImageToBuffer(commands_, nativeImage, boundary.layout, readback_, 1, &copy);
		VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
		host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
		vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
							 0, 1, &host, 0, nullptr, 0, nullptr);
		FLOWUI_CHECK(vkEndCommandBuffer(commands_) == VK_SUCCESS);
		VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
		submit.commandBufferCount = 1;
		submit.pCommandBuffers = &commands_;
		FLOWUI_CHECK(vkQueueSubmit(context_.graphicsQ, 1, &submit, fence_) == VK_SUCCESS);
		FLOWUI_CHECK(storage_.commitSubmission(std::move(reservation), receipt));
		FLOWUI_CHECK(observation.releases == 0);
		FLOWUI_CHECK(vkWaitForFences(context_.device, 1, &fence_, VK_TRUE, UINT64_MAX) ==
					 VK_SUCCESS);
		storage_.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
		storage_.collect();
		FLOWUI_CHECK(observation.releases == 1 && observation.destructions == 1 &&
					 observation.returned == boundary);
		FLOWUI_CHECK(vmaInvalidateAllocation(context_.allocator, readbackAllocation_, 0,
											 VK_WHOLE_SIZE) == VK_SUCCESS);
		check(static_cast<const Pixel*>(mapped_)[4 * extent.width + 4], {51, 77, 102, 255});
	}

	void runNativeState(VulkanViewportMode mode, bool preserveSlots,
						bool failResizedAttempt = false, bool freezeSnapshot = false) {
		storage::StorageBinding binding{};
		binding.bind(storage_);
		ViewPortManager manager{};
		renderer::ViewportManagerAccess::initialize(manager, binding, context_, MainWindowId,
													frameCount_,
													MissingVisualPolicy::UseFallbackTexture);
		struct Cleanup {
			ViewPortManager& manager;
			VulkanContext& context;
			~Cleanup() { renderer::ViewportManagerAccess::destroy(manager, context); }
		} cleanup{manager, context_};
		bool reject = !preserveSlots && !failResizedAttempt;
		uint32_t callbackCount = 0, submittedCount = 0;
		std::array<float, 4> drawColor{1, 0, 0, 1};
		const VulkanViewportCreateInfo info{
			.common = {.pixelExtent = failResizedAttempt ? PixelExtent{} : extent,
					   .sizingPolicy = failResizedAttempt ? ViewportSizingPolicy::FollowLargestUiUse
														  : ViewportSizingPolicy::FixedPixels,
					   .clearEveryFrame = !preserveSlots},
			.mode = mode,
			.outputUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
						   VK_IMAGE_USAGE_TRANSFER_DST_BIT};
		const auto failure = []() noexcept {
			return makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord);
		};
		const auto recordRed = [&](const ViewPortRenderContext& context) noexcept {
			++callbackCount;
			VkClearAttachment attachment{};
			attachment.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			std::copy(drawColor.begin(), drawColor.end(), attachment.clearValue.color.float32);
			const VkClearRect rectangle{
				.rect = {.extent = context.extent}, .baseArrayLayer = 0, .layerCount = 1};
			vkCmdClearAttachments(context.commandBuffer, 1, &attachment, 1, &rectangle);
		};
		if (mode == VulkanViewportMode::InPass) {
			FLOWUI_CHECK(FlowUi::vulkan::createLegacyNativeViewport(manager,
				ResourceKey{"native-state"}, info,
				[&](const ViewPortRenderContext& context) noexcept -> Status {
					if (preserveSlots && !freezeSnapshot && callbackCount != 0)
						return {};
					recordRed(context);
					return reject ? Status(unexpectedError(failure())) : Status{};
				}));
		} else {
			FLOWUI_CHECK(FlowUi::vulkan::createLegacyNativeViewport(manager,
				ResourceKey{"native-state"}, info,
				[&](VulkanSeparatePassContext& context) noexcept
					-> Result<VulkanViewportPassResult> {
					++callbackCount;
					VkImageMemoryBarrier dependency{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
					dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
					dependency.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
					dependency.oldLayout = context.initialLayout;
					dependency.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
					dependency.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
					dependency.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
					dependency.image = context.outputImage;
					dependency.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
					vkCmdPipelineBarrier(
						context.commandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
						VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &dependency);
					const VkClearColorValue red{{1, 0, 0, 1}};
					vkCmdClearColorImage(context.commandBuffer, context.outputImage,
										 dependency.newLayout, &red, 1,
										 &dependency.subresourceRange);
					if (reject)
						return unexpectedError(failure());
					return VulkanViewportPassResult{.finalLayout =
														VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
													.finalStages = VK_PIPELINE_STAGE_TRANSFER_BIT,
													.finalAccess = VK_ACCESS_TRANSFER_WRITE_BIT};
				}));
		}
		auto* viewport = FlowUi::test::requireValue(manager.getViewPort("native-state"));
		auto* registry = renderer::ViewportManagerAccess::registry(manager);
		const auto firstCommands =
			registry->records.at(ResourceKey{"native-state"}.value).active.commands[0].group;
		const auto secondCommands =
			registry->records.at(ResourceKey{"native-state"}.value)
										.active.commands[preserveSlots ? 1 : 0]
										.group;
		if (preserveSlots)
			FLOWUI_CHECK(firstCommands != secondCommands);
		ViewportProductionTicket ticket{};
		TextureHandle frozen{};
		storage::ImageHandle frozenImage{};
		VkImage frozenNativeImage = VK_NULL_HANDLE;
		uint64_t frozenGeneration = 0;
		FLOWUI_CHECK(!freezeSnapshot || (preserveSlots && mode == VulkanViewportMode::InPass));
		const uint32_t attempts =
			preserveSlots ? (freezeSnapshot ? 5 : 4) : (failResizedAttempt ? 3 : 2);
		for (uint32_t attempt = 0; attempt < attempts; ++attempt) {
			const uint32_t slot = preserveSlots ? attempt % 2 : 0;
			if (freezeSnapshot && attempt == 4) {
				drawColor = {0, 1, 0, 1};
			}
			if (failResizedAttempt && attempt == 1)
				reject = true;
			if (!ticket)
				ticket = FlowUi::test::requireValue(manager.requestProduction(
					viewport->imageSource(),
					failResizedAttempt && attempt != 0 ? PixelExtent{64, 64} : extent));
			renderer::ViewportManagerAccess::beginFrame(manager, context_, slot);
			const auto previousMetrics = viewport->metrics();
			const auto previousTexture = viewport->textureRef().handle;
			const auto previousImage =
				registry->records.at(ResourceKey{"native-state"}.value).active.images[slot];
			const auto frame =
				storage_.beginJob(MainWindowId, {.frameSlot = slot, .frameNumber = attempt + 1});
			Clay_RenderCommandArray noUi{};
			renderer::ViewportManagerAccess::prepareTargets(manager, noUi, 1, 1);
			const detail::manager_storage::FontFrameView fonts{};
			ImageManager images{};
			static_cast<void>(prepareCommon(manager, frame, fonts, images, nullptr));
			if (frozen) {
				const std::array uses{storage::useOf(frozen)};
				storage_.trackUses(frame, uses);
			}
			const auto lease = storage_.sealJob(frame);
			auto reservation = FlowUi::test::requireValue(storage_.reserveSubmission(lease));
			const auto receipt = reservation.submission();
			FLOWUI_CHECK(vkResetCommandPool(context_.device, pool_, 0) == VK_SUCCESS);
			FLOWUI_CHECK(vkResetFences(context_.device, 1, &fence_) == VK_SUCCESS);
			VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
			FLOWUI_CHECK(vkBeginCommandBuffer(commands_, &begin) == VK_SUCCESS);
			bool recordingFailed = false;
			try {
				renderer::ViewportManagerAccess::record(manager, context_, commands_, slot
#if FLOW_UI_DEV_MODE
														,
														nullptr, nullptr
#endif
				);
			} catch (const FlowUiException& error) {
				recordingFailed = error.error().code == ErrorCode::ViewportRecordingFailed;
			}
			if (reject) {
				FLOWUI_CHECK(recordingFailed && submittedCount == (failResizedAttempt ? 1 : 0));
				FLOWUI_CHECK(vkEndCommandBuffer(commands_) == VK_SUCCESS);
				FLOWUI_CHECK(storage_.abortSubmission(std::move(reservation)));
				renderer::ViewportManagerAccess::cancel(manager, frame.epoch);
				storage_.cancelFrame(frame);
				const auto& unchanged =
					registry->records.at(ResourceKey{"native-state"}.value).active.images[slot];
				FLOWUI_CHECK(unchanged.nativeImage == previousImage.nativeImage &&
							 unchanged.initialized == previousImage.initialized &&
							 unchanged.layout == previousImage.layout &&
							 unchanged.contentRevision == previousImage.contentRevision &&
							 viewport->metrics().targetGeneration ==
								 previousMetrics.targetGeneration &&
							 viewport->getSize().width == previousMetrics.pixelExtent.width &&
							 viewport->getSize().height == previousMetrics.pixelExtent.height &&
							 viewport->textureRef().handle == previousTexture);
				FLOWUI_CHECK(FlowUi::test::requireValue(manager.pollProduction(ticket)).state ==
							 ViewportProductionState::Pending);
				reject = false;
				continue;
			}
			FLOWUI_CHECK(!recordingFailed);
			auto& output =
				registry->records.at(ResourceKey{"native-state"}.value).active.images[slot];
			barrier(output.nativeImage, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
					VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_READ_BIT,
					VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
					VK_PIPELINE_STAGE_TRANSFER_BIT);
			VkBufferImageCopy copy{};
			copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
			copy.imageExtent = {32, 32, 1};
			vkCmdCopyImageToBuffer(commands_, output.nativeImage,
								   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_, 1, &copy);
			barrier(output.nativeImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
					VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT,
					VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
					VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
			if (frozen) {
				barrier(frozenNativeImage, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
						VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_READ_BIT,
						VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
						VK_PIPELINE_STAGE_TRANSFER_BIT);
				copy.bufferOffset = extent.width * extent.height * sizeof(Pixel);
				vkCmdCopyImageToBuffer(commands_, frozenNativeImage,
									   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_, 1, &copy);
				barrier(frozenNativeImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
						VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT,
						VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
						VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
			}
			VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
			host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
			vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT,
								 VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, nullptr, 0, nullptr);
			FLOWUI_CHECK(vkEndCommandBuffer(commands_) == VK_SUCCESS);
			VkSubmitInfo submission{VK_STRUCTURE_TYPE_SUBMIT_INFO};
			submission.commandBufferCount = 1;
			submission.pCommandBuffers = &commands_;
			const auto nativeResult = vkQueueSubmit(context_.graphicsQ, 1, &submission, fence_);
			if (nativeResult != VK_SUCCESS)
				storage_.quarantineSubmission(std::move(reservation));
			FLOWUI_CHECK(nativeResult == VK_SUCCESS);
			++submittedCount;
			FLOWUI_CHECK(storage_.commitSubmission(std::move(reservation), receipt));
			{
				struct RejectCommitAllocations {
					RejectCommitAllocations() noexcept {
						viewportAllocationProbe::rejectAllocations = true;
					}
					~RejectCommitAllocations() noexcept {
						viewportAllocationProbe::rejectAllocations = false;
					}
				} allocationGuard;
				renderer::ViewportManagerAccess::commit(manager, frame.epoch);
			}
			renderer::ViewportManagerAccess::commitProduction(manager, frame.epoch, receipt);
			const auto observed = FlowUi::test::requireValue(manager.pollProduction(ticket));
			FLOWUI_CHECK(observed.contentRevision == submittedCount);
			if (freezeSnapshot && attempt >= 2)
				FLOWUI_CHECK(viewport->metrics().targetGeneration != frozenGeneration &&
							 output.nativeImage != frozenNativeImage);
			FLOWUI_CHECK(vkWaitForFences(context_.device, 1, &fence_, VK_TRUE, UINT64_MAX) ==
						 VK_SUCCESS);
			storage_.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
			storage_.collect();
			FLOWUI_CHECK(vmaInvalidateAllocation(context_.allocator, readbackAllocation_, 0,
												 VK_WHOLE_SIZE) == VK_SUCCESS);
			check(static_cast<const Pixel*>(mapped_)[16 * extent.width + 16],
				  freezeSnapshot && attempt == 4				  ? Pixel{0, 255, 0, 255}
				  : preserveSlots && !freezeSnapshot && slot == 1 ? Pixel{0, 0, 0, 0}
																  : Pixel{255, 0, 0, 255});
			if (frozen)
				check(static_cast<const Pixel*>(
						  mapped_)[extent.width * extent.height + 16 * extent.width + 16],
					  {255, 0, 0, 255});
			FLOWUI_CHECK(FlowUi::test::requireValue(manager.pollProduction(ticket)).state ==
						 ViewportProductionState::Completed);
			FLOWUI_CHECK(manager.releaseProduction(ticket));
			ticket = {};
			if (freezeSnapshot && attempt == 0) {
				frozen = FlowUi::test::requireValue(
					storage_.snapshotTexture(viewport->textureRef().handle));
				frozenImage = output.image;
				frozenNativeImage = output.nativeImage;
				frozenGeneration = viewport->metrics().targetGeneration;
				FLOWUI_CHECK(storage_.imageSnapshotPinned(frozenImage));
			}
		}
		FLOWUI_CHECK(callbackCount == (freezeSnapshot  ? 5
									   : preserveSlots ? 1
													   : (failResizedAttempt ? 3 : 2)));
		FLOWUI_CHECK(submittedCount ==
					 (preserveSlots ? (freezeSnapshot ? 5 : 4) : (failResizedAttempt ? 2 : 1)));
		if (frozen) {
			storage_.releaseAnonymousTexture(frozen);
			FLOWUI_CHECK(storage_.imageSnapshotPinned(frozenImage));
		}
		FLOWUI_CHECK(manager.remove("native-state"));
		renderer::ViewportManagerAccess::beginFrame(manager, context_, 0);
		storage_.collect();
		if (freezeSnapshot)
			FLOWUI_CHECK(!storage_.imageSnapshotPinned(frozenImage));
		FLOWUI_CHECK(!storage_.nativeGroupRegistrationAlive(storage::useOf(firstCommands)));
		FLOWUI_CHECK(!storage_.nativeGroupRegistrationAlive(storage::useOf(secondCommands)));
	}
#endif
	void runCommonGlyphClipTransform() {
		const auto atlas = storage_.createImage(
			{.width = 4,
			 .height = 4,
			 .layers = 1,
			 .format = storage::PixelFormat::Rgba8Unorm,
			 .type = storage::ImageType::Image2DArray,
			 .usage = storage::ImageUsage::Sampled | storage::ImageUsage::TransferDestination,
			 .sharing = storage::ResourceSharing::AppShared});
		const auto atlasView =
			storage_.createImageView(atlas, {.type = storage::ImageType::Image2DArray,
											 .format = storage::PixelFormat::Rgba8Unorm,
											 .arrayLayerCount = 1});
		std::array<std::byte, 64> atlasPixels{};
		atlasPixels.fill(std::byte{255});
		const auto blob =
			storage_.createBlob(atlasPixels, storage_.intern("common.placement.atlas"));
		const auto upload = storage_.enqueueUpload({.byteCount = atlasPixels.size(),
													.imageRegion = {.width = 4, .height = 4},
													.source = blob,
													.destinationImage = atlas,
													.releaseSourceWhenComplete = true});
		FLOWUI_CHECK(upload);
		storage_.flushUploads();
		std::deque<Font::FontFaceData> faces;
		auto& face = faces.emplace_back();
		face.id = 9;
		face.faceGeneration = 42;
		face.metricsRevision = 7;
		face.atlasWidth = face.atlasHeight = face.sourceAtlasWidth = face.sourceAtlasHeight = 4;
		auto& variant = face.variants.emplace_back();
		variant.distanceRange = 4;
		variant.fontSizePx = 8;
		variant.emSize = 1;
		variant.glyphs.emplace_back(
			Font::GlyphData{.codepoint = 65, .imageRight = 4, .imageTop = 4, .advanceX = 1000});
		const auto atlasTexture = storage_.createAnonymousTexture({.imageView = atlasView,
																   .sampler = nearestSampler_,
																   .sourceWidth = 4,
																   .sourceHeight = 4});
		const detail::manager_storage::FontFrameView fonts{.fonts = &faces,
														   .fontCount = 1,
														   .atlas = {.width = 4,
																	 .height = 4,
																	 .layersUsed = 1,
																	 .layersCapacity = 1,
																	 .bindingRevision = 1},
														   .atlasImage = atlas,
														   .atlasView = atlasView,
														   .atlasSampler = nearestSampler_,
														   .atlasTexture = atlasTexture,
														   .publicationRevision = 17};
		const ManagedGlyphReference glyph{
			.metricsRevision = 7, .faceGeneration = 42, .catalogueIndex = 0, .face = 9};
		const std::array<PositionedGlyph, 2> placements{
			PositionedGlyph{.glyph = glyph, .bounds = {0, 0, 3, 5}},
			PositionedGlyph{.glyph = glyph, .bounds = {0, 8, 3, 5}}};
		storage::StorageBinding binding{};
		binding.bind(storage_);
		ViewPortManager manager{};
		renderer::ViewportManagerAccess::initialize(manager, binding, context_, MainWindowId, 1,
													MissingVisualPolicy::UseFallbackTexture);
		struct Cleanup {
			ViewPortManager& manager;
			VulkanContext& context;
			~Cleanup() { renderer::ViewportManagerAccess::destroy(manager, context); }
		} cleanup{manager, context_};
		FLOWUI_CHECK(manager.create(
			"common-placement",
			{.view = {.worldToLogical = {.tx = 0.25f, .ty = 0.25f}},
			 .logicalExtent = {32, 32},
			 .pixelExtent = extent,
			 .sizingPolicy = ViewportSizingPolicy::FixedPixels},
			[placements](CommonViewportContext& context) noexcept -> Status {
				const auto glyphs = context.resources().useGlyphRun(
					{.glyphs = placements, .colorRgba8 = 0xff00ff00u});
				if (!glyphs)
					return unexpectedError(glyphs.error());
				const std::array<ViewportCommand, 11> commands{
					ViewportPushTransform{{.xx = 1, .yy = 1, .tx = 4, .ty = 4}},
					ViewportRectangle{.bounds = {0, 0, 12, 10},
									  .cornerRadii = {4, 4, 4, 4},
									  .colorRgba8 = 0xff0000ffu},
					ViewportPopTransform{},
					ViewportPushTransform{{.xx = 1, .yy = 1, .tx = 24, .ty = 1}},
					*glyphs,
					ViewportPopTransform{},
					ViewportPushClip{{-2.75f, 18.25f, 12.25f, 10.5f}},
					ViewportPushClip{{3.25f, 20.25f, 4.5f, 6.5f}},
					ViewportRectangle{.bounds = {-10, -10, 64, 64}, .colorRgba8 = 0xffffffffu},
					ViewportPopClip{},
					ViewportPopClip{}};
				return context.draw(commands);
			}));
		const auto* viewport = FlowUi::test::requireValue(manager.getViewPort("common-placement"));
		const auto ticket =
			FlowUi::test::requireValue(manager.requestProduction(viewport->imageSource(), extent));
		renderer::ViewportManagerAccess::beginFrame(manager, context_, 0);
		const auto frame = storage_.beginJob(MainWindowId, {.frameSlot = 0, .frameNumber = 1});
		Clay_RenderCommandArray noUi{};
		renderer::ViewportManagerAccess::prepareTargets(manager, noUi, 1, 1);
		ImageManager images{};
		static_cast<void>(prepareCommon(manager, frame, fonts, images, nullptr));
		const std::array atlasUses{storage::useOf(atlas), storage::useOf(atlasView),
								   storage::useOf(nearestSampler_)};
		storage_.trackUses(frame, atlasUses);
		renderer::ViewportManagerAccess::encodeCommon(manager, frame);
		const auto lease = storage_.sealJob(frame);
		auto reservation = FlowUi::test::requireValue(storage_.reserveSubmission(lease));
		const auto receipt = reservation.submission();
		VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
		FLOWUI_CHECK(vkBeginCommandBuffer(commands_, &begin) == VK_SUCCESS);
		renderer::ViewportManagerAccess::record(manager, context_, commands_, 0
#if FLOW_UI_DEV_MODE
												,
												nullptr, nullptr
#endif
		);
		auto* registry = renderer::ViewportManagerAccess::registry(manager);
		const auto output = registry->records.at(ResourceKey{"common-placement"}.value)
								.active.images[0]
								.nativeImage;
		barrier(output, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_READ_BIT,
				VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT);
		VkBufferImageCopy copy{};
		copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		copy.imageExtent = {32, 32, 1};
		vkCmdCopyImageToBuffer(commands_, output, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_,
							   1, &copy);
		barrier(output, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
				VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT,
				VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
				VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
		VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
		host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
		vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
							 0, 1, &host, 0, nullptr, 0, nullptr);
		FLOWUI_CHECK(vkEndCommandBuffer(commands_) == VK_SUCCESS);
		VkSubmitInfo submission{VK_STRUCTURE_TYPE_SUBMIT_INFO};
		submission.commandBufferCount = 1;
		submission.pCommandBuffers = &commands_;
		const auto result = vkQueueSubmit(context_.graphicsQ, 1, &submission, fence_);
		if (result != VK_SUCCESS)
			storage_.quarantineSubmission(std::move(reservation));
		FLOWUI_CHECK(result == VK_SUCCESS);
		FLOWUI_CHECK(storage_.commitSubmission(std::move(reservation), receipt));
		renderer::ViewportManagerAccess::commit(manager, frame.epoch);
		renderer::ViewportManagerAccess::commitProduction(manager, frame.epoch, receipt);
		FLOWUI_CHECK(vkWaitForFences(context_.device, 1, &fence_, VK_TRUE, UINT64_MAX) ==
					 VK_SUCCESS);
		storage_.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
		FLOWUI_CHECK(vmaInvalidateAllocation(context_.allocator, readbackAllocation_, 0,
											 VK_WHOLE_SIZE) == VK_SUCCESS);
		const auto* pixels = static_cast<const Pixel*>(mapped_);
		check(pixels[9 * extent.width + 12], {255, 0, 0, 255});
		check(pixels[4 * extent.width + 4], {0, 0, 0, 0});
		check(pixels[5 * extent.width + 18], {0, 0, 0, 0});
		check(pixels[3 * extent.width + 26], {0, 255, 0, 255});
		check(pixels[11 * extent.width + 26], {0, 255, 0, 255});
		check(pixels[7 * extent.width + 27], {0, 0, 0, 0});
		check(pixels[20 * extent.width + 3], {255, 255, 255, 255});
		check(pixels[26 * extent.width + 7], {255, 255, 255, 255});
		check(pixels[20 * extent.width + 2], {0, 0, 0, 0});
		check(pixels[26 * extent.width + 8], {0, 0, 0, 0});
		check(pixels[27 * extent.width + 7], {0, 0, 0, 0});
		FLOWUI_CHECK(manager.releaseProduction(ticket));
		FLOWUI_CHECK(manager.remove("common-placement"));
		storage_.collect();
		storage_.releaseAnonymousTexture(atlasTexture);
		storage_.releaseImageView(atlasView);
		storage_.releaseImage(atlas);
	}

	void runCommonResourceReadiness() {
		storage::StorageBinding binding{};
		binding.bind(storage_);
		ViewPortManager manager{};
		renderer::ViewportManagerAccess::initialize(manager, binding, context_, MainWindowId, 1,
													MissingVisualPolicy::UseFallbackTexture);
		struct Cleanup {
			ViewPortManager& manager;
			VulkanContext& context;
			~Cleanup() { renderer::ViewportManagerAccess::destroy(manager, context); }
		} cleanup{manager, context_};
		const auto image = storage_.createImage(
			{.width = 1,
			 .height = 1,
			 .format = storage::PixelFormat::Rgba8Unorm,
			 .usage = storage::ImageUsage::Sampled | storage::ImageUsage::TransferDestination,
			 .memory = storage::MemoryPreference::DeviceLocal,
			 .sharing = storage::ResourceSharing::WindowLocal,
			 .window = MainWindowId});
		const auto view =
			storage_.createImageView(image, {.format = storage::PixelFormat::Rgba8Unorm});
		const storage::ResourceKey key{.domain = storage::ResourceDomain::Image,
									   .name = storage_.intern("common.readiness.source"),
									   .window = MainWindowId};
		const auto texture = storage_.publishTexture(
			key,
			{.imageView = view, .sampler = nearestSampler_, .sourceWidth = 1, .sourceHeight = 1});
		const std::array<std::byte, 4> bytes{std::byte{255}, std::byte{}, std::byte{},
											 std::byte{255}};
		const auto blob = storage_.createBlob(bytes, key.name);
		const auto upload = storage_.enqueueUpload({.byteCount = bytes.size(),
													.imageRegion = {.width = 1, .height = 1},
													.source = blob,
													.destinationImage = image,
													.releaseSourceWhenComplete = true});
		FLOWUI_CHECK(upload);
		const TextureRef reference{.handle = texture,
								   .storageDomainIdentity = storage_.storageDomainIdentity()};
		ErrorCode observed = ErrorCode::None;
		FLOWUI_CHECK(manager.create(
			"common-readiness",
			{.pixelExtent = extent, .sizingPolicy = ViewportSizingPolicy::FixedPixels},
			[reference, &observed](CommonViewportContext& context) noexcept -> Status {
				const auto use = context.resources().useTexture(reference);
				observed = use ? ErrorCode::None : use.error().code;
				if (!use)
					return {};
				const std::array<ViewportCommand, 1> commands{
					ViewportImage{.image = *use, .bounds = {0, 0, 32, 32}}};
				return context.draw(commands);
			}));
		const auto* viewport = FlowUi::test::requireValue(manager.getViewPort("common-readiness"));
		const auto ticket =
			FlowUi::test::requireValue(manager.requestProduction(viewport->imageSource(), extent));
		const std::array expected{ErrorCode::FrameNotReady, ErrorCode::None,
								  ErrorCode::ResourceHandleInvalid};
		for (uint32_t attempt = 0; attempt < expected.size(); ++attempt) {
			renderer::ViewportManagerAccess::beginFrame(manager, context_, 0);
			const auto frame =
				storage_.beginJob(MainWindowId, {.frameSlot = 0, .frameNumber = attempt + 1});
			Clay_RenderCommandArray noUi{};
			renderer::ViewportManagerAccess::prepareTargets(manager, noUi, 1, 1);
			ErrorCode preparation = ErrorCode::None;
			try {
				const detail::manager_storage::FontFrameView fonts{};
				ImageManager images{};
				static_cast<void>(prepareCommon(manager, frame, fonts, images, nullptr));
			} catch (const FlowUiException& failure) {
				preparation = failure.error().code;
			}
			FLOWUI_CHECK(observed == expected[attempt] && preparation == expected[attempt]);
			renderer::ViewportManagerAccess::cancel(manager, frame.epoch);
			storage_.cancelFrame(frame);
			FLOWUI_CHECK(FlowUi::test::requireValue(manager.pollProduction(ticket)).state ==
						 ViewportProductionState::Pending);
			if (attempt == 0) {
				storage_.flushUploads();
				FLOWUI_CHECK(storage_.textureMetadata(texture).state ==
							 storage::ResourceState::Ready);
			} else if (attempt == 1) {
				FLOWUI_CHECK(storage_.removeTexture(key));
				storage_.collect();
			}
		}
		FLOWUI_CHECK(manager.releaseProduction(ticket));
		storage_.releaseImageView(view);
		storage_.releaseImage(image);
	}

#if FLOWUI_INCLUDE_ICON_MANAGER
	void runTypedIconReadiness() {
		using FlowUi::test::requireValue;
		storage::StorageBinding binding{};
		binding.bind(storage_);
		ViewPortManager manager{};
		IconManager icons{};
		struct Cleanup {
			ViewPortManager& manager;
			IconManager& icons;
			VulkanContext& context;
			~Cleanup() {
				renderer::ViewportManagerAccess::destroy(manager, context);
				detail::icon::IconManagerAccess::destroy(icons);
			}
		} cleanup{manager, icons, context_};
		renderer::ViewportManagerAccess::initialize(manager, binding, context_, MainWindowId, 1,
			MissingVisualPolicy::UseFallbackTexture);
		IconManagerConfig iconConfig{};
		iconConfig.atlasSize = 64;
		iconConfig.maxAtlasPages = 1;
		detail::icon::IconManagerAccess::initialize(icons, binding, iconConfig);
		constexpr auto icon = ResourceKey{"common.readiness.icon"}.withDomain(ResourceDomain::Icon);
		FLOWUI_CHECK(requireValue(icons.registerSvg(icon,
			R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="12" height="12"><rect width="12" height="12" fill="#ff0000"/></svg>)svg")));
		ImageManager images{};
		const detail::manager_storage::FontFrameView fonts{};
		ViewportImageUse priorUse{};
		bool replayPriorUse = false;
		ErrorCode observed = ErrorCode::None;
		size_t invocationCount = 0;
		auto callback = [&](ViewportContext& context, const std::monostate&) noexcept
			-> Result<std::span<const ViewportPrimitive>> {
			++invocationCount;
			if (!replayPriorUse) {
				const auto use = context.resources().useIcon(icon, {16, 16});
				observed = use ? ErrorCode::None : use.error().code;
				if (!use)
					return std::span<const ViewportPrimitive>{};
				priorUse = *use;
			}
			auto& output = context.buffer();
			const auto first = output.image({.image = priorUse, .placement = {
				.bounds = {0, 0, 16, 16}, .space = ViewportSpace::SurfacePixels}});
			if (!first)
				return unexpectedError(first.error());
			const auto second = output.image({.image = priorUse, .placement = {
				.bounds = {16, 0, 16, 16}, .space = ViewportSpace::SurfacePixels}});
			if (!second)
				return unexpectedError(second.error());
			return output.finish();
		};
		const auto viewport = requireValue(manager.registerCommon(
			CommonViewportDefinition<std::monostate, decltype(callback)>{
				.settings = {.fixedPixelExtent = extent, .sizingPolicy = ViewportSizingPolicy::FixedPixels},
				.key = "typed-icon-readiness", .render = std::move(callback)}));
		const auto ticket = requireValue(manager.requestProduction(viewport.imageSource(), extent));
		const std::array expected{ErrorCode::FrameNotReady, ErrorCode::None, ErrorCode::ResourceHandleInvalid};
		for (size_t attempt = 0; attempt < expected.size(); ++attempt) {
			detail::icon::IconManagerAccess::beginTick(icons);
			FLOWUI_CHECK(renderer::ViewportManagerAccess::selectOffscreenProduction(manager));
			renderer::ViewportManagerAccess::beginFrame(manager, context_, 0);
			const auto frame = storage_.beginJob(MainWindowId, {.frameSlot = 0, .frameNumber = attempt + 1});
			Clay_RenderCommandArray noUi{};
			renderer::ViewportManagerAccess::prepareTargets(manager, noUi, 1, 1, {}, frame.epoch);
			ErrorCode preparation = ErrorCode::None;
			std::span<const TextureHandle> declared{};
			try {
				declared = prepareCommon(manager, frame, fonts, images, &icons);
			} catch (const FlowUiException& failure) {
				preparation = failure.error().code;
			}
			FLOWUI_CHECK(invocationCount == attempt + 1 && preparation == expected[attempt]);
			if (attempt == 0)
				FLOWUI_CHECK(observed == ErrorCode::FrameNotReady && !priorUse);
			if (attempt == 1) {
				FLOWUI_CHECK(observed == ErrorCode::None && priorUse && declared.size() == 1 &&
					declared.front() == priorUse.texture().handle);
				const auto* registry = renderer::ViewportManagerAccess::registry(manager);
				FLOWUI_CHECK(registry->recordOrder.size() == 1);
				const auto& record = *registry->recordOrder.front();
				FLOWUI_CHECK(record.commonPacket);
				const auto packet = record.commonPacket->view();
				FLOWUI_CHECK(packet.primitives.size() == 2 && packet.resources.size() == 1 &&
					packet.resources.front().role == render::PacketResourceRole::ColorTexture);
				FLOWUI_CHECK(record.commonCompiler.resourceStats().inserts == 1 &&
					record.commonCompiler.resourceStats().reuseHits == 1);
			}
			if (attempt == 2)
				FLOWUI_CHECK(storage_.textureMetadata(priorUse.texture().handle).state == storage::ResourceState::Ready);
			renderer::ViewportManagerAccess::cancel(manager, frame.epoch);
			storage_.cancelFrame(frame);
			renderer::ViewportManagerAccess::finishOffscreenProduction(manager);
			FLOWUI_CHECK(requireValue(manager.pollProduction(ticket)).state == ViewportProductionState::Pending);
			if (attempt == 0)
				storage_.flushUploads();
			if (attempt == 1)
				replayPriorUse = true;
		}
		FLOWUI_CHECK(manager.releaseProduction(ticket));
		FLOWUI_CHECK(requireValue(icons.remove(icon)));
	}
#endif

	void runMultipleAtlasBindings(bool layered = false) {
		std::array<uint32_t, 6> validationIndices{};
		std::array<storage::ImageHandle, 3> images{};
		std::array<storage::ImageViewHandle, 3> views{};
		std::array<TextureHandle, 3> textures{};
		for (size_t resourceIndex = 0u; resourceIndex < images.size(); ++resourceIndex) {
			const bool atlas = resourceIndex < 2u;
			const uint32_t layers = resourceIndex == 0u ? 2u : 1u;
			images[resourceIndex] = storage_.createImage(
				{.width = 4,
				 .height = 4,
				 .layers = layers,
				 .format = storage::PixelFormat::Rgba8Unorm,
				 .type = atlas ? storage::ImageType::Image2DArray : storage::ImageType::Image2D,
				 .usage = storage::ImageUsage::Sampled | storage::ImageUsage::TransferDestination,
				 .sharing = storage::ResourceSharing::AppShared});
			views[resourceIndex] = storage_.createImageView(
				images[resourceIndex],
				{.type = atlas ? storage::ImageType::Image2DArray : storage::ImageType::Image2D,
				 .format = storage::PixelFormat::Rgba8Unorm,
				 .arrayLayerCount = layers});
			textures[resourceIndex] =
				storage_.createAnonymousTexture({.imageView = views[resourceIndex],
												 .sampler = nearestSampler_,
												 .sourceWidth = 4,
												 .sourceHeight = 4});
			std::array<std::byte, 128> bytes{};
			for (size_t pixelIndex = 0u; pixelIndex < 16u * layers; ++pixelIndex) {
				const uint8_t distance = resourceIndex == 0u && pixelIndex < 16u ? 255u : 0u;
				bytes[pixelIndex * 4u] = std::byte{distance};
				bytes[pixelIndex * 4u + 1u] = std::byte{distance};
				bytes[pixelIndex * 4u + 2u] =
					std::byte{resourceIndex == 2u ? uint8_t{255u} : distance};
				bytes[pixelIndex * 4u + 3u] = std::byte{255u};
			}
			const auto blob = storage_.createBlob(std::span(bytes).first(64u * layers),
												  storage_.intern("revision3.contrasting.atlas"));
			FLOWUI_CHECK(storage_.enqueueUpload(
				{.byteCount = 64u * layers,
				 .imageRegion = {.width = 4, .height = 4, .layerCount = layers},
				 .source = blob,
				 .destinationImage = images[resourceIndex],
				 .releaseSourceWhenComplete = true}));
		}
		storage_.flushUploads();
		std::array<std::byte, 64> replacementBytes{};
		const auto replacementBlob = storage_.createBlob(
			replacementBytes, storage_.intern("revision3.ordered.atlas.upload"));
		const auto replacementUpload =
			storage_.enqueueUpload({.byteCount = replacementBytes.size(),
									.imageRegion = {.width = 4u, .height = 4u},
									.source = replacementBlob,
									.destinationImage = images[1],
									.releaseSourceWhenComplete = true});
		auto frame = storage_.beginFrame(MainWindowId, {.frameSlot = 0u, .frameNumber = 1u});
		const std::array<render::PacketResource, 3> resources{
			{{textures[0], 2u, render::PacketResourceRole::GlyphDistanceFieldAtlas},
			 {textures[1], 1u, render::PacketResourceRole::GlyphDistanceFieldAtlas},
			 {textures[2], 1u, render::PacketResourceRole::ColorTexture}}};
		std::array<render::RenderPrimitive, 8> primitives{};
		for (size_t primitiveIndex = 0u; primitiveIndex < primitives.size(); ++primitiveIndex) {
			auto& primitive = primitives[primitiveIndex];
			primitive.bounds = {static_cast<float>(primitiveIndex % 4u) * 8.0f,
								static_cast<float>(primitiveIndex / 4u) * 8.0f, 8, 8};
			primitive.colorRgba8 = 0xff0000ffu;
			primitive.resourceIndex = 0u;
			primitive.distanceRange = 4.0f;
			primitive.kind = render::PrimitiveKind::Glyph;
		}
		primitives[1].kind = primitives[3].kind = render::PrimitiveKind::Image;
		primitives[1].resourceIndex = primitives[3].resourceIndex = 2u;
		primitives[1].colorRgba8 = primitives[3].colorRgba8 = 0xffffffffu;
		primitives[2].resourceIndex = primitives[5].resourceIndex = 1u;
		primitives[4].colorRgba8 = 0xff00ff00u;
		primitives[6].colorRgba8 = primitives[7].colorRgba8 = 0xff00ff00u;
		primitives[7].atlasLayer = 1u;
		const std::array<render::ClipInterval, 1> intervals{{{{0, 0, 32, 32}, 0u, 8u}}};
		render::RenderPacket candidate{.primitives = primitives,
									   .clipIntervals = intervals,
									   .resources = resources,
									   .domainIdentity = frame.domainIdentity,
									   .window = frame.window,
									   .frameEpoch = frame.epoch,
									   .targetExtent = extent};
		auto packet =
			FlowUi::test::requireValue(render::admitRenderPacket(candidate, validationIndices));
		const auto originalBundle = base_.descriptorBundleHandle_;
		base_.bindingResourcesDirty_ = true;
		auto staleFrame = frame;
		staleFrame.epoch += 17u;
		auto staleCandidate = candidate;
		staleCandidate.frameEpoch = staleFrame.epoch;
		const auto stalePacket =
			FlowUi::test::requireValue(render::admitRenderPacket(staleCandidate, validationIndices));
		bool staleRejected = false;
		try {
			const auto rejected = preparePacket(base_, staleFrame, stalePacket, 0u);
			staleRejected = rejected.instanceCount == 0u;
		} catch (const FlowUiException& failure) {
			staleRejected = failure.error().code == ErrorCode::StorageFrameProtocolViolation;
		}
		FLOWUI_CHECK(staleRejected && base_.bindingResourcesDirty_);
		FLOWUI_CHECK(base_.descriptorBundleHandle_ == originalBundle);
		bool queuedRejected = false;
		try {
			const auto rejected = preparePacket(base_, frame, packet, 0u);
			queuedRejected = rejected.instanceCount == 0u;
		} catch (const FlowUiException& failure) {
			queuedRejected = failure.error().code == ErrorCode::StoragePublicationFailed;
		}
		FLOWUI_CHECK(queuedRejected);
		storage_.cancelFrame(frame);
		auto uploadPreparation = FlowUi::test::requireValue(storage_.prepareUpload());
		FLOWUI_CHECK(uploadPreparation.has_value());
		const auto uploadReceipt = uploadPreparation->submission();
		const VkCommandBuffer uploadCommands = uploadPreparation->payload()->commandBuffer();
		VkSubmitInfo uploadSubmit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
		uploadSubmit.commandBufferCount = 1u;
		uploadSubmit.pCommandBuffers = &uploadCommands;
		FLOWUI_CHECK(vkQueueSubmit(context_.graphicsQ, 1u, &uploadSubmit, VK_NULL_HANDLE) ==
					 VK_SUCCESS);
		FLOWUI_CHECK(storage_.commitUpload(std::move(*uploadPreparation), uploadReceipt));
		FLOWUI_CHECK(storage_.uploadState(replacementUpload) == storage::ResourceState::Uploading);
		const auto acceptedSource =
			FlowUi::test::requireValue(storage_.nativeTextureSource(textures[1]));
		FLOWUI_CHECK(acceptedSource.pendingTransfers == 1u &&
					 acceptedSource.unacceptedTransfers == 0u);
		const auto completedBeforePreparation = storage_.completedSerial();
		frame = storage_.beginFrame(MainWindowId, {.frameSlot = 1u, .frameNumber = 2u});
		candidate.frameEpoch = frame.epoch;
		packet = FlowUi::test::requireValue(render::admitRenderPacket(candidate, validationIndices));
		const auto capacityBeforePreparation = base_.frameResources_[frame.frameSlot].capacityBytes;
		for (uint32_t failureCase = 0u; failureCase < 3u; ++failureCase) {
			auto invalidResources = resources;
			if (failureCase == 0u)
				invalidResources[0].logicalLayerCount = 3u;
			else if (failureCase == 1u) {
				invalidResources[0].texture = textures[2];
				invalidResources[2].texture = {};
			} else
				++invalidResources[0].texture.generation;
			auto invalidCandidate = candidate;
			invalidCandidate.resources = invalidResources;
			const auto invalidPacket =
				FlowUi::test::requireValue(render::admitRenderPacket(invalidCandidate, validationIndices));
			bool requiredAtlasRejected = false;
			try {
				const auto invalidPrepared = preparePacket(base_, frame, invalidPacket, 0u);
				FLOWUI_CHECK(invalidPrepared.instanceCount == 0u);
			} catch (const FlowUiException& failure) {
				requiredAtlasRejected = failure.error().code == ErrorCode::RendererGenerationStale;
			}
			FLOWUI_CHECK(requiredAtlasRejected);
		}

#ifndef NDEBUG
		const auto scans = render::renderPacketValidationScanCount();
#endif
		std::array<render::RenderPrimitive, 4> secondLayerPrimitives{};
		for (size_t primitiveIndex = 0u; primitiveIndex < secondLayerPrimitives.size();
			 ++primitiveIndex) {
			secondLayerPrimitives[primitiveIndex] = primitives[4u + primitiveIndex];
			secondLayerPrimitives[primitiveIndex].resourceIndex =
				secondLayerPrimitives[primitiveIndex].resourceIndex == 0u ? 1u : 0u;
		}
		const std::array<render::PacketResource, 3> secondLayerResources{resources[1], resources[0],
																		 resources[2]};
		const std::array<render::ClipInterval, 1> layerIntervals{{{{0, 0, 32, 32}, 0u, 4u}}};
        auto firstLayerResources = resources;
        firstLayerResources[0].logicalLayerCount = 1u;
		auto firstLayerCandidate = candidate;
        firstLayerCandidate.resources = firstLayerResources;
		firstLayerCandidate.primitives = std::span(primitives).first(4u);
		firstLayerCandidate.clipIntervals = layerIntervals;
		auto secondLayerCandidate = firstLayerCandidate;
		secondLayerCandidate.primitives = secondLayerPrimitives;
		secondLayerCandidate.resources = secondLayerResources;
		const std::array layers{
			FlowUi::test::requireValue(render::admitRenderPacket(firstLayerCandidate, validationIndices)),
			FlowUi::test::requireValue(
				render::admitRenderPacket(secondLayerCandidate, validationIndices))};
#ifndef NDEBUG
		const auto layerScans = render::renderPacketValidationScanCount();
#endif
		const render::PacketTarget target{frame.domainIdentity, frame.window, frame.epoch, 0u,
										  extent};
		const auto prepared = layered
								  ? base_.prepareFrame(context_, storage_, frame, target, {layers})
								  : preparePacket(base_, frame, packet, 0u);
#ifndef NDEBUG
		FLOWUI_CHECK(layerScans >= scans);
		FLOWUI_CHECK(render::renderPacketValidationScanCount() == layerScans);
#endif
		FLOWUI_CHECK(storage_.completedSerial() == completedBeforePreparation);
		FLOWUI_CHECK(storage_.uploadState(replacementUpload) == storage::ResourceState::Uploading);
		if (layered) {
			FLOWUI_CHECK(capacityBeforePreparation < primitives.size() * sizeof(UiInstance));
			FLOWUI_CHECK(base_.frameResources_[frame.frameSlot].capacityBytes >
						 capacityBeforePreparation);
		}
		// Repeated layer-local declarations share the same exact native atlas generations.
		FLOWUI_CHECK(prepared.bindings.size() == 3u);
		FLOWUI_CHECK(prepared.runs.size() == 7u);
		FLOWUI_CHECK(prepared.runs.back().instanceCount == 2u);
		FLOWUI_CHECK(prepared.runs[0].bindingBundleIndex != prepared.runs[2].bindingBundleIndex);
		FLOWUI_CHECK(prepared.bindings[1].texturesSet != prepared.bindings[2].texturesSet);
		// Drop the source names before submission: registered bundle children and frame uses own
		// them.
		for (size_t resourceIndex = 0u; resourceIndex < textures.size(); ++resourceIndex) {
			storage_.releaseAnonymousTexture(textures[resourceIndex]);
			storage_.releaseImageView(views[resourceIndex]);
			storage_.releaseImage(images[resourceIndex]);
		}
		storage_.trackUse(frame, finalImage_);
		const auto lease = storage_.sealFrame(frame);
		const auto sealedBundle = base_.descriptorBundleHandle_;
		bool sealedRejected = false;
		try {
			const auto rejected = preparePacket(base_, frame, packet, 0u);
			sealedRejected = rejected.instanceCount == 0u;
		} catch (const FlowUiException& failure) {
			sealedRejected = failure.error().code == ErrorCode::StorageMutationSealed;
		}
		FLOWUI_CHECK(sealedRejected && base_.descriptorBundleHandle_ == sealedBundle);
		auto reservation = FlowUi::test::requireValue(storage_.reserveSubmission(lease));
		const auto receipt = reservation.submission();
		VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
		FLOWUI_CHECK(vkBeginCommandBuffer(commands_, &begin) == VK_SUCCESS);
		const auto nativeImage = storage_.nativeImage(finalImage_).nativeImage;
		clear(nativeImage, storage_.nativeImageView(finalView_).nativeImageView);
#if FLOW_UI_DEV_MODE
		if (layered) {
			VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
			attachment.imageView = storage_.nativeImageView(finalView_).nativeImageView;
			attachment.imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
			attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
			attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
			VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
			rendering.renderArea.extent = {32u, 32u};
			rendering.layerCount = 1u;
			rendering.colorAttachmentCount = 1u;
			rendering.pColorAttachments = &attachment;
			vkCmdBeginRendering(commands_, &rendering);
			base_.recordExternalReplay(commands_, {32u, 32u}, prepared.bindings[0].globalsSet,
									   prepared.bindings, prepared.runs);
			vkCmdEndRendering(commands_);
		} else
#endif
		{
			base_.recordPreparedFrame(context_, commands_, {32, 32},
									  storage_.nativeImageView(finalView_).nativeImageView, 0u,
									  prepared);
		}
		barrier(nativeImage, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
				VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT);
		VkBufferImageCopy copy{};
		copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 0u, 1u};
		copy.imageExtent = {32u, 32u, 1u};
		vkCmdCopyImageToBuffer(commands_, nativeImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
							   readback_, 1u, &copy);
		VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
		host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
		vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
							 0u, 1u, &host, 0u, nullptr, 0u, nullptr);
		FLOWUI_CHECK(vkEndCommandBuffer(commands_) == VK_SUCCESS);
		VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
		submit.commandBufferCount = 1u;
		submit.pCommandBuffers = &commands_;
		const auto result = vkQueueSubmit(context_.graphicsQ, 1u, &submit, fence_);
		if (result != VK_SUCCESS)
			storage_.quarantineSubmission(std::move(reservation));
		FLOWUI_CHECK(result == VK_SUCCESS);
		FLOWUI_CHECK(storage_.commitSubmission(std::move(reservation), receipt));
		FLOWUI_CHECK(vkWaitForFences(context_.device, 1u, &fence_, VK_TRUE, UINT64_MAX) ==
					 VK_SUCCESS);
		// This graphics fence covers the preceding upload on the same queue as well.
		storage_.noteCompleted(renderer::CompletionProofAuthority::observe(uploadReceipt));
		storage_.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
		FLOWUI_CHECK(vmaInvalidateAllocation(context_.allocator, readbackAllocation_, 0u,
											 VK_WHOLE_SIZE) == VK_SUCCESS);
		const auto* pixels = static_cast<const Pixel*>(mapped_);
		check(pixels[4u * extent.width + 4u], {255u, 0u, 0u, 255u}, 0);
		check(pixels[4u * extent.width + 12u], {0u, 0u, 255u, 255u}, 0);
		check(pixels[4u * extent.width + 20u], {0u, 0u, 0u, 0u}, 0);
		check(pixels[4u * extent.width + 28u], {0u, 0u, 255u, 255u}, 0);
		check(pixels[12u * extent.width + 4u], {0u, 255u, 0u, 255u}, 0);
		check(pixels[12u * extent.width + 12u], {0u, 0u, 0u, 0u}, 0);
		check(pixels[12u * extent.width + 20u], {0u, 255u, 0u, 255u}, 0);
		check(pixels[12u * extent.width + 28u], {0u, 0u, 0u, 0u}, 0);
	}

	void runH02SharedResources() {
		std::array<uint32_t, 8> validationIndices{};
		const auto atlas = createBindingTexture(true, {255u, 255u, 255u, 255u});
		const auto color = createBindingTexture(false, {0u, 0u, 255u, 255u});
		const std::array resources{
			render::PacketResource{atlas.texture, 1u,
								   render::PacketResourceRole::GlyphDistanceFieldAtlas},
			render::PacketResource{color.texture},
			render::PacketResource{atlas.texture, 1u,
								   render::PacketResourceRole::GlyphDistanceFieldAtlas},
			render::PacketResource{color.texture}};
		auto independentResources = resources;
		std::array primitives{render::RenderPrimitive{.bounds = {0, 0, 16, 16},
													  .colorRgba8 = 0xff0000ffu,
													  .resourceIndex = 0u,
													  .distanceRange = 4.0f,
													  .kind = render::PrimitiveKind::Glyph},
							  render::RenderPrimitive{.bounds = {16, 0, 16, 16},
													  .colorRgba8 = 0xffffffffu,
													  .resourceIndex = 1u,
													  .kind = render::PrimitiveKind::Image}};
		const std::array intervals{render::ClipInterval{{0, 0, 32, 32}, 0u, 2u}};
		for (uint32_t mode = 0u; mode < 3u; ++mode) {
			const auto frame =
				storage_.beginFrame(MainWindowId, {.frameSlot = 0u, .frameNumber = mode + 1u});
			const size_t resourceCount = mode == 2u ? 4u : 2u;
			if (mode == 2u) {
				primitives[0].resourceIndex = 2u;
				primitives[1].resourceIndex = 3u;
			}
			render::RenderPacket first{.primitives = primitives,
									   .clipIntervals = intervals,
									   .resources = std::span(resources).first(resourceCount),
									   .domainIdentity = frame.domainIdentity,
									   .window = frame.window,
									   .frameEpoch = frame.epoch,
									   .targetExtent = extent};
			auto second = first;
			if (mode == 1u)
				second.resources = std::span(independentResources).first(resourceCount);
			const std::array layers{
				FlowUi::test::requireValue(render::admitRenderPacket(first, validationIndices)),
				FlowUi::test::requireValue(render::admitRenderPacket(second, validationIndices))};
			const auto before = base_.bindingCacheSnapshot();
			const render::PacketTarget target{frame.domainIdentity, frame.window, frame.epoch, 0u,
											  extent};
			const auto prepared = base_.prepareFrame(context_, storage_, frame, target, {layers});
			const auto after = base_.bindingCacheSnapshot();
			FLOWUI_CHECK(after.resourceTablesResolved - before.resourceTablesResolved ==
						 (mode == 1u ? 2u : 1u));
			FLOWUI_CHECK(after.sharedResourceTableReuses - before.sharedResourceTableReuses ==
						 (mode == 1u ? 0u : 1u));
			FLOWUI_CHECK(after.resourceDeclarationsResolved - before.resourceDeclarationsResolved ==
						 resourceCount * (mode == 1u ? 2u : 1u));
			FLOWUI_CHECK(prepared.instanceCount == 4u);
			if (mode == 0u) {
				// A common job names the same atlas as both ordinary layers, independently.
				const auto beforeCommon = base_.bindingCacheSnapshot();
				const auto job =
					storage_.beginJob(MainWindowId, {.frameSlot = 0u, .frameNumber = 100u});
				const auto commonPrepared = prepareBindingPacket(job, primitives, resources);
				const auto afterCommon = base_.bindingCacheSnapshot();
				FLOWUI_CHECK(commonPrepared.instanceCount == primitives.size());
				FLOWUI_CHECK(afterCommon.resourceTablesResolved ==
							 beforeCommon.resourceTablesResolved + 1u);
				FLOWUI_CHECK(afterCommon.sharedResourceTableReuses ==
							 beforeCommon.sharedResourceTableReuses);
				storage_.cancelFrame(job);
			}
			submitBindingFrame(frame, prepared, {255u, 0u, 0u, 255u}, {0u, 0u, 255u, 255u});
		}
		// Fault injection violates immutable backing deliberately to exercise release guards.
		for (uint32_t invalidKind = 0u; invalidKind < 2u; ++invalidKind) {
			primitives[0].resourceIndex = 0u;
			primitives[1].resourceIndex = 1u;
			const auto frame = storage_.beginFrame(
				MainWindowId, {.frameSlot = 0u, .frameNumber = 4u + invalidKind});
			const auto packet = FlowUi::test::requireValue(
				render::admitRenderPacket({.primitives = primitives,
										   .clipIntervals = intervals,
										   .resources = resources,
										   .domainIdentity = frame.domainIdentity,
										   .window = frame.window,
										   .frameEpoch = frame.epoch,
										   .targetExtent = extent},
				validationIndices));
			primitives[invalidKind].resourceIndex = static_cast<uint32_t>(resources.size());
			bool rejected = false;
			try {
				(void)preparePacket(base_, frame, packet, 0u);
			} catch (const FlowUiException& failure) {
				rejected = failure.error().code == ErrorCode::RenderCommandInvalid;
			}
			FLOWUI_CHECK(rejected);
			storage_.cancelFrame(frame);
		}
		releaseBindingTexture(color);
		releaseBindingTexture(atlas);
	}

	void runBindingCacheReuse() {
		const auto atlas = createBindingTexture(true, {255u, 255u, 255u, 255u});
		const auto color = createBindingTexture(false, {0u, 0u, 255u, 255u});
		const storage::ResourceKey colorKey{.domain = storage::ResourceDomain::Image,
											.name = storage_.intern("h01.color.publication")};
		const auto colorPublication = storage_.publishTexture(colorKey, {.imageView = color.view,
																		 .sampler = nearestSampler_,
																		 .sourceWidth = 4,
																		 .sourceHeight = 4});
		std::array<render::PacketResource, 2> resources{
			{{atlas.texture, 1u, render::PacketResourceRole::GlyphDistanceFieldAtlas},
			 {colorPublication, 1u, render::PacketResourceRole::ColorTexture}}};
		std::vector<render::RenderPrimitive> primitives;
		primitives.reserve(64u);
		primitives.emplace_back(render::RenderPrimitive{.bounds = {0, 0, 16, 16},
														.colorRgba8 = 0xff0000ffu,
														.resourceIndex = 0u,
														.distanceRange = 4.0f,
														.kind = render::PrimitiveKind::Glyph});
		primitives.emplace_back(render::RenderPrimitive{.bounds = {16, 0, 16, 16},
														.colorRgba8 = 0xffffffffu,
														.resourceIndex = 1u,
														.kind = render::PrimitiveKind::Image});
		uint64_t frameNumber = 0u;
		auto paint = [&](uint32_t slot, bool rejectAllocations = false,
						 Pixel expectedGlyph = {255u, 0u, 0u, 255u},
						 Pixel expectedImage = {0u, 0u, 255u, 255u}) {
			const auto frame = storage_.beginFrame(
				MainWindowId, {.frameSlot = slot, .frameNumber = ++frameNumber});
			PreparedUiFrame prepared{};
			try {
				viewportAllocationProbe::rejectAllocations = rejectAllocations;
				prepared = prepareBindingPacket(frame, primitives, resources);
				viewportAllocationProbe::rejectAllocations = false;
			} catch (...) {
				viewportAllocationProbe::rejectAllocations = false;
				storage_.cancelFrame(frame);
				throw;
			}
			submitBindingFrame(frame, prepared, expectedGlyph, expectedImage);
		};
		for (uint32_t cycle = 0u; cycle < 3u; ++cycle)
			for (uint32_t slot = 0u; slot < frameCount_; ++slot)
				paint(slot);
		const auto warm = base_.bindingCacheCounters_;
		std::array<VkDescriptorSet, maximumRendererFramesInFlight> originalGlobals{};
		for (uint32_t slot = 0u; slot < frameCount_; ++slot)
			originalGlobals[slot] = base_.frameResources_[slot].globalsSet;
		for (uint32_t cycle = 0u; cycle < 3u; ++cycle)
			for (uint32_t slot = 0u; slot < frameCount_; ++slot)
				paint(slot, true);
		const auto reused = base_.bindingCacheCounters_;
		FLOWUI_CHECK(reused.globalsPoolsCreated == warm.globalsPoolsCreated);
		FLOWUI_CHECK(reused.sampledPoolsCreated == warm.sampledPoolsCreated);
		FLOWUI_CHECK(reused.globalsSetsAllocated == warm.globalsSetsAllocated);
		FLOWUI_CHECK(reused.sampledSetsAllocated == warm.sampledSetsAllocated);
		FLOWUI_CHECK(reused.descriptorWrites == warm.descriptorWrites);
		FLOWUI_CHECK(reused.descriptorWritesAvoided > warm.descriptorWritesAvoided);
		FLOWUI_CHECK(reused.descriptorAcknowledgements > warm.descriptorAcknowledgements);
		FLOWUI_CHECK(reused.descriptorBindCommands > warm.descriptorBindCommands);
		const auto snapshot = base_.bindingCacheSnapshot();
		FLOWUI_CHECK(snapshot.graphicsDomainIdentity == storage_.graphicsDomainIdentity());
		FLOWUI_CHECK(snapshot.deviceEpoch == storage_.graphicsDeviceEpoch());
		FLOWUI_CHECK(snapshot.window == MainWindowId && snapshot.producerGeneration != 0u);
		FLOWUI_CHECK(base_.bindingCacheSnapshot().snapshotSequence > snapshot.snapshotSequence);
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
		class BindingMemorySink final : public devSystems::MemorySampleSink {
		public:
			std::array<devSystems::MemoryValueSample, 8> values{};
			size_t count = 0u;
			bool append(const devSystems::MemoryValueSample& sample) noexcept override {
				if (count == values.size())
					return false;
				values[count++] = sample;
				return true;
			}
		} sink;
		base_.appendDevMemorySamples(sink);
		auto sampleFor = [&](devSystems::MemorySourceId source) {
			const auto found = std::find_if(
				sink.values.begin(), sink.values.begin() + sink.count,
				[source](const auto& value) noexcept { return value.source == source; });
			FLOWUI_CHECK(found != sink.values.begin() + sink.count);
			FLOWUI_CHECK(found->window == MainWindowId);
			FLOWUI_CHECK((static_cast<uint32_t>(found->flags) &
						  static_cast<uint32_t>(devSystems::MemorySampleFlag::TuningAggregate)) !=
						 0u);
			return *found;
		};
		const auto instanceSample =
			sampleFor(devSystems::memory_sources::kVulkanInstanceDescriptors.id);
		FLOWUI_CHECK(instanceSample.logicalLiveBytes ==
					 (base_.frameResources_.size() + base_.offscreenFrameResources_.size()) *
						 sizeof(VulkanUiRenderer::UiFrameResources));
		FLOWUI_CHECK(
			instanceSample.backingAllocatedBytes ==
			(base_.frameResources_.capacity() + base_.offscreenFrameResources_.capacity()) *
				sizeof(VulkanUiRenderer::UiFrameResources));
		const auto sampledSample =
			sampleFor(devSystems::memory_sources::kVulkanSampledDescriptors.id);
		uint64_t sampledPayload =
			base_.sampledEntries_.size() * sizeof(VulkanUiRenderer::SampledCacheEntry) +
			base_.colorTexturesScratch_.size() * sizeof(TextureHandle);
		uint64_t sampledBacking =
			base_.sampledEntries_.capacity() * sizeof(VulkanUiRenderer::SampledCacheEntry) +
			base_.colorTexturesScratch_.capacity() * sizeof(TextureHandle);
		for (const auto& entry : base_.sampledEntries_) {
			sampledPayload += entry.stamps.size() * sizeof(VulkanUiRenderer::ColorDescriptorStamp);
			sampledBacking +=
				entry.stamps.capacity() * sizeof(VulkanUiRenderer::ColorDescriptorStamp);
		}
		// Only separately owned CPU cache metadata belongs here, never registered GPU backing
		// or the native payload vectors already attributed by storage.
		FLOWUI_CHECK(sampledSample.logicalLiveBytes == sampledPayload);
		FLOWUI_CHECK(sampledSample.backingAllocatedBytes == sampledBacking);
#endif
		std::cout << "H01 warmed native pools=" << reused.globalsPoolsCreated << '+'
				  << reused.sampledPoolsCreated << " writes=" << reused.descriptorWrites
				  << " avoided=" << reused.descriptorWritesAvoided << '\n';
		std::cout << "H01_COUNTERS {\"warmGlobalsPoolDelta\":"
				  << reused.globalsPoolsCreated - warm.globalsPoolsCreated
				  << ",\"warmSampledPoolDelta\":"
				  << reused.sampledPoolsCreated - warm.sampledPoolsCreated
				  << ",\"warmNativeWriteDelta\":" << reused.descriptorWrites - warm.descriptorWrites
				  << ",\"warmNativeWritesAvoided\":"
				  << reused.descriptorWritesAvoided - warm.descriptorWritesAvoided
				  << ",\"warmAcknowledgementDelta\":"
				  << reused.descriptorAcknowledgements - warm.descriptorAcknowledgements << "}\n";

		const auto beforePixels = base_.bindingCacheSnapshot();
		uploadBindingTexture(atlas, {0u, 0u, 0u, 255u});
		paint(0u, false, {0u, 0u, 0u, 0u});
		FLOWUI_CHECK(base_.bindingCacheCounters_.globalsPoolsCreated ==
					 beforePixels.globalsPoolsCreated);
		FLOWUI_CHECK(base_.bindingCacheCounters_.sampledPoolsCreated ==
					 beforePixels.sampledPoolsCreated);
		FLOWUI_CHECK(base_.bindingCacheCounters_.descriptorWrites == beforePixels.descriptorWrites);
		uploadBindingTexture(atlas, {255u, 255u, 255u, 255u});
		paint(0u);

		const auto previousCapacity = base_.frameResources_[0].capacityBytes;
		const auto requiredInstances = previousCapacity / sizeof(UiInstance) + 1u;
		primitives.reserve(requiredInstances);
		while (primitives.size() < requiredInstances)
			primitives.emplace_back(render::RenderPrimitive{.bounds = {0, 24, 1, 1},
															.colorRgba8 = 0xff00ff00u,
															.kind = render::PrimitiveKind::Shape});
		paint(0u);
		const auto grown = base_.bindingCacheCounters_;
		FLOWUI_CHECK(base_.frameResources_[0].capacityBytes > previousCapacity);
		FLOWUI_CHECK(base_.frameResources_[0].globalsSet != originalGlobals[0]);
		FLOWUI_CHECK(grown.globalsPoolsCreated == reused.globalsPoolsCreated + 1u);
		FLOWUI_CHECK(grown.sampledPoolsCreated == reused.sampledPoolsCreated);
		FLOWUI_CHECK(grown.sampledSetsAllocated == reused.sampledSetsAllocated);
		for (uint32_t slot = 1u; slot < frameCount_; ++slot)
			FLOWUI_CHECK(base_.frameResources_[slot].globalsSet == originalGlobals[slot]);
		primitives.resize(2u);

		const auto replacementAtlas = createBindingTexture(true, {0u, 0u, 0u, 255u});
		resources[0].texture = replacementAtlas.texture;
		paint(0u, false, {0u, 0u, 0u, 0u});
		const auto replaced = base_.bindingCacheCounters_;
		FLOWUI_CHECK(replaced.globalsPoolsCreated == grown.globalsPoolsCreated);
		FLOWUI_CHECK(replaced.sampledPoolsCreated == grown.sampledPoolsCreated + 1u);
		resources[0].texture = atlas.texture;
		paint(0u, true);
		FLOWUI_CHECK(base_.bindingCacheCounters_.sampledPoolsCreated ==
					 replaced.sampledPoolsCreated);

		const auto replacementColor = createBindingTexture(false, {0u, 255u, 0u, 255u});
		FLOWUI_CHECK(storage_.replaceTexture(colorKey, {.imageView = replacementColor.view,
														.sampler = nearestSampler_,
														.sourceWidth = 4,
														.sourceHeight = 4}) == colorPublication);
		const auto beforeColor = base_.bindingCacheCounters_;
		paint(0u, false, {255u, 0u, 0u, 255u}, {0u, 255u, 0u, 255u});
		FLOWUI_CHECK(base_.bindingCacheCounters_.globalsPoolsCreated ==
					 beforeColor.globalsPoolsCreated);
		FLOWUI_CHECK(base_.bindingCacheCounters_.sampledPoolsCreated ==
					 beforeColor.sampledPoolsCreated);
		FLOWUI_CHECK(base_.bindingCacheCounters_.descriptorWrites > beforeColor.descriptorWrites);
		FLOWUI_CHECK(storage_.removeTexture(colorKey));
		releaseBindingTexture(replacementColor);
		releaseBindingTexture(replacementAtlas);
		releaseBindingTexture(color);
		releaseBindingTexture(atlas);
	}

	void runBindingCacheScopeIsolation() {
		const auto atlas = createBindingTexture(true, {255u, 255u, 255u, 255u});
		const std::array resources{render::PacketResource{
			atlas.texture, 1u, render::PacketResourceRole::GlyphDistanceFieldAtlas}};
		std::array primitives{render::RenderPrimitive{.bounds = {0, 0, 16, 16},
													  .colorRgba8 = 0xff0000ffu,
													  .resourceIndex = 0u,
													  .distanceRange = 4.0f,
													  .kind = render::PrimitiveKind::Glyph}};
		const auto windowFrame =
			storage_.beginFrame(MainWindowId, {.frameSlot = 0u, .frameNumber = 1u});
		const auto windowPrepared = prepareBindingPacket(windowFrame, primitives, resources);
		FLOWUI_CHECK_THROWS(prepareBindingPacket(windowFrame, primitives, resources));
		const auto jobFrame = storage_.beginJob(MainWindowId, {.frameSlot = 0u, .frameNumber = 2u});
		primitives[0].colorRgba8 = 0xff00ff00u;
		const auto jobPrepared = prepareBindingPacket(jobFrame, primitives, resources);
		FLOWUI_CHECK(windowPrepared.bindings.front().globalsSet !=
					 jobPrepared.bindings.front().globalsSet);
		FLOWUI_CHECK(windowPrepared.bindings[1].texturesSet != jobPrepared.bindings[1].texturesSet);
		FLOWUI_CHECK(base_.frameResources_[0].instanceBuffer !=
					 base_.offscreenFrameResources_[0].instanceBuffer);
		storage_.cancelFrame(jobFrame);
		// Render after the second scope wrote different instance bytes. A descriptor-only split
		// pointing both sets at one buffer would incorrectly turn this red glyph green.
		submitBindingFrame(windowFrame, windowPrepared, {255u, 0u, 0u, 255u}, {0u, 0u, 0u, 0u});
		releaseBindingTexture(atlas);
	}

	void runBindingCacheFailureAndPressure() {
		const auto atlas = createBindingTexture(true, {255u, 255u, 255u, 255u});
		const auto color = createBindingTexture(false, {0u, 0u, 255u, 255u});
		const storage::ResourceKey colorKey{.domain = storage::ResourceDomain::Image,
											.name = storage_.intern("h01.failure.color")};
		const auto publication = storage_.publishTexture(colorKey, {.imageView = color.view,
																	.sampler = nearestSampler_,
																	.sourceWidth = 4,
																	.sourceHeight = 4});
		std::array<render::PacketResource, 2> resources{
			{{atlas.texture, 1u, render::PacketResourceRole::GlyphDistanceFieldAtlas},
			 {publication, 1u, render::PacketResourceRole::ColorTexture}}};
		const std::array primitives{render::RenderPrimitive{.bounds = {0, 0, 16, 16},
															.colorRgba8 = 0xff0000ffu,
															.resourceIndex = 0u,
															.distanceRange = 4.0f,
															.kind = render::PrimitiveKind::Glyph},
									render::RenderPrimitive{.bounds = {16, 0, 16, 16},
															.colorRgba8 = 0xffffffffu,
															.resourceIndex = 1u,
															.kind = render::PrimitiveKind::Image}};
		uint64_t frameNumber = 0u;
		auto paint = [&](Pixel image = {0u, 0u, 255u, 255u}) {
			const auto frame =
				storage_.beginFrame(MainWindowId, {.frameSlot = 0u, .frameNumber = ++frameNumber});
			const auto prepared = prepareBindingPacket(frame, primitives, resources);
			submitBindingFrame(frame, prepared, {255u, 0u, 0u, 255u}, image);
		};
		paint();
		const std::array failurePoints{VulkanUiRenderer::BindingFailurePoint::BeforePool,
									   VulkanUiRenderer::BindingFailurePoint::BeforeAdoption,
									   VulkanUiRenderer::BindingFailurePoint::BeforeEndpoint};
		for (const auto point : failurePoints) {
			const auto candidateAtlas = createBindingTexture(true, {255u, 255u, 255u, 255u});
			resources[0].texture = candidateAtlas.texture;
			const auto frame =
				storage_.beginFrame(MainWindowId, {.frameSlot = 0u, .frameNumber = ++frameNumber});
			base_.setBindingFailurePoint(point);
			bool rejected = false;
			try {
				const auto ignored = prepareBindingPacket(frame, primitives, resources);
				FLOWUI_CHECK(ignored.instanceCount == 0u);
			} catch (const FlowUiException&) {
				rejected = true;
			}
			FLOWUI_CHECK(rejected);
			storage_.cancelFrame(frame);
			paint();
			resources[0].texture = atlas.texture;
			paint();
			releaseBindingTexture(candidateAtlas);
		}
		const auto replacement = createBindingTexture(false, {0u, 255u, 0u, 255u});
		FLOWUI_CHECK(storage_.replaceTexture(colorKey, {.imageView = replacement.view,
														.sampler = nearestSampler_,
														.sourceWidth = 4,
														.sourceHeight = 4}) == publication);
		const auto beforeFailure = base_.bindingCacheSnapshot();
		const auto frame =
			storage_.beginFrame(MainWindowId, {.frameSlot = 0u, .frameNumber = ++frameNumber});
		base_.setBindingFailurePoint(VulkanUiRenderer::BindingFailurePoint::BeforeAcknowledgement);
		bool acknowledgementRejected = false;
		try {
			const auto ignored = prepareBindingPacket(frame, primitives, resources);
			FLOWUI_CHECK(ignored.instanceCount == 0u);
		} catch (const FlowUiException&) {
			acknowledgementRejected = true;
		}
		FLOWUI_CHECK(acknowledgementRejected);
		FLOWUI_CHECK(base_.bindingCacheCounters_.descriptorWrites > beforeFailure.descriptorWrites);
		FLOWUI_CHECK(base_.bindingCacheCounters_.poisonedEntries > beforeFailure.poisonedEntries);
		storage_.cancelFrame(frame);
		paint({0u, 255u, 0u, 255u});

		const auto poolsBeforeFormat = base_.bindingCacheSnapshot();
		base_.onSwapchainFormatChanged(context_, VK_FORMAT_R8G8B8A8_SRGB);
		base_.onSwapchainFormatChanged(context_, VK_FORMAT_R8G8B8A8_UNORM);
		paint({0u, 255u, 0u, 255u});
		FLOWUI_CHECK(base_.bindingCacheCounters_.globalsPoolsCreated ==
					 poolsBeforeFormat.globalsPoolsCreated);
		FLOWUI_CHECK(base_.bindingCacheCounters_.sampledPoolsCreated ==
					 poolsBeforeFormat.sampledPoolsCreated);

		const auto beforePressure = base_.bindingCacheSnapshot();
		std::vector<BindingTexture> pressureAtlases;
		pressureAtlases.reserve(base_.maxSampledEntries_ * 2u + 2u);
		for (uint32_t atlasIndex = 0u; atlasIndex < base_.maxSampledEntries_ * 2u + 2u;
			 ++atlasIndex) {
			pressureAtlases.emplace_back(createBindingTexture(true, {255u, 255u, 255u, 255u}));
			resources[0].texture = pressureAtlases.back().texture;
			paint({0u, 255u, 0u, 255u});
			FLOWUI_CHECK(base_.sampledEntries_.size() <= base_.maxSampledEntries_);
			const auto lifetime = base_.bindingCacheSnapshot();
			FLOWUI_CHECK(lifetime.lifetimeConsistent);
			FLOWUI_CHECK(lifetime.sampledPoolsLive <= base_.maxSampledEntries_);
			FLOWUI_CHECK(lifetime.sampledPoolsRetired == 0u);
		}
		FLOWUI_CHECK(base_.bindingCacheCounters_.cacheEvictions > beforePressure.cacheEvictions);
		std::vector<render::PacketResource> simultaneousAtlases;
		simultaneousAtlases.reserve(pressureAtlases.size());
		for (const auto& texture : pressureAtlases)
			simultaneousAtlases.emplace_back(render::PacketResource{
				texture.texture, 1u, render::PacketResourceRole::GlyphDistanceFieldAtlas});
		const auto fullFrame =
			storage_.beginFrame(MainWindowId, {.frameSlot = 0u, .frameNumber = ++frameNumber});
		bool capacityRejected = false;
		try {
			const auto ignored = prepareBindingPacket(fullFrame, std::span(primitives).first(1u),
													  simultaneousAtlases);
			FLOWUI_CHECK(ignored.instanceCount == 0u);
		} catch (const FlowUiException& failure) {
			capacityRejected = failure.error().code == ErrorCode::RendererCapacityExceeded ||
							   failure.error().code == ErrorCode::StorageCapacityExceeded;
		}
		FLOWUI_CHECK(capacityRejected);
		storage_.cancelFrame(fullFrame);
		resources[0].texture = atlas.texture;
		paint({0u, 255u, 0u, 255u});
		for (const auto& texture : pressureAtlases)
			releaseBindingTexture(texture);
		FLOWUI_CHECK(storage_.removeTexture(colorKey));
		releaseBindingTexture(replacement);
		releaseBindingTexture(color);
		releaseBindingTexture(atlas);
	}

	void runBindingCacheRetainedGlobals() {
		const auto atlas = createBindingTexture(true, {255u, 255u, 255u, 255u});
		const std::array resources{render::PacketResource{
			atlas.texture, 1u, render::PacketResourceRole::GlyphDistanceFieldAtlas}};
		const std::array primitives{render::RenderPrimitive{.bounds = {0, 0, 16, 16},
															.colorRgba8 = 0xff0000ffu,
															.resourceIndex = 0u,
															.distanceRange = 4.0f,
															.kind = render::PrimitiveKind::Glyph}};
		const auto frame = storage_.beginFrame(MainWindowId, {.frameSlot = 0u, .frameNumber = 1u});
		const auto prepared = prepareBindingPacket(frame, primitives, resources);
		submitBindingFrame(frame, prepared, {255u, 0u, 0u, 255u}, {0u, 0u, 0u, 0u}, true);
		releaseBindingTexture(atlas);
	}

	void runBindingCacheTwoWindowsAndRecycling() {
		constexpr WindowId secondWindow = MainWindowId + 31u;
		auto firstColor = createBindingTexture(false, {255u, 0u, 0u, 255u});
		const auto secondColor = createBindingTexture(false, {0u, 0u, 255u, 255u});
		storage_.registerWindow(secondWindow, {.framesInFlight = frameCount_,
											   .initialTextureBindings = 8u,
											   .maxTextureBindings = 256u});
		secondWindowRegistered_ = true;
		const auto imageSlots = storage_.resourceStats(storage::ResourceKind::GpuImage).slots;
		RendererConfig graphics{};
		graphics.framesInFlight = frameCount_;
		secondary_.init(graphics, {}, context_, VK_FORMAT_R8G8B8A8_UNORM, storage_, secondWindow,
						shared_, 4096u, 256u, true);
		FLOWUI_CHECK(secondary_.layoutHandle_ == base_.layoutHandle_);
		FLOWUI_CHECK(storage_.resourceStats(storage::ResourceKind::GpuImage).slots == imageSlots);
		const std::array mainResources{
			render::PacketResource{firstColor.texture, 1u,
								   render::PacketResourceRole::ColorTexture},
			render::PacketResource{secondColor.texture, 1u,
								   render::PacketResourceRole::ColorTexture}};
		const std::array reversedResources{mainResources[1], mainResources[0]};
		const std::array primitives{render::RenderPrimitive{.bounds = {0, 0, 16, 16},
															.colorRgba8 = 0xffffffffu,
															.resourceIndex = 0u,
															.kind = render::PrimitiveKind::Image},
									render::RenderPrimitive{.bounds = {16, 0, 16, 16},
															.colorRgba8 = 0xffffffffu,
															.resourceIndex = 1u,
															.kind = render::PrimitiveKind::Image}};
		const auto mainFrame =
			storage_.beginFrame(MainWindowId, {.frameSlot = 0u, .frameNumber = 1u});
		const auto mainPrepared = prepareBindingPacket(mainFrame, primitives, mainResources);
		const auto secondFrame =
			storage_.beginFrame(secondWindow, {.frameSlot = 0u, .frameNumber = 1u});
		const auto secondPrepared =
			prepareBindingPacket(secondFrame, primitives, reversedResources, &secondary_);
		const auto firstInMain = storage_.resolveTexture(mainFrame, firstColor.texture);
		const auto secondInMain = storage_.resolveTexture(mainFrame, secondColor.texture);
		const auto firstInSecond = storage_.resolveTexture(secondFrame, firstColor.texture);
		const auto secondInSecond = storage_.resolveTexture(secondFrame, secondColor.texture);
		FLOWUI_CHECK(firstInMain.descriptorIndex == secondInSecond.descriptorIndex);
		FLOWUI_CHECK(secondInMain.descriptorIndex == firstInSecond.descriptorIndex);
		FLOWUI_CHECK(firstInMain.descriptorIndex != firstInSecond.descriptorIndex);
		FLOWUI_CHECK(firstInMain.nativeImageView == firstInSecond.nativeImageView);
		FLOWUI_CHECK(mainPrepared.bindings.front().texturesSet !=
					 secondPrepared.bindings.front().texturesSet);
		FLOWUI_CHECK(mainPrepared.bindings.front().globalsSet !=
					 secondPrepared.bindings.front().globalsSet);
		storage_.cancelFrame(secondFrame);
		submitBindingFrame(mainFrame, mainPrepared, {255u, 0u, 0u, 255u}, {0u, 0u, 255u, 255u});
		storage_.releaseAnonymousTexture(firstColor.texture);
		firstColor.texture = {};
		storage_.collect();
		const auto replacement = createBindingTexture(false, {0u, 255u, 0u, 255u});
		const std::array recycledResources{
			render::PacketResource{replacement.texture, 1u,
								   render::PacketResourceRole::ColorTexture},
			mainResources[1]};
		const auto recycledFrame =
			storage_.beginFrame(MainWindowId, {.frameSlot = 0u, .frameNumber = 2u});
		const auto recycledPrepared =
			prepareBindingPacket(recycledFrame, primitives, recycledResources);
		FLOWUI_CHECK(storage_.resolveTexture(recycledFrame, replacement.texture).descriptorIndex ==
					 firstInMain.descriptorIndex);
		FLOWUI_CHECK(storage_.resolveTexture(recycledFrame, secondColor.texture).descriptorIndex ==
					 secondInMain.descriptorIndex);
		submitBindingFrame(recycledFrame, recycledPrepared, {0u, 255u, 0u, 255u},
						   {0u, 0u, 255u, 255u});
		secondary_.destroy(context_, storage_);
		storage_.unregisterWindow(secondWindow, storage_.completedSerial());
		secondWindowRegistered_ = false;
		releaseBindingTexture(replacement);
		releaseBindingTexture(secondColor);
		releaseBindingTexture(firstColor);
	}

private:
	struct BindingTexture {
		storage::ImageHandle image{};
		storage::ImageViewHandle view{};
		TextureHandle texture{};
	};

	[[nodiscard]] BindingTexture createBindingTexture(bool atlas, Pixel pixel) {
		BindingTexture result{};
		result.image = storage_.createImage(
			{.width = 4,
			 .height = 4,
			 .layers = 1u,
			 .format = storage::PixelFormat::Rgba8Unorm,
			 .type = atlas ? storage::ImageType::Image2DArray : storage::ImageType::Image2D,
			 .usage = storage::ImageUsage::Sampled | storage::ImageUsage::TransferDestination,
			 .sharing = storage::ResourceSharing::AppShared});
		result.view =
			storage_.createImageView(result.image, {.type = atlas ? storage::ImageType::Image2DArray
																  : storage::ImageType::Image2D,
													.format = storage::PixelFormat::Rgba8Unorm,
													.arrayLayerCount = 1u});
		result.texture = storage_.createAnonymousTexture({.imageView = result.view,
														  .sampler = nearestSampler_,
														  .sourceWidth = 4,
														  .sourceHeight = 4});
		uploadBindingTexture(result, pixel);
		return result;
	}

	void uploadBindingTexture(const BindingTexture& texture, Pixel pixel) {
		std::array<Pixel, 16> pixels{};
		pixels.fill(pixel);
		uploadBindingTexture(texture, pixels);
	}
	void uploadBindingTexture(const BindingTexture& texture, std::span<const Pixel, 16> pixels) {
		const auto blob = storage_.createBlob(std::as_bytes(std::span(pixels)),
											  storage_.intern("h01.binding.texture"));
		FLOWUI_CHECK(storage_.enqueueUpload({.byteCount = pixels.size_bytes(),
											 .imageRegion = {.width = 4u, .height = 4u},
											 .source = blob,
											 .destinationImage = texture.image,
											 .releaseSourceWhenComplete = true}));
		storage_.flushUploads();
	}

	void releaseBindingTexture(const BindingTexture& texture) {
		storage_.releaseAnonymousTexture(texture.texture);
		storage_.releaseImageView(texture.view);
		storage_.releaseImage(texture.image);
	}

	[[nodiscard]] PreparedUiFrame prepareBindingPacket(
		const storage::FrameToken& frame, std::span<const render::RenderPrimitive> primitives,
		std::span<const render::PacketResource> resources, VulkanUiRenderer* encoder = nullptr) {
		const std::array intervals{
			render::ClipInterval{{0, 0, 32, 32}, 0u, static_cast<uint32_t>(primitives.size())}};
		packetValidationIndices_.resize(
			FlowUi::test::requireValue(render::packetResourceBucketCount(resources.size())));
		const auto packet = FlowUi::test::requireValue(
			render::admitRenderPacket({.primitives = primitives,
									   .clipIntervals = intervals,
									   .resources = resources,
									   .domainIdentity = frame.domainIdentity,
									   .window = frame.window,
									   .frameEpoch = frame.epoch,
									   .targetExtent = extent},
				packetValidationIndices_));
		return preparePacket(encoder ? *encoder : base_, frame, packet, 0u);
	}

	void submitBindingFrame(const storage::FrameToken& frame, const PreparedUiFrame& prepared,
							Pixel expectedGlyph, Pixel expectedImage,
							bool dropGlobalsOwner = false) {
		storage_.trackUse(frame, finalImage_);
		const auto lease = storage_.sealFrame(frame);
		auto reservation = FlowUi::test::requireValue(storage_.reserveSubmission(lease));
		const auto receipt = reservation.submission();
		FLOWUI_CHECK(vkResetFences(context_.device, 1u, &fence_) == VK_SUCCESS);
		FLOWUI_CHECK(vkResetCommandPool(context_.device, pool_, 0u) == VK_SUCCESS);
		VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
		FLOWUI_CHECK(vkBeginCommandBuffer(commands_, &begin) == VK_SUCCESS);
		const auto nativeImage = storage_.nativeImage(finalImage_).nativeImage;
		const auto nativeView = storage_.nativeImageView(finalView_).nativeImageView;
		clear(nativeImage, nativeView);
		base_.recordPreparedFrame(context_, commands_, {32u, 32u}, nativeView, frame.frameSlot,
								  prepared);
		barrier(nativeImage, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
				VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT);
		VkBufferImageCopy copy{};
		copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 0u, 1u};
		copy.imageExtent = {32u, 32u, 1u};
		vkCmdCopyImageToBuffer(commands_, nativeImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
							   readback_, 1u, &copy);
		VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
		host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
		vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
							 0u, 1u, &host, 0u, nullptr, 0u, nullptr);
		FLOWUI_CHECK(vkEndCommandBuffer(commands_) == VK_SUCCESS);
		VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
		submit.commandBufferCount = 1u;
		submit.pCommandBuffers = &commands_;
		const auto result = vkQueueSubmit(context_.graphicsQ, 1u, &submit, fence_);
		if (result != VK_SUCCESS)
			storage_.quarantineSubmission(std::move(reservation));
		FLOWUI_CHECK(result == VK_SUCCESS);
		FLOWUI_CHECK(storage_.commitSubmission(std::move(reservation), receipt));
		const auto originalGroup = base_.frameResources_[frame.frameSlot].globalsGroup;
		const auto originalBuffer = base_.frameResources_[frame.frameSlot].instanceBuffer;
		const auto lifetimeBefore = base_.bindingCacheSnapshot();
		if (dropGlobalsOwner) {
			const auto* nativeGroup = storage_.nativeGroup(originalGroup);
			FLOWUI_CHECK(nativeGroup);
			nativeGroup->markCacheReleased();
			storage_.releaseNativeGroup(originalGroup);
			storage_.releaseBuffer(originalBuffer);
			base_.frameResources_[frame.frameSlot] = {};
			storage_.collect();
			// A released native group is already Retiring and no longer admissible through
			// validateHandle. Its buffer remains Ready because the still-allocated group's
			// registered child reference survives until exact native completion.
			FLOWUI_CHECK(storage_.validateHandle(storage::ResourceKind::GpuBuffer,
												 originalBuffer.index, originalBuffer.generation));
			const auto retained = base_.bindingCacheSnapshot();
			FLOWUI_CHECK(retained.lifetimeConsistent);
			FLOWUI_CHECK(retained.globalsPoolsDestroyed == lifetimeBefore.globalsPoolsDestroyed);
			FLOWUI_CHECK(retained.globalsPoolsLive == lifetimeBefore.globalsPoolsLive);
			FLOWUI_CHECK(retained.globalsPoolsRetired == lifetimeBefore.globalsPoolsRetired + 1u);
		}
		FLOWUI_CHECK(vkWaitForFences(context_.device, 1u, &fence_, VK_TRUE, UINT64_MAX) ==
					 VK_SUCCESS);
		// Completion comes from this exact submitted frame's observed fence, never a fake receipt.
		storage_.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
		FLOWUI_CHECK(vmaInvalidateAllocation(context_.allocator, readbackAllocation_, 0u,
											 VK_WHOLE_SIZE) == VK_SUCCESS);
		const auto* pixels = static_cast<const Pixel*>(mapped_);
		check(pixels[4u * extent.width + 4u], expectedGlyph, 0);
		check(pixels[4u * extent.width + 20u], expectedImage, 0);
		storage_.resetTextureBindings(MainWindowId, frame.frameSlot);
		storage_.collect();
		if (dropGlobalsOwner) {
			const auto completed = base_.bindingCacheSnapshot();
			FLOWUI_CHECK(completed.lifetimeConsistent);
			FLOWUI_CHECK(completed.globalsPoolsDestroyed ==
						 lifetimeBefore.globalsPoolsDestroyed + 1u);
			FLOWUI_CHECK(completed.globalsPoolsLive + 1u == lifetimeBefore.globalsPoolsLive);
			FLOWUI_CHECK(completed.globalsPoolsRetired == lifetimeBefore.globalsPoolsRetired);
			FLOWUI_CHECK(!storage_.validateHandle(storage::ResourceKind::RendererObject,
												  originalGroup.registration.index,
												  originalGroup.registration.generation));
			FLOWUI_CHECK(!storage_.validateHandle(storage::ResourceKind::GpuBuffer,
												  originalBuffer.index, originalBuffer.generation));
		}
	}

	[[nodiscard]] storage::ImageHandle
	createTarget(storage::PixelFormat format = storage::PixelFormat::Rgba8Unorm) {
		return storage_.createImage({.width = 32,
									 .height = 32,
									 .format = format,
									 .usage = storage::ImageUsage::Sampled |
											  storage::ImageUsage::ColorAttachment |
											  storage::ImageUsage::TransferSource,
									 .memory = storage::MemoryPreference::DeviceLocal,
									 .sharing = storage::ResourceSharing::WindowLocal,
									 .access = storage::AccessMode::GpuWrite,
									 .window = MainWindowId});
	}
	void clear(VkImage image, VkImageView view) {
		barrier(image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, 0,
				VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
		VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
		attachment.imageView = view;
		attachment.imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
		attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
		attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
		info.renderArea.extent = {32, 32};
		info.layerCount = 1;
		info.colorAttachmentCount = 1;
		info.pColorAttachments = &attachment;
		vkCmdBeginRendering(commands_, &info);
		vkCmdEndRendering(commands_);
		VkMemoryBarrier dependency{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
		dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		dependency.dstAccessMask =
			VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
							 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 1, &dependency, 0,
							 nullptr, 0, nullptr);
	}
	void barrier(VkImage image, VkImageLayout previous, VkImageLayout next,
				 VkAccessFlags sourceAccess, VkAccessFlags destinationAccess,
				 VkPipelineStageFlags sourceStage, VkPipelineStageFlags destinationStage) {
		VkImageMemoryBarrier info{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
		info.srcAccessMask = sourceAccess;
		info.dstAccessMask = destinationAccess;
		info.oldLayout = previous;
		info.newLayout = next;
		info.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		info.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		info.image = image;
		info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		vkCmdPipelineBarrier(commands_, sourceStage, destinationStage, 0, 0, nullptr, 0, nullptr, 1,
							 &info);
	}
	static void check(const Pixel& actual, Pixel expected, int tolerance = 2) {
		if (std::any_of(actual.begin(), actual.end(),
						[&, channel = size_t{0}](uint8_t component) mutable {
							return std::abs(static_cast<int>(component) -
											static_cast<int>(expected[channel++])) > tolerance;
						})) {
			std::cerr << "pixel actual=" << unsigned(actual[0]) << ',' << unsigned(actual[1]) << ','
					  << unsigned(actual[2]) << ',' << unsigned(actual[3])
					  << " expected=" << unsigned(expected[0]) << ',' << unsigned(expected[1])
					  << ',' << unsigned(expected[2]) << ',' << unsigned(expected[3]) << '\n';
		}
		for (size_t channel = 0; channel < actual.size(); ++channel)
			FLOWUI_CHECK(std::abs(static_cast<int>(actual[channel]) -
								  static_cast<int>(expected[channel])) <= tolerance);
	}
	void cleanup() noexcept {
		vkDeviceWaitIdle(context_.device);
		try {
			secondary_.destroy(context_, storage_);
			if (secondWindowRegistered_)
				storage_.unregisterWindow(MainWindowId + 31u, storage_.completedSerial());
			common_.destroy(context_, storage_);
			base_.destroy(context_, storage_);
			if (texture_)
				storage_.releaseAnonymousTexture(texture_);
			if (nearestSampler_)
				storage_.releaseSampler(nearestSampler_);
			if (commonView_)
				storage_.releaseImageView(commonView_);
			if (finalView_)
				storage_.releaseImageView(finalView_);
			if (commonImage_)
				storage_.releaseImage(commonImage_);
			if (finalImage_)
				storage_.releaseImage(finalImage_);
			destroySharedUiByteResources(storage_, shared_);
			storage_.unregisterWindow(MainWindowId, storage_.completedSerial());
			if (const auto disposed = fixture_.shutdownStorage(storage_); !disposed)
				FlowUi::detail::terminateForFatalError(disposed.error());
		} catch (...) {
			if (const auto disposed = fixture_.shutdownStorage(storage_); !disposed)
				FlowUi::detail::terminateForFatalError(disposed.error());
		}
		if (fence_)
			vkDestroyFence(context_.device, fence_, nullptr);
		if (pool_)
			vkDestroyCommandPool(context_.device, pool_, nullptr);
		if (readback_)
			vmaDestroyBuffer(context_.allocator, readback_, readbackAllocation_);
		fence_ = VK_NULL_HANDLE;
		pool_ = VK_NULL_HANDLE;
		readback_ = VK_NULL_HANDLE;
	}
	FlowUi::test::HeadlessVulkanFixture& fixture_;
	VulkanContext& context_;
	uint32_t frameCount_ = 1;
#if FLOWUI_VIEWPORT_INTEROP
	ExternalLeaseObservation externalObservation_{};
#endif
	storage::FlowStorageSystem storage_;
	SharedUiByteResources shared_{};
	VulkanUiRenderer base_{}, common_{}, secondary_{};
	bool secondWindowRegistered_ = false;
	storage::ImageHandle commonImage_{}, finalImage_{};
	storage::ImageViewHandle commonView_{}, finalView_{};
	TextureHandle texture_{};
	storage::SamplerHandle nearestSampler_{};
	VkBuffer readback_ = VK_NULL_HANDLE;
	std::vector<uint32_t> packetValidationIndices_{};
	VmaAllocation readbackAllocation_ = nullptr;
	void* mapped_ = nullptr;
	VkCommandPool pool_ = VK_NULL_HANDLE;
	VkCommandBuffer commands_ = VK_NULL_HANDLE;
	VkFence fence_ = VK_NULL_HANDLE;
};
} // namespace

int main(int argumentCount, char** arguments) {
	try {
		FlowUi::test::HeadlessVulkanFixture fixture{true};
		VkPhysicalDeviceProperties properties{};
		vkGetPhysicalDeviceProperties(fixture.context().phys, &properties);
		std::cout << "device=" << fixture.deviceName() << " apiVersion=" << properties.apiVersion
				  << " driverVersion=" << properties.driverVersion
				  << " vendorId=" << properties.vendorID << " deviceId=" << properties.deviceID
				  << " validationLayerRequestedByEnvironment="
				  << (std::getenv("VK_INSTANCE_LAYERS") &&
					  std::string_view(std::getenv("VK_INSTANCE_LAYERS"))
							  .find("VK_LAYER_KHRONOS_validation") != std::string_view::npos)
				  << '\n';
		FlowUi::test::Runner runner;
#if FLOWUI_VIEWPORT_INTEROP
		if (argumentCount == 2 && std::string_view(arguments[1]) == "--native-extension") {
			runner.run("raw discard output transfers into mixed UI and retains an exact receipt", [&] {
				Scene scene{fixture};
				scene.runNative(true);
			});
			return runner.finish();
		}
#endif
		runner.run("common premultiplied source-over and sampled UI composition", [&] {
			Scene scene{fixture};
			scene.run();
		});
		runner.run("typed inside border and fitted destination mask preserve raster coverage", [&] {
			Scene scene{fixture};
			scene.runTypedVisualCoverage();
		});
#if FLOW_UI_DEV_MODE
		runner.run("typed preview matches legacy frozen replay and ordered sidecar pixels", [&] {
			Scene scene{fixture};
			scene.runTypedPreviewReplayParity();
		});
#endif
#if FLOWUI_VIEWPORT_INTEROP
		runner.run("native copy and completion lifetime with typed common dependency admission", [&] {
			Scene scene{fixture};
			scene.runNative(false);
		});
		runner.run("raw discard output transfers into mixed UI and retains an exact receipt", [&] {
			Scene scene{fixture};
			scene.runNative(true);
		});
#endif
		runner.run(FLOWUI_VIEWPORT_INTEROP
					   ? "native range write conflicts require a declared dependency"
					   : "common registry DAG and resource-token admission",
				   [&] {
					   Scene scene{fixture};
					   scene.runResourceAdmission();
				   });
#if FLOWUI_VIEWPORT_INTEROP
		runner.run("external image lease survives owner release until exact readback completion",
				   [&] {
					   Scene scene{fixture};
					   scene.runExternalImageLease();
				   });
		runner.run("NAT-12 failed secondary is canceled and next valid native attempt succeeds",
				   [&] {
					   Scene scene{fixture};
					   scene.runNativeState(VulkanViewportMode::InPass, false);
				   });
		runner.run(
			"NAT-13 failed primary prefix is discarded and next valid native attempt succeeds",
			[&] {
				Scene scene{fixture};
				scene.runNativeState(VulkanViewportMode::SeparatePass, false);
			});
		runner.run("NAT-20 two physical slots preserve independent content and command-group reuse",
				   [&] {
					   Scene scene{fixture, 2};
					   scene.runNativeState(VulkanViewportMode::InPass, true);
				   });
#endif
		runner.run(
			"common resource helpers distinguish pending, proven-ready and stale publications",
			[&] {
				Scene scene{fixture};
				scene.runCommonResourceReadiness();
			});
#if FLOWUI_INCLUDE_ICON_MANAGER
		runner.run("typed icon admission retries upload and rejects a prior attempt token", [&] {
			Scene scene{fixture};
			scene.runTypedIconReadiness();
		});
#endif
#if FLOWUI_VIEWPORT_INTEROP
		runner.run("D01 failed resized secondary restores the accepted target before retry", [&] {
			Scene scene{fixture};
			scene.runNativeState(VulkanViewportMode::InPass, false, true);
		});
		runner.run("D01 failed resized primary restores the accepted target before retry", [&] {
			Scene scene{fixture};
			scene.runNativeState(VulkanViewportMode::SeparatePass, false, true);
		});
		runner.run("retained viewport pixels survive COW while native slots preserve and advance",
				   [&] {
					   Scene scene{fixture, 2};
					   scene.runNativeState(VulkanViewportMode::InPass, true, false, true);
				   });
#endif
		runner.run("PKT03/07/09 common fractional clips, translated rounded shape and positioned "
				   "glyph pixels",
				   [&] {
					   Scene scene{fixture};
					   scene.runCommonGlyphClipTransform();
				   });
		runner.run("revision3 alternating atlases, exact color bundles, page coalescing and source "
				   "removal",
				   [&] {
					   Scene scene{fixture, 2u};
					   scene.runMultipleAtlasBindings();
				   });
		runner.run(
			"revision3 neutral layers keep local atlas indices and accumulated native offsets",
			[&] {
				Scene scene{fixture, 2u, sizeof(UiInstance)};
				scene.runMultipleAtlasBindings(true);
			});
		runner.run("H02 shared resource spans resolve once, legal duplicates render, and packing "
				   "guards indices",
				   [&] {
					   Scene scene{fixture, 2u};
					   scene.runH02SharedResources();
				   });
		runner.run("H01 warmed slots reuse descriptors and isolate buffer/atlas/color changes",
				   [&] {
					   Scene scene{fixture, 2u, sizeof(UiInstance)};
					   scene.runBindingCacheReuse();
				   });
		runner.run("H01 window/offscreen slots preserve separate descriptors and instance bytes",
				   [&] {
					   Scene scene{fixture, 2u};
					   scene.runBindingCacheScopeIsolation();
				   });
		runner.run(
			"H01 failed publication and acknowledgement recover under bounded cache pressure", [&] {
				Scene scene{fixture, 2u};
				scene.runBindingCacheFailureAndPressure();
			});
		runner.run("H01 accepted work retains globals after all creator references are dropped",
				   [&] {
					   Scene scene{fixture, 2u};
					   scene.runBindingCacheRetainedGlobals();
				   });
		runner.run("H01 app-shared images use per-window indices and safely recycle removed slots",
				   [&] {
					   Scene scene{fixture, 2u};
					   scene.runBindingCacheTwoWindowsAndRecycling();
				   });
		return runner.finish();
	} catch (const FlowUi::test::VulkanUnavailable& error) {
#if FLOWUI_TEST_REQUIRE_VULKAN_DEVICE
		std::cerr << "[FAIL] required Vulkan device unavailable: " << error.what() << '\n';
		return 1;
#else
		std::cout << "[SKIP] " << error.what() << '\n';
		return 77;
#endif
	}
}
