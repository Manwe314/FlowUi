#pragma once

#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"

#if FLOW_UI_DEV_MODE

#include "FlowUi/Private/Core/memory/capacity/MemoryDemandPeaks.hpp"
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

#include "devSystems/devMonitoringAndReporting/memory/DevMemoryProbe.hpp"
#if FLOWUI_DEV_MEMORY_LEVEL >= 2
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#include <array>
#endif

namespace FlowUi::devSystems {

/**
 * Estimate aggregate container payload and backing without owning or allocating source data. Node-
 * container estimates omit allocator/node overhead; strings may use inline storage.
 */
struct DevContainerMemoryAccumulator {
	/** Accumulated live element payload bytes. */
	uint64_t liveBytes = 0u;
	/** Accumulated estimated backing capacity bytes. */
	uint64_t capacityBytes = 0u;
	/** Accumulated live element or character count. */
	uint64_t objectCount = 0u;
	/** Accumulated reserved element/character capacity, including estimated hash buckets. */
	uint64_t capacityCount = 0u;
	/** Qualifiers applied to samples produced by this accumulator. */
	MemorySampleFlag flags = MemorySampleFlag::Estimate;

	template<class T, class Allocator>
	/** Accumulate vector size/capacity multiplied by sizeof(T); nested payloads are excluded. */
	void add(const std::vector<T, Allocator>& value) noexcept {
		liveBytes += static_cast<uint64_t>(value.size()) * sizeof(T);
		capacityBytes += static_cast<uint64_t>(value.capacity()) * sizeof(T);
		objectCount += value.size();
		capacityCount += value.capacity();
	}

	template<class Char, class Traits, class Allocator>
	/** Accumulate string character size/capacity; no claim is made about heap versus inline storage. */
	void add(const std::basic_string<Char, Traits, Allocator>& value) noexcept {
		liveBytes += static_cast<uint64_t>(value.size()) * sizeof(Char);
		capacityBytes += static_cast<uint64_t>(value.capacity()) * sizeof(Char);
		objectCount += value.size();
		capacityCount += value.capacity();
	}

	template<class Container>
	/**
	 * Estimate node-container value payload and pointer-sized hash buckets; allocator/node metadata is
	 * excluded.
	 */
	void addNodeContainer(const Container& value) noexcept {
		liveBytes += static_cast<uint64_t>(value.size()) * sizeof(typename Container::value_type);
		capacityBytes += static_cast<uint64_t>(value.size()) * sizeof(typename Container::value_type);
		objectCount += value.size();
		capacityCount += value.size();
		if constexpr (requires { value.bucket_count(); }) {
			capacityBytes += static_cast<uint64_t>(value.bucket_count()) * sizeof(void*);
			capacityCount += value.bucket_count();
		}
	}

