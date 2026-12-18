#include "FlowUi/Private/Contracts/renderer/RendererCompletionProof.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererConfigurationValidation.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/StorageFormatConversions.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/Vma.hpp"
#include "FlowUi/Private/Core/Runtime/memory/StorageCalculations.hpp"
#include "VulkanCpuTiming.hpp"
#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>

namespace FlowUi::detail::renderer {
void VulkanReadbackGroup::reset() noexcept {
	if (device && completion)
		vkDestroyFence(device, completion, nullptr);
	if (device && commandPool)
		vkDestroyCommandPool(device, commandPool, nullptr);
	if (allocator && buffer)
		vmaDestroyBuffer(allocator, buffer, allocation);
	allocator = nullptr;
	allocation = nullptr;
	device = VK_NULL_HANDLE;
	buffer = VK_NULL_HANDLE;
	commandPool = VK_NULL_HANDLE;
	commandBuffer = VK_NULL_HANDLE;
	completion = VK_NULL_HANDLE;
	mapped = nullptr;
}
VulkanReadbackGroup::~VulkanReadbackGroup() noexcept {
	reset();
}
VulkanReadbackGroup::VulkanReadbackGroup(VulkanReadbackGroup&& other) noexcept {
	*this = std::move(other);
}
VulkanReadbackGroup& VulkanReadbackGroup::operator=(VulkanReadbackGroup&& other) noexcept {
	if (this != &other) {
		reset();
		allocator = std::exchange(other.allocator, nullptr);
		allocation = std::exchange(other.allocation, nullptr);
		device = std::exchange(other.device, VK_NULL_HANDLE);
		buffer = std::exchange(other.buffer, VK_NULL_HANDLE);
		commandPool = std::exchange(other.commandPool, VK_NULL_HANDLE);
		commandBuffer = std::exchange(other.commandBuffer, VK_NULL_HANDLE);
		completion = std::exchange(other.completion, VK_NULL_HANDLE);
		mapped = std::exchange(other.mapped, nullptr);
		allocatedBytes = other.allocatedBytes;
		domainIdentity = other.domainIdentity;
		deviceEpoch = other.deviceEpoch;
	}
	return *this;
}
static_assert(RendererOwnedPayloadConcept<VulkanReadbackGroup> &&
			  storage::NativeObjectGroupDomainConcept<VulkanReadbackGroup>);
namespace {
[[nodiscard]] FlowUiError readbackError(ErrorCode code = ErrorCode::StoragePublicationFailed,
										VkResult native = VK_SUCCESS) noexcept {
	return makeError(code, ErrorSite::ResourceFlushUploads, InvalidWindowId, 0,
					 static_cast<uint32_t>(native));
}
void requireReadbackNative(VulkanRendererService& service, VkResult result) {
	service.deviceContext().observeNativeResult(result, ErrorSite::ResourceFlushUploads);
	if (result == VK_ERROR_DEVICE_LOST)
		service.markLost();
	if (result != VK_SUCCESS)
		throw FlowUiException(readbackError(result == VK_ERROR_DEVICE_LOST
												? ErrorCode::VulkanDeviceLost
												: ErrorCode::VulkanNativeCallFailed,
											result));
}
[[nodiscard]] WorkReport readbackReport(const VulkanReadbackRecord& record, uint64_t domain,
										uint64_t epoch, WorkReportOutcome outcome,
										WorkReportStage stage, FlowUiError error = {}) noexcept {
	return {.receipt = record.receipt,
			.error = error,
			.graphicsDomainIdentity = domain,
			.deviceEpoch = epoch,
			.attemptIdentity = record.reports.attemptIdentity(),
			.window = record.resourceOwner,
			.scope = storage::FrameScope::IndependentJob,
			.operation = WorkOperation::Observation,
			.outcome = outcome,
			.stage = stage};
}
} // namespace
Result<ReadbackTicket>
VulkanRendererService::requestReadback(const ReadbackRequest& request) noexcept {
	adoptPendingNativeLoss();
	if (!storage_ || snapshot_.state != RendererDomainState::Ready)
		return unexpectedError(readbackError(ErrorCode::ObjectNotInitialized));
	if (!request.source.handle ||
		request.source.storageDomainIdentity != storage_->storageDomainIdentity() ||
		!request.maximumBytes || ((request.extent.width == 0) != (request.extent.height == 0)))
		return unexpectedError(readbackError(ErrorCode::ResourceHandleInvalid));
	if (readbacks_.size() >= 64 || nextReadbackIdentity_ == UINT64_MAX)
		return unexpectedError(readbackError(ErrorCode::StorageCapacityExceeded));
	storage::TextureHandle frozen{};
	try {
		auto reports = workReports_.reserve(2);
		if (!reports)
			return unexpectedError(reports.error());
		uint32_t sourceRevision = 0;
		auto pin = storage_->pinTextureForReadback(request.source.handle, &sourceRevision);
		if (!pin)
			return unexpectedError(pin.error());
		frozen = *pin;
		auto observed = storage_->nativeTextureSource(frozen);
		if (!observed)
			throw FlowUiException(observed.error());
		const auto& source = *observed;
		if (source.viewDesc.depthAspect ||
			source.imageDesc.format == storage::PixelFormat::D32Float ||
			!storage::hasFlag(source.imageDesc.usage, storage::ImageUsage::TransferSource) ||
			source.imageDesc.depth != 1 || request.mipLevel >= source.viewDesc.mipLevelCount ||
			request.arrayLayer >= source.viewDesc.arrayLayerCount)
			throw FlowUiException(readbackError(ErrorCode::UnsupportedBuildFeature));
		if (source.nativeAccess.layout == VK_IMAGE_LAYOUT_UNDEFINED && source.pendingTransfers == 0)
			throw FlowUiException(readbackError(ErrorCode::FrameNotReady));
		const uint32_t mip = source.viewDesc.baseMipLevel + request.mipLevel;
		const uint32_t width = mip >= 32 ? 1 : std::max(1u, source.imageDesc.width >> mip);
		const uint32_t height = mip >= 32 ? 1 : std::max(1u, source.imageDesc.height >> mip);
		const PixelExtent extent = request.extent.drawable()
									   ? request.extent
									   : PixelExtent{width - std::min(width, request.x),
													 height - std::min(height, request.y)};
		if (!extent.drawable() || request.x > width || request.y > height ||
			extent.width > width - request.x || extent.height > height - request.y ||
			request.x > INT32_MAX || request.y > INT32_MAX)
			throw FlowUiException(readbackError(ErrorCode::AssetPayloadInvalid));
		const auto format = source.viewDesc.format == storage::PixelFormat::Undefined
								? source.imageDesc.format
								: source.viewDesc.format;
		const uint64_t pixelBytes = storage::bytesPerPixel(format);
		if (!pixelBytes || pixelBytes != storage::bytesPerPixel(source.imageDesc.format))
			throw FlowUiException(readbackError(ErrorCode::UnsupportedBuildFeature));
		VkFormatProperties formatProperties{};
		vkGetPhysicalDeviceFormatProperties(
			context_.phys, storage::toVkFormat(source.imageDesc.format), &formatProperties);
		if (!(formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_SRC_BIT))
			throw FlowUiException(readbackError(ErrorCode::UnsupportedBuildFeature));
		VkPhysicalDeviceProperties properties{};
		vkGetPhysicalDeviceProperties(context_.phys, &properties);
		const uint64_t rowBytes = static_cast<uint64_t>(extent.width) * pixelBytes;
		const uint64_t alignment = std::max<uint64_t>(
			{4, pixelBytes, properties.limits.optimalBufferCopyRowPitchAlignment});
		if (rowBytes > UINT64_MAX - (alignment - 1))
			throw FlowUiException(readbackError(ErrorCode::StorageCapacityExceeded));
		const uint64_t paddedRowBytes = (rowBytes + alignment - 1) / alignment * alignment;
		if (paddedRowBytes / pixelBytes > UINT32_MAX ||
			paddedRowBytes > request.maximumBytes / extent.height ||
			rowBytes > std::numeric_limits<size_t>::max() / extent.height)
			throw FlowUiException(readbackError(ErrorCode::StorageBudgetExceeded));
		const uint64_t stagingBytes = paddedRowBytes * extent.height;
		const uint64_t imageBytes = rowBytes * extent.height;
		if (imageBytes > UINT64_MAX - stagingBytes)
			throw FlowUiException(readbackError(ErrorCode::StorageBudgetExceeded));
		const uint64_t reservedBytes = stagingBytes + imageBytes;
		constexpr uint64_t maximumPendingBytes = 256u * 1024u * 1024u;
		if (reservedBytes > maximumPendingBytes ||
			reservedReadbackBytes_ > maximumPendingBytes - reservedBytes)
			throw FlowUiException(readbackError(ErrorCode::StorageBudgetExceeded));
		auto record = std::make_unique<VulkanReadbackRecord>();
		record->reports = std::move(*reports);
		record->frozen = frozen;
		record->ticket = {nextReadbackIdentity_++, snapshot_.domainIdentity, snapshot_.deviceEpoch};
		record->image.extent = extent;
		record->image.rowStrideBytes = rowBytes;
		record->image.format = format;
		record->image.sourceTexture = request.source.handle;
		record->image.sourceStorageDomainIdentity = request.source.storageDomainIdentity;
		record->image.sourcePublicationRevision = sourceRevision;
		record->resourceOwner = source.imageDesc.window;
		record->image.bytes.resize(static_cast<size_t>(rowBytes * extent.height));
		record->stagingRowStride = paddedRowBytes;
		record->reservedBytes = reservedBytes;
		record->x = request.x;
		record->y = request.y;
		record->mipLevel = mip;
		record->arrayLayer = source.viewDesc.baseArrayLayer + request.arrayLayer;
		readbacks_.reserve(64);
		const auto ticket = record->ticket;
		readbacks_.emplace_back(std::move(record));
		reservedReadbackBytes_ += reservedBytes;
		frozen = {};
		return ticket;
	} catch (...) {
		if (frozen)
			storage_->releaseReadbackPin(frozen);
		return unexpectedError(detail::currentExceptionError(ErrorSite::ResourceFlushUploads));
	}
}
Result<ReadbackPoll> VulkanRendererService::pollReadback(ReadbackTicket ticket) noexcept {
	adoptPendingNativeLoss();
	const auto found =
		std::find_if(readbacks_.begin(), readbacks_.end(), [ticket](const auto& record) noexcept {
			return record->ticket == ticket && !record->releaseRequested;
		});
	if (found == readbacks_.end())
		return unexpectedError(readbackError(ErrorCode::ResourceHandleInvalid));
	auto& record = **found;
	if (snapshot_.state == RendererDomainState::Lost && record.state == ReadbackState::Pending) {
		record.state = ReadbackState::Failed;
		record.error = readbackError(ErrorCode::VulkanDeviceLost);
		record.reports.publish(readbackReport(record, snapshot_.domainIdentity,
											  snapshot_.deviceEpoch, WorkReportOutcome::Lost,
											  WorkReportStage::Domain, record.error));
	}
	ReadbackPoll result{
		.error = record.error, .submissionSerial = record.receipt.serial, .state = record.state};
	if (record.state == ReadbackState::Ready) {
		result.image.emplace(std::move(record.image));
		record.state = ReadbackState::Consumed;
	}
	return result;
}
Status VulkanRendererService::cancelReadback(ReadbackTicket ticket) noexcept {
	adoptPendingNativeLoss();
	const auto found =
		std::find_if(readbacks_.begin(), readbacks_.end(), [ticket](const auto& record) noexcept {
			return record->ticket == ticket && !record->releaseRequested;
		});
	if (found == readbacks_.end())
		return unexpectedError(readbackError(ErrorCode::ResourceHandleInvalid));
	auto& record = **found;
	if (record.state == ReadbackState::Consumed || record.state == ReadbackState::Failed ||
		record.state == ReadbackState::Cancelled)
		return {};
	record.state = ReadbackState::Cancelled;
	record.image.bytes.clear();
	if (!record.submitted) {
		if (record.frozen) {
			storage_->releaseReadbackPin(record.frozen);
			record.frozen = {};
		}
		record.reports.publish(readbackReport(record, snapshot_.domainIdentity,
											  snapshot_.deviceEpoch, WorkReportOutcome::Cancelled,
											  WorkReportStage::Preparation));
		record.reports.reset();
	}
	return {};
}
Status VulkanRendererService::releaseReadback(ReadbackTicket ticket) noexcept {
	adoptPendingNativeLoss();
	const auto canceled = cancelReadback(ticket);
	if (!canceled)
		return canceled;
	const auto found =
		std::find_if(readbacks_.begin(), readbacks_.end(),
					 [ticket](const auto& record) noexcept { return record->ticket == ticket; });
	auto& record = **found;
	record.releaseRequested = true;
	if (!record.submitted) {
		reservedReadbackBytes_ -= record.reservedBytes;
		readbacks_.erase(found);
	}
	return {};
}
Result<ProgressReport> VulkanRendererService::progressReadbacks(ProgressBudget budget) noexcept {
	adoptPendingNativeLoss();
	if (terminalPreparing_ || !storage_ ||
		(snapshot_.state != RendererDomainState::Ready &&
		 snapshot_.state != RendererDomainState::Draining))
		return unexpectedError(readbackError(ErrorCode::ObjectNotInitialized));
	ProgressReport report{};
	for (uint32_t observedCount = 0;
		 observedCount < budget.maximumCompletions && !readbacks_.empty(); ++observedCount) {
		const size_t index = readbackProgressCursor_ % readbacks_.size();
		auto& record = *readbacks_[index];
		readbackProgressCursor_ = (index + 1u) % readbacks_.size();
		try {
			if (record.submitted) {
				const auto* group = storage_->nativeGroup(record.group);
				if (!group)
					throw FlowUiException(readbackError(ErrorCode::ResourceHandleInvalid));
				if (!record.proved) {
					const VkResult status = vkGetFenceStatus(context_.device, group->completion);
					context_.observeNativeResult(status, ErrorSite::ResourceFlushUploads);
					if (status == VK_NOT_READY) {
						report.remaining = true;
						continue;
					}
					if (status != VK_SUCCESS) {
						markLost();
						throw FlowUiException(readbackError(status == VK_ERROR_DEVICE_LOST
																? ErrorCode::VulkanDeviceLost
																: ErrorCode::VulkanNativeCallFailed,
															status));
					}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
					resolveIndependentGpuTiming(record.gpuQueries);
#endif
					if (record.state != ReadbackState::Cancelled) {
						try {
								FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder_, devSystems::TimingCategory::DevTool,
									devSystems::TimingZoneRole::DevToolWork, "flowui.dev.readback_host_copy");
							requireReadbackNative(*this, vmaInvalidateAllocation(context_.allocator,
																				 group->allocation,
																				 0, VK_WHOLE_SIZE));
							for (uint32_t row = 0; row < record.image.extent.height; ++row)
								std::memcpy(record.image.bytes.data() +
												row * record.image.rowStrideBytes,
											group->mapped + row * record.stagingRowStride,
											static_cast<size_t>(record.image.rowStrideBytes));
							record.state = ReadbackState::Ready;
						} catch (...) {
							if (snapshot_.state == RendererDomainState::Lost)
								throw;
							record.error =
								detail::currentExceptionError(ErrorSite::ResourceFlushUploads);
							record.state = ReadbackState::Failed;
							record.image.bytes.clear();
						}
					}
					storage_->noteCompleted(CompletionProofAuthority::observe(record.receipt));
					record.proved = true;
					record.reports.publish(readbackReport(
						record, snapshot_.domainIdentity, snapshot_.deviceEpoch,
						WorkReportOutcome::Completed, WorkReportStage::Completion, record.error));
					++report.deliveredCompletions;
				}
				storage_->releaseNativeGroup(record.group, record.receipt.serial);
				record.group = {};
				record.submitted = false;
				if (record.releaseRequested) {
					reservedReadbackBytes_ -= record.reservedBytes;
					readbacks_.erase(readbacks_.begin() + static_cast<std::ptrdiff_t>(index));
				}
				continue;
			}
			if (record.state != ReadbackState::Pending)
				continue;
			auto source = storage_->nativeTextureSource(record.frozen);
			if (!source)
				throw FlowUiException(source.error());
			if (source->state == storage::ResourceState::Failed)
				throw FlowUiException(readbackError());
			if (source->state != storage::ResourceState::Ready ||
				source->nativeAccess.layout == VK_IMAGE_LAYOUT_UNDEFINED) {
				report.remaining = true;
				continue;
			}
			if (source->nativeAccess.layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
				source->nativeAccess.layout != VK_IMAGE_LAYOUT_GENERAL)
				throw FlowUiException(readbackError(ErrorCode::UnsupportedBuildFeature));
			VulkanReadbackGroup candidate{};
			candidate.device = context_.device;
			candidate.allocator = context_.allocator;
			candidate.domainIdentity = resourceOps_.domainIdentity();
			candidate.deviceEpoch = resourceOps_.deviceEpoch();
			VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
			bufferInfo.size = record.stagingRowStride * record.image.extent.height;
			bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
			VmaAllocationCreateInfo allocationInfo{};
			allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
			allocationInfo.flags =
				VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
			VmaAllocationInfo allocated{};
			requireReadbackNative(*this, vmaCreateBuffer(context_.allocator, &bufferInfo,
														 &allocationInfo, &candidate.buffer,
														 &candidate.allocation, &allocated));
			candidate.mapped = static_cast<std::byte*>(allocated.pMappedData);
			candidate.allocatedBytes = allocated.size;
			if (!candidate.mapped)
				throw FlowUiException(readbackError(ErrorCode::ResourceCreationFailed));
			VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
			poolInfo.queueFamilyIndex = context_.graphicsQFamily;
			requireReadbackNative(*this, vkCreateCommandPool(context_.device, &poolInfo, nullptr,
															 &candidate.commandPool));
			VkCommandBufferAllocateInfo commandInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
			commandInfo.commandPool = candidate.commandPool;
			commandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
			commandInfo.commandBufferCount = 1;
			requireReadbackNative(*this, vkAllocateCommandBuffers(context_.device, &commandInfo,
																  &candidate.commandBuffer));
			VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
			requireReadbackNative(
				*this, vkCreateFence(context_.device, &fenceInfo, nullptr, &candidate.completion));
			VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
			begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
			requireReadbackNative(*this, vkBeginCommandBuffer(candidate.commandBuffer, &begin));
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
			const auto appTick = timingRecorder_ ? timingRecorder_->currentAppTick() : 0u;
			devSystems::GpuTimingCommandContext gpuRecording{};
			if (gpuTiming_ && appTick != 0u)
				gpuRecording = gpuTiming_->beginIndependentRecording(
					context_, record.gpuQueries, candidate.commandBuffer, appTick,
					devSystems::GpuTimingScope::Readback);
#endif
			VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
			barrier.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
			barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			barrier.oldLayout = source->nativeAccess.layout;
			barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			barrier.image = source->nativeAccess.image;
			barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, record.mipLevel, 1,
										record.arrayLayer, 1};
			vkCmdPipelineBarrier(candidate.commandBuffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
								 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
								 &barrier);
			VkBufferImageCopy copy{};
			copy.bufferRowLength = static_cast<uint32_t>(
				record.stagingRowStride / storage::bytesPerPixel(record.image.format));
			copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, record.mipLevel, record.arrayLayer,
									 1};
			copy.imageOffset = {static_cast<int32_t>(record.x), static_cast<int32_t>(record.y), 0};
			copy.imageExtent = {record.image.extent.width, record.image.extent.height, 1};
			vkCmdCopyImageToBuffer(candidate.commandBuffer, source->nativeAccess.image,
								   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, candidate.buffer, 1,
								   &copy);
			std::swap(barrier.oldLayout, barrier.newLayout);
			barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
			vkCmdPipelineBarrier(candidate.commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
								 VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1,
								 &barrier);
			VkMemoryBarrier hostVisibility{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
			hostVisibility.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			hostVisibility.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
			vkCmdPipelineBarrier(candidate.commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
								 VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &hostVisibility, 0, nullptr, 0,
								 nullptr);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
			if (gpuRecording.timing)
				gpuRecording.timing->endFrameRecording(gpuRecording, candidate.commandBuffer);
#endif
			requireReadbackNative(*this, vkEndCommandBuffer(candidate.commandBuffer));
			const std::array dependencies{storage::useOf(record.frozen)};
			auto group =
				storage_->adoptNativeGroup(std::move(candidate), dependencies, InvalidWindowId,
										   storage_->intern("FlowUi independent image readback"));
			if (!group)
				throw FlowUiException(group.error());
			record.group = *group;
			const std::array uses{storage::useOf(record.group)};
			auto preparation = storage_->reserveJob(uses);
			if (!preparation)
				throw FlowUiException(preparation.error());
			const auto receipt = preparation->submission();
			const auto* native = storage_->nativeGroup(record.group);
			VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
			submit.commandBufferCount = 1;
			submit.pCommandBuffers = &native->commandBuffer;
			// No application code runs between releasing the exclusion and queue admission on this
			// owner thread.
			storage_->releaseReadbackPin(record.frozen);
			record.frozen = {};
			context_.nativeWorkMayHaveEscaped.store(true, std::memory_order_release);
			nativeGraphicsRetired_ = false;
				const VkResult submitted = FLOWUI_VULKAN_TIMED_CALL(timingRecorder_, receipt.window,
					DevTool, DevToolWork, "flowui.dev.readback_queue_submit",
					vkQueueSubmit(context_.graphicsQ, 1, &submit, native->completion));
			context_.observeNativeResult(submitted, ErrorSite::ResourceFlushUploads);
			record.receipt = receipt;
			if (submitted != VK_SUCCESS) {
				storage_->quarantineJob(std::move(*preparation));
				record.submitted = true;
				const auto error = readbackError(submitted == VK_ERROR_DEVICE_LOST
													 ? ErrorCode::VulkanDeviceLost
													 : ErrorCode::VulkanNativeCallFailed,
												 submitted);
				record.reports.publish(readbackReport(
					record, snapshot_.domainIdentity, snapshot_.deviceEpoch,
					WorkReportOutcome::Quarantined, WorkReportStage::Submission, error));
				markLost();
				throw FlowUiException(error);
			}
			const auto committed = storage_->commitJob(std::move(*preparation), receipt);
			record.submitted = true;
			if (!committed) {
				record.reports.publish(
					readbackReport(record, snapshot_.domainIdentity, snapshot_.deviceEpoch,
								   WorkReportOutcome::Quarantined, WorkReportStage::Submission,
								   committed.error()));
				markLost();
				throw FlowUiException(committed.error());
			}
			record.accepted = true;
			const auto accepted = readbackReport(record, snapshot_.domainIdentity, snapshot_.deviceEpoch,
				WorkReportOutcome::Accepted, WorkReportStage::Submission);
			record.reports.publish(accepted);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
			if (gpuTiming_)
				gpuTiming_->markSubmitted(record.gpuQueries.slot, accepted);
#endif
			report.remaining = true;
		} catch (...) {
			if (snapshot_.state == RendererDomainState::Lost) {
				record.error = detail::currentExceptionError(ErrorSite::ResourceFlushUploads);
				return unexpectedError(record.error);
			}
			if (record.proved)
				return unexpectedError(
					detail::currentExceptionError(ErrorSite::ResourceFlushUploads));
			record.error = detail::currentExceptionError(ErrorSite::ResourceFlushUploads);
			record.state = ReadbackState::Failed;
			if (record.submitted) {
				const auto completionFailure = record.error;
				markLost();
				record.error = completionFailure;
				return unexpectedError(record.error);
			}
			if (record.frozen) {
				storage_->releaseReadbackPin(record.frozen);
				record.frozen = {};
			}
			if (record.group) {
				storage_->releaseNativeGroup(record.group);
				record.group = {};
			}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
			record.gpuQueries.reset();
#endif
			record.reports.publish(readbackReport(
				record, snapshot_.domainIdentity, snapshot_.deviceEpoch,
				WorkReportOutcome::RejectedNoWork, WorkReportStage::Preparation, record.error));
			record.reports.reset();
			record.image.bytes.clear();
		}
	}
	for (const auto& record : readbacks_)
		report.remaining =
			report.remaining || record->submitted || record->state == ReadbackState::Pending;
	return report;
}
Status VulkanRendererService::releaseReadbackOwners() noexcept try {
	if (!storage_)
		return {};
	for (auto& record : readbacks_) {
		if (record->frozen) {
			storage_->releaseReadbackPin(record->frozen);
			record->frozen = {};
		}
		if (record->group) {
			storage_->releaseNativeGroup(record->group, record->receipt.serial);
			record->group = {};
		}
		record->reports.reset();
	}
	readbacks_.clear();
	reservedReadbackBytes_ = 0;
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppDestroyWindow));
}
void VulkanRendererService::releaseReadbacks() noexcept {
	if (const auto released = releaseReadbackOwners(); !released)
		FlowUi::detail::terminateForFatalError(released.error());
}
} // namespace FlowUi::detail::renderer

