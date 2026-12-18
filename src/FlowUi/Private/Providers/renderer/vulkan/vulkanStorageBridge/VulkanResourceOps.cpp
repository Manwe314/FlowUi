#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/VulkanResourceOps.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererResourceAllocationConcept.hpp"

#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/StorageFormatConversions.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/Vma.hpp"
#include "FlowUi/Private/Core/Runtime/memory/StorageCalculations.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorCodeTypes.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorSites.hpp"

#include "FlowUi/Private/Core/Service/errorManagement/ErrorReporting.hpp"
#include "../vulkanService/VulkanTransferTiming.hpp"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace FlowUi::detail::renderer {
static_assert(RendererResourceAllocationConcept<VulkanResourceOps, VulkanGraphicsTypes>);

namespace {

[[nodiscard]] uint64_t acquireGraphicsDomainIdentity() noexcept {
	static std::atomic<uint64_t> nextIdentity{1};
	const auto identity = nextIdentity.fetch_add(1, std::memory_order_relaxed);
	if (identity == 0 || identity == UINT64_MAX)
		::FlowUi::detail::terminateForFatalError(
			makeError(ErrorCode::IdentitySpaceExhausted, ErrorSite::StorageInitialize));
	return identity;
}

[[nodiscard]] FlowUiError nativeError(const VulkanContext& context, VkResult result,
									  ErrorSite site) noexcept {
	context.observeNativeResult(result, site);
	ErrorCode code = ErrorCode::VulkanNativeCallFailed;
	if (result == VK_ERROR_DEVICE_LOST)
		code = ErrorCode::VulkanDeviceLost;
	else if (result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY)
		code = ErrorCode::AllocationFailed;
	return makeError(code, site, 0u, 0u, static_cast<std::uint32_t>(result));
}

[[nodiscard]] constexpr VmaMemoryUsage memoryUsage(storage::MemoryPreference preference) noexcept {
	switch (preference) {
	case storage::MemoryPreference::DeviceLocal:
		return VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
	case storage::MemoryPreference::HostVisible:
	case storage::MemoryPreference::HostCached:
		return VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
	default:
		return VMA_MEMORY_USAGE_AUTO;
	}
}

[[nodiscard]] Result<std::uint64_t> imageByteSize(const storage::ImageDesc& desc) noexcept {
	std::uint64_t totalBytes = 0;
	std::uint64_t width = desc.width;
	std::uint64_t height = desc.height;
	std::uint64_t depth = desc.depth;
	for (std::uint32_t mipIndex = 0; mipIndex < desc.mipLevels; ++mipIndex) {
		std::uint64_t mipBytes = width;
		for (const std::uint64_t factor : {height, depth, std::uint64_t{desc.layers},
										   std::uint64_t{storage::bytesPerPixel(desc.format)}}) {
			if (factor != 0 && mipBytes > UINT64_MAX / factor)
				return unexpectedError(
					makeError(ErrorCode::ArithmeticOverflow, ErrorSite::ResourceCreateImage));
			mipBytes *= factor;
		}
		if (mipBytes > UINT64_MAX - totalBytes)
			return unexpectedError(
				makeError(ErrorCode::ArithmeticOverflow, ErrorSite::ResourceCreateImage));
		totalBytes += mipBytes;
		width = std::max<std::uint64_t>(1, width / 2);
		height = std::max<std::uint64_t>(1, height / 2);
		depth = std::max<std::uint64_t>(1, depth / 2);
	}
	return totalBytes;
}

} // namespace

VulkanTransferPayload::~VulkanTransferPayload() noexcept {
	reset();
}
VulkanTransferPayload::VulkanTransferPayload(VulkanTransferPayload&& other) noexcept {
	*this = std::move(other);
}
VulkanTransferPayload& VulkanTransferPayload::operator=(VulkanTransferPayload&& other) noexcept {
	if (this != &other) {
		reset();
		staging_ = std::move(other.staging_);
		device_ = std::exchange(other.device_, VK_NULL_HANDLE);
		commandPool_ = std::exchange(other.commandPool_, VK_NULL_HANDLE);
		commandBuffer_ = std::exchange(other.commandBuffer_, VK_NULL_HANDLE);
	}
	return *this;
}
void VulkanTransferPayload::reset() noexcept {
	if (commandPool_ != VK_NULL_HANDLE)
		vkDestroyCommandPool(device_, commandPool_, nullptr);
	commandPool_ = VK_NULL_HANDLE;
	commandBuffer_ = VK_NULL_HANDLE;
	device_ = VK_NULL_HANDLE;
	staging_ = {};
}