	/** Return aggregate values attributed to source and window; zero window indicates app-wide data. */
	[[nodiscard]] MemoryValueSample sample(
		MemorySourceId source,
		WindowId window = InvalidWindowId) const noexcept {
		return MemoryValueSample{
			.source = source,
			.window = window,
			.logicalLiveBytes = liveBytes,
			.reusableBytes = capacityBytes > liveBytes ? capacityBytes - liveBytes : 0u,
			.backingAllocatedBytes = capacityBytes,
			.objectCount = objectCount,
			.capacityCount = capacityCount,
			.flags = flags,
			.value_fields = uint16_t(MemoryValueField::LogicalLive) |
							uint16_t(MemoryValueField::Reusable) |
							uint16_t(MemoryValueField::Backing) |
							uint16_t(MemoryValueField::Objects) |
							uint16_t(MemoryValueField::Capacity),
		};
	}
};

/** Sample actual entries, preserving pre-clear demand. Hash buckets remain diagnostic backing. */
template <class Container>
void append_capacity_demand(MemorySampleSink& sink, FlowUi::detail::InitialCapacityTarget target,
							const Container& container,
							const ::FlowUi::detail::MemoryDemandPeaks& peaks,
							WindowId window = InvalidWindowId, uint64_t sentinel = 0) noexcept {
	DevContainerMemoryAccumulator estimate{};
	if constexpr (requires { container.bucket_count(); })
		estimate.addNodeContainer(container);
	else
		estimate.add(container);
	const auto count = container.size() > sentinel ? container.size() - sentinel : 0;
	auto sample = estimate.sample(
		FlowUi::detail::initial_capacity_definitions[static_cast<size_t>(target)].id(), window);
	sample.objectCount = peaks.consume(target, count);
	sample.peakObjectCount = sample.objectCount;
	sample.flags = sample.flags | MemorySampleFlag::TuningAggregate;
	sample.value_fields =
		uint16_t(MemoryValueField::Objects) | uint16_t(MemoryValueField::Capacity) |
		uint16_t(MemoryValueField::Backing) | uint16_t(MemoryValueField::LogicalLive);
	if (FlowUi::detail::initial_capacity_definitions[static_cast<size_t>(target)].unit ==
		FlowUi::detail::InitialCapacityUnit::Bytes) {
		sample.peakLogicalBytes = sample.objectCount;
		sample.value_fields |= uint16_t(MemoryValueField::PeakLogical);
	}
	(void)sink.append(sample);
}

/**
 * Append an estimated manager-container sample synchronously; the sink may reject it without changing
 * the accumulator.
 */
inline void appendManagerSample(
	MemorySampleSink& sink,
	MemorySourceId source,
	const DevContainerMemoryAccumulator& accumulator,
	WindowId window = InvalidWindowId) noexcept {
	(void)sink.append(accumulator.sample(source, window));
}

#if FLOWUI_DEV_MEMORY_LEVEL >= 2
/** Combine disjoint window and viewport encoders before the reporting key drops duplicates. */
class DevEncoderMemorySampleSink final : public MemorySampleSink {
public:
	/** Borrow the window probe's destination until flush. */
	explicit DevEncoderMemorySampleSink(MemorySampleSink& destination) noexcept
		: destination_(destination) {}

	[[nodiscard]] bool append(const MemoryValueSample& sample) noexcept override {
		for (std::size_t index = 0; index < sources_.size(); ++index) {
			if (sample.source != sources_[index])
				continue;
			auto& total = totals_[index];
			if (total.source == 0u) {
				total = sample;
				return true;
			}
			if (total.window != sample.window)
				break;
			if (total.value_fields != sample.value_fields)
				total.flags = total.flags | MemorySampleFlag::Incomplete;
			total.value_fields &= sample.value_fields;
			total.flags = total.flags | sample.flags;
			total.logicalLiveBytes += sample.logicalLiveBytes;
			total.retiredBytes += sample.retiredBytes;
			total.reusableBytes += sample.reusableBytes;
			total.backingAllocatedBytes += sample.backingAllocatedBytes;
			total.objectCount += sample.objectCount;
			total.capacityCount += sample.capacityCount;
			total.allocationOps += sample.allocationOps;
			total.logicalReleaseOps += sample.logicalReleaseOps;
			total.physicalReleaseOps += sample.physicalReleaseOps;
			total.growthOps += sample.growthOps;
			// Independently observed high-water marks do not describe an aggregate peak.
			total.value_fields &= ~uint16_t(MemoryValueField::PeakLogical);
			total.peakLogicalBytes = 0u;
			total.peakBackingAllocatedBytes = 0u;
			total.peakObjectCount = 0u;
			return true;
		}
		return destination_.append(sample);
	}

	/** Publish one sample per observed source for this window. */
	void flush() noexcept {
		for (auto& sample : totals_) {
			if (sample.source == 0u)
				continue;
			(void)destination_.append(sample);
			sample = {};
		}
	}

private:
	static constexpr std::array sources_{
		memory_sources::kRenderer.id, memory_sources::kRendererFramePayload.id,
		memory_sources::kVulkanInstanceDescriptors.id, memory_sources::kVulkanSampledDescriptors.id,
		memory_sources::kVulkanPacketDemand.id,
	};
	MemorySampleSink& destination_;
	std::array<MemoryValueSample, sources_.size()> totals_{};
};
#endif

} // namespace FlowUi::devSystems

#endif
