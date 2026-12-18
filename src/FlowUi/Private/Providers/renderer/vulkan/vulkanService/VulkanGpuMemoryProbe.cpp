#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanGpuMemoryProbe.hpp"
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/Vma.hpp"
#include <array>
#include <chrono>
#include <utility>

namespace FlowUi::detail::renderer {
using namespace devSystems;
namespace {
[[nodiscard]] uint64_t steadyNowNs() noexcept {
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
									 std::chrono::steady_clock::now().time_since_epoch())
									 .count());
}
GpuHeapClass classifyHeap(uint32_t heapIndex,
						  const VkPhysicalDeviceMemoryProperties& properties) noexcept {
	bool deviceLocal =
		(properties.memoryHeaps[heapIndex].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0;
	bool hostVisible = false;
	bool combinedType = false;
	for (uint32_t type = 0; type < properties.memoryTypeCount; ++type) {
		if (properties.memoryTypes[type].heapIndex != heapIndex)
			continue;
		const VkMemoryPropertyFlags flags = properties.memoryTypes[type].propertyFlags;
		hostVisible |= (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;
		combinedType |=
			(flags & (VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) ==
			(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
	}
	if (combinedType || (deviceLocal && hostVisible))
		return GpuHeapClass::SharedLike;
	if (deviceLocal)
		return GpuHeapClass::DedicatedLike;
	if (hostVisible)
		return GpuHeapClass::HostLike;
	return GpuHeapClass::Unknown;
}

} // namespace

devSystems::GpuMemoryProbeBinding VulkanGpuMemoryProbe::binding() noexcept {
	return {this,
			[](void* owner, const DevMemoryConfig& config, uint64_t nowNs, bool detailed,
			   GpuMemorySnapshot& result) noexcept {
				return static_cast<VulkanGpuMemoryProbe*>(owner)->sample(config, nowNs, detailed,
																		 result);
			},
			[](void* owner, uint32_t frameIndex) noexcept {
				static_cast<VulkanGpuMemoryProbe*>(owner)->advanceFrameIndex(frameIndex);
			}};
}
void VulkanGpuMemoryProbe::advanceFrameIndex(uint32_t frameIndex) noexcept {
	if (context_.allocator)
		vmaSetCurrentFrameIndex(context_.allocator, frameIndex);
}
Status VulkanGpuMemoryProbe::sample(const DevMemoryConfig& config, uint64_t nowNs, [[maybe_unused]] bool detailed,
									GpuMemorySnapshot& result) noexcept try {
	if (!config.gpuMemory || !context_.allocator || context_.phys == VK_NULL_HANDLE)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::StorageInitialize));
	const auto begin = steadyNowNs();
	VkPhysicalDeviceMemoryProperties properties{};
	vkGetPhysicalDeviceMemoryProperties(context_.phys, &properties);
	std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets{};
	vmaGetHeapBudgets(context_.allocator, budgets.data());
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 4
	const bool detailedStatistics = detailed && config.level >= MemoryMonitoringLevel::DeepAllocations;
	VmaTotalStatistics detailedStats{};
	if (detailedStatistics)
		vmaCalculateStatistics(context_.allocator, &detailedStats);
#else
	constexpr bool detailedStatistics = false;
#endif
	candidate_.heaps.clear();
	candidate_.heaps.reserve(properties.memoryHeapCount);
	for (uint32_t heapIndex = 0; heapIndex < properties.memoryHeapCount; ++heapIndex) {
		const auto& statistics =
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 4
			detailedStatistics ? detailedStats.memoryHeap[heapIndex].statistics :
#endif
			budgets[heapIndex].statistics;
		const auto classification = classifyHeap(heapIndex, properties);
		auto flags = context_.flags.has_flag(VulkanContext::Flag::memory_budget_enabled)
						 ? MemorySampleFlag::None
						 : MemorySampleFlag::Estimate;
		if (classification == GpuHeapClass::SharedLike)
			flags = flags | MemorySampleFlag::SharedPhysicalMemory |
					MemorySampleFlag::OverlapsProcessResident;
		candidate_.heaps.emplace_back(GpuHeapMemorySample{
			.heapIndex = heapIndex,
			.properties = static_cast<GpuHeapProperty>(
				((properties.memoryHeaps[heapIndex].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0
					 ? static_cast<uint8_t>(GpuHeapProperty::DeviceLocal)
					 : 0u) |
				((properties.memoryHeaps[heapIndex].flags & VK_MEMORY_HEAP_MULTI_INSTANCE_BIT) != 0
					 ? static_cast<uint8_t>(GpuHeapProperty::MultiInstance)
					 : 0u)),
			.heapSizeBytes = properties.memoryHeaps[heapIndex].size,
			.allocatorUsageBytes = budgets[heapIndex].usage,
			.allocatorBudgetBytes = budgets[heapIndex].budget,
			.allocationBytes = statistics.allocationBytes,
			.blockBytes = statistics.blockBytes,
			.allocationCount = statistics.allocationCount,
			.blockCount = statistics.blockCount,
			.classification = classification,
			.flags = flags,
		});
	}
	candidate_.capturedAtNs = nowNs;
	candidate_.sampleDurationNs = steadyNowNs() - begin;
	candidate_.sampleSequence = result.sampleSequence + 1u;
	candidate_.budgetAvailable =
		context_.flags.has_flag(VulkanContext::Flag::memory_budget_enabled);
	candidate_.detailedStatisticsIncluded = detailedStatistics;
	candidate_.available = true;
	std::swap(candidate_, result);
	return {};
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::StorageInitialize));
}
} // namespace FlowUi::detail::renderer
#endif