bool VulkanResourceOps::ready() const noexcept {
	return context_.device != VK_NULL_HANDLE && context_.allocator != nullptr;
}

Result<VulkanTransferPayload>
VulkanResourceOps::prepareTransfer(const storage::UploadRequest& request,
								   std::span<const std::byte> bytes, VulkanBufferPayload* buffer,
								   VulkanImagePayload* image) noexcept {
	if (!ready() || request.byteCount == 0 || bytes.size() != request.byteCount ||
		(request.destination == storage::UploadDestination::Buffer && !buffer) ||
		(request.destination == storage::UploadDestination::Image && !image))
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceFlushUploads));
	VulkanTransferPayload transfer;
	transfer.device_ = context_.device;
	storage::BufferDesc stagingDesc{};
	stagingDesc.size = request.byteCount;
	stagingDesc.usage = storage::BufferUsage::TransferSource;
	stagingDesc.memory = storage::MemoryPreference::HostVisible;
	stagingDesc.access = storage::AccessMode::CpuWrite;
	stagingDesc.persistentlyMapped = true;
	auto staging = createBuffer(stagingDesc);
	if (!staging)
		return unexpectedError(staging.error());
	transfer.staging_ = std::move(*staging);
	const auto written = commitWrite(transfer.staging_, 0, bytes);
	if (!written)
		return unexpectedError(written.error());
	VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
	poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
	poolInfo.queueFamilyIndex = context_.graphicsQFamily;
	VkResult result =
		vkCreateCommandPool(context_.device, &poolInfo, nullptr, &transfer.commandPool_);
	if (result != VK_SUCCESS)
		return unexpectedError(nativeError(context_, result, ErrorSite::ResourceFlushUploads));
	VkCommandBufferAllocateInfo commandInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
	commandInfo.commandPool = transfer.commandPool_;
	commandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	commandInfo.commandBufferCount = 1;
	result = vkAllocateCommandBuffers(context_.device, &commandInfo, &transfer.commandBuffer_);
	if (result != VK_SUCCESS)
		return unexpectedError(nativeError(context_, result, ErrorSite::ResourceFlushUploads));
	VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	result = vkBeginCommandBuffer(transfer.commandBuffer_, &beginInfo);
	if (result != VK_SUCCESS)
		return unexpectedError(nativeError(context_, result, ErrorSite::ResourceFlushUploads));
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	VulkanTransferTiming::begin(context_, transfer.commandBuffer_);
#endif
	if (request.destination == storage::UploadDestination::Buffer) {
		const auto destination = nativeView(*buffer);
		if (destination.buffer == VK_NULL_HANDLE ||
			request.destinationBufferOffset > destination.size ||
			request.byteCount > destination.size - request.destinationBufferOffset)
			return unexpectedError(
				makeError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceEnqueueUpload));
		const VkBufferCopy copy{0, request.destinationBufferOffset, request.byteCount};
		vkCmdCopyBuffer(transfer.commandBuffer_, nativeView(transfer.staging_).buffer,
						destination.buffer, 1, &copy);
	} else {
		const auto destination = nativeView(*image);
		if (destination.image == VK_NULL_HANDLE)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceFlushUploads));
		VkImageMemoryBarrier toTransfer{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
		toTransfer.oldLayout = destination.layout;
		toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		toTransfer.image = destination.image;
		toTransfer.subresourceRange.aspectMask = image->aspectMask_;
		toTransfer.subresourceRange.baseMipLevel = request.imageRegion.mipLevel;
		toTransfer.subresourceRange.levelCount = 1;
		toTransfer.subresourceRange.baseArrayLayer = request.imageRegion.baseArrayLayer;
		toTransfer.subresourceRange.layerCount = request.imageRegion.layerCount;
		toTransfer.srcAccessMask = destination.layout == VK_IMAGE_LAYOUT_UNDEFINED
									   ? 0
									   : VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
		toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		vkCmdPipelineBarrier(
			transfer.commandBuffer_,
			destination.layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT
															: VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
			VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toTransfer);
		VkBufferImageCopy copy{};
		copy.imageSubresource.aspectMask = image->aspectMask_;
		copy.imageSubresource.mipLevel = request.imageRegion.mipLevel;
		copy.imageSubresource.baseArrayLayer = request.imageRegion.baseArrayLayer;
		copy.imageSubresource.layerCount = request.imageRegion.layerCount;
		copy.imageOffset = {static_cast<int32_t>(request.imageRegion.x),
							static_cast<int32_t>(request.imageRegion.y),
							static_cast<int32_t>(request.imageRegion.z)};
		copy.imageExtent = {request.imageRegion.width, request.imageRegion.height,
							request.imageRegion.depth};
		vkCmdCopyBufferToImage(transfer.commandBuffer_, nativeView(transfer.staging_).buffer,
							   destination.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
		VkImageMemoryBarrier toRead{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
		toRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		toRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		toRead.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		toRead.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		toRead.image = destination.image;
		toRead.subresourceRange = toTransfer.subresourceRange;
		toRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		toRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
		vkCmdPipelineBarrier(transfer.commandBuffer_, VK_PIPELINE_STAGE_TRANSFER_BIT,
							 VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1,
							 &toRead);
	}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	VulkanTransferTiming::end(context_, transfer.commandBuffer_);
#endif
	result = vkEndCommandBuffer(transfer.commandBuffer_);
	if (result != VK_SUCCESS)
		return unexpectedError(nativeError(context_, result, ErrorSite::ResourceFlushUploads));
	return transfer;
}

void VulkanResourceOps::completeTransfer(VulkanImagePayload& image) const noexcept {
	commitImageLayout(image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

VulkanBufferPayload::~VulkanBufferPayload() noexcept {
	reset();
}
VulkanBufferPayload::VulkanBufferPayload(VulkanBufferPayload&& other) noexcept {
	*this = std::move(other);
}
VulkanBufferPayload& VulkanBufferPayload::operator=(VulkanBufferPayload&& other) noexcept {
	if (this != &other) {
		reset();
		allocator_ = std::exchange(other.allocator_, nullptr);
		allocation_ = std::exchange(other.allocation_, nullptr);
		buffer_ = std::exchange(other.buffer_, VK_NULL_HANDLE);
		mapped_ = std::exchange(other.mapped_, nullptr);
		size_ = std::exchange(other.size_, 0);
		facts_ = std::exchange(other.facts_, {});
	}
	return *this;
}
void VulkanBufferPayload::reset() noexcept {
	if (buffer_ != VK_NULL_HANDLE)
		vmaDestroyBuffer(allocator_, buffer_, allocation_);
	allocator_ = nullptr;
	allocation_ = nullptr;
	buffer_ = VK_NULL_HANDLE;
	mapped_ = nullptr;
	size_ = 0;
	facts_ = {};
}

VulkanImagePayload::~VulkanImagePayload() noexcept {
	reset();
}
VulkanImagePayload::VulkanImagePayload(VulkanImagePayload&& other) noexcept {
	*this = std::move(other);
}
VulkanImagePayload& VulkanImagePayload::operator=(VulkanImagePayload&& other) noexcept {
	if (this != &other) {
		reset();
		allocator_ = std::exchange(other.allocator_, nullptr);
		allocation_ = std::exchange(other.allocation_, nullptr);
		image_ = std::exchange(other.image_, VK_NULL_HANDLE);
		facts_ = std::exchange(other.facts_, {});
		layout_ = std::exchange(other.layout_, VK_IMAGE_LAYOUT_UNDEFINED);
		aspectMask_ = std::exchange(other.aspectMask_, VK_IMAGE_ASPECT_COLOR_BIT);
	}
	return *this;
}
void VulkanImagePayload::reset() noexcept {
	if (image_ != VK_NULL_HANDLE)
		vmaDestroyImage(allocator_, image_, allocation_);
	allocator_ = nullptr;
	allocation_ = nullptr;
	image_ = VK_NULL_HANDLE;
	facts_ = {};
	layout_ = VK_IMAGE_LAYOUT_UNDEFINED;
	aspectMask_ = VK_IMAGE_ASPECT_COLOR_BIT;
}

VulkanImageViewPayload::~VulkanImageViewPayload() noexcept {
	reset();
}
VulkanImageViewPayload::VulkanImageViewPayload(VulkanImageViewPayload&& other) noexcept {
	*this = std::move(other);
}
VulkanImageViewPayload& VulkanImageViewPayload::operator=(VulkanImageViewPayload&& other) noexcept {
	if (this != &other) {
		reset();
		device_ = std::exchange(other.device_, VK_NULL_HANDLE);
		view_ = std::exchange(other.view_, VK_NULL_HANDLE);
	}
	return *this;
}
void VulkanImageViewPayload::reset() noexcept {
	if (view_ != VK_NULL_HANDLE)
		vkDestroyImageView(device_, view_, nullptr);
	device_ = VK_NULL_HANDLE;
	view_ = VK_NULL_HANDLE;
}

VulkanSamplerPayload::~VulkanSamplerPayload() noexcept {
	reset();
}
VulkanSamplerPayload::VulkanSamplerPayload(VulkanSamplerPayload&& other) noexcept {
	*this = std::move(other);
}
VulkanSamplerPayload& VulkanSamplerPayload::operator=(VulkanSamplerPayload&& other) noexcept {
	if (this != &other) {
		reset();
		device_ = std::exchange(other.device_, VK_NULL_HANDLE);
		sampler_ = std::exchange(other.sampler_, VK_NULL_HANDLE);
	}
	return *this;
}
void VulkanSamplerPayload::reset() noexcept {
	if (sampler_ != VK_NULL_HANDLE)
		vkDestroySampler(device_, sampler_, nullptr);
	device_ = VK_NULL_HANDLE;
	sampler_ = VK_NULL_HANDLE;
}

VulkanResourceOps::VulkanResourceOps(VulkanContext& context) noexcept
	: context_(context), domainIdentity_(acquireGraphicsDomainIdentity()) {}

Result<VulkanBufferPayload>
VulkanResourceOps::createBuffer(const storage::BufferDesc& desc) noexcept {
	if (!context_.allocator || context_.device == VK_NULL_HANDLE)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ResourceCreateBuffer));
	if (desc.size == 0 || storage::toVkBufferUsage(desc.usage) == 0 ||
		(desc.persistentlyMapped && (desc.size > std::numeric_limits<std::size_t>::max() ||
									 (desc.access != storage::AccessMode::CpuWrite &&
									  desc.access != storage::AccessMode::CpuAndGpuWrite))))
		return unexpectedError(
			makeError(ErrorCode::ResourceCreationFailed, ErrorSite::ResourceCreateBuffer));
	VkBufferCreateInfo bufferInfo{};
	bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
	bufferInfo.size = desc.size;
	bufferInfo.usage = storage::toVkBufferUsage(desc.usage);
	if (desc.access == storage::AccessMode::CpuWrite ||
		desc.access == storage::AccessMode::CpuAndGpuWrite)
		bufferInfo.usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
	bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	VmaAllocationCreateInfo allocationInfo{};
	allocationInfo.usage = memoryUsage(desc.memory);
	if (desc.persistentlyMapped)
		allocationInfo.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT |
							   VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
	VulkanBufferPayload candidate;
	candidate.allocator_ = context_.allocator;
	VmaAllocationInfo resultInfo{};
	const VkResult result =
		vmaCreateBuffer(context_.allocator, &bufferInfo, &allocationInfo, &candidate.buffer_,
						&candidate.allocation_, &resultInfo);
	if (result != VK_SUCCESS)
		return unexpectedError(nativeError(context_, result, ErrorSite::ResourceCreateBuffer));
	candidate.mapped_ = static_cast<std::byte*>(resultInfo.pMappedData);
	candidate.size_ = desc.size;
	VkMemoryPropertyFlags memoryProperties = 0;
	vmaGetAllocationMemoryProperties(context_.allocator, candidate.allocation_, &memoryProperties);
	candidate.facts_ = {.allocatedBytes = std::max<std::uint64_t>(desc.size, resultInfo.size),
						.memoryTypeIndex = resultInfo.memoryType,
						.hostCoherent =
							(memoryProperties & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0};
	return candidate;
}

Result<VulkanImagePayload> VulkanResourceOps::createImage(const storage::ImageDesc& desc) noexcept {
	if (!context_.allocator || context_.device == VK_NULL_HANDLE)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ResourceCreateImage));
	const VkFormat format = storage::toVkFormat(desc.format);
	if (desc.width == 0 || desc.height == 0 || desc.depth == 0 || desc.layers == 0 ||
		desc.mipLevels == 0 || format == VK_FORMAT_UNDEFINED ||
		storage::toVkImageUsage(desc.usage) == 0 || (desc.depth > 1 && desc.layers != 1) ||
		desc.mipLevels > std::bit_width(std::max({desc.width, desc.height, desc.depth})))
		return unexpectedError(
			makeError(ErrorCode::ResourceCreationFailed, ErrorSite::ResourceCreateImage));
	const auto requestedBytes = imageByteSize(desc);
	if (!requestedBytes)
		return unexpectedError(requestedBytes.error());
	VkImageCreateInfo imageInfo{};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = desc.depth > 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
	imageInfo.format = format;
	imageInfo.extent = VkExtent3D{desc.width, desc.height, desc.depth};
	imageInfo.mipLevels = desc.mipLevels;
	imageInfo.arrayLayers = desc.layers;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = storage::toVkImageUsage(desc.usage);
	imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	VmaAllocationCreateInfo allocationInfo{};
	allocationInfo.usage = memoryUsage(desc.memory);
	VulkanImagePayload candidate;
	candidate.allocator_ = context_.allocator;
	candidate.aspectMask_ =
		format == VK_FORMAT_D32_SFLOAT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
	VmaAllocationInfo resultInfo{};
	const VkResult result = vmaCreateImage(context_.allocator, &imageInfo, &allocationInfo,
										   &candidate.image_, &candidate.allocation_, &resultInfo);
	if (result != VK_SUCCESS)
		return unexpectedError(nativeError(context_, result, ErrorSite::ResourceCreateImage));
	candidate.facts_ = {.allocatedBytes = resultInfo.size > 0 ? resultInfo.size : *requestedBytes,
						.memoryTypeIndex = resultInfo.memoryType};
	return candidate;
}

