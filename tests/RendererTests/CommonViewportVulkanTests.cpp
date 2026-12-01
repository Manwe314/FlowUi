#include "FlowUi/Private/renderer/CommonViewportCompiler.hpp"
#include "FlowUi/Private/renderer/NativeResourceAccessFactory.hpp"
#include "FlowUi/Private/renderer/RendererCompletionProof.hpp"
#include "FlowUi/Private/renderer/ViewportManagerAccess.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/Vk_UiRenderer.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/vulkanStorageBridge/Vma.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/vulkanViewPort/ViewportStorageController.hpp"
#include "FlowUi/Private/resourceService/FontCatalogController.hpp"
#include "FlowUi/Private/storageSystem/FlowStorageSystem.hpp"
#include "FlowUi/Private/storageSystem/StorageBinding.hpp"
#if FLOWUI_VIEWPORT_INTEROP
#include "FlowUi/Public/interop/vulkan/ExternalImage.hpp"
#endif
#include "FlowUi/Public/managers/ImageManager.hpp"
#include "HeadlessVulkanFixture.hpp"
#include "TestHarness.hpp"
#if FLOW_UI_DEV_MODE
#include "devSystems/devTooling/catalogue/DevCatalogues.hpp"
#endif

#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <new>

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
		barrier(prepared_->nativeImage, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
				VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
		barrier(context.outputImage, context.initialLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
		VkImageCopy copy{};
		copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		copy.extent = {context.extent.width, context.extent.height, 1};
		vkCmdCopyImage(context.commandBuffer, prepared_->nativeImage, VK_IMAGE_LAYOUT_GENERAL,
					   context.outputImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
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
		const auto finalPrepared = preparePacket(
			base_, frame, FlowUi::test::requireValue(render::admitRenderPacket(composition)), 0);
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
#if FLOWUI_VIEWPORT_INTEROP
	void runNative() {
		int releases = 0, destructions = 0;
		int inPassRecordings = 0;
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
		FLOWUI_CHECK(viewports.manager.createNativeViewPort(
			ResourceKey{.name = "native-copy"}, settings,
			std::make_unique<CopyProducer>(fixture_.resourceOps(), releases, destructions,
										   reason)));
		FLOWUI_CHECK(viewports.manager.createNativeViewPort(
			ResourceKey{.name = "native-inpass"}, {},
			[&inPassRecordings](const ViewPortRenderContext& context) noexcept -> Status {
				++inPassRecordings;
				VkClearAttachment attachment{};
				attachment.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				attachment.clearValue.color = {{0.125f, 0.875f, 0.25f, 1}};
				const VkClearRect rectangle{
					.rect = {.extent = context.extent}, .baseArrayLayer = 0, .layerCount = 1};
				vkCmdClearAttachments(context.commandBuffer, 1, &attachment, 1, &rectangle);
				return {};
			}));
		const auto* sourceFacade =
			FlowUi::test::requireValue(viewports.manager.getViewPort("native-copy"));
		const auto ticket = FlowUi::test::requireValue(
			viewports.manager.requestProduction(sourceFacade->imageSource(), extent));
		const auto* inPass =
			FlowUi::test::requireValue(viewports.manager.getViewPort("native-inpass"));
		const auto inPassTicket = FlowUi::test::requireValue(
			viewports.manager.requestProduction(inPass->imageSource(), extent));
		FLOWUI_CHECK(FlowUi::test::requireValue(viewports.manager.pollProduction(ticket)).state ==
					 ViewportProductionState::Pending);
		const auto frame = storage_.beginJob(MainWindowId, {.frameSlot = 0, .frameNumber = 1});
		FLOWUI_CHECK(frame.scope == storage::FrameScope::OffscreenJob);
		renderer::ViewportManagerAccess::beginFrame(viewports.manager, context_, 0);
		Clay_RenderCommandArray commands{};
		renderer::ViewportManagerAccess::prepareTargets(viewports.manager, commands, 1, 1);
		auto output = FlowUi::test::requireValue(viewports.manager.getTexture("native-copy"));
		const detail::manager_storage::FontFrameView fonts{};
		ImageManager unusedImages{};
		const auto declared = prepareCommon(viewports.manager, frame, fonts, unusedImages, nullptr);
		FLOWUI_CHECK(declared.empty());
		const auto inPassTexture =
			FlowUi::test::requireValue(viewports.manager.getTexture("native-inpass"));
		const std::array<TextureHandle, 2> sampled{output.handle, inPassTexture.handle};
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
			{{.texture = inPassTexture.handle}}};
		const render::RenderPacket composition{.primitives = compositionPrimitives,
											   .clipIntervals = compositionRanges,
											   .resources = compositionResources,
											   .domainIdentity = frame.domainIdentity,
											   .window = frame.window,
											   .frameEpoch = frame.epoch,
											   .targetExtent = extent};
		const auto composed = preparePacket(
			base_, frame, FlowUi::test::requireValue(render::admitRenderPacket(composition)), 0);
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
		FLOWUI_CHECK(inPassRecordings == 1);
		const auto finalNative = storage_.nativeImage(finalImage_).nativeImage;
		clear(finalNative, storage_.nativeImageView(finalView_).nativeImageView);
		base_.recordPreparedFrame(context_, commands_, {32, 32},
								  storage_.nativeImageView(finalView_).nativeImageView, 0,
								  composed);
		barrier(finalNative, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
				VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT);
		auto* registry = renderer::ViewportManagerAccess::registry(viewports.manager);
		const auto inPassCommands = registry->records.at("native-inpass").active.commands[0].group;
		const auto source = registry->records.at("native-copy").active.images[0].nativeImage;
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
		renderer::ViewportManagerAccess::commit(viewports.manager, frame.epoch);
		renderer::ViewportManagerAccess::commitProduction(viewports.manager, frame.epoch, receipt);
		const auto accepted = FlowUi::test::requireValue(viewports.manager.pollProduction(ticket));
		FLOWUI_CHECK(accepted.state == ViewportProductionState::Accepted);
		FLOWUI_CHECK(accepted.extent == extent && accepted.contentRevision == 1 &&
					 accepted.submissionSerial == receipt.serial);
		FLOWUI_CHECK(viewports.manager.remove("native-copy"));
		FLOWUI_CHECK(viewports.manager.remove("native-inpass"));
		FLOWUI_CHECK(storage_.nativeGroupRegistrationAlive(storage::useOf(inPassCommands)));
		FLOWUI_CHECK(releases == 1);
		FLOWUI_CHECK(reason == NativeViewportReleaseReason::Removed);
		FLOWUI_CHECK(destructions == 0);
		FLOWUI_CHECK(vkWaitForFences(context_.device, 1, &fence_, VK_TRUE, UINT64_MAX) ==
					 VK_SUCCESS);
		storage_.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
		FLOWUI_CHECK(FlowUi::test::requireValue(viewports.manager.pollProduction(ticket)).state ==
					 ViewportProductionState::Completed);
		FLOWUI_CHECK(viewports.manager.releaseProduction(ticket));
		FLOWUI_CHECK(!viewports.manager.pollProduction(ticket));
		FLOWUI_CHECK(
			FlowUi::test::requireValue(viewports.manager.pollProduction(inPassTicket)).state ==
			ViewportProductionState::Completed);
		FLOWUI_CHECK(viewports.manager.releaseProduction(inPassTicket));
		storage_.collect();
		FLOWUI_CHECK(destructions == 1);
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
		FLOWUI_CHECK(manager.create(
			"common-a", {},
			[value = std::make_unique<int>(7)](CommonViewportContext&) noexcept -> Status {
				return *value == 7 ? Status{}
								   : unexpectedError(makeError(ErrorCode::ViewportRecordingFailed,
															   ErrorSite::ViewportPrepare));
			}));
		auto* commonA = FlowUi::test::requireValue(manager.getViewPort("common-a"));
		FLOWUI_CHECK(commonA->hasPrepareCallback());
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
		FLOWUI_CHECK(manager.createNativeViewPort(
			ResourceKey{.name = "writer"}, {.resourceAccesses = std::span(&write, 1)}, callback));
		FLOWUI_CHECK(manager.createNativeViewPort(
			ResourceKey{.name = "unordered"}, {.resourceAccesses = std::span(&next, 1)}, callback));
		auto* registry = renderer::ViewportManagerAccess::registry(manager);
		const auto frame = storage_.beginJob(MainWindowId, {.frameSlot = 0, .frameNumber = 2});
		registry->prepareNativeInputs(registry->records.at("writer"), frame);
		bool rejected = false;
		try {
			registry->prepareNativeInputs(registry->records.at("unordered"), frame);
		} catch (const FlowUiException& failure) {
			rejected = failure.error().code == ErrorCode::ViewportConfigurationInvalid;
		}
		FLOWUI_CHECK(rejected);
		renderer::ViewportManagerAccess::cancel(manager, frame.epoch);
		storage_.cancelFrame(frame);
		FLOWUI_CHECK(manager.remove("unordered"));
		const auto* writer = FlowUi::test::requireValue(manager.getViewPort("writer"));
		const auto input = writer->imageSource();
		FLOWUI_CHECK(manager.createNativeViewPort(
			ResourceKey{.name = "ordered"},
			{.common = {.inputs = {std::span(&input, 1)}}, .resourceAccesses = std::span(&next, 1)},
			callback));
		const auto secondFrame =
			storage_.beginJob(MainWindowId, {.frameSlot = 0, .frameNumber = 3});
		registry->prepareNativeInputs(registry->records.at("writer"), secondFrame);
		registry->prepareNativeInputs(registry->records.at("ordered"), secondFrame);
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
			FLOWUI_CHECK(manager.createNativeViewPort(
				ResourceKey{.name = "native-state"}, info,
				[&](const ViewPortRenderContext& context) noexcept -> Status {
					if (preserveSlots && !freezeSnapshot && callbackCount != 0)
						return {};
					recordRed(context);
					return reject ? Status(unexpectedError(failure())) : Status{};
				}));
		} else {
			FLOWUI_CHECK(manager.createNativeViewPort(
				ResourceKey{.name = "native-state"}, info,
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
		const auto firstCommands = registry->records.at("native-state").active.commands[0].group;
		const auto secondCommands =
			registry->records.at("native-state").active.commands[preserveSlots ? 1 : 0].group;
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
			const auto previousImage = registry->records.at("native-state").active.images[slot];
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
				const auto& unchanged = registry->records.at("native-state").active.images[slot];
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
			auto& output = registry->records.at("native-state").active.images[slot];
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
		const auto output = registry->records.at("common-placement").active.images[0].nativeImage;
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

	void runMultipleAtlasBindings(bool layered = false) {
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
		auto packet = FlowUi::test::requireValue(render::admitRenderPacket(candidate));
		const auto originalBundle = base_.descriptorBundleHandle_;
		base_.bindingResourcesDirty_ = true;
		auto staleFrame = frame;
		staleFrame.epoch += 17u;
		auto staleCandidate = candidate;
		staleCandidate.frameEpoch = staleFrame.epoch;
		const auto stalePacket =
			FlowUi::test::requireValue(render::admitRenderPacket(staleCandidate));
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
		packet = FlowUi::test::requireValue(render::admitRenderPacket(candidate));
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
				FlowUi::test::requireValue(render::admitRenderPacket(invalidCandidate));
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
		auto firstLayerCandidate = candidate;
		firstLayerCandidate.primitives = std::span(primitives).first(4u);
		firstLayerCandidate.clipIntervals = layerIntervals;
		auto secondLayerCandidate = firstLayerCandidate;
		secondLayerCandidate.primitives = secondLayerPrimitives;
		secondLayerCandidate.resources = secondLayerResources;
		const std::array layers{
			FlowUi::test::requireValue(render::admitRenderPacket(firstLayerCandidate)),
			FlowUi::test::requireValue(render::admitRenderPacket(secondLayerCandidate))};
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
		FLOWUI_CHECK(prepared.bindings.size() == (layered ? 5u : 3u));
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

private:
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
			storage_.shutdown();
		} catch (...) {
			storage_.shutdown();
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
	VulkanUiRenderer base_{}, common_{};
	storage::ImageHandle commonImage_{}, finalImage_{};
	storage::ImageViewHandle commonView_{}, finalView_{};
	TextureHandle texture_{};
	storage::SamplerHandle nearestSampler_{};
	VkBuffer readback_ = VK_NULL_HANDLE;
	VmaAllocation readbackAllocation_ = nullptr;
	void* mapped_ = nullptr;
	VkCommandPool pool_ = VK_NULL_HANDLE;
	VkCommandBuffer commands_ = VK_NULL_HANDLE;
	VkFence fence_ = VK_NULL_HANDLE;
};
} // namespace

int main() {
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
		runner.run("common premultiplied source-over and sampled UI composition", [&] {
			Scene scene{fixture};
			scene.run();
		});
#if FLOWUI_VIEWPORT_INTEROP
		runner.run("native separate-pass copy and registered asset completion lifetime", [&] {
			Scene scene{fixture};
			scene.runNative();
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
