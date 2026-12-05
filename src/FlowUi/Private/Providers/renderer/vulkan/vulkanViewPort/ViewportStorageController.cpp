#define FLOWUI_INTERNAL_VIEWPORT_MANAGER 1
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/ViewportStorageController.hpp"
#include "FlowUi/Private/Core/managers/viewports/NativeResourceAccessFactory.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/StorageFormatConversions.hpp"
#include "FlowUi/Private/Core/memory/capacity/InitialMemoryCapacity.hpp"
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"

#include <limits>

#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanAgenticFrameCapture.hpp"

namespace FlowUi::detail::manager_storage {

void VulkanViewportCommandGroup::reset() noexcept {
	if (device && pool)
		vkDestroyCommandPool(device, pool, nullptr);
	pool = VK_NULL_HANDLE;
	commandBuffer = VK_NULL_HANDLE;
	device = VK_NULL_HANDLE;
}
VulkanViewportCommandGroup::~VulkanViewportCommandGroup() noexcept {
	reset();
}
VulkanViewportCommandGroup::VulkanViewportCommandGroup(
	VulkanViewportCommandGroup&& other) noexcept {
	*this = std::move(other);
}
VulkanViewportCommandGroup&
VulkanViewportCommandGroup::operator=(VulkanViewportCommandGroup&& other) noexcept {
	if (this != &other) {
		reset();
		device = std::exchange(other.device, VK_NULL_HANDLE);
		pool = std::exchange(other.pool, VK_NULL_HANDLE);
		commandBuffer = std::exchange(other.commandBuffer, VK_NULL_HANDLE);
		domainIdentity = other.domainIdentity;
		deviceEpoch = other.deviceEpoch;
	}
	return *this;
}
static_assert(renderer::RendererOwnedPayloadConcept<VulkanViewportCommandGroup> &&
			  storage::NativeObjectGroupDomainConcept<VulkanViewportCommandGroup>);

namespace {

void vkCheck(VkResult result, const VulkanContext& context) {
	context.observeNativeResult(result, ErrorSite::ViewportManagerInitialize);
	if (result != VK_SUCCESS) {
		ErrorCode code = result == VK_ERROR_DEVICE_LOST ? ErrorCode::VulkanDeviceLost
														: ErrorCode::VulkanNativeCallFailed;
		if (result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
			code = ErrorCode::AllocationFailed;
		}
		throw FlowUiException(makeError(code, ErrorSite::ViewportManagerInitialize, 0u, 0u,
										static_cast<std::uint32_t>(result)));
	}
}

storage::PixelFormat storageFormat(VkFormat format) {
	switch (format) {
	case VK_FORMAT_R8G8B8A8_UNORM:
		return storage::PixelFormat::Rgba8Unorm;
	case VK_FORMAT_R8G8B8A8_SRGB:
		return storage::PixelFormat::Rgba8Srgb;
	case VK_FORMAT_B8G8R8A8_UNORM:
		return storage::PixelFormat::Bgra8Unorm;
	case VK_FORMAT_B8G8R8A8_SRGB:
		return storage::PixelFormat::Bgra8Srgb;
	case VK_FORMAT_R16G16B16A16_SFLOAT:
		return storage::PixelFormat::Rgba16Float;
	default:
		throw FlowUiException(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
	}
}

} // namespace

ViewportStorageController::ViewportStorageController(storage::ActiveStorageSystem& storageSystem,
													 VulkanContext& context, WindowId owningWindow,
													 uint32_t frameCount)
	: ViewportRegistry(storageSystem, owningWindow, frameCount), vk(&context) {
	if (!context.device || !context.graphicsQ || context.graphicsQFamily == UINT32_MAX)
		throw FlowUiException(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportManagerInitialize));
	VkPhysicalDeviceProperties properties{};
	vkGetPhysicalDeviceProperties(context.phys, &properties);
	const auto maximumDimension =
		std::min(properties.limits.maxImageDimension2D, static_cast<uint32_t>(INT32_MAX));
	maximumExtent = {maximumDimension, maximumDimension};
	interop = ViewPortVulkanInterop{
		.instance = context.instance,
		.physicalDevice = context.phys,
		.device = context.device,
		.allocator = context.allocator,
		.graphicsQueue = context.graphicsQ,
		.graphicsQueueFamily = context.graphicsQFamily,
		.framesInFlight = framesInFlight,
		.graphicsDomainIdentity = storageSystem.graphicsDomainIdentity(),
		.deviceEpoch = storageSystem.graphicsDeviceEpoch(),
		.enabledCoreFeatures = context.enabledCoreFeatures,
		.graphicsQueueFlags = context.graphicsQueueFlags,
		.dynamicRenderingEnabled = context.dynamicRenderingEnabled,
		.sampledImageArrayNonUniformIndexingEnabled =
			context.sampledImageArrayNonUniformIndexingEnabled,
	};
}

Result<renderer::ViewportOutputConfiguration> ViewportStorageController::viewportConfiguration(
	const NativeViewportCreateInfo* info) const noexcept {
	renderer::ViewportOutputConfiguration result{};
	if (!info)
		return result;
	result.native = true;
	result.format = storage::fromVkFormat(
		info->colorFormat == VK_FORMAT_UNDEFINED ? VK_FORMAT_R8G8B8A8_UNORM : info->colorFormat);
	constexpr VkImageUsageFlags allowed =
		VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
		VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
		VK_IMAGE_USAGE_STORAGE_BIT;
	if (result.format == storage::PixelFormat::Undefined || (info->outputUsage & ~allowed))
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
	if (info->outputUsage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
		result.extraUsage = result.extraUsage | storage::ImageUsage::TransferSource;
	if (info->outputUsage & VK_IMAGE_USAGE_TRANSFER_DST_BIT)
		result.extraUsage = result.extraUsage | storage::ImageUsage::TransferDestination;
	if (info->outputUsage & VK_IMAGE_USAGE_STORAGE_BIT)
		result.extraUsage = result.extraUsage | storage::ImageUsage::Storage;
	return result;
}
void ViewportStorageController::destroyEncoder(ViewportRecord& record) {
	if (record.commonRenderer)
		record.commonRenderer->destroy(*vk, *storage);
}

void ViewportStorageController::prepareNativeInputs(ViewportRecord& record,
													const storage::FrameToken& frame) {
	if (!record.state.nativeProducer)
		return;
	auto& producer = *record.state.nativeProducer;
	producer.preparedInputs.clear();
	for (size_t inputIndex = 0; inputIndex < producer.inputs.size(); ++inputIndex) {
		TextureRef input = producer.inputs[inputIndex];
		const auto source = producer.viewportInputs[inputIndex];
		if (source.producer) {
			if (source.window != frame.window ||
				source.storageDomainIdentity != frame.domainIdentity ||
				source.producer.index >= recordSlots.size())
				throw FlowUiException(
					makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
			const auto* current = recordSlots[source.producer.index];
			if (!current || current->state.id != source.producer)
				throw FlowUiException(
					makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
			input = current->facadeAddress->textureRef();
		}
		const auto resolved = storage->resolveTexture(frame, input.handle);
		if (resolved.state != detail::storage::ResourceState::Ready)
			throw FlowUiException(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
		producer.preparedInputs.emplace_back(VulkanViewportSampledImage{
			.texture = input.handle,
			.imageView = resolved.nativeImageView,
			.sampler = resolved.nativeSampler,
			.extent = {static_cast<uint32_t>(std::max(0, input.sourceWidth)),
					   static_cast<uint32_t>(std::max(0, input.sourceHeight))}});
		if (std::find(commonTextures.begin(), commonTextures.end(), input.handle) ==
			commonTextures.end())
			commonTextures.emplace_back(input.handle);
	}
	auto resourceAccess = renderer::NativeResourceAccessFactory::create(*storage, frame);
	VulkanViewportPreparationContext preparation{.metrics = record.facadeAddress->metrics(),
												 .resources = resourceAccess,
												 .vulkan = &interop,
												 .inputs = producer.preparedInputs};
	const auto prepared = producer.prepare(preparation, frame.epoch);
	if (!prepared)
		throw FlowUiException(prepared.error());
	storage->trackUses(frame, producer.describeUses());
	admitNativeAccesses(record, frame);
}
void ViewportStorageController::prepareEncoder(ViewportRecord& record, VulkanUiRenderer& source) {
	if (!record.commonRenderer) {
		auto encoder = std::make_unique<VulkanUiRenderer>();
		try {
			encoder->initCommonTarget(*vk, source);
		} catch (...) {
			encoder->destroy(*vk, *storage);
			throw;
		}
		record.commonRenderer = std::move(encoder);
	}
}
void ViewportStorageController::encodeCommon(ViewportRecord& record,
											 const storage::FrameToken& frame) {
	if (!record.commonRenderer || !record.commonPacket)
		throw FlowUiException(
			makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportPrepare));
	if (record.active.images.empty())
		throw FlowUiException(
			makeError(ErrorCode::ViewportGenerationIncomplete, ErrorSite::ViewportPrepare));
	const auto& target = record.active.images[frame.frameSlot % record.active.images.size()];
	if (record.commonTarget.extent.width != target.width ||
		record.commonTarget.extent.height != target.height)
		throw FlowUiException(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportPrepare));
	const std::span<const render::FinalizedRenderPacket> layers{&*record.commonPacket, 1u};
	record.commonPrepared = record.commonRenderer->prepareFrame(
		*vk, *storage, frame, record.commonTarget, render::RenderInput{layers});
	record.commonPreparedValid = true;
}

ViewportStorageController::~ViewportStorageController() noexcept {
	if (!storage || !vk)
		return;
	for (auto& [_, record] : records) {
		if (record.state.nativeProducer &&
			record.state.nativeProducer->releaseReason() != NativeViewportReleaseReason::DeviceLost)
			record.state.nativeProducer->setReleaseReason(
				NativeViewportReleaseReason::WindowClosed);
		if (record.commonRenderer)
			record.commonRenderer->destroy(*vk, *storage);
#if FLOW_UI_DEV_MODE
		discard_dev_capture(record.pending_capture);
		discard_dev_capture(record.published_capture);
#endif
		for (TextureHandle texture : record.active.textures) {
			try {
				if (texture)
					storage->releaseAnonymousTexture(texture);
			} catch (...) {}
		}
		destroyCommands(record.active.commands);
		destroyImages(record.active.images);
		discardUnpublished(std::move(record.previousTargets));
	}
	for (RetiredViewportGeneration& generation : retired) {
		if (!generation.referencesReleased) {
			discardUnpublished(std::move(generation.targets));
			continue;
		}
		destroyCommands(generation.targets.commands);
		destroyImages(generation.targets.images);
	}
#if FLOW_UI_DEV_MODE
	for (auto& capture : retired_dev_captures) {
		capture.texture = {};
		discard_dev_capture(capture);
	}
#endif
}

#if FLOW_UI_DEV_MODE
bool ViewportStorageController::supports_dev_capture(
	storage::PixelFormat semanticFormat) const noexcept {
	const VkFormat format = storage::toVkFormat(semanticFormat);
	if (!vk || !vk->phys ||
		(format != VK_FORMAT_R8G8B8A8_UNORM && format != VK_FORMAT_R8G8B8A8_SRGB &&
		 format != VK_FORMAT_B8G8R8A8_UNORM && format != VK_FORMAT_B8G8R8A8_SRGB))
		return false;
	VkFormatProperties properties{};
	vkGetPhysicalDeviceFormatProperties(vk->phys, format, &properties);
	constexpr VkFormatFeatureFlags required = VK_FORMAT_FEATURE_TRANSFER_SRC_BIT |
											  VK_FORMAT_FEATURE_TRANSFER_DST_BIT |
											  VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
	return (properties.optimalTilingFeatures & required) == required;
}

ViewportDevCapture
ViewportStorageController::create_dev_capture(uint32_t width, uint32_t height,
											  storage::PixelFormat semanticFormat) {
	const VkFormat format = storage::toVkFormat(semanticFormat);
	if (!supports_dev_capture(semanticFormat) || !width || !height)
		throw FlowUiException(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
	constexpr uint64_t maximum_bytes = 64ull * 1024 * 1024;
	if (width > maximum_bytes / (static_cast<uint64_t>(height) * 4))
		throw FlowUiException(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportPrepare));
	const uint64_t bytes = static_cast<uint64_t>(width) * height * 4;
	if (bytes > maximum_bytes || dev_capture_bytes() > maximum_bytes - bytes)
		throw FlowUiException(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportPrepare));
	ViewportDevCapture capture{};
	const auto name = storage->intern("flowui.dev.viewport.observation");
	const auto pixel_format = storageFormat(format);
	try {
		capture.image.image = storage->createImage(storage::ImageDesc{
			.width = width,
			.height = height,
			.format = pixel_format,
			.usage = storage::ImageUsage::Sampled | storage::ImageUsage::TransferDestination,
			.memory = storage::MemoryPreference::DeviceLocal,
			.sharing = storage::ResourceSharing::AppShared,
			.access = storage::AccessMode::GpuWrite,
			.debugName = name});
		capture.image.view = storage->createImageView(
			capture.image.image, storage::ImageViewDesc{.format = pixel_format, .debugName = name});
		capture.image.nativeImage = storage->nativeImage(capture.image.image).nativeImage;
		capture.image.width = width;
		capture.image.height = height;
		capture.texture = storage->createAnonymousTexture(
			storage::TextureViewDesc{.imageView = capture.image.view,
									 .sampler = sampler,
									 .sourceWidth = static_cast<int32_t>(width),
									 .sourceHeight = static_cast<int32_t>(height)});
		capture.format = semanticFormat;
		return capture;
	} catch (...) {
		discard_dev_capture(capture);
		throw;
	}
}

void ViewportStorageController::discard_dev_capture(ViewportDevCapture& capture) noexcept {
	try {
		if (capture.texture)
			storage->releaseAnonymousTexture(capture.texture, capture.submission);
	} catch (...) {}
	try {
		if (capture.image.view)
			storage->releaseImageView(capture.image.view, capture.submission);
	} catch (...) {}
	try {
		if (capture.image.image)
			storage->releaseImage(capture.image.image, capture.submission);
	} catch (...) {}
	capture = {};
}

bool ViewportStorageController::retire_dev_capture(ViewportDevCapture& capture) noexcept {
	if (!capture.texture)
		return true;
	if (retired_dev_captures.size() == retired_dev_captures.capacity())
		return false;
	try {
		storage->releaseAnonymousTexture(capture.texture, capture.submission);
		retired_dev_captures.emplace_back(capture);
		capture = {};
		return true;
	} catch (...) {
		return false;
	}
}

void ViewportStorageController::collect_dev_captures() noexcept {
	for (auto iterator = retired_dev_captures.begin(); iterator != retired_dev_captures.end();) {
		if (!storage->textureRetirementComplete(iterator->texture)) {
			++iterator;
			continue;
		}
		iterator->texture = {};
		discard_dev_capture(*iterator);
		iterator = retired_dev_captures.erase(iterator);
	}
	for (auto& [name, record] : records) {
		if (record.flags.has_flag(ViewportRecordFlag::capture_release_requested)) {
			const bool pending_retired =
				!record.pending_capture.texture ||
				(record.pending_capture.submission && retire_dev_capture(record.pending_capture));
			const bool published_retired = retire_dev_capture(record.published_capture);
			if (pending_retired && published_retired)
				record.flags.set_flag(ViewportRecordFlag::capture_release_requested, false);
			continue;
		}
		auto& pending = record.pending_capture;
		if (pending.submission && pending.submission <= storage->completedSerial()) {
			if (!retire_dev_capture(record.published_capture))
				continue;
			record.published_capture = pending;
			pending = {};
		}
	}
}

uint64_t ViewportStorageController::dev_capture_bytes() const noexcept {
	uint64_t bytes = 0;
	const auto add = [&](const ViewportDevCapture& capture) {
		if (capture.image.image)
			bytes += static_cast<uint64_t>(capture.image.width) * capture.image.height * 4;
	};
	for (const auto& [name, record] : records) {
		add(record.pending_capture);
		add(record.published_capture);
	}
	for (const auto& capture : retired_dev_captures)
		add(capture);
	return bytes;
}
#endif

std::vector<ViewportFrameCommands> ViewportStorageController::createCommands() const {
	std::vector<ViewportFrameCommands> resources(framesInFlight);
	try {
		for (ViewportFrameCommands& entry : resources) {
			VulkanViewportCommandGroup candidate{};
			candidate.device = vk->device;
			candidate.domainIdentity = storage->graphicsDomainIdentity();
			candidate.deviceEpoch = storage->graphicsDeviceEpoch();
			VkCommandPoolCreateInfo info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
			info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
			info.queueFamilyIndex = vk->graphicsQFamily;
			vkCheck(vkCreateCommandPool(vk->device, &info, nullptr, &candidate.pool), *vk);
			VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
			allocate.commandPool = candidate.pool;
			allocate.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
			allocate.commandBufferCount = 1;
			vkCheck(vkAllocateCommandBuffers(vk->device, &allocate, &candidate.commandBuffer), *vk);
			const auto adopted =
				storage->adoptNativeGroup(std::move(candidate), {}, window,
										  storage->intern("FlowUi viewport secondary commands"));
			if (!adopted)
				throw FlowUiException(adopted.error());
			entry.group = *adopted;
			const auto* native = storage->nativeGroup(entry.group);
			if (!native)
				throw FlowUiException(
					makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportCreate));
			entry.pool = native->pool;
			entry.commandBuffer = native->commandBuffer;
		}
		return resources;
	} catch (...) {
		destroyCommands(resources);
		throw;
	}
}

void ViewportStorageController::destroyCommands(
	std::vector<ViewportFrameCommands>& commands) const noexcept {
	for (ViewportFrameCommands& entry : commands) {
		if (entry.group) {
			try {
				storage->releaseNativeGroup(entry.group);
			} catch (...) {
				detail::reportErrorEvent(
					{.error = detail::currentExceptionError(ErrorSite::ViewportDestroy),
					 .kind = ErrorEventKind::Reported});
			}
		}
	}
	commands.clear();
}

void ViewportStorageController::prepareTargetCommands(ViewportRecord& record,
													  const storage::FrameToken& frame) {
	if (frame.window != window || frame.frameSlot >= record.active.commands.size())
		throw FlowUiException(
			makeError(ErrorCode::ViewportGenerationIncomplete, ErrorSite::ViewportPrepare));
	const auto& commands = record.active.commands[frame.frameSlot];
	const std::array uses{storage::useOf(commands.group)};
	storage->trackUses(frame, uses);
	const auto* native = storage->nativeGroup(commands.group);
	if (!native || native->pool != commands.pool || native->commandBuffer != commands.commandBuffer)
		throw FlowUiException(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
}

ViewportImageResource ViewportStorageController::createImage(uint32_t width, uint32_t height,
															 VkFormat format,
															 storage::ImageUsage extraUsage) const {
	if (!width || !height)
		throw FlowUiException(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
	const storage::PixelFormat pixelFormat = storageFormat(format);
	const storage::StringId name = storage->intern("flowui.viewport.target");
	ViewportImageResource result{};
	const storage::ImageUsage image_usage =
		storage::ImageUsage::Sampled | storage::ImageUsage::ColorAttachment |
		storage::ImageUsage::TransferSource | storage::ImageUsage::TransferDestination | extraUsage;
	try {
		result.image = storage->createImage(storage::ImageDesc{
			.width = width,
			.height = height,
			.format = pixelFormat,
			.usage = image_usage,
			.memory = storage::MemoryPreference::DeviceLocal,
			.sharing = storage::ResourceSharing::WindowLocal,
			.access = storage::AccessMode::GpuWrite,
			.window = window,
			.debugName = name,
		});
		result.view = storage->createImageView(
			result.image, storage::ImageViewDesc{.format = pixelFormat, .debugName = name});
		const storage::NativeImageView native = storage->nativeImage(result.image);
		result.nativeImage = native.nativeImage;
		result.nativeView = storage->nativeImageView(result.view).nativeImageView;
		result.width = width;
		result.height = height;
		return result;
	} catch (...) {
		try {
			if (result.view)
				storage->releaseImageView(result.view);
		} catch (...) {}
		try {
			if (result.image)
				storage->releaseImage(result.image);
		} catch (...) {}
		throw;
	}
}

void ViewportStorageController::destroyImages(
	std::vector<ViewportImageResource>& images) const noexcept {
	for (ViewportImageResource& image : images) {
		try {
			if (image.view)
				storage->releaseImageView(image.view);
		} catch (...) {}
		try {
			if (image.image)
				storage->releaseImage(image.image);
		} catch (...) {}
	}
	images.clear();
}

ViewportTargetGeneration ViewportStorageController::buildTargets(uint32_t width, uint32_t height,
																 storage::PixelFormat format,
																 storage::ImageUsage extraUsage) {
	if (format != storage::PixelFormat::Rgba8Unorm && format != storage::PixelFormat::Rgba8Srgb &&
		format != storage::PixelFormat::Bgra8Unorm && format != storage::PixelFormat::Bgra8Srgb &&
		format != storage::PixelFormat::Rgba16Float)
		throw FlowUiException(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
	if (nextGeneration == std::numeric_limits<uint64_t>::max()) {
		::FlowUi::detail::terminateForFatalError(
			makeError(ErrorCode::ViewportGenerationExhausted, ErrorSite::ViewportCreate));
	}
	ViewportTargetGeneration result{};
	result.generation = nextGeneration++;
	try {
		result.commands = createCommands();
		result.images.reserve(framesInFlight);
		result.textures.reserve(framesInFlight);
		for (uint32_t slot = 0; slot < framesInFlight; ++slot) {
			result.images.emplace_back(
				createImage(width, height, storage::toVkFormat(format), extraUsage));
			const ViewportImageResource& image = result.images.back();
			result.textures.push_back(storage->createAnonymousTexture(storage::TextureViewDesc{
				.imageView = image.view,
				.sampler = sampler,
				.sourceWidth = static_cast<int32_t>(width),
				.sourceHeight = static_cast<int32_t>(height),
			}));
		}
		return result;
	} catch (...) {
		for (TextureHandle texture : result.textures) {
			try {
				if (texture)
					storage->releaseAnonymousTexture(texture);
			} catch (...) {}
		}
		destroyCommands(result.commands);
		destroyImages(result.images);
		throw;
	}
}

void ViewportStorageController::discardUnpublished(ViewportTargetGeneration&& generation) noexcept {
	for (TextureHandle texture : generation.textures) {
		try {
			if (texture)
				storage->releaseAnonymousTexture(texture);
		} catch (...) {}
	}
	destroyCommands(generation.commands);
	destroyImages(generation.images);
}

void ViewportStorageController::reserveRetirement() {
	retired.reserve(retired.size() + 1u);
}

void ViewportStorageController::retireTargets(ViewportTargetGeneration&& generation) {
	retired.push_back(RetiredViewportGeneration{std::move(generation)});
	destroyCommands(retired.back().targets.commands);
	for (TextureHandle texture : retired.back().targets.textures) {
		textureOwners.erase(texture.packed());
		storage->releaseAnonymousTexture(texture);
	}
	retired.back().referencesReleased = true;
}

void ViewportStorageController::collectRetired() {
	FLOWUI_MEMORY_DEMAND_RECORD(
		capacity_demand, FlowUi::detail::InitialCapacityTarget::viewports_retired, retired.size());
	for (auto it = retired.begin(); it != retired.end();) {
		if (!it->referencesReleased) {
			destroyCommands(it->targets.commands);
			for (const TextureHandle texture : it->targets.textures)
				storage->releaseAnonymousTexture(texture);
			it->referencesReleased = true;
		}
		const bool complete = std::all_of(
			it->targets.textures.begin(), it->targets.textures.end(),
			[this](TextureHandle texture) { return storage->textureRetirementComplete(texture); });
		if (!complete) {
			++it;
			continue;
		}
		destroyCommands(it->targets.commands);
		destroyImages(it->targets.images);
		it = retired.erase(it);
	}
}

} // namespace FlowUi::detail::manager_storage