Result<VulkanImageViewPayload>
VulkanResourceOps::createImageView(const VulkanImagePayload& image,
								   const storage::ImageDesc& imageDesc,
								   const storage::ImageViewDesc& desc) noexcept {
	if (context_.device == VK_NULL_HANDLE || image.image_ == VK_NULL_HANDLE ||
		image.allocator_ != context_.allocator)
		return unexpectedError(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceCreateImageView));
	if (desc.mipLevelCount == 0 || desc.arrayLayerCount == 0 ||
		(desc.format != storage::PixelFormat::Undefined && desc.format != imageDesc.format) ||
		desc.depthAspect != (image.aspectMask_ == VK_IMAGE_ASPECT_DEPTH_BIT) ||
		desc.baseMipLevel > imageDesc.mipLevels ||
		desc.mipLevelCount > imageDesc.mipLevels - desc.baseMipLevel ||
		desc.baseArrayLayer > imageDesc.layers ||
		desc.arrayLayerCount > imageDesc.layers - desc.baseArrayLayer)
		return unexpectedError(
			makeError(ErrorCode::ResourceCreationFailed, ErrorSite::ResourceCreateImageView));
	VkImageViewCreateInfo viewInfo{};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = image.image_;
	viewInfo.viewType = imageDesc.depth > 1 ? VK_IMAGE_VIEW_TYPE_3D
											: (desc.type == storage::ImageType::Image2DArray
												   ? VK_IMAGE_VIEW_TYPE_2D_ARRAY
												   : VK_IMAGE_VIEW_TYPE_2D);
	viewInfo.format = storage::toVkFormat(
		desc.format == storage::PixelFormat::Undefined ? imageDesc.format : desc.format);
	viewInfo.components.a =
		desc.opaque_alpha ? VK_COMPONENT_SWIZZLE_ONE : VK_COMPONENT_SWIZZLE_IDENTITY;
	viewInfo.subresourceRange.aspectMask =
		desc.depthAspect ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
	viewInfo.subresourceRange.baseMipLevel = desc.baseMipLevel;
	viewInfo.subresourceRange.levelCount = desc.mipLevelCount;
	viewInfo.subresourceRange.baseArrayLayer = desc.baseArrayLayer;
	viewInfo.subresourceRange.layerCount = desc.arrayLayerCount;
	VulkanImageViewPayload candidate;
	candidate.device_ = context_.device;
	const VkResult result =
		vkCreateImageView(context_.device, &viewInfo, nullptr, &candidate.view_);
	if (result != VK_SUCCESS)
		return unexpectedError(nativeError(context_, result, ErrorSite::ResourceCreateImageView));
	return candidate;
}