namespace FlowUi::detail::renderer {
Status VulkanRendererService::drainReadbacks() noexcept {
	adoptPendingNativeLoss();
	if (!storage_)
		return {};
	while (true) {
		const auto progressed = progressReadbacks({.maximumCompletions = 32});
		if (!progressed)
			return unexpectedError(progressed.error());
		bool pending = false;
		for (const auto& record : readbacks_) {
			if (record->state == ReadbackState::Pending || record->submitted)
				pending = true;
			if (!record->submitted || record->proved)
				continue;
			const auto* group = storage_->nativeGroup(record->group);
			if (!group)
				return unexpectedError(readbackError(ErrorCode::ResourceHandleInvalid));
			const VkResult waited = FLOWUI_VULKAN_WAIT(timingRecorder_, record->receipt.window,
				"flowui.wait.readback_fence",
				vkWaitForFences(context_.device, 1, &group->completion, VK_TRUE, UINT64_MAX));
			context_.observeNativeResult(waited, ErrorSite::ResourceFlushUploads);
			if (waited != VK_SUCCESS) {
				markLost();
				return unexpectedError(readbackError(waited == VK_ERROR_DEVICE_LOST
														 ? ErrorCode::VulkanDeviceLost
														 : ErrorCode::VulkanNativeCallFailed,
													 waited));
			}
		}
		if (!pending)
			return {};
		if (storage_->hasPendingUploads()) {
			const auto uploads = drainTransfers();
			if (!uploads)
				return uploads;
		} else if (std::none_of(readbacks_.begin(), readbacks_.end(),
								[](const auto& record) noexcept { return record->submitted; })) {
			// An unproduced logical source is never produced implicitly during cleanup.
			for (auto& record : readbacks_)
				if (record->state == ReadbackState::Pending) {
					record->state = ReadbackState::Failed;
					record->error = readbackError(ErrorCode::FrameNotReady);
					if (record->frozen) {
						storage_->releaseReadbackPin(record->frozen);
						record->frozen = {};
					}
					record->reports.publish(
						readbackReport(*record, snapshot_.domainIdentity, snapshot_.deviceEpoch,
									   WorkReportOutcome::RejectedNoWork,
									   WorkReportStage::Preparation, record->error));
					record->reports.reset();
				}
		}
	}
}
} // namespace FlowUi::detail::renderer

