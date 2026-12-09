#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/ViewportStorageController.hpp"

#include <algorithm>
#include <array>

namespace FlowUi::detail::manager_storage {
namespace {
constexpr VkAccessFlags writeAccess =
	VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
	VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT |
	VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
constexpr VkAccessFlags readAccess =
	VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_INDEX_READ_BIT |
	VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT |
	VK_ACCESS_INPUT_ATTACHMENT_READ_BIT | VK_ACCESS_SHADER_READ_BIT |
	VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
	VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_HOST_READ_BIT | VK_ACCESS_MEMORY_READ_BIT;
[[nodiscard]] bool writes(const VulkanNativeResourceAccess& access) noexcept {
	return access.mode != VulkanNativeAccessMode::Read;
}
[[nodiscard]] bool sameObject(const VulkanNativeResourceAccess& left,
							  const VulkanNativeResourceAccess& right) noexcept {
	return left.kind == right.kind &&
		   (left.kind == VulkanNativeResourceKind::Buffer ? left.buffer == right.buffer
														  : left.image == right.image);
}
[[nodiscard]] bool sameRange(const VulkanNativeResourceAccess& left,
							 const VulkanNativeResourceAccess& right) noexcept {
	if (!sameObject(left, right))
		return false;
	if (left.kind == VulkanNativeResourceKind::Buffer)
		return left.offset == right.offset && left.size == right.size;
	const auto& first = left.subresources;
	const auto& second = right.subresources;
	return first.aspectMask == second.aspectMask && first.baseMipLevel == second.baseMipLevel &&
		   first.levelCount == second.levelCount && first.baseArrayLayer == second.baseArrayLayer &&
		   first.layerCount == second.layerCount;
}
[[nodiscard]] bool overlaps(const VulkanNativeResourceAccess& left,
							const VulkanNativeResourceAccess& right) noexcept {
	if (!sameObject(left, right))
		return false;
	if (left.kind == VulkanNativeResourceKind::Buffer)
		return left.offset < right.offset + right.size && right.offset < left.offset + left.size;
	const auto& first = left.subresources;
	const auto& second = right.subresources;
	return (first.aspectMask & second.aspectMask) != 0 &&
		   first.baseMipLevel < second.baseMipLevel + second.levelCount &&
		   second.baseMipLevel < first.baseMipLevel + first.levelCount &&
		   first.baseArrayLayer < second.baseArrayLayer + second.layerCount &&
		   second.baseArrayLayer < first.baseArrayLayer + first.layerCount;
}
[[nodiscard]] bool compatibleStages(const VulkanNativeResourceState& state) noexcept {
	if (!state.stages || (state.access & ~(readAccess | writeAccess)) != 0)
		return false;
	if ((state.stages & VK_PIPELINE_STAGE_ALL_COMMANDS_BIT) != 0)
		return true;
	const auto require = [&](VkAccessFlags access, VkPipelineStageFlags stages) noexcept {
		return (state.access & access) == 0 || (state.stages & stages) != 0;
	};
	constexpr VkPipelineStageFlags shaders =
		VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT |
		VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT |
		VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
		VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT;
	return require(VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
				   VK_PIPELINE_STAGE_TRANSFER_BIT) &&
		   require(VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
					   VK_ACCESS_UNIFORM_READ_BIT,
				   shaders) &&
		   require(VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
				   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
					   VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT) &&
		   require(VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
					   VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
				   VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
					   VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
					   VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT) &&
		   require(VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT,
				   VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT) &&
		   require(VK_ACCESS_INDIRECT_COMMAND_READ_BIT,
				   VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT) &&
		   require(VK_ACCESS_INPUT_ATTACHMENT_READ_BIT,
				   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT) &&
		   require(VK_ACCESS_HOST_READ_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT);
}
[[nodiscard]] bool validLayout(VkImageLayout layout) noexcept {
	return layout == VK_IMAGE_LAYOUT_GENERAL ||
		   layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ||
		   layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL ||
		   layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL ||
		   layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL ||
		   layout == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL ||
		   layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL ||
		   layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL ||
		   layout == VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL;
}
[[nodiscard]] bool validAccess(const VulkanNativeResourceAccess& access) noexcept {
	if (!compatibleStages(access.initialState) || !compatibleStages(access.recordingState) ||
		!compatibleStages(access.finalState))
		return false;
	if (access.mode != VulkanNativeAccessMode::Read &&
		access.mode != VulkanNativeAccessMode::Write &&
		access.mode != VulkanNativeAccessMode::ReadWrite)
		return false;
	const auto active = access.recordingState.access;
	if ((active & VK_ACCESS_HOST_WRITE_BIT) != 0 || (active & VK_ACCESS_HOST_READ_BIT) != 0 ||
		active == 0)
		return false;
	if (access.mode == VulkanNativeAccessMode::Read && (active & writeAccess) != 0)
		return false;
	if (writes(access) && (active & writeAccess) == 0)
		return false;
	if (access.mode == VulkanNativeAccessMode::ReadWrite && (active & readAccess) == 0)
		return false;
	if (access.kind == VulkanNativeResourceKind::Buffer)
		return access.buffer && !access.image && access.size != 0 && access.size != VK_WHOLE_SIZE &&
			   access.offset <= UINT64_MAX - access.size;
	if (access.kind != VulkanNativeResourceKind::Image || !access.image || access.buffer)
		return false;
	const auto& range = access.subresources;
	if (!range.aspectMask ||
		(range.aspectMask & ~(VK_IMAGE_ASPECT_COLOR_BIT | VK_IMAGE_ASPECT_DEPTH_BIT |
							  VK_IMAGE_ASPECT_STENCIL_BIT)) != 0 ||
		!range.levelCount || !range.layerCount || range.levelCount == VK_REMAINING_MIP_LEVELS ||
		range.layerCount == VK_REMAINING_ARRAY_LAYERS ||
		range.baseMipLevel > UINT32_MAX - range.levelCount ||
		range.baseArrayLayer > UINT32_MAX - range.layerCount)
		return false;
	if (!validLayout(access.recordingState.layout) || !validLayout(access.finalState.layout))
		return false;
	return validLayout(access.initialState.layout) ||
		   (access.initialState.layout == VK_IMAGE_LAYOUT_UNDEFINED &&
			access.initialState.access == 0 && writes(access));
}
[[nodiscard]] bool dependsOn(const ViewportRegistry& registry, const ViewportRecord& consumer,
							 ViewportId producer, uint32_t depth = 0) noexcept {
	if (depth > 128)
		return false;
	for (const auto dependency : consumer.state.inputs) {
		if (dependency == producer)
			return true;
		if (dependency.index >= registry.recordSlots.size())
			continue;
		const auto* upstream = registry.recordSlots[dependency.index];
		if (upstream && upstream->state.id == dependency &&
			dependsOn(registry, *upstream, producer, depth + 1))
			return true;
	}
	return false;
}
} // namespace

bool ViewportStorageController::nativeStagesSupported(VkPipelineStageFlags stages) const noexcept {
	if (!stages)
		return false;
	if ((stages & VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT) != 0 &&
		(interop.graphicsQueueFlags & VK_QUEUE_COMPUTE_BIT) == 0)
		return false;
	if ((stages & VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT) != 0 &&
		!interop.enabledCoreFeatures.geometryShader)
		return false;
	if ((stages & (VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT |
				   VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT)) != 0 &&
		!interop.enabledCoreFeatures.tessellationShader)
		return false;
	constexpr VkPipelineStageFlags supported =
		VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT |
		VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
		VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT |
		VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT |
		VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
		VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
		VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
		VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT |
		VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT |
		VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
	return (stages & ~supported) == 0;
}

void ViewportStorageController::admitNativeAccesses(ViewportRecord& record,
													const storage::FrameToken& frame) {
	if (pendingNativeEpoch_ != frame.epoch) {
		if (pendingNativeEpoch_ != 0 && !pendingNativeAccesses_.empty())
			throw FlowUiException(
				makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
		pendingNativeAccesses_.clear();
		pendingNativeEpoch_ = frame.epoch;
		std::erase_if(acceptedNativeAccesses_, [&](const auto& entry) noexcept {
			return !storage->nativeGroupRegistrationAlive(entry.access.owner);
		});
	}
	const auto* producer = record.state.nativeBinding.get<VulkanViewportProducer>();
	if (!producer)
		return;
	const auto accesses = producer->describeAccesses();
	if (accesses.size() > 4096 - pendingNativeAccesses_.size())
		throw FlowUiException(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportPrepare));
	size_t newRanges = 0;
	for (const auto& access : accesses)
		if (std::none_of(acceptedNativeAccesses_.begin(), acceptedNativeAccesses_.end(),
						 [&](const auto& accepted) noexcept {
							 return sameRange(accepted.access, access);
						 }) &&
			std::none_of(
				pendingNativeAccesses_.begin(), pendingNativeAccesses_.end(),
				[&](const auto& pending) noexcept { return sameRange(pending.access, access); }))
			++newRanges;
	if (newRanges > 4096 - acceptedNativeAccesses_.size())
		throw FlowUiException(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportPrepare));
	pendingNativeAccesses_.reserve(pendingNativeAccesses_.size() + accesses.size());
	acceptedNativeAccesses_.reserve(acceptedNativeAccesses_.size() + pendingNativeAccesses_.size() +
									accesses.size());
	for (const auto& access : accesses) {
		if (!validAccess(access) || !nativeStagesSupported(access.initialState.stages) ||
			!nativeStagesSupported(access.recordingState.stages) ||
			!nativeStagesSupported(access.finalState.stages) ||
			access.owner.kind != storage::ResourceKind::RendererObject ||
			access.owner.storageDomainIdentity != frame.domainIdentity ||
			access.owner.graphicsDomainIdentity != interop.graphicsDomainIdentity ||
			access.owner.deviceEpoch != interop.deviceEpoch ||
			!storage->nativeGroupRegistrationAlive(access.owner))
			throw FlowUiException(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
		const auto scope = storage->nativeGroupWindow(access.owner);
		if (!scope)
			throw FlowUiException(scope.error());
		if (*scope == InvalidWindowId &&
			(writes(access) || access.initialState != access.recordingState ||
			 access.recordingState != access.finalState))
			throw FlowUiException(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
		const VulkanNativeResourceState* previous = nullptr;
		const auto inspect = [&](const auto& entry, bool pending) {
			if (!overlaps(entry.access, access))
				return;
			if (entry.access.owner.packedHandle != access.owner.packedHandle ||
				!sameRange(entry.access, access))
				throw FlowUiException(
					makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
			if (pending && (writes(entry.access) || writes(access)) &&
				(entry.producer == record.state.id || !dependsOn(*this, record, entry.producer)))
				throw FlowUiException(
					makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
			previous = &entry.access.finalState;
		};
		for (const auto& entry : acceptedNativeAccesses_)
			inspect(entry, false);
		for (const auto& entry : pendingNativeAccesses_)
			inspect(entry, true);
		if (previous && *previous != access.initialState)
			throw FlowUiException(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
		storage->trackUses(frame, std::span(&access.owner, 1));
		pendingNativeAccesses_.emplace_back(NativeAccessEntry{access, record.state.id});
	}
}

void ViewportStorageController::recordNativeAccessBarriers(const ViewportRecord& record,
														   VkCommandBuffer commands,
														   bool before) const noexcept {
	for (const auto& entry : pendingNativeAccesses_) {
		if (entry.producer != record.state.id)
			continue;
		const auto& access = entry.access;
		const auto& source = before ? access.initialState : access.recordingState;
		const auto& destination = before ? access.recordingState : access.finalState;
		if (access.kind == VulkanNativeResourceKind::Buffer) {
			VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
			barrier.srcAccessMask = source.access;
			barrier.dstAccessMask = destination.access;
			barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			barrier.buffer = access.buffer;
			barrier.offset = access.offset;
			barrier.size = access.size;
			vkCmdPipelineBarrier(commands, source.stages, destination.stages, 0, 0, nullptr, 1,
								 &barrier, 0, nullptr);
		} else {
			VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
			barrier.srcAccessMask = source.access;
			barrier.dstAccessMask = destination.access;
			barrier.oldLayout = source.layout;
			barrier.newLayout = destination.layout;
			barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			barrier.image = access.image;
			barrier.subresourceRange = access.subresources;
			vkCmdPipelineBarrier(commands, source.stages, destination.stages, 0, 0, nullptr, 0,
								 nullptr, 1, &barrier);
		}
	}
}
void ViewportStorageController::commitNativeAccesses(uint64_t frameEpoch) noexcept {
	if (pendingNativeEpoch_ != frameEpoch)
		return;
	for (const auto& entry : pendingNativeAccesses_) {
		const auto existing =
			std::find_if(acceptedNativeAccesses_.begin(), acceptedNativeAccesses_.end(),
						 [&](const auto& accepted) noexcept {
							 return sameRange(accepted.access, entry.access);
						 });
		if (existing == acceptedNativeAccesses_.end())
			acceptedNativeAccesses_.emplace_back(entry);
		else
			*existing = entry;
	}
	pendingNativeAccesses_.clear();
	pendingNativeEpoch_ = 0;
}
void ViewportStorageController::cancelNativeAccesses(uint64_t frameEpoch) noexcept {
	if (pendingNativeEpoch_ == frameEpoch) {
		pendingNativeAccesses_.clear();
		pendingNativeEpoch_ = 0;
	}
}
} // namespace FlowUi::detail::manager_storage