Result<VulkanSamplerPayload>
VulkanResourceOps::createSampler(const storage::SamplerDesc& desc) noexcept {
	if (context_.device == VK_NULL_HANDLE)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ResourceAcquireSampler));
	if (!std::isfinite(desc.minLod) || !std::isfinite(desc.maxLod) ||
		!std::isfinite(desc.maxAnisotropy) || desc.minLod > desc.maxLod)
		return unexpectedError(
			makeError(ErrorCode::ResourceCreationFailed, ErrorSite::ResourceAcquireSampler));
	VkSamplerCreateInfo samplerInfo{};
	samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	samplerInfo.minFilter = storage::toVkFilter(desc.minFilter);
	samplerInfo.magFilter = storage::toVkFilter(desc.magFilter);
	samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
	samplerInfo.addressModeU = storage::toVkAddressMode(desc.addressU);
	samplerInfo.addressModeV = storage::toVkAddressMode(desc.addressV);
	samplerInfo.addressModeW = storage::toVkAddressMode(desc.addressW);
	samplerInfo.minLod = desc.minLod;
	samplerInfo.maxLod = desc.maxLod;
	samplerInfo.anisotropyEnable = desc.anisotropy ? VK_TRUE : VK_FALSE;
	samplerInfo.maxAnisotropy = std::max(1.0f, desc.maxAnisotropy);
	samplerInfo.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
	VulkanSamplerPayload candidate;
	candidate.device_ = context_.device;
	const VkResult result =
		vkCreateSampler(context_.device, &samplerInfo, nullptr, &candidate.sampler_);
	if (result != VK_SUCCESS)
		return unexpectedError(nativeError(context_, result, ErrorSite::ResourceAcquireSampler));
	return candidate;
}