namespace FlowUi::detail::renderer {
Status VulkanRendererService::initializeOffscreenDomain(const AppConfig& configuration,
														const Manifest::Options& options) noexcept {
	if (snapshot_.state != RendererDomainState::Uninitialized ||
		context_.instance != VK_NULL_HANDLE)
		return unexpectedError(readbackError(ErrorCode::ObjectAlreadyInitialized));
	if (const auto valid = validateRendererConfiguration(configuration.renderer); !valid)
		return valid;
	if (configuration.renderer.initializationModel != RendererInitializationModel::Immediate)
		return unexpectedError(readbackError(ErrorCode::RendererConfigurationInvalid));
	const auto configured = configureOptions(options);
	if (!configured)
		return configured;
	auto lifecycle = workReports_.reserve(5);
	if (!lifecycle)
		return unexpectedError(lifecycle.error());
	domainLifecycleReports_ = std::move(*lifecycle);
	domainLifecycleReports_.publish(
		RuntimeEvent{.graphicsDomainIdentity = resourceOps_.domainIdentity(),
					 .deviceEpoch = resourceOps_.deviceEpoch(),
					 .domainState = RendererDomainState::Initializing,
					 .kind = RuntimeEventKind::DomainState});
	try {
		context_.createInstance(configuration, {});
		context_.pickPhysicalDevice(configuration, VK_NULL_HANDLE);
		context_.createDevice(configuration);
		snapshot_ = {.domainIdentity = resourceOps_.domainIdentity(),
					 .deviceEpoch = resourceOps_.deviceEpoch(),
					 .state = RendererDomainState::Ready,
					 .storageAttached = false};
		domainLifecycleReports_.publish(
			RuntimeEvent{.graphicsDomainIdentity = snapshot_.domainIdentity,
						 .deviceEpoch = snapshot_.deviceEpoch,
						 .domainState = RendererDomainState::Ready,
						 .kind = RuntimeEventKind::DomainState});
		return {};
	} catch (...) {
		return unexpectedError(detail::currentExceptionError(ErrorSite::AppInitialize));
	}
}
} // namespace FlowUi::detail::renderer