std::span<std::byte> VulkanResourceOps::mappedBytes(VulkanBufferPayload& buffer) const noexcept {
	if (buffer.allocator_ != context_.allocator || !buffer.mapped_ ||
		buffer.size_ > std::numeric_limits<std::size_t>::max())
		return {};
	return {buffer.mapped_, static_cast<std::size_t>(buffer.size_)};
}

Status VulkanResourceOps::commitWrite(VulkanBufferPayload& buffer, std::uint64_t offset,
									  std::span<const std::byte> bytes) const noexcept {
	const auto mapped = mappedBytes(buffer);
	if (mapped.empty() || offset > mapped.size() || bytes.size() > mapped.size() - offset)
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer));
	if (!bytes.empty())
		std::memmove(mapped.data() + offset, bytes.data(), bytes.size());
	return flushWrite(buffer, offset, bytes.size());
}

Status VulkanResourceOps::flushWrite(VulkanBufferPayload& buffer, std::uint64_t offset,
									 std::uint64_t byteCount) const noexcept {
	if (!buffer.mapped_)
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer));
	return flushWrite(nativeView(buffer), offset, byteCount);
}

Status VulkanResourceOps::flushWrite(VulkanBufferView buffer, std::uint64_t offset,
									 std::uint64_t byteCount) const noexcept {
	if (buffer.allocator != context_.allocator || !buffer.allocation ||
		buffer.buffer == VK_NULL_HANDLE || offset > buffer.size || byteCount > buffer.size - offset)
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer));
	if (byteCount == 0 || buffer.hostCoherent)
		return {};
	const VkResult result =
		vmaFlushAllocation(context_.allocator, buffer.allocation, offset, byteCount);
	if (result != VK_SUCCESS)
		return unexpectedError(nativeError(context_, result, ErrorSite::ResourceWriteBuffer));
	return {};
}

VulkanBufferView VulkanResourceOps::nativeView(const VulkanBufferPayload& buffer) const noexcept {
	if (buffer.allocator_ != context_.allocator)
		return {};
	return {buffer.allocator_, buffer.allocation_, buffer.buffer_, buffer.size_,
			buffer.facts_.hostCoherent};
}
VulkanImageView VulkanResourceOps::nativeView(const VulkanImagePayload& image) const noexcept {
	if (image.allocator_ != context_.allocator)
		return {};
	return {image.image_, image.layout_};
}
VkImageView VulkanResourceOps::nativeView(const VulkanImageViewPayload& view) const noexcept {
	return view.device_ == context_.device ? view.view_ : VK_NULL_HANDLE;
}
VkSampler VulkanResourceOps::nativeView(const VulkanSamplerPayload& sampler) const noexcept {
	return sampler.device_ == context_.device ? sampler.sampler_ : VK_NULL_HANDLE;
}
void VulkanResourceOps::commitImageLayout(VulkanImagePayload& image,
										  VkImageLayout layout) const noexcept {
	if (image.allocator_ == context_.allocator)
		image.layout_ = layout;
}
VulkanAllocationFacts
VulkanResourceOps::allocationFacts(const VulkanBufferPayload& buffer) const noexcept {
	return buffer.facts_;
}
VulkanAllocationFacts
VulkanResourceOps::allocationFacts(const VulkanImagePayload& image) const noexcept {
	return image.facts_;
}
VulkanAllocationFacts
VulkanResourceOps::allocationFacts(const VulkanTransferPayload& transfer) const noexcept {
	return allocationFacts(transfer.staging_);
}
void VulkanResourceOps::destroy(VulkanBufferPayload& buffer) const noexcept {
	buffer.reset();
}
void VulkanResourceOps::destroy(VulkanImagePayload& image) const noexcept {
	image.reset();
}
void VulkanResourceOps::destroy(VulkanImageViewPayload& view) const noexcept {
	view.reset();
}
void VulkanResourceOps::destroy(VulkanSamplerPayload& sampler) const noexcept {
	sampler.reset();
}
VulkanMemoryProperties VulkanResourceOps::memoryProperties() const noexcept {
	VulkanMemoryProperties properties;
	properties.heapIndices.fill(UINT32_MAX);
	if (context_.phys == VK_NULL_HANDLE)
		return properties;
	VkPhysicalDeviceMemoryProperties nativeProperties{};
	vkGetPhysicalDeviceMemoryProperties(context_.phys, &nativeProperties);
	properties.memoryTypeCount = nativeProperties.memoryTypeCount;
	for (std::uint32_t memoryTypeIndex = 0; memoryTypeIndex < nativeProperties.memoryTypeCount;
		 ++memoryTypeIndex)
		properties.heapIndices[memoryTypeIndex] =
			nativeProperties.memoryTypes[memoryTypeIndex].heapIndex;
	return properties;
}

} // namespace FlowUi::detail::renderer
