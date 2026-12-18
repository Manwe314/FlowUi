#include "FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/Runtime/memory/StorageCalculations.hpp"
#include "FlowUi/Private/Core/Runtime/memory/capacity/InitialMemoryCapacity.hpp"
#include "FlowUi/Private/Core/Runtime/memory/capacity/MemoryDemandPeaks.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/RendererConfig.hpp"
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#endif

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererResourceOpsSelection.hpp"
#include "FlowUi/Private/Core/Runtime/memory/AlignedRecord.hpp"

namespace FlowUi::detail::storage {
namespace {

thread_local const void* activeBufferCommitRegistry = nullptr;

[[nodiscard]] uint64_t acquireStorageDomainIdentity() noexcept {
	static std::atomic<uint64_t> nextIdentity{1};
	const uint64_t identity = nextIdentity.fetch_add(1, std::memory_order_relaxed);
	if (identity == 0 || identity == std::numeric_limits<uint64_t>::max()) {
		::FlowUi::detail::terminateForFatalError(
			makeError(ErrorCode::IdentitySpaceExhausted, ErrorSite::StorageInitialize));
	}
	return identity;
}

[[noreturn]] void storageError(
	ErrorCode code,
	ErrorSite site) {
	const FlowUiError error = makeError(code, site);
	if (error.descriptor().category == ErrorCategory::Fatal) {
		::FlowUi::detail::terminateForFatalError(error);
	}
	throw FlowUiException(error);
}

void reportColorBindingCapacity(WindowId window, uint32_t usableSlots, uint32_t denied) noexcept {
	char message[192]{};
	std::snprintf(
		message, sizeof(message),
		"%u ordinary texture slot%s in use. Showing the default texture for %u request%s. "
		"Remove unused images with removeImage().",
		static_cast<unsigned>(usableSlots), usableSlots == 1u ? "" : "s",
		static_cast<unsigned>(denied), denied == 1u ? "" : "s");
	::FlowUi::detail::reportErrorEvent({
		.error = makeError(ErrorCode::StorageCapacityExceeded,
						   ErrorSite::ResourceColorBindingCapacity, window, denied),
		.nativeMessage = message,
		.kind = ErrorEventKind::Resolved,
		.resolution = ErrorResolution::UsedFallback,
	});
}

uint64_t nextCapacity(uint64_t current, uint64_t required, float factor) {
	uint64_t capacity = std::max<uint64_t>(current, 1u);
	const double clampedFactor = std::max(1.1, static_cast<double>(factor));
	while (capacity < required) {
		const double candidate = std::ceil(static_cast<double>(capacity) * clampedFactor);
		if (!std::isfinite(candidate) || candidate >= static_cast<double>(std::numeric_limits<uint64_t>::max())) {
			return required;
		}
		const uint64_t grown = static_cast<uint64_t>(candidate);
		if (grown <= capacity) return required;
		capacity = grown;
	}
	return capacity;
}

struct StringViewHash {
	using is_transparent = void;
	size_t operator()(std::string_view value) const noexcept {
		return std::hash<std::string_view>{}(value);
	}
};

struct StringViewEqual {
	using is_transparent = void;
	bool operator()(std::string_view lhs, std::string_view rhs) const noexcept { return lhs == rhs; }
};

struct AlignedByteDelete {
	size_t alignment = alignof(std::max_align_t);
	void operator()(std::byte* pointer) const noexcept {
		if (pointer) ::operator delete[](pointer, std::align_val_t(alignment));
	}
};

using AlignedByteArray = std::unique_ptr<std::byte[], AlignedByteDelete>;

struct SamplerKey {
	auto operator<=>(const SamplerKey&) const = default;
	FilterMode minFilter{};
	FilterMode magFilter{};
	AddressMode addressU{};
	AddressMode addressV{};
	AddressMode addressW{};
	uint32_t minLodBits = 0;
	uint32_t maxLodBits = 0;
	uint32_t anisotropyBits = 0;
	bool anisotropy = false;
};

struct SamplerKeyHash {
	[[nodiscard]] constexpr size_t operator()(const SamplerKey& key) const noexcept {
		uint64_t hash = static_cast<uint64_t>(key.minFilter) | (static_cast<uint64_t>(key.magFilter) << 8u);
		hash ^= static_cast<uint64_t>(key.addressU) << 16u;
		hash ^= static_cast<uint64_t>(key.addressV) << 24u;
		hash ^= static_cast<uint64_t>(key.addressW) << 32u;
		hash ^= static_cast<uint64_t>(key.minLodBits) * 0x9e3779b185ebca87ull;
		hash ^= static_cast<uint64_t>(key.maxLodBits) * 0xc2b2ae3d27d4eb4full;
		hash ^= static_cast<uint64_t>(key.anisotropyBits) << 1u;
		hash ^= static_cast<uint64_t>(key.anisotropy) << 63u;
		return static_cast<size_t>(hash ^ (hash >> 32u));
	}
};

[[nodiscard]] constexpr SamplerKey makeSamplerKey(const SamplerDesc& desc) noexcept {
	return SamplerKey{
		.minFilter = desc.minFilter,
		.magFilter = desc.magFilter,
		.addressU = desc.addressU,
		.addressV = desc.addressV,
		.addressW = desc.addressW,
		.minLodBits = std::bit_cast<uint32_t>(desc.minLod),
		.maxLodBits = std::bit_cast<uint32_t>(desc.maxLod),
		.anisotropyBits = std::bit_cast<uint32_t>(desc.maxAnisotropy),
		.anisotropy = desc.anisotropy,
	};
}

static_assert(makeSamplerKey(SamplerDesc{}).anisotropyBits == std::bit_cast<uint32_t>(1.0f));
static_assert(makeSamplerKey(SamplerDesc{.minLod = -0.0f}).minLodBits == 0x80000000u);
static_assert(makeSamplerKey(SamplerDesc{.minLod = -0.0f}) != makeSamplerKey(SamplerDesc{}));
static_assert(SamplerKeyHash{}(SamplerKey{}) == 0);

class LinearArena {
public:
	void initialize(size_t initialBytes, float growthFactor, bool allowGrowth,
					const FlowUi::detail::InitialMemoryCapacities& capacities = {},
					const ::FlowUi::detail::MemoryDemandControl* demand_control = nullptr) {
		demand_control_ = demand_control;
		::FlowUi::detail::reserve_initial_capacity(
			pages_, capacities.get(FlowUi::detail::InitialCapacityTarget::allocator_arena_pages));
		growthFactor_ = growthFactor;
		allowGrowth_ = allowGrowth;
		if (initialBytes > 0 && pages_.empty()) {
			addPage(initialBytes, alignof(std::max_align_t));
		}
	}

	void* allocate(size_t bytes, size_t alignment) {
		if (bytes == 0) {
			return nullptr;
		}
		(void)alignUp(0, alignment);
		for (size_t attempt = currentPage_; attempt < pages_.size(); ++attempt) {
			Page& page = pages_[attempt];
			if (page.alignment < alignment) continue;
			const size_t offset = alignUp(page.offset, alignment);
			if (offset <= page.capacity && bytes <= page.capacity - offset) {
					const size_t padding = offset - page.offset;
					page.offset = offset + bytes;
					currentPage_ = attempt;
#if FLOWUI_CONFIG_DEV_MODE
					liveBytes_ += bytes;
					highWaterBytes_ = std::max(highWaterBytes_, liveBytes_);
					paddingBytes_ += padding;
					cumulativeAllocatedBytes_ += bytes;
					++currentAllocationCount_;
					++cumulativeAllocationCount_;
					++mutationSequence_;
#endif
					return page.memory.get() + offset;
			}
		}

		if (!allowGrowth_) {
			storageError(ErrorCode::StorageCapacityExceeded, ErrorSite::ResourceAllocatePersistent);
		}
		const size_t base = pages_.empty() ? bytes : pages_.back().capacity;
		const uint64_t required = checkedAdd(bytes, alignment);
		const size_t capacity = checkedSize(nextCapacity(base, required, growthFactor_));
		addPage(capacity, std::max(alignment, alignof(std::max_align_t)));
#if FLOWUI_CONFIG_DEV_MODE
			++growthCount_;
#endif
			return allocate(bytes, alignment);
	}

	void reset() noexcept {
		for (Page& page : pages_) {
			page.offset = 0;
			}
			currentPage_ = 0;
#if FLOWUI_CONFIG_DEV_MODE
			cumulativeLogicalReleasedBytes_ += liveBytes_;
			++logicalReleaseCount_;
			++resetCount_;
			liveBytes_ = 0;
			paddingBytes_ = 0;
			currentAllocationCount_ = 0;
			++mutationSequence_;
#endif
	}

	void trimOverflow() {
		if (pages_.size() > 1) {
#if FLOWUI_CONFIG_DEV_MODE
			uint64_t releasedBytes = 0;
			for (size_t index = 1; index < pages_.size(); ++index) {
				releasedBytes += pages_[index].capacity;
			}
			cumulativePhysicalReleasedBytes_ += releasedBytes;
			physicalReleaseCount_ += pages_.size() - 1u;
			++mutationSequence_;
#endif
			pages_.erase(pages_.begin() + 1, pages_.end());
		}
		currentPage_ = 0;
	}

	[[nodiscard]] uint64_t capacity() const noexcept {
		uint64_t result = 0;
		for (const Page& page : pages_) result += page.capacity;
		return result;
	}
	[[nodiscard]] uint64_t reusableBytes() const noexcept {
		uint64_t result = 0u;
		for (const Page& page : pages_) result += page.capacity - std::min(page.capacity, page.offset);
		return result;
	}
	[[nodiscard]] uint64_t largestReusableBlock() const noexcept {
		uint64_t result = 0u;
		for (const Page& page : pages_) {
			result = std::max<uint64_t>(result, page.capacity - std::min(page.capacity, page.offset));
		}
		return result;
	}
	[[nodiscard]] uint64_t highWater() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return highWaterBytes_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t liveBytes() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return liveBytes_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t paddingBytes() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return paddingBytes_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t allocationCount() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return currentAllocationCount_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t cumulativeAllocationCount() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return cumulativeAllocationCount_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t logicalReleaseCount() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return logicalReleaseCount_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t physicalReleaseCount() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return physicalReleaseCount_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t resetCount() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return resetCount_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t cumulativeAllocatedBytes() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return cumulativeAllocatedBytes_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t cumulativeLogicalReleasedBytes() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return cumulativeLogicalReleasedBytes_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t cumulativePhysicalReleasedBytes() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return cumulativePhysicalReleasedBytes_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t mutationSequence() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return mutationSequence_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint32_t pageCount() const noexcept {
		return demand_control_ && !demand_control_->enabled.load(std::memory_order_relaxed)
				   ? 0u
				   : static_cast<uint32_t>(pages_.size());
	}
	[[nodiscard]] uint64_t growthCount() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return growthCount_;
#else
		return 0;
#endif
	}

	static void* arenaAllocate(void* context, size_t bytes, size_t alignment) {
		return static_cast<LinearArena*>(context)->allocate(bytes, alignment);
	}

private:
	struct Page {
		AlignedByteArray memory{};
		size_t capacity = 0;
		size_t offset = 0;
		size_t alignment = alignof(std::max_align_t);
	};

	void addPage(size_t capacity, size_t alignment) {
		Page page{};
		page.memory = AlignedByteArray(
			static_cast<std::byte*>(::operator new[](capacity, std::align_val_t(alignment))),
			AlignedByteDelete{alignment});
		page.capacity = capacity;
		page.alignment = alignment;
		pages_.push_back(std::move(page));
#if FLOWUI_CONFIG_DEV_MODE
		++backingAllocationCount_;
		++mutationSequence_;
#endif
	}

	const ::FlowUi::detail::MemoryDemandControl* demand_control_ = nullptr;
	std::vector<Page> pages_;
	size_t currentPage_ = 0;
#if FLOWUI_CONFIG_DEV_MODE
	uint64_t liveBytes_ = 0;
	uint64_t highWaterBytes_ = 0;
	uint64_t growthCount_ = 0;
	uint64_t paddingBytes_ = 0;
	uint64_t cumulativeAllocatedBytes_ = 0;
	uint64_t cumulativeLogicalReleasedBytes_ = 0;
	uint64_t cumulativePhysicalReleasedBytes_ = 0;
	uint64_t currentAllocationCount_ = 0;
	uint64_t cumulativeAllocationCount_ = 0;
	uint64_t logicalReleaseCount_ = 0;
	uint64_t physicalReleaseCount_ = 0;
	uint64_t resetCount_ = 0;
	uint64_t mutationSequence_ = 0;
	uint32_t backingAllocationCount_ = 0;
#endif
	float growthFactor_ = 1.5f;
	bool allowGrowth_ = true;
};

class PersistentPool {
public:
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 4
	void bindAllocationObserver(const StorageDevMemoryObserver& observer,
								devSystems::MemorySourceId source) noexcept {
		allocationObserver_ = &observer;
		allocationSource_ = source;
	}
#endif

	void initialize(size_t initialBytes, float growthFactor, bool allowGrowth,
					const FlowUi::detail::InitialMemoryCapacities& capacities = {},
					const ::FlowUi::detail::MemoryDemandControl* demand_control = nullptr) {
		capacity_demand_.bind(demand_control);
		free_block_hint_ =
			capacities.get(FlowUi::detail::InitialCapacityTarget::allocator_pool_free_blocks);
		::FlowUi::detail::reserve_initial_capacity(
			slabs_, capacities.get(FlowUi::detail::InitialCapacityTarget::allocator_pool_slabs));
		::FlowUi::detail::reserve_initial_capacity(
			allocations_,
			capacities.get(FlowUi::detail::InitialCapacityTarget::allocator_pool_allocations));
		growthFactor_ = growthFactor;
		allowGrowth_ = allowGrowth;
		if (initialBytes > 0 && slabs_.empty()) addSlab(initialBytes, alignof(std::max_align_t));
	}

	MemoryBlock allocate(size_t bytes, size_t alignment, AllocationTag tag) {
		if (bytes == 0) return {};
		(void)alignUp(0, alignment);
		for (uint32_t slabIndex = 0; slabIndex < slabs_.size(); ++slabIndex) {
			Slab& slab = slabs_[slabIndex];
			if (slab.alignment < alignment) continue;
			for (size_t blockIndex = 0; blockIndex < slab.free.size(); ++blockIndex) {
				FreeBlock block = slab.free[blockIndex];
				const size_t alignedOffset = alignUp(block.offset, alignment);
				const size_t prefix = alignedOffset - block.offset;
				if (prefix > block.size || bytes > block.size - prefix) continue;

				slab.free.reserve(slab.free.size() + slab.activeAllocations + 2u);
				if (nextId_ == 0 || allocations_.contains(nextId_)) {
					storageError(ErrorCode::IdentitySpaceExhausted, ErrorSite::ResourceAllocatePersistent);
				}
				const AllocationId id = nextId_;
				[[maybe_unused]] const auto inserted =
					allocations_.emplace(id, Allocation{slabIndex, alignedOffset, bytes, tag}).first;

				slab.free.erase(slab.free.begin() + static_cast<std::ptrdiff_t>(blockIndex));
				if (prefix > 0) slab.free.push_back({block.offset, prefix});
				const size_t consumed = prefix + bytes;
				if (consumed < block.size) slab.free.push_back({alignedOffset + bytes, block.size - consumed});

				++nextId_;
				++slab.activeAllocations;
				liveBytes_ += bytes;
#if FLOWUI_CONFIG_DEV_MODE
				peakLiveBytes_ = std::max(peakLiveBytes_, liveBytes_);
				const size_t classIndex = static_cast<size_t>(tag.memoryClass);
				classLiveBytes_[classIndex] += bytes;
				classPeakLiveBytes_[classIndex] = std::max(
					classPeakLiveBytes_[classIndex], classLiveBytes_[classIndex]);
				++classAllocationOps_[classIndex];
				classAllocatedBytes_[classIndex] += bytes;
				++allocationOps_;
				cumulativeAllocatedBytes_ += bytes;
				++mutationSequence_;
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 4
				if (observesAllocationLifetimes()) {
					inserted->second.lifetimeObserved = true;
					recordAllocationLifetime(id, inserted->second, devSystems::MemoryOperation::LogicalAllocate);
				}
#endif
				return MemoryBlock{slab.memory.get() + alignedOffset, bytes, id, tag};
			}
		}

		if (!allowGrowth_) storageError(ErrorCode::StorageCapacityExceeded, ErrorSite::ResourceAllocatePersistent);
		const size_t base = slabs_.empty() ? bytes : slabs_.back().capacity;
		const uint64_t required = checkedAdd(bytes, alignment);
		addSlab(checkedSize(nextCapacity(base, required, growthFactor_)),
			std::max(alignment, alignof(std::max_align_t)));
#if FLOWUI_CONFIG_DEV_MODE
		++growthCount_;
#endif
		return allocate(bytes, alignment, tag);
	}

	void release(const MemoryBlock& block) noexcept {
		auto it = allocations_.find(block.id);
		if (it == allocations_.end()) return;
		const Allocation allocation = it->second;
		if (allocation.slab >= slabs_.size()) return;
		Slab& slab = slabs_[allocation.slab];
		const void* expectedData = slab.memory.get() + allocation.offset;
		const bool matchingTag =
			block.tag.memoryClass == allocation.tag.memoryClass &&
			block.tag.resourceKind == allocation.tag.resourceKind &&
			block.tag.window == allocation.tag.window &&
			block.tag.frameSlot == allocation.tag.frameSlot &&
			block.tag.debugName == allocation.tag.debugName;
		if (block.data != expectedData || block.size != allocation.size || !matchingTag) return;
		slab.free.push_back({allocation.offset, allocation.size});
		if (slab.activeAllocations > 0) --slab.activeAllocations;
		FLOWUI_MEMORY_DEMAND_RECORD(
			capacity_demand_, FlowUi::detail::InitialCapacityTarget::allocator_pool_free_blocks,
			slab.free.size());
		merge(slab.free);
		liveBytes_ -= std::min<uint64_t>(liveBytes_, allocation.size);
#if FLOWUI_CONFIG_DEV_MODE
		const size_t classIndex = static_cast<size_t>(allocation.tag.memoryClass);
		classLiveBytes_[classIndex] -= std::min<uint64_t>(
			classLiveBytes_[classIndex], allocation.size);
		++classLogicalReleaseOps_[classIndex];
		classLogicalReleasedBytes_[classIndex] += allocation.size;
		++logicalReleaseOps_;
		cumulativeLogicalReleasedBytes_ += allocation.size;
		++mutationSequence_;
#endif
		FLOWUI_MEMORY_DEMAND_RECORD(
			capacity_demand_, FlowUi::detail::InitialCapacityTarget::allocator_pool_allocations,
			allocations_.size());
		allocations_.erase(it);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 4
		if (allocation.lifetimeObserved && observesAllocationLifetimes())
			recordAllocationLifetime(block.id, allocation, devSystems::MemoryOperation::LogicalRelease);
#endif
	}

	[[nodiscard]] uint64_t reservedBytes() const noexcept {
		uint64_t result = 0;
		for (const Slab& slab : slabs_) result += slab.capacity;
		return result;
	}
	[[nodiscard]] uint64_t liveBytes() const noexcept { return liveBytes_; }
	[[nodiscard]] uint64_t peakLiveBytes() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return peakLiveBytes_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t allocationCount() const noexcept { return allocations_.size(); }
	[[nodiscard]] uint64_t freeBytes() const noexcept {
		uint64_t result = 0;
		for (const Slab& slab : slabs_) {
			for (const FreeBlock& block : slab.free) result += block.size;
		}
		return result;
	}
	[[nodiscard]] uint64_t largestFreeBlock() const noexcept {
		uint64_t result = 0;
		for (const Slab& slab : slabs_) {
			for (const FreeBlock& block : slab.free) result = std::max<uint64_t>(result, block.size);
		}
		return result;
	}
	[[nodiscard]] uint32_t slabCount() const noexcept { return static_cast<uint32_t>(slabs_.size()); }
	[[nodiscard]] MemoryClassStats classStats(MemoryClass memoryClass) const noexcept {
		MemoryClassStats result{};
#if FLOWUI_CONFIG_DEV_MODE
		const size_t index = static_cast<size_t>(memoryClass);
		result.liveBytes = classLiveBytes_[index];
		result.peakLiveBytes = classPeakLiveBytes_[index];
		result.allocationCount = classAllocationOps_[index] - classLogicalReleaseOps_[index];
		result.cumulativeAllocationCount = classAllocationOps_[index];
		result.cumulativeAllocatedBytes = classAllocatedBytes_[index];
		result.cumulativeLogicalReleasedBytes = classLogicalReleasedBytes_[index];
		result.logicalReleaseCount = classLogicalReleaseOps_[index];
#else
		(void)memoryClass;
#endif
		return result;
	}
	[[nodiscard]] uint64_t allocationOps() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return allocationOps_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t logicalReleaseOps() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return logicalReleaseOps_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t physicalReleaseOps() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return physicalReleaseOps_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t cumulativeAllocatedBytes() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return cumulativeAllocatedBytes_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t cumulativeLogicalReleasedBytes() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return cumulativeLogicalReleasedBytes_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t cumulativePhysicalReleasedBytes() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return cumulativePhysicalReleasedBytes_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t mutationSequence() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return mutationSequence_;
#else
		return 0;
#endif
	}
	[[nodiscard]] uint64_t growthCount() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return growthCount_;
#else
		return 0;
#endif
	}

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	void append_capacity_demands(std::vector<StorageCapacityDemand>& output) const {
		const auto append = [&](FlowUi::detail::InitialCapacityTarget target, uint64_t entries,
								uint64_t capacity) {
			output.emplace_back(StorageCapacityDemand{
				FlowUi::detail::initial_capacity_definitions[static_cast<size_t>(target)].id(),
				capacity_demand_.consume(target, entries), capacity, 0});
		};
		append(FlowUi::detail::InitialCapacityTarget::allocator_pool_slabs, slabs_.size(),
			   slabs_.capacity());
		append(FlowUi::detail::InitialCapacityTarget::allocator_pool_allocations,
			   allocations_.size(), allocations_.bucket_count());
		uint64_t free_max = 0;
		for (const auto& slab : slabs_)
			free_max = std::max<uint64_t>(free_max, slab.free.size());
		append(FlowUi::detail::InitialCapacityTarget::allocator_pool_free_blocks, free_max, 0);
	}
#endif

private:
	struct FreeBlock { size_t offset = 0; size_t size = 0; };
	struct Slab {
		AlignedByteArray memory{};
		size_t capacity = 0;
		std::vector<FreeBlock> free;
		size_t activeAllocations = 0;
		size_t alignment = alignof(std::max_align_t);
	};
	struct Allocation {
		uint32_t slab = 0;
		size_t offset = 0;
		size_t size = 0;
		AllocationTag tag{};
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 4
		bool lifetimeObserved = false;
#endif
	};

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 4
	[[nodiscard]] bool observesAllocationLifetimes() const noexcept {
		const auto* observer = allocationObserver_;
		return observer && observer->state && observer->record && observer->accepts &&
			   observer->accepts(observer->state,
							 static_cast<uint32_t>(devSystems::MemoryMonitoringLevel::DeepAllocations));
	}

	void recordAllocationLifetime(AllocationId id, const Allocation& allocation,
								  devSystems::MemoryOperation operation) const noexcept {
		const bool allocated = operation == devSystems::MemoryOperation::LogicalAllocate;
		const auto timestamp = std::chrono::steady_clock::now().time_since_epoch();
		allocationObserver_->record(allocationObserver_->state, devSystems::MemoryOperationRecord{
			.source = allocationSource_,
			.lifetime = id,
			.operation = operation,
			.detailLevel = devSystems::MemoryMonitoringLevel::DeepAllocations,
			.frame = {.window = allocation.tag.window},
			.timestampNs = static_cast<uint64_t>(
				std::chrono::duration_cast<std::chrono::nanoseconds>(timestamp).count()),
			.bytesBefore = allocated ? 0u : allocation.size,
			.bytesAfter = allocated ? allocation.size : 0u,
			.bytesChanged = allocation.size,
			.debugName = allocation.tag.debugName,
		});
	}
#endif

	void addSlab(size_t capacity, size_t alignment) {
		Slab slab{};
		slab.memory = AlignedByteArray(
			static_cast<std::byte*>(::operator new[](capacity, std::align_val_t(alignment))),
			AlignedByteDelete{alignment});
		slab.capacity = capacity;
		slab.alignment = alignment;
		::FlowUi::detail::reserve_initial_capacity(slab.free, free_block_hint_);
		slab.free.push_back({0, capacity});
		slabs_.push_back(std::move(slab));
#if FLOWUI_CONFIG_DEV_MODE
		++backingAllocationOps_;
		++mutationSequence_;
#endif
	}

public:
	void clear() noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		for (const Slab& slab : slabs_) cumulativePhysicalReleasedBytes_ += slab.capacity;
		physicalReleaseOps_ += slabs_.size();
#endif
		slabs_.clear();
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 4
		if (observesAllocationLifetimes()) {
			for (const auto& [id, allocation] : allocations_)
				if (allocation.lifetimeObserved)
					recordAllocationLifetime(id, allocation, devSystems::MemoryOperation::LogicalRelease);
		}
#endif
		FLOWUI_MEMORY_DEMAND_RECORD(
			capacity_demand_, FlowUi::detail::InitialCapacityTarget::allocator_pool_allocations,
			allocations_.size());
		allocations_.clear();
		nextId_ = 1;
		liveBytes_ = 0;
#if FLOWUI_CONFIG_DEV_MODE
		peakLiveBytes_ = 0;
		growthCount_ = 0;
		classLiveBytes_.fill(0);
		classPeakLiveBytes_.fill(0);
		classAllocationOps_.fill(0);
		classLogicalReleaseOps_.fill(0);
		classAllocatedBytes_.fill(0);
		classLogicalReleasedBytes_.fill(0);
		allocationOps_ = 0;
		logicalReleaseOps_ = 0;
		physicalReleaseOps_ = 0;
		backingAllocationOps_ = 0;
		cumulativeAllocatedBytes_ = 0;
		cumulativeLogicalReleasedBytes_ = 0;
		cumulativePhysicalReleasedBytes_ = 0;
		mutationSequence_ = 0;
#endif
	}

private:

	static void merge(std::vector<FreeBlock>& free) noexcept {
		std::sort(free.begin(), free.end(), [](const FreeBlock& lhs, const FreeBlock& rhs) {
			return lhs.offset < rhs.offset;
		});
		size_t output = 0;
		for (const FreeBlock block : free) {
			if (output > 0 && free[output - 1].offset + free[output - 1].size == block.offset) {
				free[output - 1].size += block.size;
			} else {
				free[output++] = block;
			}
		}
		free.resize(output);
	}

	uint64_t free_block_hint_ = 2;
	::FlowUi::detail::MemoryDemandPeaks capacity_demand_;
	std::vector<Slab> slabs_;
	std::unordered_map<AllocationId, Allocation> allocations_;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 4
	const StorageDevMemoryObserver* allocationObserver_ = nullptr;
	devSystems::MemorySourceId allocationSource_ = 0u;
#endif
	AllocationId nextId_ = 1;
	uint64_t liveBytes_ = 0;
#if FLOWUI_CONFIG_DEV_MODE
	uint64_t peakLiveBytes_ = 0;
	uint64_t growthCount_ = 0;
	std::array<uint64_t, static_cast<size_t>(MemoryClass::Count)> classLiveBytes_{};
	std::array<uint64_t, static_cast<size_t>(MemoryClass::Count)> classPeakLiveBytes_{};
	std::array<uint64_t, static_cast<size_t>(MemoryClass::Count)> classAllocationOps_{};
	std::array<uint64_t, static_cast<size_t>(MemoryClass::Count)> classLogicalReleaseOps_{};
	std::array<uint64_t, static_cast<size_t>(MemoryClass::Count)> classAllocatedBytes_{};
	std::array<uint64_t, static_cast<size_t>(MemoryClass::Count)> classLogicalReleasedBytes_{};
	uint64_t allocationOps_ = 0;
	uint64_t logicalReleaseOps_ = 0;
	uint64_t physicalReleaseOps_ = 0;
	uint64_t backingAllocationOps_ = 0;
	uint64_t cumulativeAllocatedBytes_ = 0;
	uint64_t cumulativeLogicalReleasedBytes_ = 0;
	uint64_t cumulativePhysicalReleasedBytes_ = 0;
	uint64_t mutationSequence_ = 0;
#endif
	float growthFactor_ = 1.5f;
	bool allowGrowth_ = true;
};

struct UsedResource {
	ResourceKind kind = ResourceKind::Invalid;
	uint64_t packedHandle = 0;
	auto operator<=>(const UsedResource&) const = default;
};

} // namespace

/** Stable pooled authority; immutable identity fields are published before its affine owner
 * escapes. */
enum class SubmissionAdmissionDisposition : uint8_t { Available, Reserved, Accepted, Quarantined };
struct SubmissionAdmissionState {
	SubmissionToken token{};
	const void* registryOwner = nullptr;
	const void* payloadIdentity = nullptr;
	uint64_t leaseId = 0;
#if FLOWUI_CONFIG_DEV_MODE
	std::shared_ptr<ReadLeaseState> validation{};
#endif
	std::atomic<SubmissionAdmissionDisposition> disposition{
		SubmissionAdmissionDisposition::Available};
};
static_assert(std::atomic<SubmissionAdmissionDisposition>::is_always_lock_free);
static_assert(std::atomic_bool::is_always_lock_free);

struct FlowStorageSystem::Impl {
	struct DiagnosticKey {
		ResourceKey resource{};
		uint32_t code = 0;
		auto operator<=>(const DiagnosticKey&) const = default;
	};
	struct DiagnosticKeyHash {
		size_t operator()(const DiagnosticKey& key) const noexcept {
			return ResourceKeyHash{}(key.resource) ^
				(static_cast<size_t>(key.code) + 0x9e3779b9u +
				 (ResourceKeyHash{}(key.resource) << 6u) + (ResourceKeyHash{}(key.resource) >> 2u));
		}
	};
	/** Ordinary registry acquisition joins already-accepted work; native commit never acquires it.
	 */
	class RegistryMutex {
	public:
		explicit RegistryMutex(Impl& owner) noexcept : owner_(owner) {}
		void lock();
		[[nodiscard]] bool try_lock();
		void unlock() noexcept;

	private:
		std::recursive_mutex native_{};
		Impl& owner_;
	};
	explicit Impl(renderer::ActiveResourceOps& operations) : resourceOps(operations) {}

	struct BlobRecord {
#if FLOWUI_CONFIG_DEV_MODE
#endif
		MemoryBlock memory{};
		SubmissionSerial lastUse = 0;
		StringId debugName = 0;
		uint32_t generation = 0;
		ResourceState state = ResourceState::Invalid;
		uint32_t referenceCount = 0;
	};

	struct BufferRecord {
		renderer::ActiveGraphicsTypes::BufferPayload native{};
		BufferDesc desc{};
		uint64_t size = 0;
		uint64_t allocationBytes = 0;
		SubmissionSerial lastUse = 0;
		uint32_t generation = 0;
		uint32_t memoryTypeIndex = InvalidIndex;
		uint32_t referenceCount = 0;
		uint32_t unacceptedTransferCount = 0;
		uint32_t pendingTransferCount = 0;
		ResourceState state = ResourceState::Invalid;
	};

	struct ImageRecord {
		renderer::ActiveGraphicsTypes::ImagePayload native{};
		ImageDesc desc{};
		uint64_t requestedBytes = 0;
		uint64_t byteSize = 0;
		SubmissionSerial lastUse = 0;
		uint32_t generation = 0;
		uint32_t memoryTypeIndex = InvalidIndex;
		uint32_t referenceCount = 0;
		uint32_t unacceptedTransferCount = 0;
		uint32_t pendingTransferCount = 0;
		uint32_t readbackPinCount = 0;
		uint32_t snapshotPinCount = 0;
		ResourceState state = ResourceState::Invalid;
	};

	struct ImageViewRecord {
		ImageViewDesc desc{};
		renderer::ActiveGraphicsTypes::ImageViewPayload native{};
		SubmissionSerial lastUse = 0;
		ImageHandle image{};
		uint32_t generation = 0;
		uint32_t referenceCount = 0;
		ResourceState state = ResourceState::Invalid;
	};

	struct SamplerRecord {
		SamplerDesc desc{};
		SamplerKey key{};
		renderer::ActiveGraphicsTypes::SamplerPayload native{};
		SubmissionSerial lastUse = 0;
		uint32_t generation = 0;
		uint32_t referenceCount = 0;
		ResourceState state = ResourceState::Invalid;
	};

	struct NativeGroupRecord {
		MemoryBlock memory{};
		std::vector<ResourceUse> dependencies;
		NativeGroupAllocationFacts nativeAllocation{};
		NativeGroupMetadataFacts metadata{};
		const void* typeIdentity = nullptr;
		void (*destroy)(void*) noexcept = nullptr;
		WindowId window = InvalidWindowId;
		SubmissionSerial lastUse = 0;
		uint32_t generation = 0;
		uint32_t referenceCount = 0;
		ResourceState state = ResourceState::Invalid;
		uint64_t adoptionOrdinal = 0;
		bool bindingDestinationRegistered = false;
		bool retirementReserved = false;
	};
	std::vector<NativeGroupRecord> nativeGroups = std::vector<NativeGroupRecord>(1);
	std::vector<uint32_t> freeNativeGroups;

	struct TextureColdRecord {
		ResourceKey key{};
		SubmissionSerial lastUse = 0;
		TextureViewDesc desc{};
		TextureHandle sourcePublication{};
		ImageHandle snapshotImage{};
		uint32_t referenceCount = 0;
		bool published = false;
	};

	struct ManagerRecord {
		MemoryBlock memory{};
		ResourceKey key{};
		ManagerRecordDestroy destroy = nullptr;
		uint32_t generation = 0;
		ResourceState state = ResourceState::Invalid;
		ResourceKind kind = ResourceKind::Invalid;
	};

	struct PersistentRecord {
		uint32_t generation = 0;
		ResourceState state = ResourceState::Invalid;
		ResourceKind kind = ResourceKind::Invalid;
		WindowId window = InvalidWindowId;
		MemoryBlock memory{};
		size_t headerBytes = 0;
		size_t payloadOffset = 0;
		size_t payloadBytes = 0;
		size_t payloadAlignment = 0;
		PersistentRecordDestroy destroy = nullptr;
	};

	struct BindingDependencies {
		ImageViewHandle imageView{};
		SamplerHandle sampler{};
		[[nodiscard]] constexpr bool
		operator==(const BindingDependencies&) const noexcept = default;
	};

	struct RendererBindingRecord {
		uint32_t generation = 0;
		ResourceState state = ResourceState::Invalid;
		RendererBindingDesc desc{};
		// Native descriptor arrays keep their applied children alive independently of
		// logical texture publication and of which indices a later packet samples.
		std::vector<BindingDependencies> bindingDependencies;
		uint32_t referenceCount = 0;
		SubmissionSerial lastUse = 0;
	};

	struct UploadRecord {
		UploadTicket ticket{};
		UploadRequest request{};
		ResourceState state = ResourceState::Queued;
	};

	struct RetirementRecord {
		RetirementRequest request{};
		uint64_t byteSize = 0;
	};

	struct PendingBufferWrite {
		uint64_t id = 0;
		BufferHandle buffer{};
		std::byte* data = nullptr;
		uint64_t destinationOffset = 0;
		uint64_t capacity = 0;
		BufferWriteMode mode = BufferWriteMode::Default;
		bool committing = false;
	};

	struct UseEpochMarker {
		FrameEpoch epoch = 0;
		uint32_t generation = 0;
	};

	struct BindingPlanState {
		std::vector<uint32_t> appliedBindingRevisions;
		std::vector<uint32_t> preparedBindingBatches;
		std::vector<BindingDependencies> preparedBindingDependencies;
		RendererBindingHandle bundle{};
		RendererBindingHandle preparedBindingDestination{};
		size_t bindingRetirementCapacity = 0;
		uint64_t bindingPlanId = 0;
		uint64_t slotReturnSerial = 0;
		uint32_t capacityFallbackCount = 0;
		uint32_t unacknowledgedWrites = 0;
		uint32_t currentBindingBatch = 0;
	};
	struct FrameState {
		::FlowUi::detail::MemoryDemandPeaks capacity_demand{};
#if FLOWUI_CONFIG_DEV_MODE
#endif
		LinearArena transient;
		LinearArena decode;
		LinearArena upload;
		std::vector<std::unique_ptr<LinearArena>> workers;
		std::vector<UsedResource> used;
		std::vector<UseEpochMarker> usedBufferEpochs;
		std::vector<UseEpochMarker> usedImageEpochs;
		std::vector<UseEpochMarker> usedImageViewEpochs;
		std::vector<UseEpochMarker> usedSamplerEpochs;
		std::vector<UseEpochMarker> usedTextureEpochs;
		std::vector<UseEpochMarker> usedBindingDestinationEpochs;
		std::vector<PendingBufferWrite> pendingBufferWrites;
		std::vector<BindingPlanState> bindingPlans;
#if FLOWUI_CONFIG_DEV_MODE
		std::shared_ptr<ReadLeaseState> leaseValidation{};
		std::shared_ptr<ArenaLeaseState> arenaValidation{};
#endif
		FrameEpoch epoch = 0;
		uint64_t frameNumber = 0;
		uint64_t leaseId = 0;
		SubmissionSerial inFlightSerial = 0;
		SubmissionSerial reservedSerial = 0;
		size_t activeBufferCommits = 0;
		bool active = false;
		bool sealed = false;
	};

	struct WindowState {
		WindowId id = 0;
		WindowStorageDesc desc{};
		std::vector<std::unique_ptr<FrameState>> frames;
		std::vector<BindingHotRecord> bindingsByTextureIndex;
		std::vector<uint32_t> freeDescriptorIndices;
		uint64_t slotReturnSerial = 1;
		uint64_t reportedSlotReturnSerial = 0;
		uint32_t nextDescriptorIndex = 1;
		uint32_t bindingRevision = 0;
#if FLOWUI_CONFIG_DEV_MODE
		uint32_t liveBindings = 0;
		uint32_t retiredBindings = 0;
#endif
		RendererBindingHandle activeBindingDestination{};
		bool closing = false;
		SubmissionSerial retireAfter = 0;
		uint64_t managerRevision = 1;
	};
#if FLOWUI_CONFIG_DEV_MODE
#endif

#if FLOWUI_CONFIG_DEV_MODE
	StorageStats telemetry{};
#endif

	PersistentPool persistentPool;
	PersistentPool stringPool;
	StorageConfig config{};
	::FlowUi::detail::MemoryDemandPeaks capacity_demand{};
	std::deque<UploadRecord> uploads;
	struct QuarantinedUpload {
		renderer::ActiveGraphicsTypes::TransferPayload transfer;
		UploadRecord upload;
		renderer::ActiveGraphicsTypes::AllocationFacts allocation{};
	};
	struct TransferAllocationRecord {
		UploadTicket ticket{};
		renderer::ActiveGraphicsTypes::AllocationFacts allocation{};
	};
	struct PendingTransferJob {
		renderer::ActiveGraphicsTypes::TransferPayload payload;
		UploadRecord upload;
		renderer::ActiveGraphicsTypes::AllocationFacts allocation{};
		SubmissionToken submission{};
		bool terminallyResolved = false;
	};
	std::vector<std::unique_ptr<PendingTransferJob>> pendingTransferJobs;
	struct IndependentJob {
		std::vector<UsedResource> uses;
		SubmissionToken submission{};
	};
	std::vector<std::unique_ptr<IndependentJob>> independentJobs;
	std::vector<TextureHandle> readbackPins;
	std::optional<TransferAllocationRecord> activeTransfer;
	std::vector<QuarantinedUpload> quarantinedUploads;
	renderer::TransferExecutor transferExecutor{};
	bool uploadFlushActive = false;
	std::condition_variable_any bufferCommitCondition;
	std::unordered_map<std::string_view, StringId, StringViewHash, StringViewEqual> stringIds;
	std::unordered_set<DiagnosticKey, DiagnosticKeyHash> diagnosticMarks;
	std::unordered_map<ResourceKey, ManagerRecordHandle, ResourceKeyHash> managerRecordByKey;
	std::unordered_map<SamplerKey, SamplerHandle, SamplerKeyHash> samplerByKey;
	std::unordered_map<ResourceKey, TextureHandle, ResourceKeyHash> textureByKey;

	std::unordered_map<WindowId, std::unique_ptr<WindowState>> windows;
	std::unordered_set<WindowId> registeredWindowIds;
	std::unordered_map<UploadId, ResourceState> uploadStates;
	enum class SubmissionState : uint8_t {
		Reserved,
		Accepted,
		Completed,
		ResolvedNoWork,
		Quarantined
	};
	struct SubmissionRecord {
		SubmissionToken token{};
		uint64_t leaseId = 0;
		size_t retirementCapacity = 0;
		SubmissionAdmissionState* admission = nullptr;
		SubmissionState state = SubmissionState::Reserved;
	};
	std::vector<SubmissionRecord> submissions;
	std::vector<std::unique_ptr<SubmissionAdmissionState>> admissionCells;
	std::vector<SubmissionAdmissionState*> freeAdmissionCells;
	std::atomic_bool admissionRegistryOpen{false};
	std::atomic_uint32_t activeAdmissionPublications{0};
	bool terminalAdmissionStopped = false;
	bool terminalQuiescent = false;
	bool terminalDisposalInProgress = false;
	std::optional<renderer::TerminalDisposalAccess> terminalAccess;
	std::atomic_bool acceptancePending{false};
	std::atomic_bool admissionProtocolFailed{false};
	bool joiningAcceptedAdmissions = false;
#if FLOWUI_CONFIG_DEV_MODE
	template <typename T>
	[[nodiscard]] static uint64_t vectorCapacityBytes(const std::vector<T>& values) noexcept {
		return static_cast<uint64_t>(values.capacity()) * sizeof(T);
	}

	template <typename T>
	[[nodiscard]] static uint64_t vectorLiveBytes(const std::vector<T>& values) noexcept {
		return static_cast<uint64_t>(values.size()) * sizeof(T);
	}

	template <typename Container>
	[[nodiscard]] static uint64_t unorderedEstimatedBytes(const Container& values) noexcept {
		return static_cast<uint64_t>(values.bucket_count()) * sizeof(void*) +
			static_cast<uint64_t>(values.size()) * sizeof(typename Container::value_type);
	}

	[[nodiscard]] uint64_t resourceMetadataCapacityBytes() const noexcept {
		uint64_t bytes = 0u;
#define FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(member) bytes += vectorCapacityBytes(member)
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(strings);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(managerRecords);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(freeManagerRecords);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(persistentRecords);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(freePersistentRecords);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(blobs);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(freeBlobs);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(buffers);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(freeBuffers);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(images);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(freeImages);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(imageViews);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(imageViewHot);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(freeImageViews);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(samplers);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(samplerHot);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(freeSamplers);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(textureHot);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(textureCold);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(freeTextures);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(rendererBindings);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(freeRendererBindings);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(nativeGroups);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(freeNativeGroups);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(quarantinedUploads);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(pendingTransferJobs);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(independentJobs);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(readbackPins);
		for (const auto& job : independentJobs)
			bytes += sizeof(IndependentJob) + vectorCapacityBytes(job->uses);
		bytes += pendingTransferJobs.size() * sizeof(PendingTransferJob);
		FLOWUI_STORAGE_ADD_VECTOR_CAPACITY(retirements);
#undef FLOWUI_STORAGE_ADD_VECTOR_CAPACITY
		bytes += static_cast<uint64_t>(uploads.size()) * sizeof(UploadRecord);
		bytes += unorderedEstimatedBytes(stringIds);
		bytes += unorderedEstimatedBytes(diagnosticMarks);
		bytes += unorderedEstimatedBytes(managerRecordByKey);
		bytes += unorderedEstimatedBytes(samplerByKey);
		bytes += unorderedEstimatedBytes(textureByKey);
		bytes += unorderedEstimatedBytes(windows);
		bytes += unorderedEstimatedBytes(registeredWindowIds);
		bytes += unorderedEstimatedBytes(uploadStates);
		bytes += vectorCapacityBytes(submissions) + vectorCapacityBytes(admissionCells) +
				 vectorCapacityBytes(freeAdmissionCells) +
				 admissionCells.size() * sizeof(SubmissionAdmissionState);
		for (const auto& [_, window] : windows) {
			bytes += sizeof(WindowState);
			bytes += vectorCapacityBytes(window->frames);
			bytes += vectorCapacityBytes(window->bindingsByTextureIndex);
			bytes += vectorCapacityBytes(window->freeDescriptorIndices);
			for (const auto& frame : window->frames) {
				bytes += sizeof(FrameState);
				bytes += vectorCapacityBytes(frame->workers);
				bytes += vectorCapacityBytes(frame->used);
				bytes += vectorCapacityBytes(frame->usedBufferEpochs);
				bytes += vectorCapacityBytes(frame->usedImageEpochs);
				bytes += vectorCapacityBytes(frame->usedImageViewEpochs);
				bytes += vectorCapacityBytes(frame->usedSamplerEpochs);
				bytes += vectorCapacityBytes(frame->usedTextureEpochs);
				bytes += vectorCapacityBytes(frame->usedBindingDestinationEpochs);

				bytes += vectorCapacityBytes(frame->pendingBufferWrites);
				bytes += vectorCapacityBytes(frame->bindingPlans);
				for (const auto& plan : frame->bindingPlans) {
					bytes += vectorCapacityBytes(plan.appliedBindingRevisions);
					bytes += vectorCapacityBytes(plan.preparedBindingBatches);
					bytes += vectorCapacityBytes(plan.preparedBindingDependencies);
				}
			}
		}
		for (const auto& group : nativeGroups)
			bytes += vectorCapacityBytes(group.dependencies) + group.metadata.capacityBytes;
		for (const RendererBindingRecord& bundle : rendererBindings) {
			bytes += vectorCapacityBytes(bundle.bindingDependencies);
		}
		return bytes;
	}

	[[nodiscard]] uint64_t resourceMetadataLiveBytes() const noexcept {
		uint64_t bytes = 0u;
#define FLOWUI_STORAGE_ADD_VECTOR_LIVE(member) bytes += vectorLiveBytes(member)
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(strings);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(managerRecords);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(persistentRecords);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(blobs);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(buffers);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(images);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(imageViews);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(imageViewHot);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(samplers);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(samplerHot);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(textureHot);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(textureCold);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(rendererBindings);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(nativeGroups);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(quarantinedUploads);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(pendingTransferJobs);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(independentJobs);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(readbackPins);
		for (const auto& job : independentJobs)
			bytes += sizeof(IndependentJob) + vectorLiveBytes(job->uses);
		bytes += pendingTransferJobs.size() * sizeof(PendingTransferJob);
		FLOWUI_STORAGE_ADD_VECTOR_LIVE(retirements);
#undef FLOWUI_STORAGE_ADD_VECTOR_LIVE
		bytes += static_cast<uint64_t>(uploads.size()) * sizeof(UploadRecord);
		bytes += unorderedEstimatedBytes(stringIds);
		bytes += unorderedEstimatedBytes(diagnosticMarks);
		bytes += unorderedEstimatedBytes(managerRecordByKey);
		bytes += unorderedEstimatedBytes(samplerByKey);
		bytes += unorderedEstimatedBytes(textureByKey);
		bytes += unorderedEstimatedBytes(windows);
		bytes += unorderedEstimatedBytes(registeredWindowIds);
		bytes += unorderedEstimatedBytes(uploadStates);
		bytes += vectorLiveBytes(submissions) + vectorLiveBytes(admissionCells) +
				 vectorLiveBytes(freeAdmissionCells) +
				 admissionCells.size() * sizeof(SubmissionAdmissionState);
		for (const auto& [windowId, window] : windows)
			for (const auto& frame : window->frames)
				for (const auto& plan : frame->bindingPlans)
					bytes += vectorLiveBytes(plan.preparedBindingDependencies);
		for (const auto& group : nativeGroups)
			bytes += vectorLiveBytes(group.dependencies) + group.metadata.liveBytes;
		for (const RendererBindingRecord& bundle : rendererBindings)
			bytes += vectorLiveBytes(bundle.bindingDependencies);
		return bytes;
	}
#endif

	template <typename Record>
	static uint32_t acquireIndex(std::vector<Record>& records, std::vector<uint32_t>& freeIndices) {
		if (!freeIndices.empty()) {
			const uint32_t index = freeIndices.back();
			freeIndices.pop_back();
			return index;
		}
		if (records.size() >= std::numeric_limits<uint32_t>::max()) storageError(ErrorCode::ResourceGenerationExhausted, ErrorSite::ResourceValidateHandle);
		// Every published slot may later be released together inside noexcept cleanup.
		// Follow record-table growth so those releases never need to grow this list.
		freeIndices.reserve(std::max(records.capacity(), records.size() + 1u));
		records.emplace_back();
		return static_cast<uint32_t>(records.size() - 1u);
	}

	void recordCheckpoint(ErrorSite site = ErrorSite::ResourceCreatePersistentRecord) {
		if (recordFailureCountdown == 0) return;
		--recordFailureCountdown;
		if (recordFailureCountdown == 0)
			storageError(ErrorCode::StoragePublicationFailed, site);
	}

	[[nodiscard]] bool usableManagerRecord(
		ManagerRecordHandle handle, ResourceKind kind) const noexcept {
		return handle && handle.index < managerRecords.size() &&
			managerRecords[handle.index].generation == handle.generation &&
			managerRecords[handle.index].state == ResourceState::Ready &&
			managerRecords[handle.index].kind == kind;
	}

	[[nodiscard]] bool usablePersistentRecord(
		PersistentRecordHandle handle, ResourceKind kind) const noexcept {
		return handle && handle.index < persistentRecords.size() &&
			persistentRecords[handle.index].generation == handle.generation &&
			persistentRecords[handle.index].state == ResourceState::Ready &&
			persistentRecords[handle.index].kind == kind;
	}

	void incrementManagerRevision(WindowId window) {
		uint64_t* revision = &sharedManagerRevision;
		if (window != 0) revision = &requireWindow(window).managerRevision;
		if (*revision == std::numeric_limits<uint64_t>::max()) {
			storageError(ErrorCode::StorageGenerationExhausted, ErrorSite::ResourceCreateManagerRecord);
		}
		++*revision;
	}

	void destroyManagerRecord(uint32_t index) noexcept {
		if (index == 0 || index >= managerRecords.size()) return;
		ManagerRecord& record = managerRecords[index];
		if (record.state == ResourceState::Invalid) return;
		const uint32_t generation = nextGeneration(record.generation);
		if (record.destroy && record.memory.data) record.destroy(record.memory.data);
		persistentPool.release(record.memory);
		record = ManagerRecord{.generation = generation};
		freeManagerRecords.push_back(index);
	}

	void destroyAllManagerRecords() noexcept {
		for (uint32_t index = 1; index < managerRecords.size(); ++index) {
			destroyManagerRecord(index);
		}
		managerRecordByKey.clear();
		managerRecords.assign(1u, ManagerRecord{});
		freeManagerRecords.clear();
	}

	void destroyPersistentRecord(uint32_t index) noexcept {
		if (index == 0 || index >= persistentRecords.size()) return;
		PersistentRecord& record = persistentRecords[index];
		if (record.state == ResourceState::Invalid) return;
		const uint32_t generation = nextGeneration(record.generation);
		if (record.destroy && record.memory.data) {
			record.destroy(
				record.memory.data,
				static_cast<std::byte*>(record.memory.data) + record.payloadOffset);
		}
		persistentPool.release(record.memory);
		record = PersistentRecord{.generation = generation};
		freePersistentRecords.push_back(index);
	}

	void destroyAllPersistentRecords() noexcept {
		for (uint32_t index = 1; index < persistentRecords.size(); ++index) {
			destroyPersistentRecord(index);
		}
		persistentRecords.assign(1u, PersistentRecord{});
		freePersistentRecords.clear();
	}

	uint32_t acquireImageViewIndex() {
		const uint32_t index = acquireIndex(imageViews, freeImageViews);
		try {
			if (imageViewHot.size() <= index) imageViewHot.resize(static_cast<size_t>(index) + 1u);
		} catch (...) {
			freeImageViews.push_back(index);
			throw;
		}
		return index;
	}

	uint32_t acquireSamplerIndex() {
		const uint32_t index = acquireIndex(samplers, freeSamplers);
		try {
			if (samplerHot.size() <= index) samplerHot.resize(static_cast<size_t>(index) + 1u);
		} catch (...) {
			freeSamplers.push_back(index);
			throw;
		}
		return index;
	}

	uint32_t acquireTextureIndex() {
		uint32_t index = 0;
		if (!freeTextures.empty()) {
			index = freeTextures.back();
			freeTextures.pop_back();
		} else {
			if (textureHot.size() >= std::numeric_limits<uint32_t>::max()) storageError(ErrorCode::ResourceGenerationExhausted, ErrorSite::ResourceValidateHandle);
			freeTextures.reserve(std::max(textureHot.capacity(), textureHot.size() + 1u));
			textureHot.reserve(textureHot.size() + 1u);
			textureCold.reserve(textureCold.size() + 1u);
			index = static_cast<uint32_t>(textureHot.size());
			textureHot.emplace_back();
			textureCold.emplace_back();
		}
		return index;
	}

	void requireInitialized() const {
		if (!initialized) storageError(ErrorCode::ObjectNotInitialized, ErrorSite::StorageRequireInitialized);
	}

	void requireCpuBudget(uint64_t bytes) const {
		const uint64_t live = persistentPool.liveBytes() + stringPool.liveBytes();
		if (bytes > cpuSoftBudgetBytes || live > cpuSoftBudgetBytes - bytes) {
			storageError(ErrorCode::StorageBudgetExceeded, ErrorSite::ResourceAllocatePersistent);
		}
	}

	[[nodiscard]] bool hasActiveFrames() const noexcept {
		for (const auto& [_, window] : windows) {
			for (const auto& frame : window->frames) {
				if (frame->active) return true;
			}
		}
		return false;
	}

	[[nodiscard]] bool hasSealedFrames() const noexcept {
		for (const auto& [_, window] : windows) {
			for (const auto& frame : window->frames) {
				if (frame->active && frame->sealed) return true;
			}
		}
		return false;
	}

	[[nodiscard]] uint32_t terminalCpuBorrowerCount() const noexcept {
		uint64_t count = 0;
		for (const auto& [windowId, window] : windows) {
			for (const auto& frame : window->frames) {
				count += frame->pendingBufferWrites.size();
			}
		}
		for (const auto& submission : submissions)
			if (submission.state == SubmissionState::Reserved && submission.admission &&
				submission.admission->disposition.load(std::memory_order_acquire) ==
					SubmissionAdmissionDisposition::Reserved)
				++count;
		return static_cast<uint32_t>(std::min<uint64_t>(count, UINT32_MAX));
	}

	[[nodiscard]] bool hasNativeOwners() const noexcept {
		const auto live = [](const auto& record) noexcept {
			return record.state != ResourceState::Invalid;
		};
		return std::any_of(buffers.begin(), buffers.end(), live) ||
			   std::any_of(images.begin(), images.end(), live) ||
			   std::any_of(imageViews.begin(), imageViews.end(), live) ||
			   std::any_of(samplers.begin(), samplers.end(), live) ||
			   std::any_of(nativeGroups.begin(), nativeGroups.end(), live) ||
			   std::any_of(rendererBindings.begin(), rendererBindings.end(), live) ||
			   !pendingTransferJobs.empty() || !quarantinedUploads.empty() ||
			   !independentJobs.empty() || activeTransfer.has_value() ||
			   std::any_of(submissions.begin(), submissions.end(),
						   [](const auto& submission) noexcept {
							   return submission.state == SubmissionState::Reserved ||
									  submission.state == SubmissionState::Accepted ||
									  submission.state == SubmissionState::Quarantined;
						   });
	}

	[[nodiscard]] bool terminalDisposalAllowed() const noexcept {
		return terminalAccess &&
			   bool(terminalAccess->validateFor(domainIdentity, resourceOps.domainIdentity(),
												resourceOps.deviceEpoch()));
	}

	void requireMutationAdmission() const {
		if (terminalAdmissionStopped && activeBufferCommitRegistry != this)
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageShutdown);
	}

	void requireSharedMutationPhase() const {
		if (hasSealedFrames() && !terminalDisposalAllowed()) {
			storageError(ErrorCode::StorageMutationSealed, ErrorSite::StorageValidateFrame);
		}
	}

	void requireWindowBindingMutationPhase(const WindowState& window, uint32_t currentFrameSlot) const {
		for (uint32_t slot = 0; slot < window.frames.size(); ++slot) {
			if (slot == currentFrameSlot) continue;
			const FrameState& frame = *window.frames[slot];
			if (frame.active && frame.sealed) {
				storageError(ErrorCode::StorageMutationSealed, ErrorSite::StorageValidateFrame);
			}
		}
	}

	WindowState& requireWindow(WindowId id) {
		auto it = windows.find(id);
		if (it == windows.end() || it->second->closing) storageError(ErrorCode::InvalidWindowId, ErrorSite::StorageLookupWindow);
		return *it->second;
	}

	const WindowState& requireWindow(WindowId id) const {
		auto it = windows.find(id);
		if (it == windows.end() || it->second->closing) storageError(ErrorCode::InvalidWindowId, ErrorSite::StorageLookupWindow);
		return *it->second;
	}

	void validateSharingAttribution(
		ResourceSharing sharing,
		WindowId window,
		uint32_t frameSlot,
		const char* resourceName) const {
		switch (sharing) {
		case ResourceSharing::AppShared:
			if (window != 0 || frameSlot != InvalidFrameSlot) {
				storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceNormalizeKey);
			}
			break;
		case ResourceSharing::WindowLocal: {
			const WindowState& owner = requireWindow(window);
			(void)owner;
			if (frameSlot != InvalidFrameSlot) {
				storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceNormalizeKey);
			}
			break;
		}
		case ResourceSharing::FrameLocal: {
			const WindowState& owner = requireWindow(window);
			if (frameSlot >= owner.frames.size()) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceNormalizeKey);
			break;
		}
		default:
			(void)resourceName;
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceNormalizeKey);
		}
	}

	static bool visibleToFrame(
		ResourceSharing sharing,
		WindowId ownerWindow,
		uint32_t ownerFrameSlot,
		const FrameToken& frame) noexcept {
		switch (sharing) {
		case ResourceSharing::AppShared: return true;
		case ResourceSharing::WindowLocal: return ownerWindow == frame.window;
		case ResourceSharing::FrameLocal:
			return ownerWindow == frame.window && ownerFrameSlot == frame.frameSlot;
		default: return false;
		}
	}

	bool bufferVisibleToFrame(BufferHandle handle, const FrameToken& frame) const noexcept {
		if (!usableBuffer(handle)) return false;
		const BufferDesc& desc = buffers[handle.index].desc;
		return visibleToFrame(desc.sharing, desc.window, desc.frameSlot, frame);
	}

	bool imageVisibleToFrame(ImageHandle handle, const FrameToken& frame) const noexcept {
		if (!usableImage(handle)) return false;
		const ImageDesc& desc = images[handle.index].desc;
		return visibleToFrame(desc.sharing, desc.window, desc.frameSlot, frame);
	}

	ImageHandle textureBackingImage(TextureHandle handle) const noexcept {
		if (!usableTexture(handle)) return {};
		const ImageViewHandle view = textureCold[handle.index].desc.imageView;
		return usableImageView(view) ? imageViews[view.index].image : ImageHandle{};
	}

	bool textureVisibleToFrame(TextureHandle handle, const FrameToken& frame) const noexcept {
		if (!usableTexture(handle)) return false;
		const auto image = textureBackingImage(handle);
		// An immutable observation grants sampling across window lifetimes, never raw image writes.
		if (textureCold[handle.index].snapshotImage == image && usableImage(image) &&
			images[image.index].snapshotPinCount != 0)
			return frame.domainIdentity == domainIdentity;
		return imageVisibleToFrame(image, frame);
	}

	void validateTextureOwnership(ResourceKey key, const TextureViewDesc& desc) const {
		if (!usableImageView(desc.imageView)) storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourcePublishTexture);
		const ImageHandle image = imageViews[desc.imageView.index].image;
		if (!usableImage(image)) storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourcePublishTexture);
		const ImageDesc& imageDesc = images[image.index].desc;
		if (imageDesc.sharing == ResourceSharing::AppShared) {
			if (key.window != 0) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourcePublishTexture);
		} else if (key.window != imageDesc.window) {
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourcePublishTexture);
		}
	}

	[[nodiscard]] static size_t accountingSlot(const WindowState& window, uint32_t resourceSlot,
											   FrameScope scope) {
		if (resourceSlot >= window.desc.framesInFlight ||
			(scope != FrameScope::WindowFrame && scope != FrameScope::OffscreenJob))
			storageError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::StorageValidateFrame);
		return resourceSlot + (scope == FrameScope::OffscreenJob ? window.desc.framesInFlight : 0u);
	}

	FrameState& requireFrame(const FrameToken& token, bool allowSealed = true,
							 bool existingWriteCommit = false) {
		if (!allowSealed && !existingWriteCommit)
			requireMutationAdmission();
		if (token.domainIdentity != domainIdentity)
			storageError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::StorageValidateFrame);
		WindowState& window = requireWindow(token.window);
		FrameState& frame = *window.frames[accountingSlot(window, token.frameSlot, token.scope)];
		if (!frame.active || frame.epoch != token.epoch) storageError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::StorageValidateFrame);
		if (!allowSealed && frame.sealed) storageError(ErrorCode::StorageMutationSealed, ErrorSite::StorageValidateFrame);
		return frame;
	}

	FrameState& requireLease(const FrameReadLease& lease) {
		if (!lease) storageError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::StorageValidateFrame);
		FrameState& frame = requireFrame(lease.frame);
		if (!frame.sealed || frame.leaseId != lease.leaseId) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageValidateFrame);
#if FLOWUI_CONFIG_DEV_MODE
		if (!lease.valid() || frame.leaseValidation != lease.validation) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageValidateFrame);
#endif
		return frame;
	}

	const FrameState& requireLease(const FrameReadLease& lease) const {
		if (!lease) storageError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::StorageValidateFrame);
		const FrameState& frame = requireFrame(lease.frame);
		if (!frame.sealed || frame.leaseId != lease.leaseId) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageValidateFrame);
#if FLOWUI_CONFIG_DEV_MODE
		if (!lease.valid() || frame.leaseValidation != lease.validation) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageValidateFrame);
#endif
		return frame;
	}

	[[nodiscard]] SubmissionAdmissionState*
	acquireAdmission(SubmissionToken token, uint64_t leaseId, const void* payloadIdentity = nullptr
#if FLOWUI_CONFIG_DEV_MODE
					 ,
					 std::shared_ptr<ReadLeaseState> validation = {}
#endif
	) {
		SubmissionAdmissionState* cell = nullptr;
		if (freeAdmissionCells.empty()) {
			const size_t capacity = std::max<size_t>(8, admissionCells.size() + 1);
			admissionCells.reserve(capacity);
			// Every future completion can return its cell without allocating.
			freeAdmissionCells.reserve(admissionCells.capacity());
			auto candidate = std::make_unique<SubmissionAdmissionState>();
			cell = candidate.get();
			admissionCells.emplace_back(std::move(candidate));
		} else {
			cell = freeAdmissionCells.back();
			freeAdmissionCells.pop_back();
		}
		cell->token = token;
		cell->registryOwner = this;
		cell->leaseId = leaseId;
		cell->payloadIdentity = payloadIdentity;
#if FLOWUI_CONFIG_DEV_MODE
		cell->validation = std::move(validation);
#endif
		cell->disposition.store(SubmissionAdmissionDisposition::Reserved,
								std::memory_order_release);
		return cell;
	}
	void recycleAdmission(SubmissionRecord& record) noexcept {
		if (!record.admission)
			return;
		auto* cell = record.admission;
		record.admission = nullptr;
		cell->disposition.store(SubmissionAdmissionDisposition::Available,
								std::memory_order_relaxed);
		freeAdmissionCells.emplace_back(cell);
	}
	/** Publish only to pre-existing atomics. The cell may be recycled immediately after this store.
	 */
	[[nodiscard]] Status publishAdmission(SubmissionAdmissionState* cell, SubmissionToken token,
										  SubmissionToken receipt, uint64_t leaseId,
										  const void* payloadIdentity = nullptr,
										  SubmissionAdmissionDisposition outcome =
											  SubmissionAdmissionDisposition::Accepted) noexcept {
		activeAdmissionPublications.fetch_add(1, std::memory_order_acq_rel);
		struct PublicationGuard {
			Impl& owner;
			~PublicationGuard() noexcept {
				owner.activeAdmissionPublications.fetch_sub(1, std::memory_order_release);
				owner.activeAdmissionPublications.notify_all();
			}
		} publicationGuard{*this};
		if (!cell || !admissionRegistryOpen.load(std::memory_order_acquire) ||
			token.domainIdentity != domainIdentity || cell->registryOwner != this ||
			cell->token != token || cell->leaseId != leaseId ||
			cell->payloadIdentity != payloadIdentity) {
			admissionProtocolFailed.store(true, std::memory_order_release);
			acceptancePending.store(true, std::memory_order_release);
			return unexpectedError(
				makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
		}
#if FLOWUI_CONFIG_DEV_MODE
		if (cell->validation)
			cell->validation->valid.store(false, std::memory_order_release);
#endif
		auto expected = SubmissionAdmissionDisposition::Reserved;
		if (receipt != token) {
			cell->disposition.compare_exchange_strong(
				expected, SubmissionAdmissionDisposition::Quarantined, std::memory_order_release,
				std::memory_order_relaxed);
			admissionProtocolFailed.store(true, std::memory_order_release);
			acceptancePending.store(true, std::memory_order_release);
			return unexpectedError(
				makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
		}
		const bool published = cell->disposition.compare_exchange_strong(
			expected, outcome, std::memory_order_release, std::memory_order_relaxed);
		// Do not dereference cell after publication: an exact concurrent proof may recycle it.
		if (!published || outcome == SubmissionAdmissionDisposition::Quarantined)
			admissionProtocolFailed.store(true, std::memory_order_release);
		acceptancePending.store(true, std::memory_order_release);
		if (!published)
			return unexpectedError(
				makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
		return {};
	}
	void joinAcceptedRecord(SubmissionRecord& record) noexcept {
		const auto token = record.token;
		if (token.scope == FrameScope::TransferJob) {
			const auto found = std::find_if(
				pendingTransferJobs.begin(), pendingTransferJobs.end(),
				[token](const auto& job) noexcept { return job->submission == token; });
			if (found == pendingTransferJobs.end()) {
				record.state = SubmissionState::Quarantined;
				submissionAdmissionStopped = true;
				return;
			}
			const auto& upload = (*found)->upload;
			blobs[upload.request.source.index].lastUse =
				std::max(blobs[upload.request.source.index].lastUse, token.serial);
			if (upload.request.destination == UploadDestination::Buffer) {
				auto& destination = buffers[upload.request.destinationBuffer.index];
				destination.lastUse = std::max(destination.lastUse, token.serial);
			} else {
				auto& destination = images[upload.request.destinationImage.index];
				destination.lastUse = std::max(destination.lastUse, token.serial);
				resourceOps.completeTransfer(destination.native);
			}
			acceptUploadDestination(upload.request);
		} else if (token.scope == FrameScope::IndependentJob) {
			const auto found = std::find_if(
				independentJobs.begin(), independentJobs.end(),
				[token](const auto& job) noexcept { return job->submission == token; });
			if (found == independentJobs.end()) {
				record.state = SubmissionState::Quarantined;
				submissionAdmissionStopped = true;
				return;
			}
			reservedRetirementCapacity -= record.retirementCapacity;
			record.retirementCapacity = 0;
			for (const auto use : (*found)->uses) {
				stampUse(use, token.serial);
				releaseUsed(use, token.serial);
			}
			independentJobs.erase(found);
		} else {
			const auto found = windows.find(token.window);
			if (found == windows.end() || token.frameSlot >= found->second->desc.framesInFlight) {
				record.state = SubmissionState::Quarantined;
				submissionAdmissionStopped = true;
				return;
			}
			auto& frame =
				*found->second
					 ->frames[accountingSlot(*found->second, token.frameSlot, token.scope)];
			if (!frame.active || !frame.sealed || frame.reservedSerial != token.serial ||
				frame.leaseId != record.leaseId || frame.inFlightSerial != 0) {
				record.state = SubmissionState::Quarantined;
				submissionAdmissionStopped = true;
				return;
			}
			reservedRetirementCapacity -= record.retirementCapacity;
			record.retirementCapacity = 0;
			for (const auto used : frame.used) {
				stampUse(used, token.serial);
				releaseUsed(used, token.serial);
			}
			FLOWUI_MEMORY_DEMAND_RECORD(frame.capacity_demand,
										FlowUi::detail::InitialCapacityTarget::frame_used_resources,
										frame.used.size());
			frame.used.clear();
			frame.inFlightSerial = token.serial;
			frame.reservedSerial = 0;
			invalidateLease(frame);
			invalidateArena(frame);
			frame.active = false;
			frame.sealed = false;
		}
		record.state = SubmissionState::Accepted;
#if FLOWUI_CONFIG_DEV_MODE
		telemetry.currentSubmissionSerial = token.serial;
#endif
	}
	void joinAcceptedAdmissions() noexcept {
		if (joiningAcceptedAdmissions || !acceptancePending.load(std::memory_order_acquire))
			return;
		joiningAcceptedAdmissions = true;
		acceptancePending.exchange(false, std::memory_order_acq_rel);
		if (admissionProtocolFailed.exchange(false, std::memory_order_acq_rel))
			submissionAdmissionStopped = true;
		for (auto& record : submissions) {
			if (!record.admission || record.state != SubmissionState::Reserved)
				continue;
			const auto published = record.admission->disposition.load(std::memory_order_acquire);
			if (published == SubmissionAdmissionDisposition::Accepted)
				joinAcceptedRecord(record);
			else if (published == SubmissionAdmissionDisposition::Quarantined) {
				record.state = SubmissionState::Quarantined;
				submissionAdmissionStopped = true;
			}
		}
		joiningAcceptedAdmissions = false;
	}
	[[nodiscard]] SubmissionRecord* findSubmission(SubmissionToken token) noexcept {
		if (token.domainIdentity != domainIdentity || token.domainEpoch != 1 ||
			token.completionLane != 0)
			return nullptr;
		const auto found =
			std::lower_bound(submissions.begin(), submissions.end(), token.serial,
							 [](const SubmissionRecord& record, SubmissionSerial serial) {
								 return record.token.serial < serial;
							 });
		if (found == submissions.end() || found->token != token)
			return nullptr;
		if (found->state == SubmissionState::Reserved && found->admission &&
			found->admission->disposition.load(std::memory_order_acquire) ==
				SubmissionAdmissionDisposition::Accepted)
			joinAcceptedRecord(*found);
		return &*found;
	}

	void advanceCompletionWatermark() noexcept {
		size_t resolvedCount = 0;
		for (const SubmissionRecord& record : submissions) {
			if (record.state != SubmissionState::Completed &&
				record.state != SubmissionState::ResolvedNoWork)
				break;
			completedWatermark = record.token.serial;
			++resolvedCount;
		}
		for (size_t index = 0; index < resolvedCount; ++index)
			recycleAdmission(submissions[index]);
		submissions.erase(submissions.begin(), submissions.begin() + resolvedCount);
	}

	static void invalidateLease(FrameState& frame) noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		if (frame.leaseValidation) frame.leaseValidation->valid.store(false, std::memory_order_release);
		frame.leaseValidation.reset();
#endif
		frame.leaseId = 0;
	}

	static void invalidateArena(FrameState& frame) noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		if (frame.arenaValidation) frame.arenaValidation->valid.store(false, std::memory_order_release);
		frame.arenaValidation.reset();
#else
		(void)frame;
#endif
	}

	const FrameState& requireFrame(const FrameToken& token) const {
		if (token.domainIdentity != domainIdentity)
			storageError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::StorageValidateFrame);
		const WindowState& window = requireWindow(token.window);
		const FrameState& frame =
			*window.frames[accountingSlot(window, token.frameSlot, token.scope)];
		if (!frame.active || frame.epoch != token.epoch) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageValidateFrame);
		return frame;
	}

	[[nodiscard]] bool validNativeGroup(RendererObjectHandle handle) const noexcept {
		return handle && handle.index < nativeGroups.size() &&
			   nativeGroups[handle.index].generation == handle.generation &&
			   nativeGroups[handle.index].state != ResourceState::Invalid;
	}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
	void recordGpuLifetime(devSystems::MemorySourceId source, uint64_t lifetime,
						   devSystems::MemoryOperation operation, uint64_t bytes, WindowId window,
						   SubmissionSerial lastUse) const noexcept {
		const auto& observer = config.devMemoryObserver;
		constexpr auto level = devSystems::MemoryMonitoringLevel::DetailedLifetimes;
		if (!observer.state || !observer.record || !observer.accepts || bytes == 0u ||
			!observer.accepts(observer.state, static_cast<uint32_t>(level)))
			return;
		const auto timestamp = std::chrono::steady_clock::now().time_since_epoch();
		observer.record(observer.state, devSystems::MemoryOperationRecord{
			.source = source,
			.lifetime = lifetime,
			.operation = operation,
			.detailLevel = level,
			.frame = {.window = window},
			.submissionSerial = lastUse,
			.timestampNs = static_cast<uint64_t>(
				std::chrono::duration_cast<std::chrono::nanoseconds>(timestamp).count()),
			.bytesBefore = operation == devSystems::MemoryOperation::GpuCreate ? 0u : bytes,
			.bytesAfter = operation == devSystems::MemoryOperation::GpuDestroy ? 0u : bytes,
			.bytesChanged = bytes,
		});
	}

	void recordNativeGroupLifetime(const NativeGroupRecord& record,
								   devSystems::MemoryOperation operation) const noexcept {
		recordGpuLifetime(devSystems::memory_sources::kStorageNativeGroupLifetimes.id,
						  record.adoptionOrdinal, operation, record.nativeAllocation.allocatedBytes,
						  record.window, record.lastUse);
	}
#endif
	void retainNativeGroup(RendererObjectHandle handle) {
		if (!validNativeGroup(handle) || nativeGroups[handle.index].state != ResourceState::Ready ||
			nativeGroups[handle.index].referenceCount == UINT32_MAX)
			storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
		++nativeGroups[handle.index].referenceCount;
	}
	void releaseNativeGroupReference(RendererObjectHandle handle, SubmissionSerial lastUse) {
		if (!validNativeGroup(handle))
			return;
		auto& record = nativeGroups[handle.index];
		if (record.referenceCount == 0)
			return;
		record.lastUse = std::max(record.lastUse, lastUse);
		if (record.referenceCount == 1) {
			if (record.retirementReserved) {
				--reservedRetirementCapacity;
				record.retirementReserved = false;
			} else
				reserveRetirements(1);
		}
		--record.referenceCount;
		if (record.referenceCount == 0) {
			enqueueRetirement(RetirementKind::RendererObject, handle.packed(), record.lastUse,
							  record.nativeAllocation.allocatedBytes);
			record.state = ResourceState::Retiring;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
			recordNativeGroupLifetime(record, devSystems::MemoryOperation::GpuRetire);
#endif
		}
	}
	void retainNativeDependency(ResourceUse resource, WindowId ownerWindow) {
		const auto allowedWindow = [ownerWindow](WindowId resourceWindow) noexcept {
			return resourceWindow == InvalidWindowId || resourceWindow == ownerWindow;
		};
		switch (resource.kind) {
		case ResourceKind::GpuBuffer: {
			const auto handle = BufferHandle::fromPacked(resource.packedHandle);
			if (!usableBuffer(handle) || !allowedWindow(buffers[handle.index].desc.window))
				storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
			retainBuffer(handle);
			break;
		}
		case ResourceKind::GpuImage: {
			const auto handle = ImageHandle::fromPacked(resource.packedHandle);
			if (!usableImage(handle) || !allowedWindow(images[handle.index].desc.window))
				storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
			retainImage(handle);
			break;
		}
		case ResourceKind::ImageView: {
			const auto handle = ImageViewHandle::fromPacked(resource.packedHandle);
			if (!usableImageView(handle) ||
				!allowedWindow(images[imageViews[handle.index].image.index].desc.window))
				storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
			retainImageView(handle);
			break;
		}
		case ResourceKind::Sampler:
			retainSampler(SamplerHandle::fromPacked(resource.packedHandle));
			break;
		case ResourceKind::TextureView: {
			const auto handle = TextureHandle::fromPacked(resource.packedHandle);
			if (!usableTexture(handle) || !allowedWindow(textureCold[handle.index].key.window))
				storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
			retainTexture(handle);
			break;
		}
		case ResourceKind::RendererBinding: {
			const auto handle = RendererBindingHandle::fromPacked(resource.packedHandle);
			if (!usableRendererBinding(handle) ||
				!allowedWindow(rendererBindings[handle.index].desc.window))
				storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
			retainRendererBinding(handle);
			break;
		}
		case ResourceKind::RendererObject: {
			const auto handle = RendererObjectHandle::fromPacked(resource.packedHandle);
			if (!validNativeGroup(handle) || !allowedWindow(nativeGroups[handle.index].window))
				storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
			retainNativeGroup(handle);
			break;
		}
		default:
			storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
		}
	}

	void addUse(FrameState& frame, ResourceKind kind, uint64_t packed) {
		if (packed == 0) return;
		const uint32_t index = static_cast<uint32_t>(packed);
		const uint32_t generation = static_cast<uint32_t>(packed >> 32u);
		std::vector<UseEpochMarker>* markers = nullptr;
		UseEpochMarker* marker = nullptr;
		switch (kind) {
		case ResourceKind::GpuBuffer: markers = &frame.usedBufferEpochs; break;
		case ResourceKind::GpuImage: markers = &frame.usedImageEpochs; break;
		case ResourceKind::ImageView: markers = &frame.usedImageViewEpochs; break;
		case ResourceKind::Sampler: markers = &frame.usedSamplerEpochs; break;
		case ResourceKind::TextureView: markers = &frame.usedTextureEpochs; break;
		case ResourceKind::RendererBinding:
			markers = &frame.usedBindingDestinationEpochs;
			break;
		default: break;
		}
		if (markers) {
			if (markers->size() <= index) markers->resize(static_cast<size_t>(index) + 1u);
			marker = &(*markers)[index];
			if (marker->epoch == frame.epoch && marker->generation == generation) return;
		}
		if (kind == ResourceKind::RendererObject &&
			std::any_of(frame.used.begin(), frame.used.end(),
						[packed](const UsedResource& existing) noexcept {
							return existing.kind == ResourceKind::RendererObject &&
								   existing.packedHandle == packed;
						}))
			return;
		const UsedResource used{kind, packed};
		switch (kind) {
		case ResourceKind::RendererObject:
			retainNativeGroup(RendererObjectHandle::fromPacked(packed));
			break;
		case ResourceKind::GpuBuffer: retainBuffer(BufferHandle::fromPacked(packed)); break;
		case ResourceKind::GpuImage: retainImage(ImageHandle::fromPacked(packed)); break;
		case ResourceKind::ImageView: retainImageView(ImageViewHandle::fromPacked(packed)); break;
		case ResourceKind::Sampler: retainSampler(SamplerHandle::fromPacked(packed)); break;
		case ResourceKind::TextureView: retainTexture(TextureHandle::fromPacked(packed)); break;
		case ResourceKind::RendererBinding:
			retainRendererBinding(RendererBindingHandle::fromPacked(packed));
			break;
		default: break;
		}
		try {
			frame.used.push_back(used);
			if (marker) *marker = UseEpochMarker{frame.epoch, generation};
		} catch (...) {
			releaseUsed(used, 0);
			throw;
		}
	}

	void noteInvalidHandle() noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		++telemetry.invalidHandleCount;
#endif
	}

	void updateGpuPeak() noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		telemetry.gpuPeakBytes = std::max(
			telemetry.gpuPeakBytes,
			gpuLiveBytes + gpuRetiredBytes);
#endif
	}

	void enqueueRetirement(RetirementKind kind, uint64_t packed, SubmissionSerial serial, uint64_t bytes = 0) {
		reserveRetirements(1);
		retirements.push_back(RetirementRecord{
			.request = RetirementRequest{kind, packed, serial},
			.byteSize = bytes,
		});
		gpuLiveBytes -= std::min(gpuLiveBytes, bytes);
		gpuRetiredBytes += bytes;
#if FLOWUI_CONFIG_DEV_MODE
		if (bytes != 0u) ++telemetry.gpuRetireCount;
#endif
		updateGpuPeak();
	}

	void reserveRetirements(size_t additional) {
		if (reservedRetirementCapacity > retirements.max_size() - retirements.size() ||
			additional > retirements.max_size() - retirements.size() - reservedRetirementCapacity) {
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageRetire);
		}
		retirements.reserve(retirements.size() + reservedRetirementCapacity + additional);
	}

	void releasePreparedBindingDependencies(BindingPlanState& plan) noexcept {
		plan.preparedBindingDestination = {};
		plan.capacityFallbackCount = 0;
		plan.unacknowledgedWrites = 0;
		if (plan.bindingRetirementCapacity == 0)
			return;
		reservedRetirementCapacity -= plan.bindingRetirementCapacity;
		plan.bindingRetirementCapacity = 0;
		for (BindingDependencies& dependencies : plan.preparedBindingDependencies) {
			const auto released = std::exchange(dependencies, {});
			releaseImageViewReference(released.imageView, 0);
			releaseSamplerReference(released.sampler, 0);
		}
	}

	void releasePreparedBindingDependencies(FrameState& frame) noexcept {
		for (auto& plan : frame.bindingPlans)
			releasePreparedBindingDependencies(plan);
	}
	[[nodiscard]] BindingPlanState& bindingPlan(FrameState& frame, RendererBindingHandle bundle) {
		for (auto& plan : frame.bindingPlans) {
			if (plan.bundle == bundle)
				return plan;
		}
		for (auto& plan : frame.bindingPlans) {
			if (plan.bundle && !usableRendererBinding(plan.bundle)) {
				releasePreparedBindingDependencies(plan);
				plan.bundle = bundle;
				plan.appliedBindingRevisions.clear();
				plan.preparedBindingBatches.clear();
				plan.currentBindingBatch = 0;
				return plan;
			}
		}
		frame.bindingPlans.emplace_back();
		frame.bindingPlans.back().bundle = bundle;
		return frame.bindingPlans.back();
	}

	[[nodiscard]] bool
	bindingDependenciesMatch(const BindingDependencies& dependencies,
							 const DescriptorWriteRecord& applied) const noexcept {
		return validImageView(dependencies.imageView) && validSampler(dependencies.sampler) &&
			   imageViewHot[dependencies.imageView.index].nativeImageView ==
				   applied.nativeImageView &&
			   samplerHot[dependencies.sampler.index].nativeSampler == applied.nativeSampler;
	}

	void retainImage(ImageHandle handle) {
		if (!usableImage(handle))
			storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
		incrementReference(images[handle.index].referenceCount);
	}

	void retainBlob(BlobHandle handle) {
		if (!validBlob(handle) || blobs[handle.index].state == ResourceState::Retiring)
			storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
		incrementReference(blobs[handle.index].referenceCount);
	}

	void retainBuffer(BufferHandle handle) {
		if (!usableBuffer(handle)) storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
		incrementReference(buffers[handle.index].referenceCount);
	}

	void retainImageView(ImageViewHandle handle) {
		if (!usableImageView(handle)) storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
		incrementReference(imageViews[handle.index].referenceCount);
	}

	void retainSampler(SamplerHandle handle) {
		if (!usableSampler(handle)) storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
		incrementReference(samplers[handle.index].referenceCount);
	}

	[[nodiscard]] BindingDependencies
	appliedBindingDependencies(const DescriptorWriteRecord& applied) const {
		const TextureHandle source = applied.nativeImageView == fallbackBinding.nativeImageView &&
											 applied.nativeSampler == fallbackBinding.nativeSampler
										 ? fallbackTexture
										 : applied.texture;
		if (!usableTexture(source))
			storageError(ErrorCode::StoragePublicationFailed,
						 ErrorSite::ResourcePublishTextureBindings);
		const TextureHotRecord& texture = textureHot[source.index];
		const BindingDependencies dependencies{
			.imageView = {texture.imageViewIndex, texture.imageViewGeneration},
			.sampler = {texture.samplerIndex, texture.samplerGeneration}};
		if (!usableImageView(dependencies.imageView) || !usableSampler(dependencies.sampler) ||
			imageViewHot[dependencies.imageView.index].nativeImageView != applied.nativeImageView ||
			samplerHot[dependencies.sampler.index].nativeSampler != applied.nativeSampler) {
			storageError(ErrorCode::StoragePublicationFailed,
						 ErrorSite::ResourcePublishTextureBindings);
		}
		return dependencies;
	}

	template <typename Visitor>
	void visitUploadDestination(const UploadRequest& request, Visitor&& visitor) {
		if (request.destination == UploadDestination::Buffer)
			visitor(buffers[request.destinationBuffer.index]);
		else
			visitor(images[request.destinationImage.index]);
	}
	void acceptUploadDestination(const UploadRequest& request) noexcept {
		visitUploadDestination(request, [](auto& destination) noexcept {
			if (destination.unacceptedTransferCount)
				--destination.unacceptedTransferCount;
			if (destination.state != ResourceState::Failed)
				destination.state = ResourceState::Uploading;
		});
	}
	void finishUploadDestination(const UploadRequest& request, bool accepted, bool completed) {
		visitUploadDestination(request, [&](auto& destination) noexcept {
			if (!accepted && destination.unacceptedTransferCount)
				--destination.unacceptedTransferCount;
			if (destination.pendingTransferCount)
				--destination.pendingTransferCount;
			if (!completed)
				destination.state = ResourceState::Failed;
			else if (destination.state != ResourceState::Failed &&
					 destination.pendingTransferCount == 0)
				destination.state = request.finalState;
		});
		if (request.destination == UploadDestination::Image)
			refreshTexturesForImage(request.destinationImage);
	}
	void requireTransferAcceptance(UsedResource used, bool physicalTexture = false,
								   bool observation = false) const {
		switch (used.kind) {
		case ResourceKind::GpuBuffer: {
			const auto handle = BufferHandle::fromPacked(used.packedHandle);
			if (!validBuffer(handle) || buffers[handle.index].unacceptedTransferCount ||
				buffers[handle.index].state == ResourceState::Failed)
				storageError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::StorageSealFrame);
			break;
		}
		case ResourceKind::GpuImage: {
			const auto handle = ImageHandle::fromPacked(used.packedHandle);
			if (!validImage(handle) || images[handle.index].unacceptedTransferCount ||
				images[handle.index].state == ResourceState::Failed ||
				(!observation && images[handle.index].readbackPinCount))
				storageError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::StorageSealFrame);
			break;
		}
		case ResourceKind::ImageView: {
			const auto handle = ImageViewHandle::fromPacked(used.packedHandle);
			if (validImageView(handle))
				requireTransferAcceptance(
					{ResourceKind::GpuImage, imageViews[handle.index].image.packed()}, true,
					observation);
			break;
		}
		case ResourceKind::TextureView: {
			const auto handle = TextureHandle::fromPacked(used.packedHandle);
			// A logical pending texture can be retained while its physically applied fallback is
			// used.
			if (physicalTexture && validTexture(handle))
				requireTransferAcceptance(
					{ResourceKind::ImageView, textureCold[handle.index].desc.imageView.packed()},
					true, observation);
			break;
		}
		case ResourceKind::RendererObject: {
			const auto handle = RendererObjectHandle::fromPacked(used.packedHandle);
			if (validNativeGroup(handle))
				for (const auto dependency : nativeGroups[handle.index].dependencies)
					requireTransferAcceptance({dependency.kind, dependency.packedHandle}, true,
											  observation);
			break;
		}
		case ResourceKind::RendererBinding: {
			const auto handle = RendererBindingHandle::fromPacked(used.packedHandle);
			if (validRendererBinding(handle)) {
				const auto& binding = rendererBindings[handle.index];
				requireTransferAcceptance(
					{ResourceKind::RendererObject, binding.desc.owner.packedHandle}, true,
					observation);
				// Sampled children are chosen by exact ready/fallback plans; archived inactive
				// slots only retain lifetime.
			}
			break;
		}
		default:
			break;
		}
	}

	void refreshTexturesForImage(ImageHandle image) {
		if (!validImage(image))
			return;
		const ResourceState imageState = images[image.index].state;
		for (size_t textureIndex = 1; textureIndex < textureHot.size(); ++textureIndex) {
			TextureHotRecord& hot = textureHot[textureIndex];
			if (hot.state == ResourceState::Invalid || hot.imageViewIndex >= imageViews.size())
				continue;
			const ImageViewRecord& view = imageViews[hot.imageViewIndex];
			if (view.generation != hot.imageViewGeneration || view.image != image) continue;
			if (hot.state != imageState) {
				hot.state = imageState;
				hot.revision = nextGeneration(hot.revision);
			}
		}
	}

	bool validBlob(BlobHandle handle) const noexcept {
		return handle && handle.index < blobs.size() && blobs[handle.index].generation == handle.generation &&
			blobs[handle.index].state != ResourceState::Invalid;
	}
	bool validBuffer(BufferHandle handle) const noexcept {
		return handle && handle.index < buffers.size() && buffers[handle.index].generation == handle.generation &&
			buffers[handle.index].state != ResourceState::Invalid;
	}
	bool validImage(ImageHandle handle) const noexcept {
		return handle && handle.index < images.size() && images[handle.index].generation == handle.generation &&
			images[handle.index].state != ResourceState::Invalid;
	}
	bool validImageView(ImageViewHandle handle) const noexcept {
		return handle && handle.index < imageViews.size() && imageViews[handle.index].generation == handle.generation &&
			imageViews[handle.index].state != ResourceState::Invalid;
	}
	bool validSampler(SamplerHandle handle) const noexcept {
		return handle && handle.index < samplers.size() && samplers[handle.index].generation == handle.generation &&
			samplers[handle.index].state != ResourceState::Invalid;
	}
	bool validTexture(TextureHandle handle) const noexcept {
		return handle && handle.index < textureHot.size() && textureHot[handle.index].generation == handle.generation &&
			textureHot[handle.index].state != ResourceState::Invalid;
	}
	bool usableBuffer(BufferHandle handle) const noexcept {
		return validBuffer(handle) && buffers[handle.index].state != ResourceState::Retiring;
	}
	bool usableImage(ImageHandle handle) const noexcept {
		return validImage(handle) && images[handle.index].state != ResourceState::Retiring;
	}
	bool usableImageView(ImageViewHandle handle) const noexcept {
		return validImageView(handle) && imageViews[handle.index].state != ResourceState::Retiring;
	}
	bool usableSampler(SamplerHandle handle) const noexcept {
		return validSampler(handle) && samplers[handle.index].state != ResourceState::Retiring;
	}
	bool usableTexture(TextureHandle handle) const noexcept {
		return validTexture(handle) && textureHot[handle.index].state != ResourceState::Retiring &&
			(textureCold[handle.index].published || handle == fallbackTexture);
	}
	bool usableRendererBinding(RendererBindingHandle handle) const noexcept {
		return validRendererBinding(handle) &&
			   rendererBindings[handle.index].state != ResourceState::Retiring;
	}

	static void incrementReference(uint32_t& count) {
		if (count == std::numeric_limits<uint32_t>::max()) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceValidateHandle);
		++count;
	}
	bool validRendererBinding(RendererBindingHandle handle) const noexcept {
		return handle && handle.index < rendererBindings.size() &&
			   rendererBindings[handle.index].generation == handle.generation &&
			   rendererBindings[handle.index].state != ResourceState::Invalid;
	}

	void retainTexture(TextureHandle handle) {
		if (!usableTexture(handle)) storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
		incrementReference(textureCold[handle.index].referenceCount);
	}
	void retainRendererBinding(RendererBindingHandle handle) {
		if (!usableRendererBinding(handle))
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceValidateHandle);
		incrementReference(rendererBindings[handle.index].referenceCount);
	}

	void releaseRendererBindingReference(RendererBindingHandle handle, SubmissionSerial lastUse) {
		if (!validRendererBinding(handle))
			return;
		RendererBindingRecord& record = rendererBindings[handle.index];
		record.lastUse = std::max(record.lastUse, lastUse);
		if (record.referenceCount == 0) return;
		if (record.referenceCount > 1) { --record.referenceCount; return; }
		enqueueRetirement(RetirementKind::RendererBinding, handle.packed(), record.lastUse);
		record.referenceCount = 0;
		record.state = ResourceState::Retiring;
	}

	void stampUse(const UsedResource& used, SubmissionSerial serial) {
		switch (used.kind) {
		case ResourceKind::GpuBuffer: {
			const BufferHandle handle = BufferHandle::fromPacked(used.packedHandle);
			if (validBuffer(handle)) buffers[handle.index].lastUse = std::max(buffers[handle.index].lastUse, serial);
			break;
		}
		case ResourceKind::GpuImage: {
			const ImageHandle handle = ImageHandle::fromPacked(used.packedHandle);
			if (validImage(handle)) images[handle.index].lastUse = std::max(images[handle.index].lastUse, serial);
			break;
		}
		case ResourceKind::ImageView: {
			const ImageViewHandle handle = ImageViewHandle::fromPacked(used.packedHandle);
			if (validImageView(handle)) imageViews[handle.index].lastUse = std::max(imageViews[handle.index].lastUse, serial);
			break;
		}
		case ResourceKind::Sampler: {
			const SamplerHandle handle = SamplerHandle::fromPacked(used.packedHandle);
			if (validSampler(handle)) samplers[handle.index].lastUse = std::max(samplers[handle.index].lastUse, serial);
			break;
		}
		case ResourceKind::TextureView: {
			const TextureHandle handle = TextureHandle::fromPacked(used.packedHandle);
			if (validTexture(handle)) {
				TextureColdRecord& cold = textureCold[handle.index];
				cold.lastUse = std::max(cold.lastUse, serial);
				stampUse({ResourceKind::ImageView, cold.desc.imageView.packed()}, serial);
				stampUse({ResourceKind::Sampler, cold.desc.sampler.packed()}, serial);
			}
			break;
		}
		case ResourceKind::RendererBinding: {
			const RendererBindingHandle handle =
				RendererBindingHandle::fromPacked(used.packedHandle);
			if (validRendererBinding(handle)) {
				auto& binding = rendererBindings[handle.index];
				binding.lastUse = std::max(binding.lastUse, serial);
				stampUse({ResourceKind::RendererObject, binding.desc.owner.packedHandle}, serial);
			}
			break;
		}
		case ResourceKind::RendererObject: {
			const auto handle = RendererObjectHandle::fromPacked(used.packedHandle);
			if (validNativeGroup(handle)) {
				auto& group = nativeGroups[handle.index];
				group.lastUse = std::max(group.lastUse, serial);
				for (const auto dependency : group.dependencies)
					stampUse({dependency.kind, dependency.packedHandle}, serial);
			}
			break;
		}
		default: break;
		}
	}

	ResolvedTextureBinding resolve(
		WindowState& window,
		FrameState& frame,
		const FrameToken& frameToken,
		TextureHandle texture) {
		if (!fallbackTexture || fallbackBinding.nativeImageView == 0 || fallbackBinding.nativeSampler == 0) {
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceResolveTexture);
		}
		if (!usableTexture(texture)) {
			noteInvalidHandle();
			addUse(frame, ResourceKind::TextureView, fallbackTexture.packed());
			return ResolvedTextureBinding{
				.descriptorIndex = 0,
				.bindingRevision = fallbackBinding.bindingRevision,
				.state = fallbackBinding.state,
				.format = fallbackBinding.format,
				.nativeImageView = fallbackBinding.nativeImageView,
				.nativeSampler = fallbackBinding.nativeSampler,
			};
		}
		if (!textureVisibleToFrame(texture, frameToken)) {
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceResolveTexture);
		}
		if (texture == fallbackTexture) {
			addUse(frame, ResourceKind::TextureView, fallbackTexture.packed());
			return ResolvedTextureBinding{
				.descriptorIndex = 0,
				.bindingRevision = fallbackBinding.bindingRevision,
				.state = fallbackBinding.state,
				.format = fallbackBinding.format,
				.nativeImageView = fallbackBinding.nativeImageView,
				.nativeSampler = fallbackBinding.nativeSampler,
			};
		}
		if (window.bindingsByTextureIndex.size() <= texture.index) {
			window.bindingsByTextureIndex.resize(static_cast<size_t>(texture.index) + 1u);
		}

		const TextureHotRecord& hot = textureHot[texture.index];
		BindingHotRecord& binding = window.bindingsByTextureIndex[texture.index];
		const bool hit = binding.textureGeneration == texture.generation &&
			binding.textureRevision == hot.revision && binding.descriptorIndex != 0;
		if (hit) {
#if FLOWUI_CONFIG_DEV_MODE
			++telemetry.bindingCacheHits;
#endif
		} else {
#if FLOWUI_CONFIG_DEV_MODE
			++telemetry.bindingCacheMisses;
#endif
			if (binding.descriptorIndex == 0) {
				if (!window.freeDescriptorIndices.empty()) {
					binding.descriptorIndex = window.freeDescriptorIndices.back();
					window.freeDescriptorIndices.pop_back();
				} else {
					if (window.nextDescriptorIndex >= window.desc.maxTextureBindings) {
						storageError(ErrorCode::StorageCapacityExceeded, ErrorSite::ResourceResolveTexture);
					}
					binding.descriptorIndex = window.nextDescriptorIndex++;
				}
#if FLOWUI_CONFIG_DEV_MODE
				++window.liveBindings;
#endif
			}

			binding.textureGeneration = texture.generation;
			binding.textureRevision = hot.revision;
			if (window.bindingRevision == std::numeric_limits<uint32_t>::max()) {
				storageError(ErrorCode::StorageGenerationExhausted, ErrorSite::ResourceResolveTexture);
			}
			binding.bindingRevision = ++window.bindingRevision;
			binding.state = hot.state;
			binding.format = fallbackBinding.format;
			binding.nativeImageView = fallbackBinding.nativeImageView;
			binding.nativeSampler = fallbackBinding.nativeSampler;
				if (hot.state == ResourceState::Ready && hot.imageViewIndex < imageViewHot.size()) {
				const ImageViewHotRecord& view = imageViewHot[hot.imageViewIndex];
				if (view.generation == hot.imageViewGeneration) {
					binding.nativeImageView = view.nativeImageView;
					binding.format = view.format;
				}
				if (hot.samplerIndex < samplerHot.size()) {
				const SamplerHotRecord& sampler = samplerHot[hot.samplerIndex];
				if (sampler.generation == hot.samplerGeneration) binding.nativeSampler = sampler.nativeSampler;
				}
			}
		}

		addUse(frame, ResourceKind::TextureView, texture.packed());
		if (binding.nativeImageView == fallbackBinding.nativeImageView &&
			binding.nativeSampler == fallbackBinding.nativeSampler && texture != fallbackTexture) {
			addUse(frame, ResourceKind::TextureView, fallbackTexture.packed());
		}
		return ResolvedTextureBinding{
			.descriptorIndex = binding.descriptorIndex,
			.bindingRevision = binding.bindingRevision,
			.state = binding.state,
			.format = binding.format,
			.nativeImageView = binding.nativeImageView,
			.nativeSampler = binding.nativeSampler,
		};
	}

	void releaseBufferReference(BufferHandle handle, SubmissionSerial lastUse) {
		if (!validBuffer(handle)) return;
		BufferRecord& record = buffers[handle.index];
		record.lastUse = std::max(record.lastUse, lastUse);
		if (record.referenceCount == 0) return;
		if (record.referenceCount > 1) { --record.referenceCount; return; }
		enqueueRetirement(RetirementKind::Buffer, handle.packed(), record.lastUse, record.allocationBytes);
		record.referenceCount = 0;
		record.state = ResourceState::Retiring;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
		recordGpuLifetime(devSystems::memory_sources::kStorageBufferLifetimes.id, handle.packed(),
						  devSystems::MemoryOperation::GpuRetire, record.allocationBytes,
						  record.desc.window, record.lastUse);
#endif
	}

	void releaseImageReference(ImageHandle handle, SubmissionSerial lastUse) {
		if (!validImage(handle)) return;
		ImageRecord& record = images[handle.index];
		record.lastUse = std::max(record.lastUse, lastUse);
		if (record.referenceCount == 0) return;
		if (record.referenceCount > 1) { --record.referenceCount; return; }
		enqueueRetirement(RetirementKind::Image, handle.packed(), record.lastUse, record.byteSize);
		record.referenceCount = 0;
		record.state = ResourceState::Retiring;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
		recordGpuLifetime(devSystems::memory_sources::kStorageImageLifetimes.id, handle.packed(),
						  devSystems::MemoryOperation::GpuRetire, record.byteSize,
						  record.desc.window, record.lastUse);
#endif
	}

	void releaseImageViewReference(ImageViewHandle handle, SubmissionSerial lastUse) {
		if (!validImageView(handle)) return;
		ImageViewRecord& record = imageViews[handle.index];
		record.lastUse = std::max(record.lastUse, lastUse);
		if (record.referenceCount == 0) return;
		if (record.referenceCount > 1) { --record.referenceCount; return; }
		enqueueRetirement(RetirementKind::ImageView, handle.packed(), record.lastUse);
		record.referenceCount = 0;
		record.state = ResourceState::Retiring;
	}

	void releaseSamplerReference(SamplerHandle handle, SubmissionSerial lastUse) {
		if (!validSampler(handle)) return;
		SamplerRecord& record = samplers[handle.index];
		record.lastUse = std::max(record.lastUse, lastUse);
		if (record.referenceCount == 0) return;
		if (record.referenceCount > 1) { --record.referenceCount; return; }
		enqueueRetirement(RetirementKind::Sampler, handle.packed(), record.lastUse);
		record.referenceCount = 0;
		record.state = ResourceState::Retiring;
		samplerByKey.erase(record.key);
	}

	void releaseTextureReference(TextureHandle handle, SubmissionSerial lastUse) {
		if (!validTexture(handle)) return;
		TextureHotRecord& hot = textureHot[handle.index];
		TextureColdRecord& cold = textureCold[handle.index];
		cold.lastUse = std::max(cold.lastUse, lastUse);
		if (cold.referenceCount == 0) return;
		if (cold.referenceCount > 1) { --cold.referenceCount; return; }
		enqueueRetirement(RetirementKind::Texture, handle.packed(), cold.lastUse);
		cold.referenceCount = 0;
		hot.state = ResourceState::Retiring;
		for (auto& [_, window] : windows) {
			if (window->bindingsByTextureIndex.size() > handle.index) {
				const BindingHotRecord& binding = window->bindingsByTextureIndex[handle.index];
				if (binding.textureGeneration == handle.generation && binding.descriptorIndex != 0) {
#if FLOWUI_CONFIG_DEV_MODE
					++window->retiredBindings;
#endif
				}
			}
		}
	}

	void releaseUsed(const UsedResource& used, SubmissionSerial lastUse) {
		switch (used.kind) {
		case ResourceKind::GpuBuffer:
			releaseBufferReference(BufferHandle::fromPacked(used.packedHandle), lastUse);
			break;
		case ResourceKind::GpuImage:
			releaseImageReference(ImageHandle::fromPacked(used.packedHandle), lastUse);
			break;
		case ResourceKind::ImageView:
			releaseImageViewReference(ImageViewHandle::fromPacked(used.packedHandle), lastUse);
			break;
		case ResourceKind::Sampler:
			releaseSamplerReference(SamplerHandle::fromPacked(used.packedHandle), lastUse);
			break;
		case ResourceKind::TextureView:
			releaseTextureReference(TextureHandle::fromPacked(used.packedHandle), lastUse);
			break;
		case ResourceKind::RendererBinding:
			releaseRendererBindingReference(RendererBindingHandle::fromPacked(used.packedHandle),
											lastUse);
			break;
		case ResourceKind::RendererObject:
			releaseNativeGroupReference(RendererObjectHandle::fromPacked(used.packedHandle),
										lastUse);
			break;
		default:
			break;
		}
	}

	void destroyRetired(const RetirementRecord& retired, std::unique_lock<RegistryMutex>& lock) {
		const RetirementRequest& request = retired.request;
		switch (request.kind) {
		case RetirementKind::Blob: {
			const BlobHandle handle = BlobHandle::fromPacked(request.packedHandle);
			if (handle.index >= blobs.size()) break;
			BlobRecord& record = blobs[handle.index];
			if (record.generation != handle.generation) break;
			persistentPool.release(record.memory);
			record.memory = {};
			record.state = ResourceState::Invalid;
			record.generation = nextGeneration(record.generation);
			freeBlobs.push_back(handle.index);
			break;
		}
		case RetirementKind::Buffer: {
			const BufferHandle handle = BufferHandle::fromPacked(request.packedHandle);
			if (handle.index >= buffers.size()) break;
			BufferRecord& record = buffers[handle.index];
			if (record.generation != handle.generation) break;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
			const WindowId window = record.desc.window;
#endif
			auto native = std::move(record.native);
			record = BufferRecord{.generation = nextGeneration(record.generation)};
			freeBuffers.push_back(handle.index);
			lock.unlock();
			resourceOps.destroy(native);
			lock.lock();
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
			recordGpuLifetime(devSystems::memory_sources::kStorageBufferLifetimes.id, handle.packed(),
							  devSystems::MemoryOperation::GpuDestroy, retired.byteSize, window,
							  request.retireAfter);
#endif
			break;
		}
		case RetirementKind::Image: {
			const ImageHandle handle = ImageHandle::fromPacked(request.packedHandle);
			if (handle.index >= images.size()) break;
			ImageRecord& record = images[handle.index];
			if (record.generation != handle.generation) break;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
			const WindowId window = record.desc.window;
#endif
			auto native = std::move(record.native);
			record = ImageRecord{.generation = nextGeneration(record.generation)};
			freeImages.push_back(handle.index);
			lock.unlock();
			resourceOps.destroy(native);
			lock.lock();
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
			recordGpuLifetime(devSystems::memory_sources::kStorageImageLifetimes.id, handle.packed(),
							  devSystems::MemoryOperation::GpuDestroy, retired.byteSize, window,
							  request.retireAfter);
#endif
			break;
		}
		case RetirementKind::ImageView: {
			const ImageViewHandle handle = ImageViewHandle::fromPacked(request.packedHandle);
			if (handle.index >= imageViews.size()) break;
			ImageViewRecord& record = imageViews[handle.index];
			if (record.generation != handle.generation) break;
			const ImageHandle image = record.image;
			auto native = std::move(record.native);
			record = ImageViewRecord{.generation = nextGeneration(record.generation)};
			imageViewHot[handle.index] = ImageViewHotRecord{.generation = record.generation};
			freeImageViews.push_back(handle.index);
			lock.unlock();
			resourceOps.destroy(native);
			lock.lock();
			releaseImageReference(image, request.retireAfter);
			break;
		}
		case RetirementKind::Sampler: {
			const SamplerHandle handle = SamplerHandle::fromPacked(request.packedHandle);
			if (handle.index >= samplers.size()) break;
			SamplerRecord& record = samplers[handle.index];
			if (record.generation != handle.generation) break;
			auto native = std::move(record.native);
			record = SamplerRecord{.generation = nextGeneration(record.generation)};
			samplerHot[handle.index] = SamplerHotRecord{.generation = record.generation};
			freeSamplers.push_back(handle.index);
			lock.unlock();
			resourceOps.destroy(native);
			lock.lock();
			break;
		}
		case RetirementKind::Texture: {
			const TextureHandle handle = TextureHandle::fromPacked(request.packedHandle);
			if (handle.index >= textureHot.size()) break;
			TextureHotRecord& hot = textureHot[handle.index];
			if (hot.generation != handle.generation) break;
			TextureColdRecord& cold = textureCold[handle.index];
			const ImageViewHandle view = cold.desc.imageView;
			const SamplerHandle sampler = cold.desc.sampler;
			const auto sourcePublication = cold.sourcePublication;
			const auto snapshotImage = cold.snapshotImage;
			if (validImage(snapshotImage) && images[snapshotImage.index].snapshotPinCount)
				--images[snapshotImage.index].snapshotPinCount;
			hot = TextureHotRecord{.generation = nextGeneration(hot.generation)};
			cold = {};
			freeTextures.push_back(handle.index);
				releaseImageViewReference(view, request.retireAfter);
				releaseSamplerReference(sampler, request.retireAfter);
				if (sourcePublication)
					releaseTextureReference(sourcePublication, request.retireAfter);
				for (auto& [_, window] : windows) {
					if (window->bindingsByTextureIndex.size() <= handle.index)
						continue;
					BindingHotRecord& binding = window->bindingsByTextureIndex[handle.index];
					if (binding.descriptorIndex != 0) {
						window->freeDescriptorIndices.push_back(binding.descriptorIndex);
						++window->slotReturnSerial;
#if FLOWUI_CONFIG_DEV_MODE
					if (window->liveBindings > 0) --window->liveBindings;
					if (window->retiredBindings > 0) --window->retiredBindings;
#endif
				}
				binding = {};
			}
			break;
		}
		case RetirementKind::RendererBinding: {
			const auto handle = RendererBindingHandle::fromPacked(request.packedHandle);
			if (!validRendererBinding(handle))
				break;
			auto& record = rendererBindings[handle.index];
			const auto ownerHandle =
				RendererObjectHandle::fromPacked(record.desc.owner.packedHandle);
			auto& owner = nativeGroups[ownerHandle.index];
			for (const auto& dependency : record.bindingDependencies) {
				if (dependency.imageView)
					owner.dependencies.emplace_back(useOf(dependency.imageView));
				if (dependency.sampler)
					owner.dependencies.emplace_back(useOf(dependency.sampler));
			}
			record = RendererBindingRecord{.generation = nextGeneration(record.generation)};
			freeRendererBindings.emplace_back(handle.index);
			releaseNativeGroupReference(ownerHandle, request.retireAfter);
			break;
		}
		}
		gpuRetiredBytes -= std::min(gpuRetiredBytes, retired.byteSize);
#if FLOWUI_CONFIG_DEV_MODE
		if (retired.byteSize != 0u) {
			++telemetry.gpuDestroyCount;
			telemetry.cumulativeGpuDestroyedBytes += retired.byteSize;
		}
#endif
	}

	mutable RegistryMutex mutex{*this};
	BindingHotRecord fallbackBinding{};
	std::vector<std::string_view> strings{std::string_view{}};
	std::vector<ManagerRecord> managerRecords{ManagerRecord{}};
	std::vector<uint32_t> freeManagerRecords;
	std::vector<PersistentRecord> persistentRecords{PersistentRecord{}};
	std::vector<uint32_t> freePersistentRecords;

	std::vector<BlobRecord> blobs{BlobRecord{}};
	std::vector<uint32_t> freeBlobs;
	std::vector<BufferRecord> buffers = std::vector<BufferRecord>(1);
	std::vector<uint32_t> freeBuffers;
	std::vector<ImageRecord> images = std::vector<ImageRecord>(1);
	std::vector<uint32_t> freeImages;
	std::vector<ImageViewRecord> imageViews = std::vector<ImageViewRecord>(1);
	std::vector<ImageViewHotRecord> imageViewHot{ImageViewHotRecord{}};
	std::vector<uint32_t> freeImageViews;
	std::vector<SamplerRecord> samplers = std::vector<SamplerRecord>(1);
	std::vector<SamplerHotRecord> samplerHot{SamplerHotRecord{}};
	std::vector<uint32_t> freeSamplers;
	std::vector<TextureHotRecord> textureHot{TextureHotRecord{.generation = 1, .revision = 1, .state = ResourceState::Ready}};
	std::vector<TextureColdRecord> textureCold{TextureColdRecord{}};
	std::vector<uint32_t> freeTextures;
	std::vector<RendererBindingRecord> rendererBindings{RendererBindingRecord{}};
	std::vector<uint32_t> freeRendererBindings;
	std::vector<RetirementRecord> retirements;

	renderer::ActiveResourceOps& resourceOps;
	uint64_t cpuSoftBudgetBytes = 0;
	uint64_t gpuSoftBudgetBytes = 0;
	uint64_t gpuLiveBytes = 0;
	uint64_t gpuRetiredBytes = 0;
	uint64_t sharedManagerRevision = 1;

	UploadId nextUploadId = 1;
	FrameEpoch nextFrameEpoch = 1;
	uint64_t nextReadLeaseId = 1;
	uint64_t nextBufferWriteId = 1;
	uint64_t nextBindingPlanId = 1;
	uint64_t nextNativeGroupOrdinal = 1;
	SubmissionSerial nextSubmissionSerial = 1;
	SubmissionSerial completedWatermark = 0;
	const uint64_t domainIdentity = acquireStorageDomainIdentity();
	size_t reservedRetirementCapacity = 0;
	bool submissionAdmissionStopped = false;
	mutable uint64_t memorySnapshotSequence = 0u;
	mutable uint64_t memorySnapshotSignature = 0u;
	mutable uint64_t resourceMetadataPeakBytes = 0u;
	TextureHandle fallbackTexture{};
	uint32_t recordFailureCountdown = 0;
	bool initialized = false;
	bool terminated = false;
};

void FlowStorageSystem::Impl::RegistryMutex::lock() {
	native_.lock();
	owner_.joinAcceptedAdmissions();
}
bool FlowStorageSystem::Impl::RegistryMutex::try_lock() {
	if (!native_.try_lock())
		return false;
	owner_.joinAcceptedAdmissions();
	return true;
}
void FlowStorageSystem::Impl::RegistryMutex::unlock() noexcept {
	native_.unlock();
}

FlowStorageSystem::FlowStorageSystem(renderer::ActiveResourceOps& resourceOps)
	: impl_(std::make_unique<Impl>(resourceOps)) {}

FlowStorageSystem::~FlowStorageSystem() noexcept {
	shutdown();
}

bool FlowStorageSystem::usesResourceOps(
	const renderer::ActiveResourceOps& operations) const noexcept {
	return &impl_->resourceOps == &operations;
}

uint64_t FlowStorageSystem::storageDomainIdentity() const noexcept {
	return impl_->domainIdentity;
}
bool FlowStorageSystem::matchesNativeGroupDomain(ResourceUse resource) const noexcept {
	return resource.kind == ResourceKind::RendererObject &&
		   resource.storageDomainIdentity == impl_->domainIdentity &&
		   resource.graphicsDomainIdentity == graphicsDomainIdentity() &&
		   resource.deviceEpoch == graphicsDeviceEpoch();
}
bool FlowStorageSystem::nativeGroupRegistrationAlive(ResourceUse resource) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	return matchesNativeGroupDomain(resource) &&
		   impl_->validNativeGroup(RendererObjectHandle::fromPacked(resource.packedHandle));
}
Result<WindowId> FlowStorageSystem::nativeGroupWindow(ResourceUse resource) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	const auto handle = RendererObjectHandle::fromPacked(resource.packedHandle);
	if (!matchesNativeGroupDomain(resource) || !impl_->validNativeGroup(handle))
		return unexpectedError(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle));
	return impl_->nativeGroups[handle.index].window;
}
uint64_t FlowStorageSystem::graphicsDomainIdentity() const noexcept {
	return impl_->resourceOps.domainIdentity();
}
uint64_t FlowStorageSystem::graphicsDeviceEpoch() const noexcept {
	return impl_->resourceOps.deviceEpoch();
}

void FlowStorageSystem::initialize(const StorageConfig& config) {
	std::scoped_lock lock(impl_->mutex);
	if (impl_->initialized) storageError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::StorageInitialize);
	if (impl_->terminated) storageError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::StorageInitialize);
	if (!impl_->resourceOps.ready()) {
		storageError(ErrorCode::ObjectNotInitialized, ErrorSite::StorageInitialize);
	}
	if (config.framesInFlight == 0 || config.framesInFlight > maximumRendererFramesInFlight)
		storageError(ErrorCode::StorageConfigurationInvalid, ErrorSite::StorageInitialize);
	if (config.growthFactor <= 1.0f) storageError(ErrorCode::StorageConfigurationInvalid, ErrorSite::StorageInitialize);
	if (config.cpuSoftBudgetBytes == 0 || config.gpuSoftBudgetBytes == 0) {
		storageError(ErrorCode::StorageConfigurationInvalid, ErrorSite::StorageInitialize);
	}
	if (config.defaultBufferWriteMode != BufferWriteMode::DirectMapped &&
		config.defaultBufferWriteMode != BufferWriteMode::HostScratchThenCopy) {
		storageError(ErrorCode::StorageConfigurationInvalid, ErrorSite::StorageInitialize);
	}

	impl_->config = config;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 4
	impl_->persistentPool.bindAllocationObserver(impl_->config.devMemoryObserver,
		devSystems::memory_sources::kStoragePersistentAllocationLifetimes.id);
	impl_->stringPool.bindAllocationObserver(impl_->config.devMemoryObserver,
		devSystems::memory_sources::kStorageStringAllocationLifetimes.id);
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	impl_->capacity_demand.bind(config.memory_demand_control);
#endif
	impl_->config.expectedWorkerCount = std::max(1u, config.expectedWorkerCount);
	const ::FlowUi::detail::MemoryDemandControl* demand_control = nullptr;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	demand_control = config.memory_demand_control;
#endif
	impl_->persistentPool.initialize(checkedSize(config.initialPersistentCpuBytes),
									 config.growthFactor, config.allowPersistentGrowth,
									 config.initial_capacities, demand_control);
	impl_->stringPool.initialize(checkedSize(config.initialStringBytes), config.growthFactor,
								 config.allowPersistentGrowth, config.initial_capacities,
								 demand_control);
	impl_->blobs.reserve(static_cast<size_t>(config.expectedBlobs) + 1u);
	impl_->buffers.reserve(static_cast<size_t>(config.expectedBuffers) + 1u);
	impl_->images.reserve(static_cast<size_t>(config.expectedImages) + 1u);
	impl_->imageViews.reserve(static_cast<size_t>(config.expectedImageViews) + 1u);
	impl_->imageViewHot.reserve(static_cast<size_t>(config.expectedImageViews) + 1u);
	impl_->samplers.reserve(static_cast<size_t>(config.expectedSamplers) + 1u);
	impl_->samplerHot.reserve(static_cast<size_t>(config.expectedSamplers) + 1u);
	impl_->textureHot.reserve(static_cast<size_t>(config.expectedTextureViews) + 1u);
	impl_->textureCold.reserve(static_cast<size_t>(config.expectedTextureViews) + 1u);
	impl_->rendererBindings.reserve(static_cast<size_t>(config.expectedRendererObjects) + 1u);
	impl_->managerRecords.reserve(static_cast<size_t>(config.expectedManagerRecords) + 1u);
	impl_->managerRecordByKey.reserve(config.expectedManagerRecords);
	impl_->persistentRecords.reserve(static_cast<size_t>(config.expectedPersistentRecords) + 1u);
	impl_->retirements.reserve(static_cast<size_t>(config.expectedBlobs) + config.expectedBuffers +
							   config.expectedImages + config.expectedImageViews +
							   config.expectedSamplers + config.expectedTextureViews +
							   static_cast<size_t>(config.expectedRendererObjects) * 2u);
	impl_->nativeGroups.reserve(static_cast<size_t>(config.expectedRendererObjects) + 1);
	impl_->freeNativeGroups.reserve(config.expectedRendererObjects);
	impl_->windows.reserve(config.expectedWindows);
	impl_->registeredWindowIds.reserve(config.expectedWindows);

	::FlowUi::detail::reserve_initial_capacity(
		impl_->strings,
		config.initial_capacities.get(FlowUi::detail::InitialCapacityTarget::storage_strings) + 1u);
	::FlowUi::detail::reserve_initial_capacity(
		impl_->stringIds,
		config.initial_capacities.get(FlowUi::detail::InitialCapacityTarget::storage_string_ids));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->textureByKey, config.initial_capacities.get(
								 FlowUi::detail::InitialCapacityTarget::storage_texture_lookup));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->samplerByKey, config.initial_capacities.get(
								 FlowUi::detail::InitialCapacityTarget::storage_sampler_lookup));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->uploadStates, config.initial_capacities.get(
								 FlowUi::detail::InitialCapacityTarget::storage_upload_states));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->submissions,
		config.initial_capacities.get(
			FlowUi::detail::InitialCapacityTarget::storage_completed_submissions));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->diagnosticMarks,
		config.initial_capacities.get(FlowUi::detail::InitialCapacityTarget::storage_diagnostics));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->retirements,
		config.initial_capacities.get(FlowUi::detail::InitialCapacityTarget::storage_retirements));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->freeBlobs,
		config.initial_capacities.get(FlowUi::detail::InitialCapacityTarget::storage_blobs));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->freeBuffers,
		config.initial_capacities.get(FlowUi::detail::InitialCapacityTarget::storage_buffers));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->freeImages,
		config.initial_capacities.get(FlowUi::detail::InitialCapacityTarget::storage_images));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->freeImageViews,
		config.initial_capacities.get(FlowUi::detail::InitialCapacityTarget::storage_image_views));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->freeSamplers,
		config.initial_capacities.get(FlowUi::detail::InitialCapacityTarget::storage_samplers));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->freeTextures,
		config.initial_capacities.get(FlowUi::detail::InitialCapacityTarget::storage_textures));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->freeRendererBindings,
		config.initial_capacities.get(
			FlowUi::detail::InitialCapacityTarget::storage_renderer_objects));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->freeManagerRecords,
		config.initial_capacities.get(
			FlowUi::detail::InitialCapacityTarget::storage_manager_records));
	::FlowUi::detail::reserve_initial_capacity(
		impl_->freePersistentRecords,
		config.initial_capacities.get(
			FlowUi::detail::InitialCapacityTarget::storage_persistent_records));

	impl_->cpuSoftBudgetBytes = config.cpuSoftBudgetBytes;
	impl_->gpuSoftBudgetBytes = config.gpuSoftBudgetBytes;
#if FLOWUI_CONFIG_DEV_MODE
	impl_->telemetry.cpuSoftBudgetBytes = config.cpuSoftBudgetBytes;
	impl_->telemetry.gpuSoftBudgetBytes = config.gpuSoftBudgetBytes;
#endif
	impl_->initialized = true;
	impl_->admissionRegistryOpen.store(true, std::memory_order_release);
}

StepResult<FlowStorageSystem::mayDeferTerminalQuiescence>
FlowStorageSystem::quiesceForTerminalRelease() noexcept try {
	const auto step = []<bool deferred = mayDeferTerminalQuiescence>(
						  RuntimeStep outcome) noexcept -> StepResult<deferred> {
		if constexpr (deferred)
			return outcome;
		else
			return {};
	};
	std::unique_lock lock(impl_->mutex, std::defer_lock);
	if constexpr (mayDeferTerminalQuiescence) {
		if (!lock.try_lock())
			return step(RuntimeStep::Pending);
	} else {
		lock.lock();
	}
	if (impl_->terminalDisposalInProgress)
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageShutdown));
	if (impl_->terminated)
		return step(RuntimeStep::Ready);
	impl_->terminalAdmissionStopped = true;
	impl_->submissionAdmissionStopped = true;
	const auto writesIdle = [this] {
		if (impl_->uploadFlushActive)
			return false;
		for (const auto& [windowId, window] : impl_->windows)
			for (const auto& frame : window->frames)
				if (frame->activeBufferCommits != 0)
					return false;
		return true;
	};
	if constexpr (mayDeferTerminalQuiescence) {
		if (!writesIdle())
			return step(RuntimeStep::Pending);
	} else {
		impl_->bufferCommitCondition.wait(lock, writesIdle);
	}
	for (;;) {
		const uint32_t publishers =
			impl_->activeAdmissionPublications.load(std::memory_order_acquire);
		if (publishers != 0) {
			if constexpr (mayDeferTerminalQuiescence)
				return step(RuntimeStep::Pending);
			// Publication cannot take the registry lock. Atomic waiting avoids a missed
			// notification between a condition predicate and its unlocked publication.
			lock.unlock();
			impl_->activeAdmissionPublications.wait(publishers, std::memory_order_acquire);
			lock.lock();
			continue;
		}
		impl_->joinAcceptedAdmissions();
		if (impl_->terminalCpuBorrowerCount() != 0)
			return unexpectedError(
				makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageShutdown));
		// A publisher can consume a Reserved cell while this scan runs. Once both
		// counts are zero, closed admission prevents another legitimate publisher.
		if (impl_->activeAdmissionPublications.load(std::memory_order_acquire) == 0)
			break;
		if constexpr (mayDeferTerminalQuiescence)
			return step(RuntimeStep::Pending);
	}
	impl_->admissionRegistryOpen.store(false, std::memory_order_release);
	impl_->terminalQuiescent = true;
	return step(RuntimeStep::Ready);
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::StorageShutdown));
}

bool FlowStorageSystem::terminalReleaseQuiescent() const noexcept {
	std::scoped_lock lock(impl_->mutex);
	return impl_->terminalQuiescent || impl_->terminated;
}

bool FlowStorageSystem::terminalDisposalComplete() const noexcept {
	std::scoped_lock lock(impl_->mutex);
	return impl_->terminated && !impl_->terminalDisposalInProgress;
}

uint32_t FlowStorageSystem::terminalCpuBorrowerCount() const noexcept {
	std::scoped_lock lock(impl_->mutex);
	return impl_->terminalCpuBorrowerCount();
}

Status
FlowStorageSystem::beginTerminalDisposal(const renderer::TerminalDisposalAccess& access) noexcept {
	if (const auto valid = access.validateFor(storageDomainIdentity(), graphicsDomainIdentity(),
											  graphicsDeviceEpoch());
		!valid)
		return valid;
	std::scoped_lock lock(impl_->mutex);
	if (impl_->terminalDisposalInProgress)
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageShutdown));
	if (impl_->terminated)
		return {};
	if (!impl_->terminalQuiescent || impl_->terminalCpuBorrowerCount() != 0)
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageShutdown));
	impl_->terminalAccess = access;
	return {};
}

Status FlowStorageSystem::shutdown(const renderer::TerminalDisposalAccess& access) noexcept {
	if (const auto authorized = beginTerminalDisposal(access); !authorized)
		return authorized;
	shutdownAuthorized();
	return {};
}

void FlowStorageSystem::shutdown() noexcept {
	if (!impl_)
		return;
	{
		std::scoped_lock lock(impl_->mutex);
		if (impl_->terminalDisposalInProgress)
			::FlowUi::detail::terminateForFatalError(
				makeError(ErrorCode::InternalInvariantBroken, ErrorSite::StorageShutdown));
		if (impl_->terminated)
			return;
		if (!impl_->terminalDisposalAllowed() &&
			(impl_->hasNativeOwners() || impl_->terminalCpuBorrowerCount() != 0 ||
			 impl_->uploadFlushActive || impl_->hasActiveFrames() ||
			 impl_->activeAdmissionPublications.load(std::memory_order_acquire) != 0))
			::FlowUi::detail::terminateForFatalError(
				makeError(ErrorCode::InternalInvariantBroken, ErrorSite::StorageShutdown));
	}
	if (const auto quiesced = quiesceForTerminalRelease(); !quiesced)
		::FlowUi::detail::terminateForFatalError(quiesced.error());
	else if (isPending(quiesced))
		::FlowUi::detail::terminateForFatalError(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::StorageShutdown));
	shutdownAuthorized();
}

void FlowStorageSystem::shutdownAuthorized() noexcept {
	std::unique_lock lock(impl_->mutex);
	if (impl_->terminated)
		return;
	impl_->terminalDisposalInProgress = true;
	impl_->admissionRegistryOpen.store(false, std::memory_order_release);
	for (auto& [_, window] : impl_->windows) {
		for (auto& frame : window->frames) {
			Impl::invalidateLease(*frame);
			Impl::invalidateArena(*frame);
		}
	}
	impl_->destroyAllPersistentRecords();
	impl_->destroyAllManagerRecords();
	// Terminal teardown detaches all selected payload owners before native callbacks run.
	// Graphics roots still belong to the renderer and outlive every detached cleanup owner.
	impl_->initialized = false;
	impl_->terminated = true;
	auto nativeGroups = std::move(impl_->nativeGroups);
	std::sort(nativeGroups.begin(), nativeGroups.end(),
			  [](const auto& first, const auto& second) noexcept {
				  return first.adoptionOrdinal > second.adoptionOrdinal;
			  });
	auto quarantinedUploads = std::move(impl_->quarantinedUploads);
	auto pendingTransferJobs = std::move(impl_->pendingTransferJobs);
#if FLOWUI_CONFIG_DEV_MODE
	for (const auto& job : pendingTransferJobs)
		if (job->terminallyResolved && job->allocation.allocatedBytes) {
			++impl_->telemetry.gpuDestroyCount;
			impl_->telemetry.cumulativeGpuDestroyedBytes += job->allocation.allocatedBytes;
		}
#endif
	impl_->independentJobs.clear();
	auto descriptorBundles = std::move(impl_->rendererBindings);
	auto imageViews = std::move(impl_->imageViews);
	auto samplers = std::move(impl_->samplers);
	auto buffers = std::move(impl_->buffers);
	auto images = std::move(impl_->images);
	lock.unlock();
	for (auto& group : nativeGroups) {
		if (group.memory && group.destroy) {
			group.destroy(group.memory.data);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
			impl_->recordNativeGroupLifetime(group, devSystems::MemoryOperation::GpuDestroy);
#endif
		}
	}
	quarantinedUploads.clear();
	pendingTransferJobs.clear();
	for (auto& view : imageViews)
		impl_->resourceOps.destroy(view.native);
	for (auto& sampler : samplers)
		impl_->resourceOps.destroy(sampler.native);
	for (std::size_t index = 0; index < buffers.size(); ++index) {
		auto& buffer = buffers[index];
		impl_->resourceOps.destroy(buffer.native);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
		if (buffer.state != ResourceState::Invalid) {
			const BufferHandle handle{static_cast<uint32_t>(index), buffer.generation};
			impl_->recordGpuLifetime(devSystems::memory_sources::kStorageBufferLifetimes.id,
									 handle.packed(), devSystems::MemoryOperation::GpuDestroy,
									 buffer.allocationBytes, buffer.desc.window, buffer.lastUse);
		}
#endif
	}
	for (std::size_t index = 0; index < images.size(); ++index) {
		auto& image = images[index];
		impl_->resourceOps.destroy(image.native);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
		if (image.state != ResourceState::Invalid) {
			const ImageHandle handle{static_cast<uint32_t>(index), image.generation};
			impl_->recordGpuLifetime(devSystems::memory_sources::kStorageImageLifetimes.id,
									 handle.packed(), devSystems::MemoryOperation::GpuDestroy,
									 image.byteSize, image.desc.window, image.lastUse);
		}
#endif
	}
	const auto resetRegistry = [](auto& records) noexcept {
		records.clear();
		// Every initialized registry has its invalid sentinel and retains that capacity.
		records.emplace_back();
	};
	resetRegistry(descriptorBundles);
	resetRegistry(imageViews);
	resetRegistry(samplers);
	resetRegistry(buffers);
	resetRegistry(images);
	lock.lock();
	for (auto& group : nativeGroups)
		if (group.memory)
			releasePersistent(group.memory);
	resetRegistry(nativeGroups);
	impl_->nativeGroups = std::move(nativeGroups);
	impl_->quarantinedUploads = std::move(quarantinedUploads);
	impl_->rendererBindings = std::move(descriptorBundles);
	impl_->imageViews = std::move(imageViews);
	impl_->samplers = std::move(samplers);
	impl_->buffers = std::move(buffers);
	impl_->images = std::move(images);
	impl_->freeNativeGroups.clear();
	impl_->uploads.clear();
	FLOWUI_MEMORY_DEMAND_RECORD(impl_->capacity_demand,
								FlowUi::detail::InitialCapacityTarget::storage_upload_states,
								impl_->uploadStates.size());
	impl_->uploadStates.clear();
	FLOWUI_MEMORY_DEMAND_RECORD(impl_->capacity_demand,
								FlowUi::detail::InitialCapacityTarget::storage_retirements,
								impl_->retirements.size());
	impl_->retirements.clear();
	impl_->windows.clear();
	impl_->registeredWindowIds.clear();
	FLOWUI_MEMORY_DEMAND_RECORD(impl_->capacity_demand,
								FlowUi::detail::InitialCapacityTarget::storage_texture_lookup,
								impl_->textureByKey.size());
	impl_->textureByKey.clear();
	FLOWUI_MEMORY_DEMAND_RECORD(impl_->capacity_demand,
								FlowUi::detail::InitialCapacityTarget::storage_sampler_lookup,
								impl_->samplerByKey.size());
	impl_->samplerByKey.clear();
	impl_->persistentPool.clear();
	impl_->stringPool.clear();
	impl_->strings.assign(1u, std::string_view{});
	FLOWUI_MEMORY_DEMAND_RECORD(impl_->capacity_demand,
								FlowUi::detail::InitialCapacityTarget::storage_string_ids,
								impl_->stringIds.size());
	impl_->stringIds.clear();
	FLOWUI_MEMORY_DEMAND_RECORD(impl_->capacity_demand,
								FlowUi::detail::InitialCapacityTarget::storage_diagnostics,
								impl_->diagnosticMarks.size());
	impl_->diagnosticMarks.clear();
	impl_->managerRecordByKey.clear();
	impl_->managerRecords.assign(1u, Impl::ManagerRecord{});
	impl_->freeManagerRecords.clear();
	impl_->persistentRecords.assign(1u, Impl::PersistentRecord{});
	impl_->freePersistentRecords.clear();
	impl_->sharedManagerRevision = 1;
	impl_->recordFailureCountdown = 0;
	impl_->blobs.assign(1u, Impl::BlobRecord{});
	impl_->freeBlobs.clear();
	impl_->buffers.clear();
	impl_->buffers.resize(1u);
	impl_->freeBuffers.clear();
	impl_->images.clear();
	impl_->images.resize(1u);
	impl_->freeImages.clear();
	impl_->imageViews.clear();
	impl_->imageViews.resize(1u);
	impl_->imageViewHot.assign(1u, ImageViewHotRecord{});
	impl_->freeImageViews.clear();
	impl_->samplers.clear();
	impl_->samplers.resize(1u);
	impl_->samplerHot.assign(1u, SamplerHotRecord{});
	impl_->freeSamplers.clear();
	impl_->textureHot.assign(1u, TextureHotRecord{.generation = 1, .revision = 1, .state = ResourceState::Ready});
	impl_->textureCold.assign(1u, Impl::TextureColdRecord{});
	impl_->freeTextures.clear();
	impl_->fallbackTexture = {};
	impl_->fallbackBinding = {};
	impl_->rendererBindings.assign(1u, Impl::RendererBindingRecord{});
	impl_->freeRendererBindings.clear();
	FLOWUI_MEMORY_DEMAND_RECORD(
		impl_->capacity_demand,
		FlowUi::detail::InitialCapacityTarget::storage_completed_submissions,
		impl_->submissions.size());
	impl_->submissions.clear();
	impl_->freeAdmissionCells.clear(); // One-shot cell backing survives until Impl destruction.
	impl_->acceptancePending.store(false, std::memory_order_relaxed);
	impl_->admissionProtocolFailed.store(false, std::memory_order_relaxed);
	impl_->gpuLiveBytes = 0;
	impl_->gpuRetiredBytes = 0;
	impl_->nextUploadId = 1;
	impl_->nextFrameEpoch = 1;
	impl_->nextReadLeaseId = 1;
	impl_->nextBufferWriteId = 1;
	impl_->nextSubmissionSerial = 1;
	impl_->completedWatermark = 0;
	impl_->reservedRetirementCapacity = 0;
	impl_->submissionAdmissionStopped = false;
#if FLOWUI_CONFIG_DEV_MODE
	impl_->telemetry = {};
	impl_->memorySnapshotSequence = 0u;
	impl_->memorySnapshotSignature = 0u;
	impl_->resourceMetadataPeakBytes = 0u;
#endif
	impl_->initialized = false;
	impl_->terminated = true;
	impl_->terminalAccess.reset();
	impl_->terminalDisposalInProgress = false;
}

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
const ::FlowUi::detail::MemoryDemandControl*
FlowStorageSystem::memory_demand_control() const noexcept {
	return impl_->config.memory_demand_control;
}
#endif
uint64_t FlowStorageSystem::initial_memory_capacity(
	FlowUi::detail::InitialCapacityTarget target) const noexcept {
	return impl_->config.initial_capacities.get(target);
}

uint32_t FlowStorageSystem::interfaceVersion() const noexcept {
	return interfaceVersionValue;
}
uint64_t FlowStorageSystem::capabilities() const noexcept {
	return supportedCapabilities;
}

void FlowStorageSystem::registerWindow(WindowId id, const WindowStorageDesc& desc) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	if (id == 0) storageError(ErrorCode::InvalidWindowId, ErrorSite::StorageRegisterWindow);
	if (desc.framesInFlight == 0 || desc.framesInFlight > maximumRendererFramesInFlight)
		storageError(ErrorCode::StorageConfigurationInvalid, ErrorSite::StorageRegisterWindow);
	if (impl_->registeredWindowIds.contains(id)) {
		storageError(ErrorCode::InvalidWindowId, ErrorSite::StorageRegisterWindow);
	}

	auto window = std::make_unique<Impl::WindowState>();
	window->id = id;
	window->desc = desc;
	window->desc.workerCount = std::max(1u, desc.workerCount);
	window->desc.maxTextureBindings = std::max(1u, desc.maxTextureBindings);
	if (desc.initialTextureBindings > window->desc.maxTextureBindings) {
		storageError(ErrorCode::StorageConfigurationInvalid, ErrorSite::StorageRegisterWindow);
	}
	window->bindingsByTextureIndex.reserve(std::max({
		static_cast<size_t>(desc.initialTextureBindings),
		impl_->textureHot.size(),
		checkedSize(static_cast<uint64_t>(impl_->config.expectedTextureViews) + 1u),
	}));
	window->bindingsByTextureIndex.resize(impl_->textureHot.size());
	if (!window->bindingsByTextureIndex.empty() && impl_->fallbackTexture) {
		window->bindingsByTextureIndex[0] = impl_->fallbackBinding;
		if (window->bindingsByTextureIndex.size() <= impl_->fallbackTexture.index) {
			window->bindingsByTextureIndex.resize(static_cast<size_t>(impl_->fallbackTexture.index) + 1u);
		}
		window->bindingsByTextureIndex[impl_->fallbackTexture.index] = impl_->fallbackBinding;
	}
	const ::FlowUi::detail::MemoryDemandControl* demand_control = nullptr;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	demand_control = impl_->config.memory_demand_control;
#endif
	const size_t accountingSlotCount =
		checkedSize(checkedMultiply(window->desc.framesInFlight, 2u));
	window->frames.reserve(accountingSlotCount);
	const auto expectedSlots = [](uint32_t expected) {
		return checkedSize(static_cast<uint64_t>(expected) + 1u);
	};
	for (size_t slot = 0; slot < accountingSlotCount; ++slot) {
		auto frame = std::make_unique<Impl::FrameState>();
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
		frame->capacity_demand.bind(impl_->config.memory_demand_control);
#endif
		frame->transient.initialize(checkedSize(desc.transientBytesPerFrame),
									impl_->config.growthFactor, impl_->config.allowTransientGrowth,
									impl_->config.initial_capacities, demand_control);
		frame->decode.initialize(checkedSize(impl_->config.initialDecodeScratchBytes),
								 impl_->config.growthFactor, impl_->config.allowTransientGrowth,
								 impl_->config.initial_capacities, demand_control);
		frame->upload.initialize(checkedSize(impl_->config.initialUploadStagingBytes),
								 impl_->config.growthFactor, impl_->config.allowTransientGrowth,
								 impl_->config.initial_capacities, demand_control);
		frame->workers.reserve(window->desc.workerCount);
		frame->pendingBufferWrites.reserve(
			initial_memory_capacity(FlowUi::detail::InitialCapacityTarget::frame_pending_writes));
		frame->used.reserve(std::max<size_t>(
			std::max<uint64_t>(64u,
							   initial_memory_capacity(
								   FlowUi::detail::InitialCapacityTarget::frame_used_resources)),
			expectedSlots(impl_->config.expectedBindingsPerWindow) + 8u));
		frame->usedBufferEpochs.resize(expectedSlots(impl_->config.expectedBuffers));
		frame->usedImageEpochs.resize(expectedSlots(impl_->config.expectedImages));
		frame->usedImageViewEpochs.resize(expectedSlots(impl_->config.expectedImageViews));
		frame->usedSamplerEpochs.resize(expectedSlots(impl_->config.expectedSamplers));
		frame->usedTextureEpochs.resize(expectedSlots(impl_->config.expectedTextureViews));
		frame->usedBindingDestinationEpochs.resize(
			expectedSlots(impl_->config.expectedRendererObjects));
		frame->bindingPlans.reserve(2);
		frame->bindingPlans.emplace_back();
		frame->bindingPlans.front().appliedBindingRevisions.reserve(
			window->desc.maxTextureBindings);
		frame->bindingPlans.front().preparedBindingBatches.reserve(window->desc.maxTextureBindings);
		frame->bindingPlans.front().preparedBindingDependencies.reserve(
			window->desc.maxTextureBindings);
		for (uint32_t worker = 0; worker < window->desc.workerCount; ++worker) {
			auto arena = std::make_unique<LinearArena>();
			arena->initialize(checkedSize(desc.transientBytesPerWorker), impl_->config.growthFactor,
							  impl_->config.allowTransientGrowth, impl_->config.initial_capacities,
							  demand_control);
			frame->workers.push_back(std::move(arena));
		}
		window->frames.push_back(std::move(frame));
	}
	auto [registered, inserted] = impl_->windows.emplace(id, std::move(window));
	if (!inserted) storageError(ErrorCode::WindowRegistryCollision, ErrorSite::StorageRegisterWindow);
	try {
		if (!impl_->registeredWindowIds.insert(id).second) {
			storageError(ErrorCode::WindowRegistryCollision, ErrorSite::StorageRegisterWindow);
		}
	} catch (...) {
		impl_->windows.erase(registered);
		throw;
	}
#if FLOWUI_CONFIG_DEV_MODE
	impl_->telemetry.windowCount = static_cast<uint32_t>(impl_->windows.size());
#endif
}

void FlowStorageSystem::unregisterWindow(WindowId id, SubmissionSerial lastUse) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	auto it = impl_->windows.find(id);
	if (it == impl_->windows.end()) return;
	SubmissionSerial highestOutstanding = 0;
	for (const auto& frame : it->second->frames) {
		if (frame->active) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageUnregisterWindow);
		highestOutstanding = std::max(highestOutstanding, frame->inFlightSerial);
	}
	if (lastUse < highestOutstanding) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageUnregisterWindow);
	}
	lastUse = std::max(lastUse, highestOutstanding);
	if (it->second->activeBindingDestination) {
		impl_->releaseRendererBindingReference(it->second->activeBindingDestination, lastUse);
		it->second->activeBindingDestination = {};
	}
	if (highestOutstanding == 0 && lastUse <= impl_->completedWatermark) {
		impl_->windows.erase(it);
	} else {
		it->second->closing = true;
		it->second->retireAfter = lastUse;
	}
#if FLOWUI_CONFIG_DEV_MODE
	impl_->telemetry.windowCount = static_cast<uint32_t>(impl_->windows.size());
#endif
}

FrameToken FlowStorageSystem::beginFrame(WindowId id, const FrameStorageDesc& desc) {
	return beginScopedFrame(id, desc, FrameScope::WindowFrame);
}
FrameToken FlowStorageSystem::beginJob(WindowId owner, const FrameStorageDesc& desc) {
	return beginScopedFrame(owner, desc, FrameScope::OffscreenJob);
}
FrameToken FlowStorageSystem::beginScopedFrame(WindowId id, const FrameStorageDesc& desc,
											   FrameScope scope) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	Impl::WindowState& window = impl_->requireWindow(id);
	Impl::FrameState& frame = *window.frames[Impl::accountingSlot(window, desc.frameSlot, scope)];
	if (impl_->submissionAdmissionStopped || frame.reservedSerial != 0) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageBeginFrame);
	}
	if (frame.active) storageError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::StorageBeginFrame);
	if (frame.inFlightSerial != 0) {
		storageError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::StorageBeginFrame);
	}
#if FLOWUI_CONFIG_DEV_MODE
	auto arenaValidation = std::make_shared<ArenaLeaseState>();
#endif
	frame.transient.reset();
	frame.decode.reset();
	frame.upload.reset();
	for (const auto& worker : frame.workers) worker->reset();
	FLOWUI_MEMORY_DEMAND_RECORD(frame.capacity_demand,
								FlowUi::detail::InitialCapacityTarget::frame_used_resources,
								frame.used.size());
	frame.used.clear();
	FLOWUI_MEMORY_DEMAND_RECORD(frame.capacity_demand,
								FlowUi::detail::InitialCapacityTarget::frame_pending_writes,
								frame.pendingBufferWrites.size());
	frame.pendingBufferWrites.clear();
	Impl::invalidateLease(frame);
	Impl::invalidateArena(frame);
	frame.frameNumber = desc.frameNumber;
	if (impl_->nextFrameEpoch == 0 || impl_->nextFrameEpoch == std::numeric_limits<FrameEpoch>::max()) {
		storageError(ErrorCode::StorageGenerationExhausted, ErrorSite::StorageBeginFrame);
	}
	frame.epoch = impl_->nextFrameEpoch++;
	// Keep batch identities distinct across reuse of this frame slot: its
	// preparedBindingBatches markers persist alongside the applied revisions.
	frame.active = true;
	frame.sealed = false;
#if FLOWUI_CONFIG_DEV_MODE
	frame.arenaValidation = std::move(arenaValidation);
#endif
	return FrameToken{
		.window = id,
		.frameSlot = desc.frameSlot,
		.frameNumber = desc.frameNumber,
		.epoch = frame.epoch,
		.managerSharedRevision = impl_->sharedManagerRevision,
		.managerWindowRevision = window.managerRevision,
		.domainIdentity = impl_->domainIdentity,
		.scope = scope,
	};
}

FrameReadLease FlowStorageSystem::sealFrame(const FrameToken& frame) {
	if (frame.scope != FrameScope::WindowFrame)
		storageError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::StorageSealFrame);
	return sealScopedFrame(frame);
}
FrameReadLease FlowStorageSystem::sealJob(const FrameToken& job) {
	if (job.scope != FrameScope::OffscreenJob)
		storageError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::StorageSealFrame);
	return sealScopedFrame(job);
}
FrameReadLease FlowStorageSystem::sealScopedFrame(const FrameToken& frame) {
	std::scoped_lock lock(impl_->mutex);
	Impl::FrameState& state = impl_->requireFrame(frame, false);
	if (!state.pendingBufferWrites.empty()) storageError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::StorageSealFrame);
	impl_->releasePreparedBindingDependencies(state);
	const Impl::WindowState& window = impl_->requireWindow(frame.window);
	if (frame.scope == FrameScope::WindowFrame && window.activeBindingDestination) {
		impl_->addUse(state, ResourceKind::RendererBinding,
					  window.activeBindingDestination.packed());
	}
	for (const auto used : state.used)
		impl_->requireTransferAcceptance(used);
	if (impl_->nextReadLeaseId == 0 || impl_->nextReadLeaseId == std::numeric_limits<uint64_t>::max()) {
		storageError(ErrorCode::StorageGenerationExhausted, ErrorSite::StorageSealFrame);
	}
#if FLOWUI_CONFIG_DEV_MODE
	auto leaseValidation = std::make_shared<ReadLeaseState>();
#endif
	Impl::invalidateArena(state);
	state.sealed = true;
	state.leaseId = impl_->nextReadLeaseId++;
	FrameReadLease lease{.frame = frame, .leaseId = state.leaseId};
	lease.frame.managerSharedRevision = impl_->sharedManagerRevision;
	lease.frame.managerWindowRevision = window.managerRevision;
#if FLOWUI_CONFIG_DEV_MODE
	state.leaseValidation = std::move(leaseValidation);
	lease.validation = state.leaseValidation;
#endif
	return lease;
}

void FlowStorageSystem::cancelFrame(const FrameToken& frame) noexcept {
	try {
		std::unique_lock lock(impl_->mutex);
		Impl::FrameState& state = impl_->requireFrame(frame);
		if (state.reservedSerial != 0)
			return;
		impl_->releasePreparedBindingDependencies(state);
		impl_->bufferCommitCondition.wait(lock, [&state] { return state.activeBufferCommits == 0; });
		const size_t pendingReleases = state.pendingBufferWrites.size() + state.used.size();
		impl_->reserveRetirements(pendingReleases);
		for (const Impl::PendingBufferWrite& write : state.pendingBufferWrites) {
			impl_->releaseBufferReference(write.buffer, 0);
		}
		state.pendingBufferWrites.clear();
		for (const UsedResource& used : state.used) impl_->releaseUsed(used, 0);
		state.used.clear();
		Impl::invalidateLease(state);
		Impl::invalidateArena(state);
		state.active = false;
		state.sealed = false;
	} catch (...) {
	}
}

MemoryBlock FlowStorageSystem::allocatePersistent(
	size_t bytes, size_t alignment, MemoryClass memoryClass, StringId debugName) {
	return allocatePersistent(bytes, alignment,
		AllocationTag{memoryClass, ResourceKind::Invalid, 0, InvalidFrameSlot, debugName});
}

MemoryBlock FlowStorageSystem::allocatePersistent(
	size_t bytes, size_t alignment, const AllocationTag& tag) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	if (static_cast<uint8_t>(tag.memoryClass) >= static_cast<uint8_t>(MemoryClass::Count)) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceAllocatePersistent);
	}
	if (tag.memoryClass == MemoryClass::FrameTransient || tag.memoryClass == MemoryClass::WorkerTransient ||
		tag.memoryClass == MemoryClass::DecodeTransient || tag.memoryClass == MemoryClass::UploadStaging) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceAllocatePersistent);
	}
	if (tag.memoryClass == MemoryClass::WindowPersistent) {
		if (tag.window == 0 || !impl_->windows.contains(tag.window)) {
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceAllocatePersistent);
		}
	}
	impl_->requireCpuBudget(bytes);
	PersistentPool& pool = tag.memoryClass == MemoryClass::StringPool ? impl_->stringPool : impl_->persistentPool;
	return pool.allocate(bytes, alignment, tag);
}

void FlowStorageSystem::releasePersistent(MemoryBlock block) noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (block.tag.memoryClass == MemoryClass::StringPool) impl_->stringPool.release(block);
	else impl_->persistentPool.release(block);
}

ArenaView FlowStorageSystem::frameArena(const FrameToken& frame, MemoryClass memoryClass) {
	std::scoped_lock lock(impl_->mutex);
	Impl::FrameState& state = impl_->requireFrame(frame, false);
	LinearArena* arena = nullptr;
	if (memoryClass == MemoryClass::FrameTransient) arena = &state.transient;
	else if (memoryClass == MemoryClass::DecodeTransient) arena = &state.decode;
	else if (memoryClass == MemoryClass::UploadStaging) arena = &state.upload;
	else storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageBeginFrame);
	ArenaView view{.context = arena, .allocateFunction = &LinearArena::arenaAllocate, .epoch = frame.epoch};
#if FLOWUI_CONFIG_DEV_MODE
	view.validation = state.arenaValidation;
#endif
	return view;
}

ArenaView FlowStorageSystem::workerArena(const FrameToken& frame, uint32_t workerIndex) {
	std::scoped_lock lock(impl_->mutex);
	Impl::FrameState& state = impl_->requireFrame(frame, false);
	if (workerIndex >= state.workers.size()) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageBeginFrame);
	ArenaView view{
		.context = state.workers[workerIndex].get(),
		.allocateFunction = &LinearArena::arenaAllocate,
		.epoch = frame.epoch,
	};
#if FLOWUI_CONFIG_DEV_MODE
	view.validation = state.arenaValidation;
#endif
	return view;
}

BufferWriteView FlowStorageSystem::beginBufferWrite(
	const FrameToken& frame,
	BufferHandle buffer,
	uint64_t destinationOffset,
	uint64_t bytes,
	BufferWriteMode mode) {
	std::scoped_lock lock(impl_->mutex);
	Impl::FrameState& state = impl_->requireFrame(frame, false);
	if (!impl_->usableBuffer(buffer)) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
	if (bytes == 0) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
	Impl::BufferRecord& record = impl_->buffers[buffer.index];
	if (record.desc.access != AccessMode::CpuWrite && record.desc.access != AccessMode::CpuAndGpuWrite) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
	}
	if (!Impl::visibleToFrame(
		record.desc.sharing, record.desc.window, record.desc.frameSlot, frame)) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
	}
	if (destinationOffset > record.size || bytes > record.size - destinationOffset) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
	}
	for (const auto& [_, window] : impl_->windows) {
		for (const auto& frameState : window->frames) {
			for (const Impl::PendingBufferWrite& active : frameState->pendingBufferWrites) {
				if (active.buffer != buffer) continue;
				const uint64_t activeEnd = active.destinationOffset + active.capacity;
				const uint64_t requestedEnd = destinationOffset + bytes;
				if (destinationOffset < activeEnd && active.destinationOffset < requestedEnd) {
					storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
				}
			}
		}
	}
	if (mode == BufferWriteMode::Default) {
		mode = impl_->config.defaultBufferWriteMode;
		if (impl_->resourceOps.mappedBytes(record.native).empty())
			mode = BufferWriteMode::HostScratchThenCopy;
	}
	if (mode == BufferWriteMode::Default) mode = BufferWriteMode::DirectMapped;

	std::byte* writeData = nullptr;
	if (mode == BufferWriteMode::DirectMapped) {
		if (impl_->resourceOps.mappedBytes(record.native).empty())
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
		writeData = impl_->resourceOps.mappedBytes(record.native).data() + destinationOffset;
	} else if (mode == BufferWriteMode::HostScratchThenCopy) {
		if (bytes > std::numeric_limits<size_t>::max()) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
		writeData = static_cast<std::byte*>(state.upload.allocate(
			static_cast<size_t>(bytes), alignof(std::max_align_t)));
	} else {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
	}
	if (!writeData) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);

	if (impl_->nextBufferWriteId == 0 || impl_->nextBufferWriteId == std::numeric_limits<uint64_t>::max()) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
	}
	const uint64_t writeId = impl_->nextBufferWriteId++;
	impl_->retainBuffer(buffer);
	try {
		state.pendingBufferWrites.push_back(Impl::PendingBufferWrite{
			.id = writeId,
			.buffer = buffer,
			.data = writeData,
			.destinationOffset = destinationOffset,
			.capacity = bytes,
			.mode = mode,
		});
	} catch (...) {
		impl_->buffers[buffer.index].referenceCount--;
		throw;
	}

	return BufferWriteView{
		.buffer = buffer,
		.data = writeData,
		.destinationOffset = destinationOffset,
		.capacity = bytes,
		.epoch = frame.epoch,
		.writeId = writeId,
		.mode = mode,
	};
}

void FlowStorageSystem::commitBufferWrite(
	const FrameToken& frame,
	const BufferWriteView& write,
	uint64_t bytesWritten) {
	commitBufferWriteInternal(frame, write, bytesWritten, nullptr);
}

void FlowStorageSystem::commitBufferWriteInternal(
	const FrameToken& frame,
	const BufferWriteView& write,
	uint64_t bytesWritten,
	const std::byte* sourceData) {
	std::unique_lock lock(impl_->mutex);
	Impl::FrameState& state = impl_->requireFrame(frame, false, true);
	if (!write || write.epoch != frame.epoch) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
	auto pendingIt = std::find_if(
		state.pendingBufferWrites.begin(), state.pendingBufferWrites.end(),
		[&](const Impl::PendingBufferWrite& pending) { return pending.id == write.writeId; });
	if (pendingIt == state.pendingBufferWrites.end()) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
	const Impl::PendingBufferWrite pending = *pendingIt;
	if (pending.buffer != write.buffer || pending.data != write.data || pending.capacity != write.capacity ||
		pending.destinationOffset != write.destinationOffset || pending.mode != write.mode) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
	}
	if (pending.committing) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
	if (bytesWritten > pending.capacity) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
	if (!impl_->validBuffer(pending.buffer)) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);

	Impl::BufferRecord& record = impl_->buffers[pending.buffer.index];
	// Retain the typed write borrow across unlock; its backing cannot relocate with the table.
	const auto nativeWriteView = impl_->resourceOps.nativeView(record.native);
	const auto mappedWriteBytes = impl_->resourceOps.mappedBytes(record.native);
	void* destination =
		mappedWriteBytes.empty() ? nullptr : mappedWriteBytes.data() + pending.destinationOffset;
	impl_->retainBuffer(pending.buffer);
	pendingIt->committing = true;
	++state.activeBufferCommits;
	struct ExistingCommitScope {
		const void* previous = activeBufferCommitRegistry;
		explicit ExistingCommitScope(const void* registry) noexcept {
			activeBufferCommitRegistry = registry;
		}
		~ExistingCommitScope() noexcept { activeBufferCommitRegistry = previous; }
	} existingCommitScope{impl_.get()};
	lock.unlock();
	try {
		if (bytesWritten > 0 && sourceData != nullptr) {
			std::memcpy(pending.data, sourceData, static_cast<size_t>(bytesWritten));
		}
		if (bytesWritten > 0 && mappedWriteBytes.empty()) {
			const auto source = createBlob(
				std::span<const std::byte>(pending.data, static_cast<size_t>(bytesWritten)), 0);
			try {
				const auto upload = enqueueUpload(
					UploadRequest{.byteCount = bytesWritten,
								  .destinationBufferOffset = pending.destinationOffset,
								  .source = source,
								  .destinationBuffer = pending.buffer,
								  .destination = UploadDestination::Buffer,
								  .releaseSourceWhenComplete = true});
				if (!upload)
					storageError(ErrorCode::StoragePublicationFailed,
								 ErrorSite::ResourceWriteBuffer);
			} catch (...) {
				releaseBlob(source);
				throw;
			}
		} else if (bytesWritten > 0) {
			if (pending.mode == BufferWriteMode::HostScratchThenCopy)
				std::memcpy(destination, pending.data, static_cast<size_t>(bytesWritten));
			const auto status = impl_->resourceOps.flushWrite(
				nativeWriteView, pending.destinationOffset, bytesWritten);
			if (!status)
				throw FlowUiException(status.error());
		}
	} catch (...) {
		lock.lock();
		auto currentWrite = std::find_if(
			state.pendingBufferWrites.begin(), state.pendingBufferWrites.end(),
			[&](const Impl::PendingBufferWrite& candidate) { return candidate.id == pending.id; });
		if (currentWrite != state.pendingBufferWrites.end()) currentWrite->committing = false;
		--state.activeBufferCommits;
		impl_->bufferCommitCondition.notify_all();
		impl_->releaseBufferReference(pending.buffer, 0);
		throw;
	}
	lock.lock();
	auto currentWrite = std::find_if(
		state.pendingBufferWrites.begin(), state.pendingBufferWrites.end(),
		[&](const Impl::PendingBufferWrite& candidate) { return candidate.id == pending.id; });
	if (currentWrite == state.pendingBufferWrites.end()) {
		--state.activeBufferCommits;
		impl_->bufferCommitCondition.notify_all();
		impl_->releaseBufferReference(pending.buffer, 0);
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer);
	}
	try {
		impl_->addUse(state, ResourceKind::GpuBuffer, pending.buffer.packed());
	} catch (...) {
		currentWrite->committing = false;
		--state.activeBufferCommits;
		impl_->bufferCommitCondition.notify_all();
		impl_->releaseBufferReference(pending.buffer, 0);
		throw;
	}
	state.pendingBufferWrites.erase(currentWrite);
	impl_->releaseBufferReference(pending.buffer, 0);
	impl_->releaseBufferReference(pending.buffer, 0);
	--state.activeBufferCommits;
	impl_->bufferCommitCondition.notify_all();
}

void FlowStorageSystem::writeBuffer(
	const FrameToken& frame,
	BufferHandle buffer,
	uint64_t destinationOffset,
	std::span<const std::byte> bytes) {
	if (bytes.empty()) return;
	BufferWriteView write =
		beginBufferWrite(frame, buffer, destinationOffset, bytes.size(), BufferWriteMode::Default);
	commitBufferWriteInternal(frame, write, bytes.size(), bytes.data());
}

StringId FlowStorageSystem::intern(std::string_view value) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	if (value.empty()) return 0;
	if (const auto it = impl_->stringIds.find(value); it != impl_->stringIds.end()) return it->second;
	if (value.size() == std::numeric_limits<size_t>::max()) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceInternKey);
	if (impl_->strings.size() >= std::numeric_limits<StringId>::max()) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceInternKey);
	impl_->requireCpuBudget(value.size() + 1u);
	MemoryBlock block = impl_->stringPool.allocate(
		value.size() + 1u, alignof(char), AllocationTag{MemoryClass::StringPool, ResourceKind::Invalid, 0, InvalidFrameSlot, 0});
	auto* chars = static_cast<char*>(block.data);
	std::memcpy(chars, value.data(), value.size());
	chars[value.size()] = '\0';
	const std::string_view stable(chars, value.size());
	const StringId id = static_cast<StringId>(impl_->strings.size());
	try {
		impl_->strings.push_back(stable);
		try {
			impl_->stringIds.emplace(stable, id);
		} catch (...) {
			impl_->strings.pop_back();
			throw;
		}
	} catch (...) {
		impl_->stringPool.release(block);
		throw;
	}
	return id;
}

std::string_view FlowStorageSystem::string(StringId id) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	return id < impl_->strings.size() ? impl_->strings[id] : std::string_view{};
}

bool FlowStorageSystem::markDiagnosticOnce(ResourceKey key, uint32_t diagnosticCode) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	try {
		return impl_->diagnosticMarks.emplace(Impl::DiagnosticKey{key, diagnosticCode}).second;
	} catch (...) {
		// Deduplication is best effort; a diagnostic allocation cannot replace a valid fallback.
		return true;
	}
}

void FlowStorageSystem::clearDiagnosticMark(ResourceKey key, uint32_t diagnosticCode) {
	std::scoped_lock lock(impl_->mutex);
	impl_->diagnosticMarks.erase(Impl::DiagnosticKey{key, diagnosticCode});
}

ManagerRecordHandle FlowStorageSystem::createManagerRecord(const ManagerRecordDesc& desc) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	if (desc.key.name == 0) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceCreateManagerRecord);
	if (desc.bytes == 0 || desc.construct == nullptr || desc.destroy == nullptr) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceCreateManagerRecord);
	}
	if (desc.kind == ResourceKind::Invalid || desc.kind == ResourceKind::Count) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceCreateManagerRecord);
	}
	(void)alignUp(0, desc.alignment);
	if (desc.key.window == 0) impl_->requireSharedMutationPhase();
	else (void)impl_->requireWindow(desc.key.window);
	if (impl_->managerRecordByKey.contains(desc.key)) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceCreateManagerRecord);
	}

	impl_->recordCheckpoint();
	const uint32_t index = Impl::acquireIndex(impl_->managerRecords, impl_->freeManagerRecords);
	Impl::ManagerRecord& record = impl_->managerRecords[index];
	const uint32_t generation = record.generation == 0 ? 1u : record.generation;
	MemoryBlock memory{};
	bool constructed = false;
	bool published = false;
	try {
		impl_->recordCheckpoint();
		impl_->requireCpuBudget(desc.bytes);
		memory = impl_->persistentPool.allocate(desc.bytes, desc.alignment,
			AllocationTag{
				.memoryClass = desc.key.window == 0 ? MemoryClass::ResourceMetadata : MemoryClass::WindowPersistent,
				.resourceKind = desc.kind,
				.window = desc.key.window,
				.frameSlot = InvalidFrameSlot,
				.debugName = desc.debugName,
			});
		impl_->recordCheckpoint();
		desc.construct(memory.data, desc.userData);
		constructed = true;
		impl_->recordCheckpoint();
		record = Impl::ManagerRecord{
			.memory = memory,
			.key = desc.key,
			.destroy = desc.destroy,
			.generation = generation,
			.state = ResourceState::Ready,
			.kind = desc.kind,};
		const ManagerRecordHandle handle{index, generation};
		impl_->managerRecordByKey.emplace(desc.key, handle);
		published = true;
		impl_->incrementManagerRevision(desc.key.window);
		return handle;
	} catch (...) {
		if (published) impl_->managerRecordByKey.erase(desc.key);
		if (constructed) desc.destroy(memory.data);
		if (memory) impl_->persistentPool.release(memory);
		record = Impl::ManagerRecord{.generation = generation};
		impl_->freeManagerRecords.push_back(index);
		throw;
	}
}

ManagerRecordHandle FlowStorageSystem::findManagerRecord(
	ResourceKey key, ResourceKind kind) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	const auto it = impl_->managerRecordByKey.find(key);
	if (it == impl_->managerRecordByKey.end() || !impl_->usableManagerRecord(it->second, kind)) return {};
	return it->second;
}

void* FlowStorageSystem::managerRecordData(ManagerRecordHandle handle, ResourceKind kind) noexcept {
	std::scoped_lock lock(impl_->mutex);
	return impl_->usableManagerRecord(handle, kind)
		? impl_->managerRecords[handle.index].memory.data
		: nullptr;
}

const void* FlowStorageSystem::managerRecordData(ManagerRecordHandle handle,
												 ResourceKind kind) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	return impl_->usableManagerRecord(handle, kind)
		? impl_->managerRecords[handle.index].memory.data
		: nullptr;
}

bool FlowStorageSystem::removeManagerRecord(ResourceKey key, ResourceKind kind) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	const auto it = impl_->managerRecordByKey.find(key);
	if (it == impl_->managerRecordByKey.end() || !impl_->usableManagerRecord(it->second, kind)) return false;
	impl_->recordCheckpoint(ErrorSite::ResourceRemoveManagerRecord);
	if (key.window == 0) impl_->requireSharedMutationPhase();
	else (void)impl_->requireWindow(key.window);
	impl_->incrementManagerRevision(key.window);
	const uint32_t index = it->second.index;
	impl_->managerRecordByKey.erase(it);
	impl_->destroyManagerRecord(index);
	return true;
}

void FlowStorageSystem::releaseWindowManagerRecords(WindowId window) noexcept {
	if (window == 0) return;
	try {
		std::scoped_lock lock(impl_->mutex);
		for (auto it = impl_->managerRecordByKey.begin(); it != impl_->managerRecordByKey.end();) {
			if (it->first.window != window) {
				++it;
				continue;
			}
			const uint32_t index = it->second.index;
			it = impl_->managerRecordByKey.erase(it);
			impl_->destroyManagerRecord(index);
		}
	} catch (...) {
	}
}

PersistentRecordHandle FlowStorageSystem::createPersistentRecord(
	const PersistentRecordDesc& desc) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	if (desc.kind != ResourceKind::UiElementState &&
		desc.kind != ResourceKind::UiElementResources &&
		desc.kind != ResourceKind::AppActionBinding) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceCreatePersistentRecord);
	}
	if (desc.construct == nullptr || desc.destroy == nullptr) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceCreatePersistentRecord);
	}
	if (desc.kind == ResourceKind::UiElementState) {
		if (desc.window == InvalidWindowId) {
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceCreatePersistentRecord);
		}
		(void)impl_->requireWindow(desc.window);
	} else {
		if (desc.window != InvalidWindowId) {
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceCreatePersistentRecord);
		}
		impl_->requireSharedMutationPhase();
	}

	const AlignedRecordLayout layout = makeAlignedRecordLayout(
		desc.headerBytes,
		desc.headerAlignment,
		desc.payloadBytes,
		desc.payloadAlignment);

	impl_->recordCheckpoint();
	const uint32_t index = Impl::acquireIndex(
		impl_->persistentRecords, impl_->freePersistentRecords);
	Impl::PersistentRecord& record = impl_->persistentRecords[index];
	const uint32_t generation = record.generation == 0 ? 1u : record.generation;
	MemoryBlock memory{};
	bool constructed = false;
	try {
		impl_->recordCheckpoint();
		impl_->requireCpuBudget(layout.allocationBytes);
		memory = impl_->persistentPool.allocate(
			layout.allocationBytes,
			layout.allocationAlignment,
			AllocationTag{
				.memoryClass = desc.window == InvalidWindowId
					? MemoryClass::ResourceMetadata
					: MemoryClass::WindowPersistent,
				.resourceKind = desc.kind,
				.window = desc.window,
				.frameSlot = InvalidFrameSlot,
				.debugName = desc.debugName,
			});
		impl_->recordCheckpoint();
		desc.construct(memory.data, layout.payload(memory.data), desc.userData);
		constructed = true;
		impl_->recordCheckpoint();
		record = Impl::PersistentRecord{
			.generation = generation,
			.state = ResourceState::Ready,
			.kind = desc.kind,
			.window = desc.window,
			.memory = memory,
			.headerBytes = layout.headerBytes,
			.payloadOffset = layout.payloadOffset,
			.payloadBytes = layout.payloadBytes,
			.payloadAlignment = layout.payloadAlignment,
			.destroy = desc.destroy,
		};
		return PersistentRecordHandle{index, generation};
	} catch (...) {
		if (constructed) {
			desc.destroy(memory.data, layout.payload(memory.data));
		}
		if (memory) impl_->persistentPool.release(memory);
		record = Impl::PersistentRecord{.generation = generation};
		impl_->freePersistentRecords.push_back(index);
		throw;
	}
}

PersistentRecordView FlowStorageSystem::persistentRecord(
	PersistentRecordHandle handle, ResourceKind kind) noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->usablePersistentRecord(handle, kind)) return {};
	Impl::PersistentRecord& record = impl_->persistentRecords[handle.index];
	return PersistentRecordView{
		.header = record.memory.data,
		.payload = static_cast<std::byte*>(record.memory.data) + record.payloadOffset,
		.headerBytes = record.headerBytes,
		.payloadBytes = record.payloadBytes,
		.payloadAlignment = record.payloadAlignment,
		.kind = record.kind,
		.window = record.window,
	};
}

ConstPersistentRecordView FlowStorageSystem::persistentRecord(
	PersistentRecordHandle handle, ResourceKind kind) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->usablePersistentRecord(handle, kind)) return {};
	const Impl::PersistentRecord& record = impl_->persistentRecords[handle.index];
	return ConstPersistentRecordView{
		.header = record.memory.data,
		.payload = static_cast<const std::byte*>(record.memory.data) + record.payloadOffset,
		.headerBytes = record.headerBytes,
		.payloadBytes = record.payloadBytes,
		.payloadAlignment = record.payloadAlignment,
		.kind = record.kind,
		.window = record.window,
	};
}

bool FlowStorageSystem::removePersistentRecord(
	PersistentRecordHandle handle, ResourceKind kind) noexcept {
	try {
		std::scoped_lock lock(impl_->mutex);
		if (!impl_->usablePersistentRecord(handle, kind)) return false;
		impl_->destroyPersistentRecord(handle.index);
		return true;
	} catch (...) {
		return false;
	}
}

void FlowStorageSystem::releaseWindowPersistentRecords(WindowId window) noexcept {
	if (window == InvalidWindowId) return;
	try {
		std::scoped_lock lock(impl_->mutex);
		for (uint32_t index = 1; index < impl_->persistentRecords.size(); ++index) {
			if (impl_->persistentRecords[index].window == window) {
				impl_->destroyPersistentRecord(index);
			}
		}
	} catch (...) {
	}
}

void FlowStorageSystem::noteManagerMutation(WindowId window) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	if (window == 0) impl_->requireSharedMutationPhase();
	impl_->incrementManagerRevision(window);
}

ManagerFrameView FlowStorageSystem::managerFrameView(const FrameToken& frame) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (frame.domainIdentity != impl_->domainIdentity)
		return {};
	const auto windowIt = impl_->windows.find(frame.window);
	if (windowIt == impl_->windows.end() ||
		frame.frameSlot >= windowIt->second->desc.framesInFlight ||
		(frame.scope != FrameScope::WindowFrame && frame.scope != FrameScope::OffscreenJob))
		return {};
	const Impl::FrameState& state =
		*windowIt->second
			 ->frames[Impl::accountingSlot(*windowIt->second, frame.frameSlot, frame.scope)];
	if (!state.active || state.epoch != frame.epoch) return {};
	return ManagerFrameView{
		.sharedRevision = frame.managerSharedRevision,
		.windowRevision = frame.managerWindowRevision,
		.window = frame.window,
		.epoch = frame.epoch,
	};
}

uint64_t FlowStorageSystem::managerSharedRevision() const noexcept {
	std::scoped_lock lock(impl_->mutex);
	return impl_->sharedManagerRevision;
}

uint64_t FlowStorageSystem::managerWindowRevision(WindowId window) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	const auto it = impl_->windows.find(window);
	return it == impl_->windows.end() ? 0 : it->second->managerRevision;
}

void FlowStorageSystem::setRecordFailureCountdown(uint32_t checkpoints) noexcept {
	std::scoped_lock lock(impl_->mutex);
	impl_->recordFailureCountdown = checkpoints;
}

BlobHandle FlowStorageSystem::createBlob(std::span<const std::byte> bytes, StringId debugName) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	impl_->requireCpuBudget(bytes.size());
	const uint32_t index = Impl::acquireIndex(impl_->blobs, impl_->freeBlobs);
	Impl::BlobRecord& record = impl_->blobs[index];
	const uint32_t generation = record.generation == 0 ? 1u : record.generation;
	MemoryBlock memory{};
	try {
		memory = impl_->persistentPool.allocate(bytes.size(), alignof(std::max_align_t),
			AllocationTag{MemoryClass::Persistent, ResourceKind::CpuBlob, 0, InvalidFrameSlot, debugName});
	} catch (...) {
		impl_->freeBlobs.push_back(index);
		throw;
	}
	record.generation = generation;
	record.state = ResourceState::Ready;
	record.referenceCount = 1;
#if FLOWUI_CONFIG_DEV_MODE
	record.debugName = debugName;
#else
	(void)debugName;
#endif
	record.memory = memory;
	if (!bytes.empty()) std::memcpy(record.memory.data, bytes.data(), bytes.size());
	return BlobHandle{index, record.generation};
}

std::span<const std::byte> FlowStorageSystem::readBlob(BlobHandle handle) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->validBlob(handle)) return {};
	const Impl::BlobRecord& record = impl_->blobs[handle.index];
	return {static_cast<const std::byte*>(record.memory.data), record.memory.size};
}

void FlowStorageSystem::releaseBlob(BlobHandle handle, SubmissionSerial lastUse) {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->validBlob(handle)) return;
	Impl::BlobRecord& record = impl_->blobs[handle.index];
	record.lastUse = std::max(record.lastUse, lastUse);
	if (record.referenceCount == 0) return;
	if (record.referenceCount > 1) {
		--record.referenceCount;
		return;
	}
	impl_->enqueueRetirement(RetirementKind::Blob, handle.packed(), record.lastUse);
	record.referenceCount = 0;
	record.state = ResourceState::Retiring;
}

BufferHandle FlowStorageSystem::createBuffer(const BufferDesc& desc) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	if (desc.size == 0 || desc.usage == BufferUsage::None)
		storageError(ErrorCode::ResourceCreationFailed, ErrorSite::ResourceCreateBuffer);
	impl_->validateSharingAttribution(desc.sharing, desc.window, desc.frameSlot, "buffer");
	if (desc.persistentlyMapped && desc.access != AccessMode::CpuWrite && desc.access != AccessMode::CpuAndGpuWrite) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceCreateBuffer);
	}
	if (desc.size > impl_->gpuSoftBudgetBytes ||
		impl_->gpuLiveBytes + impl_->gpuRetiredBytes > impl_->gpuSoftBudgetBytes - desc.size)
		storageError(ErrorCode::StorageBudgetExceeded, ErrorSite::ResourceCreateBuffer);

	const uint32_t index = Impl::acquireIndex(impl_->buffers, impl_->freeBuffers);
	Impl::BufferRecord& record = impl_->buffers[index];
	record.generation = record.generation == 0 ? 1u : record.generation;
	record.desc = desc;
	record.size = desc.size;
	record.referenceCount = 1;
	record.state = ResourceState::Queued;

	auto candidate = impl_->resourceOps.createBuffer(desc);
	if (!candidate) {
		record.state = ResourceState::Invalid;
		impl_->freeBuffers.push_back(index);
		throw FlowUiException(candidate.error());
	}
	record.native = std::move(*candidate);
	const auto allocationFacts = impl_->resourceOps.allocationFacts(record.native);
	record.allocationBytes = allocationFacts.allocatedBytes;
	record.memoryTypeIndex = allocationFacts.memoryTypeIndex;
	if (record.allocationBytes > impl_->gpuSoftBudgetBytes ||
		impl_->gpuLiveBytes + impl_->gpuRetiredBytes > impl_->gpuSoftBudgetBytes - record.allocationBytes) {
		impl_->resourceOps.destroy(record.native);
		record = Impl::BufferRecord{.generation = record.generation};
		impl_->freeBuffers.push_back(index);
		storageError(ErrorCode::StorageBudgetExceeded, ErrorSite::ResourceCreateBuffer);
	}
	record.state = ResourceState::Ready;
	impl_->gpuLiveBytes += record.allocationBytes;
#if FLOWUI_CONFIG_DEV_MODE
	++impl_->telemetry.gpuCreateCount;
	impl_->telemetry.cumulativeGpuCreatedBytes += record.allocationBytes;
#endif
	impl_->updateGpuPeak();
	const BufferHandle handle{index, record.generation};
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
	impl_->recordGpuLifetime(devSystems::memory_sources::kStorageBufferLifetimes.id, handle.packed(),
							 devSystems::MemoryOperation::GpuCreate, record.allocationBytes,
							 record.desc.window, record.lastUse);
#endif
	return handle;
}

ImageHandle FlowStorageSystem::createImage(const ImageDesc& desc) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	if (desc.width == 0 || desc.height == 0 || desc.depth == 0 || desc.layers == 0 ||
		desc.mipLevels == 0 || desc.format == PixelFormat::Undefined ||
		desc.usage == ImageUsage::None)
		storageError(ErrorCode::ResourceCreationFailed, ErrorSite::ResourceCreateImage);
	const uint64_t estimatedBytes = estimateImageBytes(desc);
	impl_->validateSharingAttribution(desc.sharing, desc.window, desc.frameSlot, "image");
	if (estimatedBytes > impl_->gpuSoftBudgetBytes ||
		impl_->gpuLiveBytes + impl_->gpuRetiredBytes > impl_->gpuSoftBudgetBytes - estimatedBytes)
		storageError(ErrorCode::StorageBudgetExceeded, ErrorSite::ResourceCreateImage);

	const uint32_t index = Impl::acquireIndex(impl_->images, impl_->freeImages);
	Impl::ImageRecord& record = impl_->images[index];
	record.generation = record.generation == 0 ? 1u : record.generation;
	record.desc = desc;
	record.referenceCount = 1;
	record.requestedBytes = estimatedBytes;
	record.byteSize = estimatedBytes;
	record.state = ResourceState::Queued;

	auto candidate = impl_->resourceOps.createImage(desc);
	if (!candidate) {
		record.state = ResourceState::Invalid;
		impl_->freeImages.push_back(index);
		throw FlowUiException(candidate.error());
	}
	record.native = std::move(*candidate);
	const auto allocationFacts = impl_->resourceOps.allocationFacts(record.native);
	record.byteSize = allocationFacts.allocatedBytes;
	record.memoryTypeIndex = allocationFacts.memoryTypeIndex;
	const bool rendererProduced = hasFlag(desc.usage, ImageUsage::ColorAttachment) ||
								  hasFlag(desc.usage, ImageUsage::DepthAttachment) ||
								  desc.access == AccessMode::GpuWrite ||
								  desc.access == AccessMode::CpuAndGpuWrite;
	record.state = hasFlag(desc.usage, ImageUsage::TransferDestination) && !rendererProduced
					   ? ResourceState::Queued
					   : ResourceState::Ready;
	if (record.byteSize > impl_->gpuSoftBudgetBytes ||
		impl_->gpuLiveBytes + impl_->gpuRetiredBytes >
			impl_->gpuSoftBudgetBytes - record.byteSize) {
		impl_->resourceOps.destroy(record.native);
		record = Impl::ImageRecord{.generation = record.generation};
		impl_->freeImages.push_back(index);
		storageError(ErrorCode::StorageBudgetExceeded, ErrorSite::ResourceCreateImage);
	}
	impl_->gpuLiveBytes += record.byteSize;
#if FLOWUI_CONFIG_DEV_MODE
	++impl_->telemetry.gpuCreateCount;
	impl_->telemetry.cumulativeGpuCreatedBytes += record.byteSize;
#endif
	impl_->updateGpuPeak();
	const ImageHandle handle{index, record.generation};
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
	impl_->recordGpuLifetime(devSystems::memory_sources::kStorageImageLifetimes.id, handle.packed(),
							 devSystems::MemoryOperation::GpuCreate, record.byteSize,
							 record.desc.window, record.lastUse);
#endif
	return handle;
}

ImageViewHandle FlowStorageSystem::createImageView(ImageHandle image, const ImageViewDesc& desc) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	impl_->requireSharedMutationPhase();
	if (!impl_->usableImage(image)) storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceCreateImageView);
	Impl::ImageRecord& imageRecord = impl_->images[image.index];
	if (desc.mipLevelCount == 0 || desc.arrayLayerCount == 0 ||
		desc.baseMipLevel > imageRecord.desc.mipLevels ||
		desc.mipLevelCount > imageRecord.desc.mipLevels - desc.baseMipLevel ||
		desc.baseArrayLayer > imageRecord.desc.layers ||
		desc.arrayLayerCount > imageRecord.desc.layers - desc.baseArrayLayer) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceCreateImageView);
	}

	const uint32_t index = impl_->acquireImageViewIndex();
	Impl::ImageViewRecord& record = impl_->imageViews[index];
	record.generation = record.generation == 0 ? 1u : record.generation;
	record.image = image;
	record.desc = desc;
	record.referenceCount = 1;
	record.state = ResourceState::Queued;
	try {
		impl_->retainImage(image);
	} catch (...) {
		record = Impl::ImageViewRecord{.generation = record.generation};
		impl_->imageViewHot[index] = ImageViewHotRecord{.generation = record.generation};
		impl_->freeImageViews.push_back(index);
		throw;
	}

	auto candidate = impl_->resourceOps.createImageView(imageRecord.native, imageRecord.desc, desc);
	if (!candidate) {
		impl_->releaseImageReference(image, 0);
		record = Impl::ImageViewRecord{.generation = record.generation};
		impl_->imageViewHot[index] = ImageViewHotRecord{.generation = record.generation};
		impl_->freeImageViews.push_back(index);
		throw FlowUiException(candidate.error());
	}
	record.native = std::move(*candidate);

	record.state = ResourceState::Ready;
	impl_->imageViewHot[index] = ImageViewHotRecord{
		.generation = record.generation,
		.imageIndex = image.index,
		.imageGeneration = image.generation,
		.format = desc.format == PixelFormat::Undefined ? impl_->images[image.index].desc.format
														: desc.format,
		.nativeImageView = impl_->resourceOps.nativeView(record.native),
	};
	return ImageViewHandle{index, record.generation};
}

SamplerHandle FlowStorageSystem::acquireSampler(const SamplerDesc& desc) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	impl_->requireSharedMutationPhase();
	const SamplerKey key = makeSamplerKey(desc);
	if (const auto found = impl_->samplerByKey.find(key); found != impl_->samplerByKey.end() && impl_->validSampler(found->second)) {
		impl_->retainSampler(found->second);
		return found->second;
	}

	const uint32_t index = impl_->acquireSamplerIndex();
	Impl::SamplerRecord& record = impl_->samplers[index];
	record.generation = record.generation == 0 ? 1u : record.generation;
	record.desc = desc;
	record.key = key;
	record.referenceCount = 1;
	record.state = ResourceState::Queued;

	auto candidate = impl_->resourceOps.createSampler(desc);
	if (!candidate) {
		record = Impl::SamplerRecord{.generation = record.generation};
		impl_->samplerHot[index] = SamplerHotRecord{.generation = record.generation};
		impl_->freeSamplers.push_back(index);
		throw FlowUiException(candidate.error());
	}
	record.native = std::move(*candidate);

	record.state = ResourceState::Ready;
	const SamplerHandle handle{index, record.generation};
	try {
		impl_->samplerByKey.emplace(key, handle);
	} catch (...) {
		impl_->resourceOps.destroy(record.native);
		record = Impl::SamplerRecord{.generation = record.generation};
		impl_->samplerHot[index] = SamplerHotRecord{.generation = record.generation};
		impl_->freeSamplers.push_back(index);
		throw;
	}
	impl_->samplerHot[index] =
		SamplerHotRecord{record.generation, 0, impl_->resourceOps.nativeView(record.native)};
	return handle;
}

void FlowStorageSystem::releaseBuffer(BufferHandle handle, SubmissionSerial lastUse) {
	std::scoped_lock lock(impl_->mutex);
	impl_->releaseBufferReference(handle, lastUse);
}

void FlowStorageSystem::releaseImage(ImageHandle handle, SubmissionSerial lastUse) {
	std::scoped_lock lock(impl_->mutex);
	impl_->releaseImageReference(handle, lastUse);
}

void FlowStorageSystem::releaseImageView(ImageViewHandle handle, SubmissionSerial lastUse) {
	std::scoped_lock lock(impl_->mutex);
	impl_->releaseImageViewReference(handle, lastUse);
}

void FlowStorageSystem::releaseSampler(SamplerHandle handle, SubmissionSerial lastUse) {
	std::scoped_lock lock(impl_->mutex);
	impl_->releaseSamplerReference(handle, lastUse);
}

TextureHandle FlowStorageSystem::publishTexture(ResourceKey key, const TextureViewDesc& desc, bool* inserted) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	impl_->requireSharedMutationPhase();
	if (!impl_->usableImageView(desc.imageView) || !impl_->usableSampler(desc.sampler))
		storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourcePublishTexture);
	impl_->validateTextureOwnership(key, desc);
	if (const auto found = impl_->textureByKey.find(key); found != impl_->textureByKey.end()) {
		if (inserted) *inserted = false;
		return replaceTexture(key, desc);
	}

	const uint32_t index = impl_->acquireTextureIndex();
	TextureHotRecord& hot = impl_->textureHot[index];
	const uint32_t generation = hot.generation == 0 ? 1u : hot.generation;
	try {
		impl_->retainImageView(desc.imageView);
		try {
			impl_->retainSampler(desc.sampler);
		} catch (...) {
			impl_->releaseImageViewReference(desc.imageView, 0);
			throw;
		}
	} catch (...) {
		impl_->freeTextures.push_back(index);
		throw;
	}
	hot.generation = generation;
	hot.revision = 1u;
	hot.imageViewIndex = desc.imageView.index;
	hot.imageViewGeneration = desc.imageView.generation;
	hot.samplerIndex = desc.sampler.index;
	hot.samplerGeneration = desc.sampler.generation;
	const ImageHandle backingImage = impl_->imageViews[desc.imageView.index].image;
	hot.state = impl_->validImage(backingImage) ? impl_->images[backingImage.index].state : ResourceState::Invalid;
	hot.sourceWidth = desc.sourceWidth;
	hot.sourceHeight = desc.sourceHeight;
	impl_->textureCold[index] = Impl::TextureColdRecord{
		.key = key,
		.desc = desc,
		.referenceCount = 1u,
		.published = true,
	};
	const TextureHandle handle{index, hot.generation};
	try {
		if (!impl_->textureByKey.emplace(key, handle).second) {
			storageError(ErrorCode::ResourcePublicationFailed, ErrorSite::ResourcePublishTexture);
		}
	} catch (...) {
		impl_->releaseImageViewReference(desc.imageView, 0);
		impl_->releaseSamplerReference(desc.sampler, 0);
		hot = TextureHotRecord{.generation = generation};
		impl_->textureCold[index] = {};
		impl_->freeTextures.push_back(index);
		throw;
	}
	if (inserted) *inserted = true;
	return handle;
}

TextureHandle FlowStorageSystem::createAnonymousTexture(const TextureViewDesc& desc) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	impl_->requireSharedMutationPhase();
	if (!impl_->usableImageView(desc.imageView) || !impl_->usableSampler(desc.sampler)) {
		storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourcePublishTexture);
	}
	const ImageHandle backingImage = impl_->imageViews[desc.imageView.index].image;
	const ImageDesc& imageDesc = impl_->images[backingImage.index].desc;
	impl_->validateTextureOwnership(
		ResourceKey{.domain = ResourceDomain::Internal, .window = imageDesc.window}, desc);
	const uint32_t index = impl_->acquireTextureIndex();
	TextureHotRecord& hot = impl_->textureHot[index];
	const uint32_t generation = hot.generation == 0 ? 1u : hot.generation;
	try {
		impl_->retainImageView(desc.imageView);
		try { impl_->retainSampler(desc.sampler); }
		catch (...) { impl_->releaseImageViewReference(desc.imageView, 0); throw; }
	} catch (...) {
		impl_->freeTextures.push_back(index);
		throw;
	}
	hot = TextureHotRecord{
		.generation = generation,
		.revision = 1,
		.imageViewIndex = desc.imageView.index,
		.imageViewGeneration = desc.imageView.generation,
		.samplerIndex = desc.sampler.index,
		.samplerGeneration = desc.sampler.generation,
		.state = impl_->images[backingImage.index].state,
		.sourceWidth = desc.sourceWidth,
		.sourceHeight = desc.sourceHeight,
	};
	impl_->textureCold[index] = Impl::TextureColdRecord{
		.key = ResourceKey{.domain = ResourceDomain::Internal, .window = imageDesc.window},
		.desc = desc,
		.referenceCount = 1,
		.published = true,
	};
	return TextureHandle{index, generation};
}

Result<TextureHandle> FlowStorageSystem::snapshotTexture(TextureHandle texture) noexcept {
	return snapshotTextureImpl(texture, true);
}
Result<TextureHandle> FlowStorageSystem::snapshotTextureImpl(TextureHandle texture,
															 bool immutable) noexcept {
	bool sourceRetained = false;
	std::unique_lock<Impl::RegistryMutex> lock;
	try {
		lock = std::unique_lock(impl_->mutex);
		impl_->requireInitialized();
		impl_->requireMutationAdmission();
		impl_->requireSharedMutationPhase();
		if (!impl_->usableTexture(texture))
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourcePublishTexture));
		const auto publication = impl_->textureCold[texture.index].desc;
		if (!impl_->usableImageView(publication.imageView))
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourcePublishTexture));
		const auto image = impl_->imageViews[publication.imageView.index].image;
		if (!impl_->usableImage(image) ||
			(immutable && impl_->images[image.index].snapshotPinCount == UINT32_MAX))
			return unexpectedError(
				makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ResourcePublishTexture));
		impl_->reserveRetirements(3);
		impl_->retainTexture(texture);
		sourceRetained = true;
		const auto alias = createAnonymousTexture(publication);
		auto& cold = impl_->textureCold[alias.index];
		cold.sourcePublication = texture;
		cold.key.window = InvalidWindowId;
		if (immutable) {
			cold.snapshotImage = image;
			++impl_->images[image.index].snapshotPinCount;
		}
		return alias;
	} catch (...) {
		const auto error =
			::FlowUi::detail::currentExceptionError(ErrorSite::ResourcePublishTexture);
		if (sourceRetained)
			impl_->releaseTextureReference(texture, 0);
		return unexpectedError(error);
	}
}

void FlowStorageSystem::releaseAnonymousTexture(TextureHandle texture, SubmissionSerial lastUse) {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->validTexture(texture)) return;
	Impl::TextureColdRecord& cold = impl_->textureCold[texture.index];
	if (cold.key.name != 0) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceRemoveTexture);
	impl_->reserveRetirements(1u);
	cold.published = false;
	impl_->releaseTextureReference(texture, std::max(lastUse, cold.lastUse));
}

TextureHandle FlowStorageSystem::replaceTexture(ResourceKey key, const TextureViewDesc& desc) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	impl_->requireSharedMutationPhase();
	if (!impl_->usableImageView(desc.imageView) || !impl_->usableSampler(desc.sampler))
		storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceReplaceTexture);
	const auto found = impl_->textureByKey.find(key);
	if (found == impl_->textureByKey.end()) return publishTexture(key, desc, nullptr);
	impl_->validateTextureOwnership(key, desc);
	const TextureHandle handle = found->second;
	if (!impl_->validTexture(handle)) storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceReplaceTexture);
	const ImageHandle newBackingImage = impl_->imageViews[desc.imageView.index].image;
	if (handle == impl_->fallbackTexture &&
		(!impl_->usableImage(newBackingImage) || impl_->images[newBackingImage.index].state != ResourceState::Ready)) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceReplaceTexture);
	}
	if (handle == impl_->fallbackTexture &&
		impl_->fallbackBinding.bindingRevision == std::numeric_limits<uint32_t>::max()) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceReplaceTexture);
	}

	TextureHotRecord& hot = impl_->textureHot[handle.index];
	Impl::TextureColdRecord& cold = impl_->textureCold[handle.index];
	const ImageViewHandle oldView = cold.desc.imageView;
	const SamplerHandle oldSampler = cold.desc.sampler;
	const SubmissionSerial oldLastUse = cold.lastUse;
	impl_->reserveRetirements(2u);
	if (handle == impl_->fallbackTexture) {
		for (auto& [_, window] : impl_->windows) {
			if (window->bindingsByTextureIndex.size() <= handle.index) {
				window->bindingsByTextureIndex.resize(static_cast<size_t>(handle.index) + 1u);
			}
		}
	}
	impl_->retainImageView(desc.imageView);
	try {
		impl_->retainSampler(desc.sampler);
	} catch (...) {
		impl_->releaseImageViewReference(desc.imageView, 0);
		throw;
	}
	cold.desc = desc;
	hot.revision = nextGeneration(hot.revision);
	hot.imageViewIndex = desc.imageView.index;
	hot.imageViewGeneration = desc.imageView.generation;
	hot.samplerIndex = desc.sampler.index;
	hot.samplerGeneration = desc.sampler.generation;
	hot.state = impl_->validImage(newBackingImage) ? impl_->images[newBackingImage.index].state : ResourceState::Invalid;
	hot.sourceWidth = desc.sourceWidth;
	hot.sourceHeight = desc.sourceHeight;
	impl_->releaseImageViewReference(oldView, oldLastUse);
	impl_->releaseSamplerReference(oldSampler, oldLastUse);
	if (handle == impl_->fallbackTexture) {
		const ImageViewHotRecord& view = impl_->imageViewHot[hot.imageViewIndex];
		const SamplerHotRecord& sampler = impl_->samplerHot[hot.samplerIndex];
		impl_->fallbackBinding = BindingHotRecord{
			.textureGeneration = handle.generation,
			.textureRevision = hot.revision,
			.descriptorIndex = 0,
			.bindingRevision = impl_->fallbackBinding.bindingRevision + 1u,
			.state = ResourceState::Ready,
			.format = view.format,
			.nativeImageView = view.nativeImageView,
			.nativeSampler = sampler.nativeSampler,
		};
		for (auto& [_, window] : impl_->windows) {
			window->bindingsByTextureIndex[0] = impl_->fallbackBinding;
			window->bindingsByTextureIndex[handle.index] = impl_->fallbackBinding;
		}
	}
	return handle;
}

bool FlowStorageSystem::removeTexture(ResourceKey key, SubmissionSerial lastUse) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireSharedMutationPhase();
	const auto found = impl_->textureByKey.find(key);
	if (found == impl_->textureByKey.end()) return false;
	const TextureHandle handle = found->second;
	if (!impl_->validTexture(handle)) {
		impl_->textureByKey.erase(found);
		return false;
	}
	Impl::TextureColdRecord& cold = impl_->textureCold[handle.index];
	if (!cold.published) return false;
	impl_->reserveRetirements(1u);
	impl_->textureByKey.erase(found);
	cold.published = false;
	cold.lastUse = std::max(cold.lastUse, lastUse);
	impl_->releaseTextureReference(handle, cold.lastUse);
	return true;
}

TextureHandle FlowStorageSystem::findTexture(ResourceKey key) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	const auto found = impl_->textureByKey.find(key);
	return found == impl_->textureByKey.end() ? TextureHandle{} : found->second;
}

TextureMetadata FlowStorageSystem::textureMetadata(TextureHandle texture) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->validTexture(texture)) return {};
	const TextureHotRecord& hot = impl_->textureHot[texture.index];
	const auto& view = impl_->imageViews[hot.imageViewIndex].desc;
	return TextureMetadata{hot.state,
						   hot.sourceWidth,
						   hot.sourceHeight,
						   hot.revision,
						   view.type,
						   view.arrayLayerCount,
						   impl_->imageViewHot[hot.imageViewIndex].format};
}

bool FlowStorageSystem::textureRetirementComplete(TextureHandle texture) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	return !impl_->validTexture(texture);
}

#if FLOWUI_CONFIG_DEV_MODE
DevTextureMetadata FlowStorageSystem::devTextureMetadata(TextureHandle texture) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->validTexture(texture)) return {};
	const TextureHotRecord& hot = impl_->textureHot[texture.index];
	const Impl::TextureColdRecord& cold = impl_->textureCold[texture.index];
	DevTextureMetadata result{
		.key = cold.key,
		.texture = textureMetadata(texture),
		.published = cold.published,
	};
	if (impl_->validImageView(cold.desc.imageView)) {
		const ImageHandle image = impl_->imageViews[cold.desc.imageView.index].image;
		if (impl_->validImage(image)) {
			const Impl::ImageRecord& record = impl_->images[image.index];
			result.format = record.desc.format;
			result.gpuMemoryBytes = record.byteSize;
		}
	}
	return result;
}

bool FlowStorageSystem::retainTextureForDevInspection(TextureHandle texture) noexcept {
	try {
		std::scoped_lock lock(impl_->mutex);
		if (impl_->terminalAdmissionStopped || !impl_->usableTexture(texture))
			return false;
		impl_->retainTexture(texture);
		return true;
	} catch (...) {
		return false;
	}
}

void FlowStorageSystem::releaseTextureFromDevInspection(TextureHandle texture) {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->validTexture(texture)) return;
	impl_->releaseTextureReference(texture, impl_->textureCold[texture.index].lastUse);
}
#endif

void FlowStorageSystem::setFallbackTexture(TextureHandle texture) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	impl_->requireSharedMutationPhase();
	if (texture == impl_->fallbackTexture) return;
	if (!impl_->usableTexture(texture) || impl_->textureHot[texture.index].state != ResourceState::Ready) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourcePublishTexture);
	}
	const ImageHandle fallbackImage = impl_->textureBackingImage(texture);
	if (!fallbackImage || impl_->textureCold[texture.index].key.window != 0 ||
		impl_->images[fallbackImage.index].desc.sharing != ResourceSharing::AppShared) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourcePublishTexture);
	}
	const TextureHotRecord& hot = impl_->textureHot[texture.index];
	if (hot.imageViewIndex >= impl_->imageViewHot.size() || hot.samplerIndex >= impl_->samplerHot.size()) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourcePublishTexture);
	}
	const ImageViewHotRecord& view = impl_->imageViewHot[hot.imageViewIndex];
	const SamplerHotRecord& sampler = impl_->samplerHot[hot.samplerIndex];
	if (view.generation != hot.imageViewGeneration || sampler.generation != hot.samplerGeneration ||
		view.nativeImageView == 0 || sampler.nativeSampler == 0) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourcePublishTexture);
	}
	if (impl_->fallbackBinding.bindingRevision == std::numeric_limits<uint32_t>::max()) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourcePublishTexture);
	}
	for (auto& [_, window] : impl_->windows) {
		const size_t requiredSize = std::max<size_t>(1u, static_cast<size_t>(texture.index) + 1u);
		if (window->bindingsByTextureIndex.size() < requiredSize) {
			window->bindingsByTextureIndex.resize(requiredSize);
		}
	}
	impl_->reserveRetirements(impl_->fallbackTexture ? 1u : 0u);
	impl_->retainTexture(texture);
	const TextureHandle previous = impl_->fallbackTexture;
	impl_->fallbackTexture = texture;
	impl_->fallbackBinding = BindingHotRecord{
		.textureGeneration = texture.generation,
		.textureRevision = hot.revision,
		.descriptorIndex = 0,
		.bindingRevision = impl_->fallbackBinding.bindingRevision + 1u,
		.state = ResourceState::Ready,
		.format = view.format,
		.nativeImageView = view.nativeImageView,
		.nativeSampler = sampler.nativeSampler,
	};
	for (auto& [_, window] : impl_->windows) {
		if (previous && previous.index < window->bindingsByTextureIndex.size()) {
			BindingHotRecord& previousBinding = window->bindingsByTextureIndex[previous.index];
			if (previousBinding.textureGeneration == previous.generation && previousBinding.descriptorIndex == 0) {
				previousBinding = {};
			}
		}
		window->bindingsByTextureIndex[0] = impl_->fallbackBinding;
		window->bindingsByTextureIndex[texture.index] = impl_->fallbackBinding;
	}
	if (previous) impl_->releaseTextureReference(previous, 0);
}

PreparedTextureBindings
FlowStorageSystem::prepareTextureBindings(const FrameToken& frame,
										  std::span<const TextureHandle> textures) {
	std::scoped_lock lock(impl_->mutex);
	return prepareTextureBindings(frame, textures,
								  impl_->requireWindow(frame.window).activeBindingDestination);
}

PreparedTextureBindings
FlowStorageSystem::prepareTextureBindings(const FrameToken& frame,
										  std::span<const TextureHandle> textures,
										  RendererBindingHandle targetBundle) {
	std::scoped_lock lock(impl_->mutex);
	Impl::FrameState& state = impl_->requireFrame(frame, false);
	auto& plan = impl_->bindingPlan(state, targetBundle);
	impl_->releasePreparedBindingDependencies(plan);
	Impl::WindowState& window = impl_->requireWindow(frame.window);
	impl_->requireWindowBindingMutationPhase(window, frame.frameSlot);
	if (targetBundle && (!impl_->usableRendererBinding(targetBundle) ||
						 impl_->rendererBindings[targetBundle.index].desc.window != frame.window))
		storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourcePrepareTextureBindings);
	if (targetBundle)
		impl_->addUse(state, ResourceKind::RendererBinding, targetBundle.packed());
	if (!impl_->fallbackTexture || !impl_->fallbackBinding.nativeImageView ||
		!impl_->fallbackBinding.nativeSampler ||
		window.nextDescriptorIndex > window.desc.maxTextureBindings)
		storageError(ErrorCode::StoragePublicationFailed,
					 ErrorSite::ResourcePrepareTextureBindings);
	if (textures.size() >= std::numeric_limits<size_t>::max() ||
		textures.size() + 1u > std::numeric_limits<size_t>::max() / sizeof(DescriptorWriteRecord)) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourcePrepareTextureBindings);
	}
	const size_t maximumWrites =
		std::min<size_t>(textures.size() + 1u, window.desc.maxTextureBindings);
	auto* writes = static_cast<DescriptorWriteRecord*>(state.transient.allocate(
		maximumWrites * sizeof(DescriptorWriteRecord), alignof(DescriptorWriteRecord)));
	if (maximumWrites > 0 && !writes) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourcePrepareTextureBindings);

	uint32_t* seen = nullptr;
	if (!impl_->textureHot.empty()) {
		seen = static_cast<uint32_t*>(state.transient.allocate(
			impl_->textureHot.size() * sizeof(uint32_t), alignof(uint32_t)));
		if (!seen) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourcePrepareTextureBindings);
		std::fill_n(seen, impl_->textureHot.size(), 0u);
	}
	const auto assigned = [&window](TextureHandle texture) noexcept {
		return texture.index < window.bindingsByTextureIndex.size() &&
			   window.bindingsByTextureIndex[texture.index].descriptorIndex != 0;
	};
	uint32_t requiredNewBindings = 0;
	for (TextureHandle texture : textures) {
		if (!impl_->usableTexture(texture) || texture == impl_->fallbackTexture) continue;
		if (!impl_->textureVisibleToFrame(texture, frame)) {
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourcePrepareTextureBindings);
		}
		if (seen[texture.index] != 0u) continue;
		seen[texture.index] = texture.generation;
		if (!assigned(texture))
			++requiredNewBindings;
	}
	uint64_t remaining = checkedAdd(window.freeDescriptorIndices.size(),
									window.desc.maxTextureBindings - window.nextDescriptorIndex);
	std::span<TextureHandle> capacityFallbacks;
	if (requiredNewBindings > remaining) {
		const size_t denied = checkedSize(requiredNewBindings - remaining);
		auto* handles = static_cast<TextureHandle*>(state.transient.allocate(
			checkedSize(checkedMultiply(denied, sizeof(TextureHandle))), alignof(TextureHandle)));
		if (!handles)
			storageError(ErrorCode::StoragePublicationFailed,
						 ErrorSite::ResourcePrepareTextureBindings);
		capacityFallbacks = {handles, denied};
	}

	if (plan.currentBindingBatch == std::numeric_limits<uint32_t>::max()) {
		std::fill(plan.preparedBindingBatches.begin(), plan.preparedBindingBatches.end(), 0u);
		plan.currentBindingBatch = 1u;
	} else {
		++plan.currentBindingBatch;
	}
	const uint32_t batch = plan.currentBindingBatch;
	if (impl_->nextBindingPlanId == UINT64_MAX)
		storageError(ErrorCode::IdentitySpaceExhausted, ErrorSite::ResourcePrepareTextureBindings);
	plan.bindingPlanId = impl_->nextBindingPlanId++;
	size_t writeCount = 0;
	auto appendIfDirty = [&](TextureHandle texture, const ResolvedTextureBinding& resolved) {
		const size_t descriptorIndex = resolved.descriptorIndex;
		if (plan.appliedBindingRevisions.size() <= descriptorIndex) {
			plan.appliedBindingRevisions.resize(descriptorIndex + 1u, 0u);
		}
		if (plan.preparedBindingBatches.size() <= descriptorIndex) {
			plan.preparedBindingBatches.resize(descriptorIndex + 1u, 0u);
		}
		if (plan.preparedBindingBatches[descriptorIndex] == batch ||
			plan.appliedBindingRevisions[descriptorIndex] == resolved.bindingRevision)
			return;
		plan.preparedBindingBatches[descriptorIndex] = batch;
		writes[writeCount++] = DescriptorWriteRecord{
			.planId = plan.bindingPlanId,
			.domainIdentity = impl_->domainIdentity,
			.texture = texture,
			.descriptorIndex = resolved.descriptorIndex,
			.bindingRevision = resolved.bindingRevision,
			.state = resolved.state,
			.format = resolved.format,
			.nativeImageView = resolved.nativeImageView,
			.nativeSampler = resolved.nativeSampler,
		};
	};
	appendIfDirty(impl_->fallbackTexture,
				  ResolvedTextureBinding{
					  .descriptorIndex = 0,
					  .bindingRevision = impl_->fallbackBinding.bindingRevision,
					  .state = impl_->fallbackBinding.state,
					  .format = impl_->fallbackBinding.format,
					  .nativeImageView = impl_->fallbackBinding.nativeImageView,
					  .nativeSampler = impl_->fallbackBinding.nativeSampler,
				  });
	impl_->addUse(state, ResourceKind::TextureView, impl_->fallbackTexture.packed());
	// Preserve every live assignment. Only first uses of unassigned colors compete for space.
	size_t fallbackCount = 0;
	for (TextureHandle texture : textures) {
		if (impl_->usableTexture(texture) && texture != impl_->fallbackTexture) {
			if (seen[texture.index] == 0u)
				continue;
			seen[texture.index] = 0u;
			if (!assigned(texture)) {
				if (remaining == 0u) {
					capacityFallbacks[fallbackCount++] = texture;
					continue;
				}
				--remaining;
			}
		}
		appendIfDirty(texture, impl_->resolve(window, state, frame, texture));
	}
	if (targetBundle && writeCount != 0) {
		if (!impl_->usableRendererBinding(targetBundle))
			storageError(ErrorCode::StoragePublicationFailed,
						 ErrorSite::ResourcePrepareTextureBindings);
		plan.preparedBindingDependencies.resize(plan.appliedBindingRevisions.size());
		const size_t retirementCapacity = checkedSize(checkedMultiply(writeCount, 2));
		impl_->reserveRetirements(retirementCapacity);
		impl_->reservedRetirementCapacity += retirementCapacity;
		plan.bindingRetirementCapacity = retirementCapacity;
		plan.preparedBindingDestination = targetBundle;
		for (const DescriptorWriteRecord& write : std::span(writes, writeCount)) {
			const auto dependencies = impl_->appliedBindingDependencies(write);
			impl_->retainImageView(dependencies.imageView);
			try {
				impl_->retainSampler(dependencies.sampler);
			} catch (...) {
				impl_->releaseImageViewReference(dependencies.imageView, 0);
				throw;
			}
			plan.preparedBindingDependencies[write.descriptorIndex] = dependencies;
		}
	}
	if (fallbackCount != 0u && window.reportedSlotReturnSerial != window.slotReturnSerial) {
		plan.slotReturnSerial = window.slotReturnSerial;
		plan.capacityFallbackCount = static_cast<uint32_t>(fallbackCount);
		plan.unacknowledgedWrites = static_cast<uint32_t>(writeCount);
	}
	return PreparedTextureBindings{
		.dirtyBindings = std::span<const DescriptorWriteRecord>(writes, writeCount),
		.bindingsByTextureIndex = window.bindingsByTextureIndex,
		.capacityFallbacks = capacityFallbacks,
		.planId = plan.bindingPlanId,
		.domainIdentity = impl_->domainIdentity,
		.targetBundle = targetBundle,
		.requiredDescriptorCapacity = std::max(1u, window.nextDescriptorIndex),
		.epoch = frame.epoch,
	};
}

void FlowStorageSystem::acknowledgeTextureBindings(
	const FrameToken& frame, std::span<const DescriptorWriteRecord> appliedBindings) {
	acknowledgeTextureBindingsImpl(frame, appliedBindings, std::nullopt);
}

void FlowStorageSystem::acknowledgeTextureBindings(
	const FrameToken& frame, std::span<const DescriptorWriteRecord> appliedBindings,
	RendererBindingHandle targetBundle) {
	acknowledgeTextureBindingsImpl(frame, appliedBindings, targetBundle);
}

void FlowStorageSystem::acknowledgeTextureBindingsImpl(
	const FrameToken& frame, std::span<const DescriptorWriteRecord> appliedBindings,
	std::optional<RendererBindingHandle> target) {
	std::unique_lock lock(impl_->mutex);
	Impl::FrameState& state = impl_->requireFrame(frame, false);
	Impl::WindowState& window = impl_->requireWindow(frame.window);
	const auto targetBundle = target.value_or(window.activeBindingDestination);
	auto foundPlan = std::find_if(state.bindingPlans.begin(), state.bindingPlans.end(),
								  [targetBundle](const auto& candidate) noexcept {
									  return candidate.bundle == targetBundle;
								  });
	// A full, already applied table can need a fallback without any dirty writes.
	if (appliedBindings.empty() &&
		(foundPlan == state.bindingPlans.end() || foundPlan->capacityFallbackCount == 0u))
		return;
	if (foundPlan == state.bindingPlans.end())
		storageError(ErrorCode::StoragePublicationFailed,
					 ErrorSite::ResourcePublishTextureBindings);
	auto& plan = *foundPlan;
	Impl::RendererBindingRecord* descriptorBundle = nullptr;
	if (targetBundle) {
		if (!impl_->usableRendererBinding(targetBundle) ||
			impl_->rendererBindings[targetBundle.index].desc.window != frame.window)
			storageError(ErrorCode::StoragePublicationFailed,
						 ErrorSite::ResourcePublishTextureBindings);
		descriptorBundle = &impl_->rendererBindings[targetBundle.index];
	}
	for (const DescriptorWriteRecord& applied : appliedBindings) {
		if (applied.planId != plan.bindingPlanId ||
			applied.domainIdentity != impl_->domainIdentity ||
			applied.descriptorIndex >= window.nextDescriptorIndex ||
			applied.descriptorIndex >= plan.appliedBindingRevisions.size()) {
			storageError(ErrorCode::StoragePublicationFailed,
						 ErrorSite::ResourcePublishTextureBindings);
		}
		const BindingHotRecord* current = nullptr;
		if (applied.descriptorIndex == 0) {
			if (applied.texture != impl_->fallbackTexture) {
				storageError(ErrorCode::StoragePublicationFailed,
							 ErrorSite::ResourcePublishTextureBindings);
			}
			current = &impl_->fallbackBinding;
		} else if (applied.texture &&
				   applied.texture.index < window.bindingsByTextureIndex.size()) {
			const BindingHotRecord& candidate =
				window.bindingsByTextureIndex[applied.texture.index];
			if (candidate.textureGeneration == applied.texture.generation &&
				candidate.descriptorIndex == applied.descriptorIndex)
				current = &candidate;
		}
		if (applied.descriptorIndex >= plan.preparedBindingBatches.size() ||
			plan.preparedBindingBatches[applied.descriptorIndex] != plan.currentBindingBatch ||
			!current || current->bindingRevision != applied.bindingRevision ||
			current->state != applied.state || current->format != applied.format ||
			current->nativeImageView != applied.nativeImageView ||
			current->nativeSampler != applied.nativeSampler) {
			storageError(ErrorCode::StoragePublicationFailed,
						 ErrorSite::ResourcePublishTextureBindings);
		}
		if (descriptorBundle) {
			if (applied.descriptorIndex >= plan.preparedBindingDependencies.size())
				storageError(ErrorCode::StoragePublicationFailed,
							 ErrorSite::ResourcePublishTextureBindings);
			const auto& pending = plan.preparedBindingDependencies[applied.descriptorIndex];
			const size_t bindingOffset =
				static_cast<size_t>(frame.frameSlot) * descriptorBundle->desc.bindingCapacity +
				applied.descriptorIndex;
			const auto& held = descriptorBundle->bindingDependencies[bindingOffset];
			if (pending.imageView) {
				if (plan.preparedBindingDestination != targetBundle ||
					plan.bindingRetirementCapacity < 2 ||
					!impl_->bindingDependenciesMatch(pending, applied))
					storageError(ErrorCode::StoragePublicationFailed,
								 ErrorSite::ResourcePublishTextureBindings);
			} else if (plan.appliedBindingRevisions[applied.descriptorIndex] !=
						   applied.bindingRevision ||
					   !impl_->bindingDependenciesMatch(held, applied)) {
				storageError(ErrorCode::StoragePublicationFailed,
							 ErrorSite::ResourcePublishTextureBindings);
			}
		}
	}
	for (const DescriptorWriteRecord& applied : appliedBindings) {
		if (descriptorBundle) {
			auto& pending = plan.preparedBindingDependencies[applied.descriptorIndex];
			const size_t bindingOffset =
				static_cast<size_t>(frame.frameSlot) * descriptorBundle->desc.bindingCapacity +
				applied.descriptorIndex;
			auto& held = descriptorBundle->bindingDependencies[bindingOffset];
			if (pending.imageView) {
				impl_->reservedRetirementCapacity -= 2;
				plan.bindingRetirementCapacity -= 2;
				const auto previous = std::exchange(held, std::exchange(pending, {}));
				impl_->releaseImageViewReference(previous.imageView, 0);
				impl_->releaseSamplerReference(previous.sampler, 0);
			}
		}
		auto& revision = plan.appliedBindingRevisions[applied.descriptorIndex];
		if (plan.unacknowledgedWrites && revision != applied.bindingRevision)
			--plan.unacknowledgedWrites;
		revision = applied.bindingRevision;
	}
	if (plan.capacityFallbackCount && plan.unacknowledgedWrites == 0u &&
		plan.slotReturnSerial > window.reportedSlotReturnSerial) {
		window.reportedSlotReturnSerial = plan.slotReturnSerial;
		const auto denied = std::exchange(plan.capacityFallbackCount, 0u);
		const auto usableSlots = window.desc.maxTextureBindings - 1u;
		lock.unlock();
		reportColorBindingCapacity(frame.window, usableSlots, denied);
	}
}

void FlowStorageSystem::resetTextureBindings(WindowId id, uint32_t frameSlot) {
	std::scoped_lock lock(impl_->mutex);
	Impl::WindowState& window = impl_->requireWindow(id);
	if (frameSlot >= window.desc.framesInFlight)
		storageError(ErrorCode::StoragePublicationFailed,
					 ErrorSite::ResourcePublishTextureBindings);
	for (const auto scope : {FrameScope::WindowFrame, FrameScope::OffscreenJob}) {
		const auto& frame = *window.frames[Impl::accountingSlot(window, frameSlot, scope)];
		if (frame.active || frame.inFlightSerial != 0)
			storageError(ErrorCode::StoragePublicationFailed,
						 ErrorSite::ResourcePublishTextureBindings);
	}
	for (const auto scope : {FrameScope::WindowFrame, FrameScope::OffscreenJob}) {
		auto& frame = *window.frames[Impl::accountingSlot(window, frameSlot, scope)];
		for (auto& plan : frame.bindingPlans) {
			plan.appliedBindingRevisions.clear();
			plan.preparedBindingBatches.clear();
		}
	}
}

ResolvedTextureBinding FlowStorageSystem::resolveTexture(const FrameToken& frame,
														 TextureHandle texture) {
	std::scoped_lock lock(impl_->mutex);
	Impl::FrameState& state = impl_->requireFrame(frame, false);
	Impl::WindowState& window = impl_->requireWindow(frame.window);
	impl_->requireWindowBindingMutationPhase(window, frame.frameSlot);
	return impl_->resolve(window, state, frame, texture);
}

void FlowStorageSystem::trackUse(const FrameToken& frame, BufferHandle buffer) {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->bufferVisibleToFrame(buffer, frame)) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceValidateHandle);
	}
	impl_->addUse(impl_->requireFrame(frame, false), ResourceKind::GpuBuffer, buffer.packed());
}

void FlowStorageSystem::trackUse(const FrameToken& frame, ImageHandle image) {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->imageVisibleToFrame(image, frame)) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceValidateHandle);
	}
	impl_->addUse(impl_->requireFrame(frame, false), ResourceKind::GpuImage, image.packed());
}

void FlowStorageSystem::trackUses(const FrameToken& frame, std::span<const ResourceUse> resources) {
	std::scoped_lock lock(impl_->mutex);
	Impl::FrameState& state = impl_->requireFrame(frame, false);
	for (const ResourceUse& resource : resources) {
		if (resource.kind == ResourceKind::RendererObject && !matchesNativeGroupDomain(resource))
			storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
		switch (resource.kind) {
		case ResourceKind::GpuBuffer:
			if (!impl_->bufferVisibleToFrame(BufferHandle::fromPacked(resource.packedHandle), frame))
				storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceValidateHandle);
			break;
		case ResourceKind::GpuImage:
			if (!impl_->imageVisibleToFrame(ImageHandle::fromPacked(resource.packedHandle), frame))
				storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceValidateHandle);
			break;
		case ResourceKind::ImageView: {
			const ImageViewHandle handle = ImageViewHandle::fromPacked(resource.packedHandle);
			if (!impl_->usableImageView(handle) ||
				!impl_->imageVisibleToFrame(impl_->imageViews[handle.index].image, frame)) {
				storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceValidateHandle);
			}
			break;
		}
		case ResourceKind::Sampler:
			if (!impl_->usableSampler(SamplerHandle::fromPacked(resource.packedHandle)))
				storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceValidateHandle);
			break;
		case ResourceKind::TextureView:
			if (!impl_->textureVisibleToFrame(TextureHandle::fromPacked(resource.packedHandle), frame))
				storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceValidateHandle);
			break;
		case ResourceKind::RendererBinding: {
			const RendererBindingHandle handle =
				RendererBindingHandle::fromPacked(resource.packedHandle);
			if (!impl_->usableRendererBinding(handle) ||
				impl_->rendererBindings[handle.index].desc.window != frame.window) {
				storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceValidateHandle);
			}
			break;
		}
		case ResourceKind::RendererObject: {
			const auto handle = RendererObjectHandle::fromPacked(resource.packedHandle);
			if (!impl_->validNativeGroup(handle) ||
				impl_->nativeGroups[handle.index].state != ResourceState::Ready ||
				(impl_->nativeGroups[handle.index].window != InvalidWindowId &&
				 impl_->nativeGroups[handle.index].window != frame.window))
				storageError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle);
			break;
		}
		default:
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceValidateHandle);
		}
	}
	for (const ResourceUse& resource : resources) {
		impl_->addUse(state, resource.kind, resource.packedHandle);
	}
}

void FlowStorageSystem::invalidateWindowBindings(WindowId id, TextureHandle texture) {
	std::scoped_lock lock(impl_->mutex);
	Impl::WindowState& window = impl_->requireWindow(id);
	impl_->requireWindowBindingMutationPhase(window, InvalidFrameSlot);
	if (texture.index >= window.bindingsByTextureIndex.size()) return;
	BindingHotRecord& binding = window.bindingsByTextureIndex[texture.index];
	if (binding.textureGeneration == texture.generation) {
		binding.textureRevision = 0;
		if (window.bindingRevision == std::numeric_limits<uint32_t>::max()) {
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceValidateHandle);
		}
		binding.bindingRevision = ++window.bindingRevision;
	}
}

StorageReadView FlowStorageSystem::readView(const FrameReadLease& lease) const {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireLease(lease);
	StorageReadView view{
		.textures = impl_->textureHot,
		.imageViews = impl_->imageViewHot,
		.samplers = impl_->samplerHot,
		.epoch = lease.frame.epoch,
	};
#if FLOWUI_CONFIG_DEV_MODE
	view.validation = lease.validation;
#endif
	return view;
}

WindowBindingView FlowStorageSystem::windowBindingView(const FrameReadLease& lease) const {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireLease(lease);
	const Impl::WindowState& window = impl_->requireWindow(lease.frame.window);
	WindowBindingView view{
		.bindingsByTextureIndex = window.bindingsByTextureIndex,
		.epoch = lease.frame.epoch,
	};
#if FLOWUI_CONFIG_DEV_MODE
	view.validation = lease.validation;
#endif
	return view;
}

WindowStorageSnapshot FlowStorageSystem::windowSnapshot(WindowId id) const {
#if !FLOWUI_CONFIG_DEV_MODE
	(void)id;
	return {};
#else
	std::scoped_lock lock(impl_->mutex);
	const Impl::WindowState& window = impl_->requireWindow(id);
	WindowStorageSnapshot result{};
	result.window = id;
	result.framesInFlight = window.desc.framesInFlight;
	result.bindingCapacity = window.desc.maxTextureBindings;
	result.liveBindings = window.liveBindings;
	result.retiredBindings = window.retiredBindings;
	for (const auto& frame : window.frames) {
		result.transientCapacityBytes +=
			frame->transient.capacity() + frame->decode.capacity() + frame->upload.capacity();
		result.transientHighWaterBytes +=
			frame->transient.highWater() + frame->decode.highWater() + frame->upload.highWater();
		for (const auto& worker : frame->workers) {
			result.transientCapacityBytes += worker->capacity();
			result.transientHighWaterBytes += worker->highWater();
		}
	}
	return result;
#endif
}

UploadTicket FlowStorageSystem::enqueueUpload(const UploadRequest& request) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	impl_->requireSharedMutationPhase();
	if (!impl_->validBlob(request.source) || impl_->blobs[request.source.index].state != ResourceState::Ready) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceEnqueueUpload);
	}
	if (request.byteCount == 0) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceEnqueueUpload);
	if (impl_->nextUploadId == 0 || impl_->nextUploadId == std::numeric_limits<UploadId>::max()) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceEnqueueUpload);
	}
	const auto bytes = readBlob(request.source);
	if (request.sourceOffset > bytes.size() || request.byteCount > bytes.size() - request.sourceOffset)
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceEnqueueUpload);
	if (request.destination == UploadDestination::Buffer) {
		if (!impl_->usableBuffer(request.destinationBuffer)) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceEnqueueUpload);
		const Impl::BufferRecord& destination = impl_->buffers[request.destinationBuffer.index];
		if ((!hasFlag(destination.desc.usage, BufferUsage::TransferDestination) &&
			 destination.desc.access != AccessMode::CpuWrite &&
			 destination.desc.access != AccessMode::CpuAndGpuWrite) ||
			request.destinationBufferOffset > destination.size ||
			request.byteCount > destination.size - request.destinationBufferOffset) {
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceEnqueueUpload);
		}
	} else if (request.destination == UploadDestination::Image) {
		if (!impl_->usableImage(request.destinationImage)) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceEnqueueUpload);
		const Impl::ImageRecord& destination = impl_->images[request.destinationImage.index];
		if (destination.readbackPinCount)
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceEnqueueUpload);
		const ImageRegion& region = request.imageRegion;
		if (!hasFlag(destination.desc.usage, ImageUsage::TransferDestination) || region.width == 0 ||
			region.height == 0 || region.depth == 0 || region.layerCount == 0 ||
			region.mipLevel >= destination.desc.mipLevels ||
			region.baseArrayLayer > destination.desc.layers ||
			region.layerCount > destination.desc.layers - region.baseArrayLayer) {
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceEnqueueUpload);
		}
		const uint32_t mipWidth = region.mipLevel >= 31u
			? 1u : std::max(1u, destination.desc.width >> region.mipLevel);
		const uint32_t mipHeight = region.mipLevel >= 31u
			? 1u : std::max(1u, destination.desc.height >> region.mipLevel);
		const uint32_t mipDepth = region.mipLevel >= 31u
			? 1u : std::max(1u, destination.desc.depth >> region.mipLevel);
		if (region.x > mipWidth || region.width > mipWidth - region.x ||
			region.y > mipHeight || region.height > mipHeight - region.y ||
			region.z > mipDepth || region.depth > mipDepth - region.z) {
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceEnqueueUpload);
		}
		uint64_t requiredBytes = checkedMultiply(region.width, region.height);
		requiredBytes = checkedMultiply(requiredBytes, region.depth);
		requiredBytes = checkedMultiply(requiredBytes, region.layerCount);
		requiredBytes = checkedMultiply(
			requiredBytes, bytesPerPixel(destination.desc.format));
		if (request.byteCount != requiredBytes) storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceEnqueueUpload);
	} else {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceEnqueueUpload);
	}
	impl_->visitUploadDestination(request, [](const auto& destination) {
		if (destination.unacceptedTransferCount == UINT32_MAX ||
			destination.pendingTransferCount == UINT32_MAX)
			storageError(ErrorCode::StorageCapacityExceeded, ErrorSite::ResourceEnqueueUpload);
	});
	const UploadTicket ticket{impl_->nextUploadId++};
	impl_->retainBlob(request.source);
	try {
		if (request.destination == UploadDestination::Buffer) impl_->retainBuffer(request.destinationBuffer);
		else impl_->retainImage(request.destinationImage);
	} catch (...) {
		Impl::BlobRecord& source = impl_->blobs[request.source.index];
		if (source.referenceCount > 0) --source.referenceCount;
		throw;
	}
	try {
		impl_->uploads.push_back(Impl::UploadRecord{ticket, request, ResourceState::Queued});
		try {
			impl_->uploadStates.emplace(ticket.value, ResourceState::Queued);
		} catch (...) {
			impl_->uploads.pop_back();
			throw;
		}
	} catch (...) {
		if (request.destination == UploadDestination::Buffer) {
			impl_->releaseBufferReference(request.destinationBuffer, 0);
		} else {
			impl_->releaseImageReference(request.destinationImage, 0);
		}
		Impl::BlobRecord& source = impl_->blobs[request.source.index];
		if (source.referenceCount > 0) --source.referenceCount;
		throw;
	}
	impl_->visitUploadDestination(request, [](auto& destination) noexcept {
		++destination.unacceptedTransferCount;
		++destination.pendingTransferCount;
		if (destination.state != ResourceState::Failed)
			destination.state = ResourceState::Queued;
	});
	if (request.destination == UploadDestination::Image)
		impl_->refreshTexturesForImage(request.destinationImage);
#if FLOWUI_CONFIG_DEV_MODE
	impl_->telemetry.queuedUploadBytes += request.byteCount;
#endif
	return ticket;
}

ResourceState FlowStorageSystem::uploadState(UploadTicket ticket) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	const auto found = impl_->uploadStates.find(ticket.value);
	return found == impl_->uploadStates.end() ? ResourceState::Invalid : found->second;
}

void FlowStorageSystem::setTransferExecutor(renderer::TransferExecutor executor) noexcept {
	std::scoped_lock lock(impl_->mutex);
	impl_->transferExecutor = executor;
}

void FlowStorageSystem::flushUploads() {
	std::unique_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireSharedMutationPhase();
	if (impl_->uploads.empty())
		return;
	if (!impl_->transferExecutor || impl_->submissionAdmissionStopped || impl_->uploadFlushActive)
		storageError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::ResourceFlushUploads);
	impl_->uploadFlushActive = true;
	try {
		while (!impl_->uploads.empty()) {
			const Impl::UploadRecord upload = impl_->uploads.front();
			impl_->uploads.pop_front();
			impl_->uploadStates[upload.ticket.value] = ResourceState::Uploading;
			bool quarantined = false;
			bool acceptedDestination = false;
			SubmissionToken token{};
			Result<renderer::ActiveGraphicsTypes::TransferPayload> prepared{};
			const auto reclaimPrepared = [&] {
				lock.unlock();
				if (prepared)
					*prepared = renderer::ActiveGraphicsTypes::TransferPayload{};
				lock.lock();
				if (impl_->activeTransfer) {
					const uint64_t bytes = impl_->activeTransfer->allocation.allocatedBytes;
					impl_->gpuLiveBytes -= std::min(impl_->gpuLiveBytes, bytes);
#if FLOWUI_CONFIG_DEV_MODE
					if (bytes != 0) {
						++impl_->telemetry.gpuDestroyCount;
						impl_->telemetry.cumulativeGpuDestroyedBytes += bytes;
					}
#endif
					impl_->activeTransfer.reset();
				}
			};
			try {
				if (upload.request.byteCount > impl_->gpuSoftBudgetBytes ||
					impl_->gpuLiveBytes + impl_->gpuRetiredBytes >
						impl_->gpuSoftBudgetBytes - upload.request.byteCount)
					storageError(ErrorCode::StorageBudgetExceeded, ErrorSite::ResourceFlushUploads);
				const auto source = readBlob(upload.request.source)
										.subspan(static_cast<size_t>(upload.request.sourceOffset),
												 static_cast<size_t>(upload.request.byteCount));
				prepared = impl_->resourceOps.prepareTransfer(
					upload.request, source,
					upload.request.destination == UploadDestination::Buffer
						? &impl_->buffers[upload.request.destinationBuffer.index].native
						: nullptr,
					upload.request.destination == UploadDestination::Image
						? &impl_->images[upload.request.destinationImage.index].native
						: nullptr);
				if (!prepared)
					throw FlowUiException(prepared.error());
				const auto allocation = impl_->resourceOps.allocationFacts(*prepared);
				if (allocation.allocatedBytes > impl_->gpuSoftBudgetBytes ||
					impl_->gpuLiveBytes + impl_->gpuRetiredBytes >
						impl_->gpuSoftBudgetBytes - allocation.allocatedBytes)
					storageError(ErrorCode::StorageBudgetExceeded, ErrorSite::ResourceFlushUploads);
				impl_->gpuLiveBytes += allocation.allocatedBytes;
				impl_->activeTransfer = Impl::TransferAllocationRecord{upload.ticket, allocation};
				impl_->updateGpuPeak();
#if FLOWUI_CONFIG_DEV_MODE
				if (allocation.allocatedBytes != 0) {
					++impl_->telemetry.gpuCreateCount;
					impl_->telemetry.cumulativeGpuCreatedBytes += allocation.allocatedBytes;
				}
#endif
				// Reserve all durable acceptance/quarantine/release bookkeeping before execution.
				impl_->submissions.reserve(impl_->submissions.size() + 1);
				impl_->quarantinedUploads.reserve(impl_->quarantinedUploads.size() + 1);
				impl_->reserveRetirements(2);
				if (impl_->nextSubmissionSerial == 0 || impl_->nextSubmissionSerial == UINT64_MAX)
					storageError(ErrorCode::IdentitySpaceExhausted,
								 ErrorSite::StorageNoteSubmission);
				token = SubmissionToken{.window = InvalidWindowId,
										.serial = impl_->nextSubmissionSerial++,
										.frameSlot = InvalidFrameSlot,
										.domainIdentity = impl_->domainIdentity,
										.domainEpoch = 1,
										.completionLane = 0};
				impl_->submissions.emplace_back(
					Impl::SubmissionRecord{.token = token, .leaseId = upload.ticket.value});
				const auto executor = impl_->transferExecutor;
				lock.unlock();
				const auto execution = executor.execute(executor.context, *prepared, token);
				lock.lock();
				auto* record = impl_->findSubmission(token);
				if (execution.state == renderer::TransferExecutionState::Uncertain) {
					record->state = Impl::SubmissionState::Quarantined;
					impl_->submissionAdmissionStopped = true;
					impl_->quarantinedUploads.emplace_back(Impl::QuarantinedUpload{
						std::move(*prepared), upload, impl_->activeTransfer->allocation});
					impl_->activeTransfer.reset();
					quarantined = true;
					throw FlowUiException(execution.error
											  ? execution.error
											  : makeError(ErrorCode::StoragePublicationFailed,
														  ErrorSite::ResourceFlushUploads));
				}
				if (execution.state == renderer::TransferExecutionState::RejectedNoWork) {
					record->state = Impl::SubmissionState::ResolvedNoWork;
					impl_->advanceCompletionWatermark();
					throw FlowUiException(execution.error
											  ? execution.error
											  : makeError(ErrorCode::StoragePublicationFailed,
														  ErrorSite::ResourceFlushUploads));
				}
				record->state = Impl::SubmissionState::Accepted;
				impl_->acceptUploadDestination(upload.request);
				acceptedDestination = true;
				impl_->blobs[upload.request.source.index].lastUse =
					std::max(impl_->blobs[upload.request.source.index].lastUse, token.serial);
				if (upload.request.destination == UploadDestination::Buffer) {
					auto& destination = impl_->buffers[upload.request.destinationBuffer.index];
					destination.lastUse = std::max(destination.lastUse, token.serial);
					destination.state = upload.request.finalState;
				} else {
					auto& destination = impl_->images[upload.request.destinationImage.index];
					destination.lastUse = std::max(destination.lastUse, token.serial);
					impl_->resourceOps.completeTransfer(destination.native);
					destination.state = upload.request.finalState;
					impl_->refreshTexturesForImage(upload.request.destinationImage);
				}
				impl_->finishUploadDestination(upload.request, true, true);
				record->state = Impl::SubmissionState::Completed;
				impl_->advanceCompletionWatermark();
				impl_->uploadStates[upload.ticket.value] = ResourceState::Ready;
#if FLOWUI_CONFIG_DEV_MODE
				impl_->telemetry.currentSubmissionSerial = token.serial;
				impl_->telemetry.completedSubmissionSerial = impl_->completedWatermark;
				impl_->telemetry.queuedUploadBytes -=
					std::min(impl_->telemetry.queuedUploadBytes, upload.request.byteCount);
				impl_->telemetry.completedUploadBytes += upload.request.byteCount;
#endif
				reclaimPrepared();
				if (upload.request.destination == UploadDestination::Buffer)
					releaseBuffer(upload.request.destinationBuffer, token.serial);
				else
					releaseImage(upload.request.destinationImage, token.serial);
				releaseBlob(upload.request.source, token.serial);
				if (upload.request.releaseSourceWhenComplete)
					releaseBlob(upload.request.source, token.serial);
			} catch (...) {
				if (quarantined)
					throw;
				impl_->finishUploadDestination(upload.request, acceptedDestination, false);
				reclaimPrepared();
				if (token) {
					if (auto* record = impl_->findSubmission(token);
						record && record->state == Impl::SubmissionState::Reserved) {
						record->state = Impl::SubmissionState::ResolvedNoWork;
						impl_->advanceCompletionWatermark();
					}
				}
				impl_->uploadStates[upload.ticket.value] = ResourceState::Failed;
#if FLOWUI_CONFIG_DEV_MODE
				impl_->telemetry.queuedUploadBytes -=
					std::min(impl_->telemetry.queuedUploadBytes, upload.request.byteCount);
#endif
				if (upload.request.destination == UploadDestination::Buffer) {
					impl_->buffers[upload.request.destinationBuffer.index].state =
						ResourceState::Failed;
					releaseBuffer(upload.request.destinationBuffer, 0);
				} else {
					impl_->images[upload.request.destinationImage.index].state =
						ResourceState::Failed;
					impl_->refreshTexturesForImage(upload.request.destinationImage);
					releaseImage(upload.request.destinationImage, 0);
				}
				releaseBlob(upload.request.source, 0);
				throw;
			}
		}
	} catch (...) {
		impl_->uploadFlushActive = false;
		impl_->bufferCommitCondition.notify_all();
		throw;
	}
	impl_->uploadFlushActive = false;
	impl_->bufferCommitCondition.notify_all();
}

Result<SubmissionReservation>
FlowStorageSystem::reserveSubmission(const FrameReadLease& lease) noexcept {
	try {
		std::scoped_lock lock(impl_->mutex);
		Impl::FrameState& frame = impl_->requireLease(lease);
		if (impl_->terminalAdmissionStopped || impl_->submissionAdmissionStopped ||
			frame.inFlightSerial != 0 || frame.reservedSerial != 0 ||
			impl_->nextSubmissionSerial == 0 ||
			impl_->nextSubmissionSerial == std::numeric_limits<SubmissionSerial>::max()) {
			return unexpectedError(
				makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
		}
		// Every allocation precedes admission. No native work may have escaped yet.
		if (impl_->submissions.size() == impl_->submissions.capacity()) {
			const size_t currentCapacity = impl_->submissions.capacity();
			const size_t nextCapacity = currentCapacity > impl_->submissions.max_size() / 2
											? impl_->submissions.max_size()
											: std::max<size_t>(8, currentCapacity * 2);
			if (nextCapacity <= currentCapacity) {
				return unexpectedError(makeError(ErrorCode::StorageCapacityExceeded,
												 ErrorSite::StorageNoteSubmission));
			}
			impl_->submissions.reserve(nextCapacity);
		}
		impl_->reserveRetirements(frame.used.size());
		const SubmissionToken token{
			.window = lease.frame.window,
			.serial = impl_->nextSubmissionSerial,
			.frameSlot = lease.frame.frameSlot,
			.domainIdentity = impl_->domainIdentity,
			.domainEpoch = 1,
			.completionLane = 0,
			.scope = lease.frame.scope,
		};
		auto* admission = impl_->acquireAdmission(token, lease.leaseId, nullptr
#if FLOWUI_CONFIG_DEV_MODE
												  ,
												  frame.leaseValidation
#endif
		);
		impl_->submissions.emplace_back(
			Impl::SubmissionRecord{.token = token,
								   .leaseId = lease.leaseId,
								   .retirementCapacity = frame.used.size(),
								   .admission = admission});
		impl_->reservedRetirementCapacity += frame.used.size();
		frame.reservedSerial = token.serial;
		++impl_->nextSubmissionSerial;
		return SubmissionReservation{
			token, lease.leaseId, admission, [](SubmissionAdmissionState* cell) noexcept {
				auto* registry = const_cast<Impl*>(static_cast<const Impl*>(cell->registryOwner));
				const auto result = registry->publishAdmission(
					cell, cell->token, cell->token, cell->leaseId, cell->payloadIdentity,
					SubmissionAdmissionDisposition::Quarantined);
				if (!result)
					::FlowUi::detail::reportErrorEvent(
						{.error = result.error(), .kind = ErrorEventKind::Reported});
			}};
	} catch (...) {
		return unexpectedError(
			::FlowUi::detail::currentExceptionError(ErrorSite::StorageNoteSubmission));
	}
}

Status FlowStorageSystem::commitSubmission(SubmissionReservation&& admission,
										   SubmissionToken receipt) noexcept {
	SubmissionReservation owned{std::move(admission)};
	auto* cell = owned.admission_;
	const auto token = owned.submission_;
	const auto leaseId = owned.readLeaseId_;
	if (token.domainIdentity != impl_->domainIdentity ||
		!impl_->admissionRegistryOpen.load(std::memory_order_acquire))
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
	owned.admission_ = nullptr;
	owned.abandon_ = nullptr;
	return impl_->publishAdmission(cell, token, receipt, leaseId);
}

Status FlowStorageSystem::abortSubmission(SubmissionReservation&& admission) noexcept {
	if (admission.submission_.domainIdentity != impl_->domainIdentity ||
		!impl_->admissionRegistryOpen.load(std::memory_order_acquire))
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
	SubmissionReservation reservation{std::move(admission)};
	std::scoped_lock lock(impl_->mutex);
	Impl::SubmissionRecord* record = impl_->findSubmission(reservation.submission());
	if (!record || record->state != Impl::SubmissionState::Reserved || !reservation.admission_ ||
		record->admission != reservation.admission_ ||
		record->leaseId != reservation.readLeaseId()) {
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
	}
	const auto foundWindow = impl_->windows.find(record->token.window);
	if (foundWindow == impl_->windows.end() ||
		record->token.frameSlot >= foundWindow->second->desc.framesInFlight) {
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
	}
	Impl::FrameState& frame = *foundWindow->second->frames[Impl::accountingSlot(
		*foundWindow->second, record->token.frameSlot, record->token.scope)];
	if (frame.reservedSerial != record->token.serial || frame.leaseId != record->leaseId) {
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
	}
	reservation.abandon_ = nullptr;
	reservation.admission_ = nullptr;
	frame.reservedSerial = 0;
	impl_->reservedRetirementCapacity -= record->retirementCapacity;
	record->retirementCapacity = 0;
	record->state = Impl::SubmissionState::ResolvedNoWork;
	impl_->advanceCompletionWatermark();
	return {};
}

void FlowStorageSystem::quarantineSubmission(SubmissionReservation&& admission) noexcept {
	SubmissionReservation owned{std::move(admission)};
	auto* cell = owned.admission_;
	const auto token = owned.submission_;
	const auto leaseId = owned.readLeaseId_;
	if (!cell || token.domainIdentity != impl_->domainIdentity ||
		!impl_->admissionRegistryOpen.load(std::memory_order_acquire))
		return;
	owned.admission_ = nullptr;
	owned.abandon_ = nullptr;
	if (!impl_->publishAdmission(cell, token, token, leaseId, nullptr,
								 SubmissionAdmissionDisposition::Quarantined))
		return;
}

SubmissionToken FlowStorageSystem::noteSubmission(const FrameReadLease& lease) {
	auto result = reserveSubmission(lease);
	if (!result)
		throw FlowUiException(result.error());
	const SubmissionToken token = result->submission();
	const Status committed = commitSubmission(std::move(*result), token);
	if (!committed)
		throw FlowUiException(committed.error());
	return token;
}

void FlowStorageSystem::noteCompleted(CompletionProof proof) {
	const auto submission = proof.submission();
	if (submission.scope == FrameScope::IndependentJob) {
		std::scoped_lock lock(impl_->mutex);
		auto* record = impl_->findSubmission(submission);
		if (!record || record->state != Impl::SubmissionState::Accepted)
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteCompletion);
		record->state = Impl::SubmissionState::Completed;
		impl_->advanceCompletionWatermark();
#if FLOWUI_CONFIG_DEV_MODE
		impl_->telemetry.completedSubmissionSerial = impl_->completedWatermark;
#endif
		return;
	}
	if (submission.scope == FrameScope::TransferJob) {
		const auto completed = finishUpload(submission, true);
		if (!completed)
			throw FlowUiException(completed.error());
		return;
	}
	std::scoped_lock lock(impl_->mutex);
	Impl::SubmissionRecord* record = impl_->findSubmission(submission);
	if (!record || record->state != Impl::SubmissionState::Accepted) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteCompletion);
	}
	const auto foundWindow = impl_->windows.find(submission.window);
	if (foundWindow == impl_->windows.end() ||
		submission.frameSlot >= foundWindow->second->desc.framesInFlight) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteCompletion);
	}
	Impl::FrameState& frame = *foundWindow->second->frames[Impl::accountingSlot(
		*foundWindow->second, submission.frameSlot, submission.scope)];
	if (frame.inFlightSerial != submission.serial) {
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteCompletion);
	}
	frame.inFlightSerial = 0;
	record->state = Impl::SubmissionState::Completed;
	FLOWUI_MEMORY_DEMAND_RECORD(
		impl_->capacity_demand,
		FlowUi::detail::InitialCapacityTarget::storage_completed_submissions,
		impl_->submissions.size());
	impl_->advanceCompletionWatermark();
#if FLOWUI_CONFIG_DEV_MODE
	impl_->telemetry.completedSubmissionSerial = impl_->completedWatermark;
#endif
	for (auto window = impl_->windows.begin(); window != impl_->windows.end();) {
		bool anyOutstanding = false;
		for (const auto& slot : window->second->frames)
			anyOutstanding = anyOutstanding || slot->active || slot->inFlightSerial != 0 ||
							 slot->reservedSerial != 0;
		if (window->second->closing && !anyOutstanding &&
			window->second->retireAfter <= impl_->completedWatermark)
			window = impl_->windows.erase(window);
		else
			++window;
	}
#if FLOWUI_CONFIG_DEV_MODE
	impl_->telemetry.windowCount = static_cast<uint32_t>(impl_->windows.size());
#endif
}

SubmissionSerial FlowStorageSystem::completedSerial() const noexcept {
	std::scoped_lock lock(impl_->mutex);
	return impl_->completedWatermark;
}

void FlowStorageSystem::retire(const RetirementRequest& request) {
	switch (request.kind) {
	case RetirementKind::RendererObject:
		releaseNativeGroupRegistration(RendererObjectHandle::fromPacked(request.packedHandle),
									   request.retireAfter);
		break;
	case RetirementKind::Blob: releaseBlob(BlobHandle::fromPacked(request.packedHandle), request.retireAfter); break;
	case RetirementKind::Buffer: releaseBuffer(BufferHandle::fromPacked(request.packedHandle), request.retireAfter); break;
	case RetirementKind::Image: releaseImage(ImageHandle::fromPacked(request.packedHandle), request.retireAfter); break;
	case RetirementKind::ImageView: releaseImageView(ImageViewHandle::fromPacked(request.packedHandle), request.retireAfter); break;
	case RetirementKind::Sampler: releaseSampler(SamplerHandle::fromPacked(request.packedHandle), request.retireAfter); break;
	case RetirementKind::Texture: {
		std::scoped_lock lock(impl_->mutex);
		impl_->requireSharedMutationPhase();
		const TextureHandle handle = TextureHandle::fromPacked(request.packedHandle);
		if (!impl_->validTexture(handle)) return;
		Impl::TextureColdRecord& cold = impl_->textureCold[handle.index];
		if (!cold.published) return;
		impl_->reserveRetirements(1u);
		impl_->textureByKey.erase(cold.key);
		cold.published = false;
		impl_->releaseTextureReference(handle, request.retireAfter);
		break;
	}
	case RetirementKind::RendererBinding:
		releaseRendererBinding(RendererBindingHandle::fromPacked(request.packedHandle),
							   request.retireAfter);
		break;
	}
}

void FlowStorageSystem::collect() {
	std::unique_lock lock(impl_->mutex);
	impl_->requireSharedMutationPhase();
	while (true) {
		size_t readyCount = 0;
		size_t nativeGroupCount = 0;
		size_t nativeDependencyCount = 0;
		size_t blobCount = 0;
		size_t bufferCount = 0;
		size_t imageCount = 0;
		size_t imageViewCount = 0;
		size_t samplerCount = 0;
		size_t textureCount = 0;
		size_t bindingDestinationCount = 0;
		size_t bindingDependencyCount = 0;
		for (const Impl::RetirementRecord& retired : impl_->retirements) {
			if (retired.request.retireAfter > impl_->completedWatermark)
				continue;
			++readyCount;
			switch (retired.request.kind) {
			case RetirementKind::RendererObject: {
				++nativeGroupCount;
				const auto handle = RendererObjectHandle::fromPacked(retired.request.packedHandle);
				if (impl_->validNativeGroup(handle))
					nativeDependencyCount += impl_->nativeGroups[handle.index].dependencies.size();
				break;
			}
			case RetirementKind::Blob:
				++blobCount;
				break;
			case RetirementKind::Buffer:
				++bufferCount;
				break;
			case RetirementKind::Image:
				++imageCount;
				break;
			case RetirementKind::ImageView:
				++imageViewCount;
				break;
			case RetirementKind::Sampler:
				++samplerCount;
				break;
			case RetirementKind::Texture: {
				++textureCount;
				const auto handle = TextureHandle::fromPacked(retired.request.packedHandle);
				if (impl_->validTexture(handle) &&
					impl_->textureCold[handle.index].sourcePublication)
					++nativeDependencyCount;
				break;
			}
			case RetirementKind::RendererBinding: {
				++bindingDestinationCount;
				const auto handle = RendererBindingHandle::fromPacked(retired.request.packedHandle);
				if (impl_->validRendererBinding(handle))
					bindingDependencyCount = checkedSize(checkedAdd(
						bindingDependencyCount,
						impl_->rendererBindings[handle.index].bindingDependencies.size()));
				break;
			}
			}
		}
		if (readyCount == 0)
			break;
		auto reserveAdditional = [](auto& values, size_t count) {
			if (count > values.max_size() - values.size()) {
				storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageCollect);
			}
			values.reserve(values.size() + count);
		};
		reserveAdditional(impl_->freeNativeGroups, nativeGroupCount);
		reserveAdditional(impl_->freeBlobs, blobCount);
		reserveAdditional(impl_->freeBuffers, bufferCount);
		reserveAdditional(impl_->freeImages, imageCount);
		reserveAdditional(impl_->freeImageViews, imageViewCount);
		reserveAdditional(impl_->freeSamplers, samplerCount);
		reserveAdditional(impl_->freeTextures, textureCount);
		reserveAdditional(impl_->freeRendererBindings, bindingDestinationCount);
		for (auto& [_, window] : impl_->windows) {
			reserveAdditional(window->freeDescriptorIndices, textureCount);
		}
		if (readyCount > std::numeric_limits<size_t>::max() / 2u) {
			storageError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageCollect);
		}
		impl_->reserveRetirements(checkedSize(
			checkedAdd(checkedAdd(readyCount * 2u, checkedMultiply(bindingDependencyCount, 2u)),
					   nativeDependencyCount)));
		std::vector<Impl::RetirementRecord> ready;
		ready.reserve(readyCount);
		auto pending = std::remove_if(
			impl_->retirements.begin(), impl_->retirements.end(), [&](Impl::RetirementRecord& retired) {
				if (retired.request.retireAfter > impl_->completedWatermark) return false;
				ready.push_back(std::move(retired));
				return true;
			});
		FLOWUI_MEMORY_DEMAND_RECORD(impl_->capacity_demand,
									FlowUi::detail::InitialCapacityTarget::storage_retirements,
									impl_->retirements.size());
		impl_->retirements.erase(pending, impl_->retirements.end());
		for (const Impl::RetirementRecord& retired : ready) {
			if (retired.request.kind != RetirementKind::RendererObject) {
				impl_->destroyRetired(retired, lock);
				continue;
			}
			const auto handle = RendererObjectHandle::fromPacked(retired.request.packedHandle);
			if (!impl_->validNativeGroup(handle))
				continue;
			auto group = std::move(impl_->nativeGroups[handle.index]);
			impl_->nativeGroups[handle.index] =
				Impl::NativeGroupRecord{.generation = nextGeneration(group.generation)};
			impl_->freeNativeGroups.emplace_back(handle.index);
			// The detached candidate still owns its native payload and dependency holds.
			// Native teardown may call into storage; do not hold its broad metadata lock.
			lock.unlock();
			group.destroy(group.memory.data);
			lock.lock();
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
			impl_->recordNativeGroupLifetime(group, devSystems::MemoryOperation::GpuDestroy);
#endif
			impl_->gpuRetiredBytes -=
				std::min(impl_->gpuRetiredBytes, group.nativeAllocation.allocatedBytes);
#if FLOWUI_CONFIG_DEV_MODE
			if (group.nativeAllocation.allocatedBytes != 0) {
				++impl_->telemetry.gpuDestroyCount;
				impl_->telemetry.cumulativeGpuDestroyedBytes +=
					group.nativeAllocation.allocatedBytes;
			}
#endif
			for (const auto dependency : group.dependencies)
				impl_->releaseUsed({dependency.kind, dependency.packedHandle},
								   retired.request.retireAfter);
			releasePersistent(group.memory);
		}
	}
}

void FlowStorageSystem::trim(uint64_t targetBytes) {
	std::scoped_lock lock(impl_->mutex);
	if (targetBytes == 0) return;
	uint64_t released = 0;
	for (auto& [_, window] : impl_->windows) {
		for (auto& frame : window->frames) {
			if (frame->active || frame->inFlightSerial != 0) continue;
			uint64_t before = frame->transient.capacity() + frame->decode.capacity() + frame->upload.capacity();
			for (const auto& worker : frame->workers) before += worker->capacity();
			frame->transient.trimOverflow();
			frame->decode.trimOverflow();
			frame->upload.trimOverflow();
			for (auto& worker : frame->workers) worker->trimOverflow();
			uint64_t after = frame->transient.capacity() + frame->decode.capacity() + frame->upload.capacity();
			for (const auto& worker : frame->workers) after += worker->capacity();
			released += before - std::min(before, after);
			if (released >= targetBytes) return;
		}
	}
}

StorageStats FlowStorageSystem::stats() const {
#if !FLOWUI_CONFIG_DEV_MODE
	return {};
#else
	std::scoped_lock lock(impl_->mutex);
	StorageStats result = impl_->telemetry;
	result.gpuLiveBytes = impl_->gpuLiveBytes;
	result.gpuRetiredBytes = impl_->gpuRetiredBytes;
	result.gpuAllocationCount = impl_->pendingTransferJobs.size() +
								impl_->quarantinedUploads.size() +
								(impl_->activeTransfer ? 1u : 0u);
	for (size_t index = 1u; index < impl_->buffers.size(); ++index) {
		if (impl_->buffers[index].state != ResourceState::Invalid) ++result.gpuAllocationCount;
	}
	for (size_t index = 1u; index < impl_->images.size(); ++index) {
		if (impl_->images[index].state != ResourceState::Invalid) ++result.gpuAllocationCount;
	}
	result.cpuSoftBudgetBytes = impl_->cpuSoftBudgetBytes;
	result.gpuSoftBudgetBytes = impl_->gpuSoftBudgetBytes;
	for (size_t index = 0; index < static_cast<size_t>(MemoryClass::Count); ++index) {
		const MemoryClass memoryClass = static_cast<MemoryClass>(index);
		MemoryClassStats combined = impl_->persistentPool.classStats(memoryClass);
		const MemoryClassStats stringValues = impl_->stringPool.classStats(memoryClass);
		combined.liveBytes += stringValues.liveBytes;
		combined.peakLiveBytes += stringValues.peakLiveBytes;
		combined.allocationCount += stringValues.allocationCount;
		combined.cumulativeAllocationCount += stringValues.cumulativeAllocationCount;
		combined.cumulativeAllocatedBytes += stringValues.cumulativeAllocatedBytes;
		combined.cumulativeLogicalReleasedBytes += stringValues.cumulativeLogicalReleasedBytes;
		combined.logicalReleaseCount += stringValues.logicalReleaseCount;
		result.cpu[index] = combined;
	}
	auto& persistent = result.cpu[static_cast<size_t>(MemoryClass::Persistent)];
	persistent.reservedBytes = impl_->persistentPool.reservedBytes();
	persistent.committedBytes = persistent.reservedBytes;
	persistent.reusableBytes = impl_->persistentPool.freeBytes();
	persistent.largestReusableBlockBytes = impl_->persistentPool.largestFreeBlock();
	persistent.growthCount = impl_->persistentPool.growthCount();
	persistent.backingAllocationCount = impl_->persistentPool.slabCount();
	auto& strings = result.cpu[static_cast<size_t>(MemoryClass::StringPool)];
	strings.reservedBytes = impl_->stringPool.reservedBytes();
	strings.committedBytes = strings.reservedBytes;
	strings.reusableBytes = impl_->stringPool.freeBytes();
	strings.largestReusableBlockBytes = impl_->stringPool.largestFreeBlock();
	strings.growthCount = impl_->stringPool.growthCount();
	strings.backingAllocationCount = impl_->stringPool.slabCount();

	auto addArena = [&](MemoryClass memoryClass, const LinearArena& arena) {
		MemoryClassStats& values = result.cpu[static_cast<size_t>(memoryClass)];
		values.reservedBytes += arena.capacity();
		values.committedBytes += arena.capacity();
		values.liveBytes += arena.liveBytes();
		values.peakLiveBytes += arena.highWater();
		values.reusableBytes += arena.reusableBytes();
		values.largestReusableBlockBytes = std::max(
			values.largestReusableBlockBytes, arena.largestReusableBlock());
		values.paddingBytes += arena.paddingBytes();
		values.allocationCount += arena.allocationCount();
		values.cumulativeAllocationCount += arena.cumulativeAllocationCount();
		values.growthCount += arena.growthCount();
		values.cumulativeAllocatedBytes += arena.cumulativeAllocatedBytes();
		values.cumulativeLogicalReleasedBytes += arena.cumulativeLogicalReleasedBytes();
		values.cumulativePhysicalReleasedBytes += arena.cumulativePhysicalReleasedBytes();
		values.logicalReleaseCount += arena.logicalReleaseCount();
		values.physicalReleaseCount += arena.physicalReleaseCount();
		values.resetCount += arena.resetCount();
		values.backingAllocationCount += arena.pageCount();
	};
	for (const auto& [_, window] : impl_->windows) {
		for (const auto& frame : window->frames) {
			addArena(MemoryClass::FrameTransient, frame->transient);
			addArena(MemoryClass::DecodeTransient, frame->decode);
			addArena(MemoryClass::UploadStaging, frame->upload);
			for (const auto& worker : frame->workers) {
				addArena(MemoryClass::WorkerTransient, *worker);
			}
		}
	}
	MemoryClassStats& metadata = result.cpu[static_cast<size_t>(MemoryClass::ResourceMetadata)];
	const uint64_t metadataCapacity = impl_->resourceMetadataCapacityBytes();
	const uint64_t metadataLive = impl_->resourceMetadataLiveBytes();
	impl_->resourceMetadataPeakBytes = std::max(impl_->resourceMetadataPeakBytes, metadataLive);
	metadata.reservedBytes += metadataCapacity;
	metadata.committedBytes += metadataCapacity;
	metadata.liveBytes += metadataLive;
	metadata.peakLiveBytes = std::max(metadata.peakLiveBytes, impl_->resourceMetadataPeakBytes);
	metadata.reusableBytes += metadataCapacity - std::min(metadataCapacity, metadataLive);
	return result;
#endif
}

ResourceStats FlowStorageSystem::resourceStats(ResourceKind kind) const {
#if !FLOWUI_CONFIG_DEV_MODE
	return ResourceStats{.kind = kind};
#else
	std::scoped_lock lock(impl_->mutex);
	ResourceStats result{};
	result.kind = kind;
	auto add = [&](ResourceState state, uint64_t bytes) {
		if (state == ResourceState::Invalid) { ++result.free; return; }
		++result.live;
		if (state == ResourceState::Retiring) result.retiredBytes += bytes;
		else result.liveBytes += bytes;
		switch (state) {
		case ResourceState::Queued:
		case ResourceState::Decoding:
		case ResourceState::Uploading: ++result.queued; break;
		case ResourceState::Ready: ++result.ready; break;
		case ResourceState::Failed: ++result.failed; break;
		case ResourceState::Retiring: ++result.retiring; break;
		default: break;
		}
	};
	switch (kind) {
	case ResourceKind::CpuBlob:
		result.slots = static_cast<uint32_t>(impl_->blobs.size() - 1u);
		for (size_t i = 1; i < impl_->blobs.size(); ++i) add(impl_->blobs[i].state, impl_->blobs[i].memory.size);
		break;
	case ResourceKind::GpuBuffer:
		result.slots = static_cast<uint32_t>(impl_->buffers.size() - 1u);
		for (size_t i = 1; i < impl_->buffers.size(); ++i)
			add(impl_->buffers[i].state, impl_->buffers[i].allocationBytes);
		break;
	case ResourceKind::GpuImage:
		result.slots = static_cast<uint32_t>(impl_->images.size() - 1u);
		for (size_t i = 1; i < impl_->images.size(); ++i) add(impl_->images[i].state, impl_->images[i].byteSize);
		break;
	case ResourceKind::ImageView:
		result.slots = static_cast<uint32_t>(impl_->imageViews.size() - 1u);
		for (size_t i = 1; i < impl_->imageViews.size(); ++i) add(impl_->imageViews[i].state, 0);
		break;
	case ResourceKind::Sampler:
		result.slots = static_cast<uint32_t>(impl_->samplers.size() - 1u);
		for (size_t i = 1; i < impl_->samplers.size(); ++i) add(impl_->samplers[i].state, 0);
		break;
	case ResourceKind::TextureView:
		result.slots = static_cast<uint32_t>(impl_->textureHot.size() - 1u);
		for (size_t i = 1; i < impl_->textureHot.size(); ++i) add(impl_->textureHot[i].state, 0);
		break;
	case ResourceKind::RendererTransfer:
		result.slots = static_cast<uint32_t>(impl_->pendingTransferJobs.size() +
											 impl_->quarantinedUploads.size() +
											 (impl_->activeTransfer ? 1u : 0u));
		for (const auto& job : impl_->pendingTransferJobs)
			add(ResourceState::Uploading, job->allocation.allocatedBytes);
		if (impl_->activeTransfer)
			add(ResourceState::Uploading, impl_->activeTransfer->allocation.allocatedBytes);
		for (const auto& transfer : impl_->quarantinedUploads)
			add(ResourceState::Uploading, transfer.allocation.allocatedBytes);
		break;
	case ResourceKind::RendererObject:
		result.slots = static_cast<uint32_t>(impl_->nativeGroups.size() - 1);
		for (size_t index = 1; index < impl_->nativeGroups.size(); ++index)
			add(impl_->nativeGroups[index].state,
				impl_->nativeGroups[index].nativeAllocation.allocatedBytes);
		break;
	case ResourceKind::RendererBinding:
		result.slots = static_cast<uint32_t>(impl_->rendererBindings.size() - 1u);
		for (size_t i = 1; i < impl_->rendererBindings.size(); ++i)
			add(impl_->rendererBindings[i].state, 0);
		break;
	case ResourceKind::UiElementState:
	case ResourceKind::UiElementResources:
		result.slots = static_cast<uint32_t>(impl_->persistentRecords.size() - 1u);
		for (size_t i = 1; i < impl_->persistentRecords.size(); ++i) {
			const Impl::PersistentRecord& record = impl_->persistentRecords[i];
			if (record.kind == kind) add(record.state, record.memory.size);
		}
		break;
	case ResourceKind::UiContext:
	case ResourceKind::UiInteractionState:
	case ResourceKind::ImageAsset:
	case ResourceKind::FontFamily:
	case ResourceKind::FontFace:
	case ResourceKind::FontAtlas:
	case ResourceKind::SvgDocument:
	case ResourceKind::IconAtlasPage:
	case ResourceKind::IconVariant:
	case ResourceKind::InputField:
	case ResourceKind::ShortcutRegistration:
	case ResourceKind::PopupManager:
	case ResourceKind::Viewport:
	case ResourceKind::ViewportTarget:
	case ResourceKind::ManagerRoot:
	case ResourceKind::UiTheme:
	case ResourceKind::ActionManager:
	case ResourceKind::AppActionBinding:
		result.slots = static_cast<uint32_t>(impl_->managerRecords.size() - 1u);
		for (size_t i = 1; i < impl_->managerRecords.size(); ++i) {
			const Impl::ManagerRecord& record = impl_->managerRecords[i];
			if (record.kind == kind) add(record.state, record.memory.size);
		}
		break;
	default: break;
	}
	return result;
#endif
}

#if FLOWUI_CONFIG_DEV_MODE
void FlowStorageSystem::appendMemorySnapshot(
	const StorageMemorySnapshotRequest& request,
	StorageMemorySnapshot& destination) const {
	const auto started = std::chrono::steady_clock::now();
	std::scoped_lock lock(impl_->mutex);
	const auto lockedAt = std::chrono::steady_clock::now();

	destination.windows.clear();
	destination.allocators.clear();
	destination.capacity_demands.clear();
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	const auto append_demand = [&](FlowUi::detail::InitialCapacityTarget target,
								   const auto& container, uint64_t sentinel = 0) {
		uint64_t capacity = container.size(),
				 bytes = container.size() *
						 sizeof(typename std::decay_t<decltype(container)>::value_type);
		if constexpr (requires { container.capacity(); }) {
			capacity = container.capacity();
			bytes = capacity * sizeof(typename std::decay_t<decltype(container)>::value_type);
		} else if constexpr (requires { container.bucket_count(); }) {
			capacity = container.bucket_count();
			bytes += capacity * sizeof(void*);
		}
		const uint64_t count = container.size() > sentinel ? container.size() - sentinel : 0;
		destination.capacity_demands.emplace_back(StorageCapacityDemand{
			FlowUi::detail::initial_capacity_definitions[static_cast<size_t>(target)].id(),
			impl_->capacity_demand.consume(target, count), capacity, bytes});
	};
	std::vector<StorageCapacityDemand> pool_demands;
	impl_->persistentPool.append_capacity_demands(pool_demands);
	impl_->stringPool.append_capacity_demands(pool_demands);
	for (const auto& demand : pool_demands) {
		const auto found =
			std::find_if(destination.capacity_demands.begin(), destination.capacity_demands.end(),
						 [&](const auto& existing) { return existing.target == demand.target; });
		if (found == destination.capacity_demands.end())
			destination.capacity_demands.emplace_back(demand);
		else {
			found->entries = std::max(found->entries, demand.entries);
			found->capacity = std::max(found->capacity, demand.capacity);
		}
	}
	uint64_t pages_max = 0;
	for (const auto& [window_id, window] : impl_->windows)
		for (const auto& frame : window->frames) {
			pages_max = std::max<uint64_t>({pages_max, frame->transient.pageCount(),
											frame->decode.pageCount(), frame->upload.pageCount()});
			for (const auto& worker : frame->workers)
				pages_max = std::max<uint64_t>(pages_max, worker->pageCount());
		}
	destination.capacity_demands.emplace_back(StorageCapacityDemand{
		FlowUi::detail::initial_capacity_definitions
			[static_cast<size_t>(FlowUi::detail::InitialCapacityTarget::allocator_arena_pages)]
				.id(),
		pages_max, 0, 0});
	for (const auto& [window_id, window] : impl_->windows) {
		uint64_t used_max = 0, writes_max = 0;
		for (const auto& frame : window->frames) {
			used_max =
				std::max(used_max, frame->capacity_demand.consume(
									   FlowUi::detail::InitialCapacityTarget::frame_used_resources,
									   frame->used.size()));
			writes_max = std::max(writes_max,
								  frame->capacity_demand.consume(
									  FlowUi::detail::InitialCapacityTarget::frame_pending_writes,
									  frame->pendingBufferWrites.size()));
		}
		destination.capacity_demands.emplace_back(StorageCapacityDemand{
			FlowUi::detail::initial_capacity_definitions
				[static_cast<size_t>(FlowUi::detail::InitialCapacityTarget::frame_used_resources)]
					.id(),
			used_max, 0, 0, window_id});
		destination.capacity_demands.emplace_back(StorageCapacityDemand{
			FlowUi::detail::initial_capacity_definitions
				[static_cast<size_t>(FlowUi::detail::InitialCapacityTarget::frame_pending_writes)]
					.id(),
			writes_max, 0, 0, window_id});
	}
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_blobs, impl_->blobs, 1);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_buffers, impl_->buffers, 1);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_images, impl_->images, 1);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_image_views, impl_->imageViews, 1);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_samplers, impl_->samplers, 1);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_textures, impl_->textureHot, 1);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_renderer_objects,
				  impl_->nativeGroups, 1);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_manager_records,
				  impl_->managerRecords, 1);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_persistent_records,
				  impl_->persistentRecords, 1);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_windows, impl_->windows, 0);

	append_demand(FlowUi::detail::InitialCapacityTarget::storage_strings, impl_->strings, 1);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_string_ids, impl_->stringIds, 0);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_texture_lookup,
				  impl_->textureByKey, 0);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_sampler_lookup,
				  impl_->samplerByKey, 0);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_upload_states, impl_->uploadStates,
				  0);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_completed_submissions,
				  impl_->submissions, 0);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_diagnostics,
				  impl_->diagnosticMarks, 0);
	append_demand(FlowUi::detail::InitialCapacityTarget::storage_retirements, impl_->retirements,
				  0);
#endif
	destination.individualResources.clear();
	destination.resources.fill({});
	destination.flags.set_flag(FlowUi::detail::storage::StorageMemorySnapshot::Flag::includes_resource_kinds,
		request.includeResourceKinds);
	destination.flags.set_flag(FlowUi::detail::storage::StorageMemorySnapshot::Flag::includes_windows,
		request.includeWindows);
	destination.flags.set_flag(FlowUi::detail::storage::StorageMemorySnapshot::Flag::includes_individual_resources,
		request.detail == StorageMemoryDetail::IndividualResources);
	destination.flags.set_flag(FlowUi::detail::storage::StorageMemorySnapshot::Flag::resource_metadata_estimated,
		true);
	destination.totals = stats();
	destination.resourceMetadataBytes = impl_->resourceMetadataCapacityBytes();
	destination.resourceMetadataLiveBytes = impl_->resourceMetadataLiveBytes();

	if (request.includeResourceKinds) {
		for (size_t index = 0; index < static_cast<size_t>(ResourceKind::Count); ++index) {
			destination.resources[index] = resourceStats(static_cast<ResourceKind>(index));
		}
	}

	auto appendPool = [&](MemoryClass memoryClass, const PersistentPool& pool) {
		destination.allocators.push_back(StorageAllocatorSnapshot{
			.reservedBytes = pool.reservedBytes(),
			.liveBytes = pool.liveBytes(),
			.peakLiveBytes = pool.peakLiveBytes(),
			.reusableBytes = pool.freeBytes(),
			.largestReusableBlockBytes = pool.largestFreeBlock(),
			.cumulativeAllocatedBytes = pool.cumulativeAllocatedBytes(),
			.cumulativeLogicalReleasedBytes = pool.cumulativeLogicalReleasedBytes(),
			.cumulativePhysicalReleasedBytes = pool.cumulativePhysicalReleasedBytes(),
			.allocationCount = pool.allocationCount(),
			.cumulativeAllocationCount = pool.allocationOps(),
			.logicalReleaseCount = pool.logicalReleaseOps(),
			.physicalReleaseCount = pool.physicalReleaseOps(),
			.growthCount = pool.growthCount(),
			.mutationSequence = pool.mutationSequence(),
			.kind = StorageAllocatorKind::PersistentPool,
			.memoryClass = memoryClass,
			.backingAllocationCount = pool.slabCount(),});
	};
	appendPool(MemoryClass::Persistent, impl_->persistentPool);
	appendPool(MemoryClass::StringPool, impl_->stringPool);

	destination.allocators.push_back(StorageAllocatorSnapshot{
		.reservedBytes = destination.resourceMetadataBytes,
		.liveBytes = destination.resourceMetadataLiveBytes,
		.reusableBytes = destination.resourceMetadataBytes - std::min(
			destination.resourceMetadataBytes, destination.resourceMetadataLiveBytes),
		.kind = StorageAllocatorKind::ResourceMetadata,
		.memoryClass = MemoryClass::ResourceMetadata,});

	auto appendArena = [&](MemoryClass memoryClass, WindowId window, uint32_t frameSlot,
						   uint32_t workerIndex, const LinearArena& arena,
						   FrameScope scope = FrameScope::WindowFrame) {
		destination.allocators.push_back(StorageAllocatorSnapshot{
			.window = window,
			.reservedBytes = arena.capacity(),
			.liveBytes = arena.liveBytes(),
			.peakLiveBytes = arena.highWater(),
			.reusableBytes = arena.reusableBytes(),
			.largestReusableBlockBytes = arena.largestReusableBlock(),
			.paddingBytes = arena.paddingBytes(),
			.cumulativeAllocatedBytes = arena.cumulativeAllocatedBytes(),
			.cumulativeLogicalReleasedBytes = arena.cumulativeLogicalReleasedBytes(),
			.cumulativePhysicalReleasedBytes = arena.cumulativePhysicalReleasedBytes(),
			.allocationCount = arena.allocationCount(),
			.cumulativeAllocationCount = arena.cumulativeAllocationCount(),
			.logicalReleaseCount = arena.logicalReleaseCount(),
			.physicalReleaseCount = arena.physicalReleaseCount(),
			.growthCount = arena.growthCount(),
			.resetCount = arena.resetCount(),
			.mutationSequence = arena.mutationSequence(),
			.kind = StorageAllocatorKind::LinearArena,
			.memoryClass = memoryClass,
			.frameSlot = frameSlot,
			.workerIndex = workerIndex,
			.backingAllocationCount = arena.pageCount(),
			.frameScope = scope,
		});
	};

	if (request.includeWindows) destination.windows.reserve(impl_->windows.size());
	for (const auto& [windowId, window] : impl_->windows) {
		if (request.includeWindows) destination.windows.push_back(windowSnapshot(windowId));
		for (uint32_t slot = 0u; slot < window->frames.size(); ++slot) {
			const Impl::FrameState& frame = *window->frames[slot];
			appendArena(MemoryClass::FrameTransient, windowId, slot % window->desc.framesInFlight,
						InvalidIndex, frame.transient,
						slot < window->desc.framesInFlight ? FrameScope::WindowFrame
														   : FrameScope::OffscreenJob);
			appendArena(MemoryClass::DecodeTransient, windowId, slot % window->desc.framesInFlight,
						InvalidIndex, frame.decode,
						slot < window->desc.framesInFlight ? FrameScope::WindowFrame
														   : FrameScope::OffscreenJob);
			appendArena(MemoryClass::UploadStaging, windowId, slot % window->desc.framesInFlight,
						InvalidIndex, frame.upload,
						slot < window->desc.framesInFlight ? FrameScope::WindowFrame
														   : FrameScope::OffscreenJob);
			for (uint32_t worker = 0u; worker < frame.workers.size(); ++worker) {
				appendArena(MemoryClass::WorkerTransient, windowId,
							slot % window->desc.framesInFlight, worker, *frame.workers[worker],
							slot < window->desc.framesInFlight ? FrameScope::WindowFrame
															   : FrameScope::OffscreenJob);
			}
		}
	}

	if (request.detail == StorageMemoryDetail::IndividualResources) {
		const auto memoryProperties = impl_->resourceOps.memoryProperties();
		const auto heapForType = [&](uint32_t memoryTypeIndex) {
			return memoryTypeIndex < memoryProperties.memoryTypeCount
					   ? memoryProperties.heapIndices[memoryTypeIndex]
					   : InvalidIndex;
		};
		const auto include = [&](uint64_t bytes) {
			return bytes >= request.individualResourceThresholdBytes;
		};
		for (uint32_t index = 1u; index < impl_->blobs.size(); ++index) {
			const Impl::BlobRecord& record = impl_->blobs[index];
			if (record.state == ResourceState::Invalid || !include(record.memory.size)) continue;
			destination.individualResources.push_back(ResourceMemoryRecord{
				.lifetimeId = BlobHandle{index, record.generation}.packed(),
				.debugName = record.debugName,
				.requestedBytes = record.memory.size,
				.allocationBytes = record.memory.size,
				.retireAfter = record.lastUse,
				.kind = ResourceKind::CpuBlob,
				.state = record.state,});
		}
		const auto appendTransfer = [&](UploadTicket ticket, const auto& allocation) {
			if (!include(allocation.allocatedBytes))
				return;
			destination.individualResources.emplace_back(
				ResourceMemoryRecord{.lifetimeId = ticket.value,
									 .requestedBytes = allocation.allocatedBytes,
									 .allocationBytes = allocation.allocatedBytes,
									 .kind = ResourceKind::RendererTransfer,
									 .memoryTypeIndex = allocation.memoryTypeIndex,
									 .memoryHeapIndex = heapForType(allocation.memoryTypeIndex),
									 .state = ResourceState::Uploading});
		};
		for (const auto& job : impl_->pendingTransferJobs)
			appendTransfer(job->upload.ticket, job->allocation);
		if (impl_->activeTransfer)
			appendTransfer(impl_->activeTransfer->ticket, impl_->activeTransfer->allocation);
		for (const auto& transfer : impl_->quarantinedUploads)
			appendTransfer(transfer.upload.ticket, transfer.allocation);
		for (uint32_t index = 1u; index < impl_->nativeGroups.size(); ++index) {
			const auto& record = impl_->nativeGroups[index];
			if (record.state == ResourceState::Invalid ||
				(record.nativeAllocation.accuracy != NativeCostAccuracy::Unavailable &&
				 !include(record.nativeAllocation.allocatedBytes)))
				continue;
			destination.individualResources.emplace_back(ResourceMemoryRecord{
				.lifetimeId = RendererObjectHandle{index, record.generation}.packed(),
				.debugName = record.memory.tag.debugName,
				.window = record.window,
				.requestedBytes = record.nativeAllocation.allocatedBytes,
				.allocationBytes = record.nativeAllocation.allocatedBytes,
				.retireAfter = record.lastUse,
				.kind = ResourceKind::RendererObject,
				.state = record.state,
				.allocationBytesKnown =
					record.nativeAllocation.accuracy != NativeCostAccuracy::Unavailable,
				.allocationBytesEstimated =
					record.nativeAllocation.accuracy == NativeCostAccuracy::Estimated});
		}
		for (uint32_t index = 1u; index < impl_->buffers.size(); ++index) {
			const Impl::BufferRecord& record = impl_->buffers[index];
			if (record.state == ResourceState::Invalid || !include(record.allocationBytes)) continue;
			destination.individualResources.push_back(ResourceMemoryRecord{
				.lifetimeId = BufferHandle{index, record.generation}.packed(),
				.debugName = record.desc.debugName,
				.window = record.desc.window,
				.requestedBytes = record.size,
				.allocationBytes = record.allocationBytes,
				.retireAfter = record.lastUse,
				.kind = ResourceKind::GpuBuffer,
				.frameSlot = record.desc.frameSlot,
				.memoryTypeIndex = record.memoryTypeIndex,
				.memoryHeapIndex = heapForType(record.memoryTypeIndex),
				.state = record.state,});
		}
		for (uint32_t index = 1u; index < impl_->images.size(); ++index) {
			const Impl::ImageRecord& record = impl_->images[index];
			if (record.state == ResourceState::Invalid || !include(record.byteSize)) continue;
			destination.individualResources.push_back(ResourceMemoryRecord{
				.lifetimeId = ImageHandle{index, record.generation}.packed(),
				.debugName = record.desc.debugName,
				.window = record.desc.window,
				.requestedBytes = record.requestedBytes,
				.allocationBytes = record.byteSize,
				.retireAfter = record.lastUse,
				.kind = ResourceKind::GpuImage,
				.frameSlot = record.desc.frameSlot,
				.memoryTypeIndex = record.memoryTypeIndex,
				.memoryHeapIndex = heapForType(record.memoryTypeIndex),
				.state = record.state,});
		}
		for (uint32_t index = 1u; index < impl_->managerRecords.size(); ++index) {
			const Impl::ManagerRecord& record = impl_->managerRecords[index];
			if (record.state == ResourceState::Invalid || !include(record.memory.size)) continue;
			destination.individualResources.push_back(ResourceMemoryRecord{
				.lifetimeId = ManagerRecordHandle{index, record.generation}.packed(),
				.debugName = record.memory.tag.debugName,
				.window = record.key.window,
				.requestedBytes = record.memory.size,
				.allocationBytes = record.memory.size,
				.kind = record.kind,
				.state = record.state,});
		}
		for (uint32_t index = 1u; index < impl_->persistentRecords.size(); ++index) {
			const Impl::PersistentRecord& record = impl_->persistentRecords[index];
			if (record.state == ResourceState::Invalid || !include(record.memory.size)) continue;
			destination.individualResources.push_back(ResourceMemoryRecord{
				.lifetimeId = PersistentRecordHandle{index, record.generation}.packed(),
				.debugName = record.memory.tag.debugName,
				.window = record.window,
				.requestedBytes = record.memory.size,
				.allocationBytes = record.memory.size,
				.kind = record.kind,
				.state = record.state,
			});
		}
	}

	uint64_t signature = 14695981039346656037ull;
	const auto mix = [&](uint64_t value) {
		signature ^= value;
		signature *= 1099511628211ull;
	};
	for (const MemoryClassStats& values : destination.totals.cpu) {
		mix(values.reservedBytes);
		mix(values.liveBytes);
		mix(values.peakLiveBytes);
		mix(values.allocationCount);
		mix(values.cumulativeAllocationCount);
		mix(values.growthCount);
		mix(values.logicalReleaseCount);
		mix(values.physicalReleaseCount);
	}
	mix(destination.totals.gpuLiveBytes);
	mix(destination.totals.gpuRetiredBytes);
	mix(destination.totals.gpuCreateCount);
	mix(destination.totals.gpuRetireCount);
	mix(destination.totals.gpuDestroyCount);
	mix(destination.resourceMetadataBytes);
	if (destination.flags.has_flag(FlowUi::detail::storage::StorageMemorySnapshot::Flag::includes_resource_kinds)) {
		for (const ResourceStats& values : destination.resources) {
			mix(values.liveBytes);
			mix(values.retiredBytes);
			mix(values.live);
			mix(values.free);
			mix(values.queued);
			mix(values.ready);
			mix(values.failed);
			mix(values.retiring);
		}
	}
	if (signature != impl_->memorySnapshotSignature) {
		impl_->memorySnapshotSignature = signature;
		++impl_->memorySnapshotSequence;
	}
	destination.mutationSequence = impl_->memorySnapshotSequence;
	destination.snapshotLockWaitNs = static_cast<uint64_t>(
		std::chrono::duration_cast<std::chrono::nanoseconds>(lockedAt - started).count());
	destination.snapshotBuildNs = static_cast<uint64_t>(
		std::chrono::duration_cast<std::chrono::nanoseconds>(
			std::chrono::steady_clock::now() - lockedAt).count());
}
#endif

bool FlowStorageSystem::validateHandle(ResourceKind kind, uint32_t index, uint32_t generation) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	switch (kind) {
	case ResourceKind::RendererObject:
		return impl_->validNativeGroup({index, generation}) &&
			   impl_->nativeGroups[index].state == ResourceState::Ready;
	case ResourceKind::CpuBlob: {
		const BlobHandle handle{index, generation};
		return impl_->validBlob(handle) && impl_->blobs[index].state != ResourceState::Retiring;
	}
	case ResourceKind::GpuBuffer: return impl_->usableBuffer({index, generation});
	case ResourceKind::GpuImage: return impl_->usableImage({index, generation});
	case ResourceKind::ImageView: return impl_->usableImageView({index, generation});
	case ResourceKind::Sampler: return impl_->usableSampler({index, generation});
	case ResourceKind::TextureView: return impl_->usableTexture({index, generation});
	case ResourceKind::RendererBinding:
		return impl_->usableRendererBinding({index, generation});
	case ResourceKind::UiElementState:
	case ResourceKind::UiElementResources:
		return impl_->usablePersistentRecord({index, generation}, kind);
	case ResourceKind::UiContext:
	case ResourceKind::UiInteractionState:
	case ResourceKind::ImageAsset:
	case ResourceKind::FontFamily:
	case ResourceKind::FontFace:
	case ResourceKind::FontAtlas:
	case ResourceKind::SvgDocument:
	case ResourceKind::IconAtlasPage:
	case ResourceKind::IconVariant:
	case ResourceKind::InputField:
	case ResourceKind::ShortcutRegistration:
	case ResourceKind::PopupManager:
	case ResourceKind::Viewport:
	case ResourceKind::ViewportTarget:
	case ResourceKind::ManagerRoot:
	case ResourceKind::UiTheme:
		return impl_->usableManagerRecord({index, generation}, kind);
	default: return false;
	}
}

void FlowStorageSystem::setBudget(uint64_t cpuBytes, uint64_t gpuBytes) {
	std::scoped_lock lock(impl_->mutex);
	if (cpuBytes == 0 || gpuBytes == 0) storageError(ErrorCode::StorageConfigurationInvalid, ErrorSite::StorageSetBudget);
	if (impl_->persistentPool.liveBytes() + impl_->stringPool.liveBytes() > cpuBytes ||
		impl_->gpuLiveBytes + impl_->gpuRetiredBytes > gpuBytes) {
		storageError(ErrorCode::StorageBudgetExceeded, ErrorSite::StorageSetBudget);
	}
	impl_->cpuSoftBudgetBytes = cpuBytes;
	impl_->gpuSoftBudgetBytes = gpuBytes;
#if FLOWUI_CONFIG_DEV_MODE
	impl_->telemetry.cpuSoftBudgetBytes = cpuBytes;
	impl_->telemetry.gpuSoftBudgetBytes = gpuBytes;
#endif
}

RendererBindingHandle FlowStorageSystem::createRendererBinding(const RendererBindingDesc& desc) {
	std::scoped_lock lock(impl_->mutex);
	impl_->requireInitialized();
	impl_->requireMutationAdmission();
	impl_->requireSharedMutationPhase();
	auto& window = impl_->requireWindow(desc.window);
	const auto ownerHandle = RendererObjectHandle::fromPacked(desc.owner.packedHandle);
	if (!matchesNativeGroupDomain(desc.owner) || !impl_->validNativeGroup(ownerHandle) ||
		impl_->nativeGroups[ownerHandle.index].state != ResourceState::Ready ||
		impl_->nativeGroups[ownerHandle.index].bindingDestinationRegistered ||
		(desc.window != impl_->nativeGroups[ownerHandle.index].window &&
		 impl_->nativeGroups[ownerHandle.index].window != InvalidWindowId) ||
		desc.framesInFlight != window.desc.framesInFlight || desc.bindingCapacity == 0 ||
		desc.bindingCapacity != window.desc.maxTextureBindings ||
		desc.bindingCapacity < window.nextDescriptorIndex)
		storageError(ErrorCode::StoragePublicationFailed, ErrorSite::RendererPublishDescriptors);
	const size_t bindingCount =
		checkedSize(checkedMultiply(desc.framesInFlight, desc.bindingCapacity));
	std::vector<Impl::BindingDependencies> bindingDependencies(bindingCount);
	// Native group teardown owns these holds once the logical binding endpoint retires.
	// Pre-reserve their transfer before any native binding publication can occur.
	auto& owner = impl_->nativeGroups[ownerHandle.index];
	owner.dependencies.reserve(
		checkedSize(checkedAdd(owner.dependencies.size(), checkedMultiply(bindingCount, 2))));
	const RendererBindingHandle previous =
		desc.activateForWindow ? window.activeBindingDestination : RendererBindingHandle{};
	impl_->reserveRetirements(previous ? 1u : 0u);
	impl_->retainNativeGroup(ownerHandle);
	try {
		const uint32_t index =
			Impl::acquireIndex(impl_->rendererBindings, impl_->freeRendererBindings);
		auto& record = impl_->rendererBindings[index];
		const uint32_t generation = record.generation == 0 ? 1 : record.generation;
		record = Impl::RendererBindingRecord{.generation = generation,
											 .state = ResourceState::Ready,
											 .desc = desc,
											 .bindingDependencies = std::move(bindingDependencies),
											 .referenceCount = 1};
		owner.bindingDestinationRegistered = true;
		const RendererBindingHandle handle{index, generation};
		if (desc.activateForWindow) {
			window.activeBindingDestination = handle;
			for (auto& frame : window.frames) {
				for (auto& plan : frame->bindingPlans) {
					if (plan.bundle != previous)
						continue;
					impl_->releasePreparedBindingDependencies(plan);
					plan.bundle = handle;
					plan.appliedBindingRevisions.clear();
					plan.preparedBindingBatches.clear();
					plan.currentBindingBatch = 0;
					plan.bindingPlanId = 0;
				}
			}
			if (previous)
				impl_->releaseRendererBindingReference(previous, 0);
		}
		return handle;
	} catch (...) {
		impl_->releaseNativeGroupReference(ownerHandle, 0);
		throw;
	}
}

void FlowStorageSystem::releaseRendererBinding(RendererBindingHandle handle,
											   SubmissionSerial lastUse) {
	std::scoped_lock lock(impl_->mutex);
	if (impl_->validRendererBinding(handle)) {
		const WindowId windowId = impl_->rendererBindings[handle.index].desc.window;
		if (auto window = impl_->windows.find(windowId);
			window != impl_->windows.end() && window->second->activeBindingDestination == handle) {
			window->second->activeBindingDestination = {};
		}
	}
	impl_->releaseRendererBindingReference(handle, lastUse);
}

NativeBufferView FlowStorageSystem::nativeBuffer(BufferHandle handle) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->usableBuffer(handle)) return {};
	const Impl::BufferRecord& record = impl_->buffers[handle.index];
	return NativeBufferView{
		.nativeBuffer = impl_->resourceOps.bufferHandle(record.native),
		.size = record.size,
		.hostCoherent = impl_->resourceOps.allocationFacts(record.native).hostCoherent,
	};
}

NativeImageView FlowStorageSystem::nativeImage(ImageHandle handle) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->usableImage(handle)) return {};
	const Impl::ImageRecord& record = impl_->images[handle.index];
	return NativeImageView{
		.nativeImage = impl_->resourceOps.imageHandle(record.native),
		.nativeImageView = 0,
		.format = record.desc.format,
		.width = record.desc.width,
		.height = record.desc.height,
		.layers = record.desc.layers,
	};
}

NativeImageViewInfo FlowStorageSystem::nativeImageView(ImageViewHandle handle) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->usableImageView(handle)) return {};
	const Impl::ImageViewRecord& record = impl_->imageViews[handle.index];
	return NativeImageViewInfo{
		.nativeImageView = impl_->resourceOps.nativeView(record.native),
		.image = record.image,
	};
}

NativeSamplerInfo FlowStorageSystem::nativeSampler(SamplerHandle handle) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->usableSampler(handle)) return {};
	return NativeSamplerInfo{
		.nativeSampler = impl_->resourceOps.nativeView(impl_->samplers[handle.index].native),
	};
}

Result<RendererObjectHandle>
FlowStorageSystem::adoptNativeGroupErased(const NativeObjectGroupDesc& desc) noexcept {
	try {
		std::scoped_lock lock(impl_->mutex);
		impl_->requireInitialized();
		impl_->requireSharedMutationPhase();
		if (!desc.candidate || !desc.typeIdentity || !desc.construct || !desc.destroy ||
			desc.bytes == 0 || !std::has_single_bit(desc.alignment) ||
			desc.metadata.liveBytes > desc.metadata.capacityBytes ||
			desc.graphicsDomainIdentity != graphicsDomainIdentity() ||
			desc.deviceEpoch != graphicsDeviceEpoch() ||
			(desc.nativeAllocation.accuracy == NativeCostAccuracy::Unavailable &&
			 desc.nativeAllocation.allocatedBytes != 0) ||
			static_cast<uint8_t>(desc.nativeAllocation.accuracy) >
				static_cast<uint8_t>(NativeCostAccuracy::Known) ||
			impl_->submissionAdmissionStopped)
			return unexpectedError(
				makeError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceValidateHandle));
		if (desc.nativeAllocation.allocatedBytes > impl_->gpuSoftBudgetBytes ||
			impl_->gpuLiveBytes + impl_->gpuRetiredBytes >
				impl_->gpuSoftBudgetBytes - desc.nativeAllocation.allocatedBytes)
			return unexpectedError(
				makeError(ErrorCode::StorageBudgetExceeded, ErrorSite::ResourceValidateHandle));
		if (desc.window != InvalidWindowId)
			impl_->requireWindow(desc.window);
		std::vector<ResourceUse> dependencies;
		dependencies.reserve(desc.dependencies.size());
		// Registration is cold-path work. Canonicalize declarations once, never per native draw.
		for (const auto dependency : desc.dependencies) {
			if (dependency.packedHandle == 0 || (dependency.kind == ResourceKind::RendererObject &&
												 !matchesNativeGroupDomain(dependency)))
				return unexpectedError(
					makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle));
			if (std::find_if(dependencies.begin(), dependencies.end(),
							 [dependency](ResourceUse existing) noexcept {
								 return existing.kind == dependency.kind &&
										existing.packedHandle == dependency.packedHandle;
							 }) != dependencies.end())
				continue;
			dependencies.emplace_back(dependency);
		}
		if (impl_->nativeGroups.size() >= UINT32_MAX || impl_->nextNativeGroupOrdinal == UINT64_MAX)
			return unexpectedError(
				makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ResourceValidateHandle));
		impl_->nativeGroups.reserve(impl_->nativeGroups.size() + 1);
		impl_->reserveRetirements(dependencies.size() + 1);
		const auto memory = allocatePersistent(
			desc.bytes, desc.alignment,
			AllocationTag{MemoryClass::ResourceMetadata, ResourceKind::RendererObject, desc.window,
						  InvalidFrameSlot, desc.debugName});
		size_t retainedCount = 0;
		try {
			for (const auto dependency : dependencies) {
				impl_->retainNativeDependency(dependency, desc.window);
				++retainedCount;
			}
		} catch (...) {
			for (size_t dependencyIndex = 0; dependencyIndex < retainedCount; ++dependencyIndex) {
				const auto dependency = dependencies[dependencyIndex];
				impl_->releaseUsed({dependency.kind, dependency.packedHandle}, 0);
			}
			releasePersistent(memory);
			throw;
		}
		uint32_t index = 0;
		uint32_t generation = 1;
		if (!impl_->freeNativeGroups.empty()) {
			index = impl_->freeNativeGroups.back();
			impl_->freeNativeGroups.pop_back();
			generation = impl_->nativeGroups[index].generation;
		} else {
			index = static_cast<uint32_t>(impl_->nativeGroups.size());
			impl_->nativeGroups.emplace_back();
		}
		desc.construct(memory.data, desc.candidate);
		impl_->nativeGroups[index] =
			Impl::NativeGroupRecord{.memory = memory,
									.dependencies = std::move(dependencies),
									.nativeAllocation = desc.nativeAllocation,
									.metadata = desc.metadata,
									.typeIdentity = desc.typeIdentity,
									.destroy = desc.destroy,
									.window = desc.window,
									.generation = generation,
									.referenceCount = 1,
									.state = ResourceState::Ready,
									.adoptionOrdinal = impl_->nextNativeGroupOrdinal++,
									.retirementReserved = true};
		++impl_->reservedRetirementCapacity;
		impl_->gpuLiveBytes += desc.nativeAllocation.allocatedBytes;
		impl_->updateGpuPeak();
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
		impl_->recordNativeGroupLifetime(
			impl_->nativeGroups[index], devSystems::MemoryOperation::GpuCreate);
#endif
#if FLOWUI_CONFIG_DEV_MODE
		if (desc.nativeAllocation.allocatedBytes != 0) {
			++impl_->telemetry.gpuCreateCount;
			impl_->telemetry.cumulativeGpuCreatedBytes += desc.nativeAllocation.allocatedBytes;
		}
#endif
		return RendererObjectHandle{index, generation};
	} catch (...) {
		return unexpectedError(
			::FlowUi::detail::currentExceptionError(ErrorSite::ResourceValidateHandle));
	}
}

const void* FlowStorageSystem::nativeGroupErased(RendererObjectHandle handle,
												 const void* typeIdentity) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->validNativeGroup(handle))
		return nullptr;
	const auto& group = impl_->nativeGroups[handle.index];
	return group.typeIdentity == typeIdentity && group.state == ResourceState::Ready
			   ? group.memory.data
			   : nullptr;
}

Status FlowStorageSystem::retainNativeGroupRegistration(RendererObjectHandle handle,
														const void* typeIdentity) noexcept {
	try {
		std::scoped_lock lock(impl_->mutex);
		impl_->requireMutationAdmission();
		if (!impl_->validNativeGroup(handle) ||
			impl_->nativeGroups[handle.index].typeIdentity != typeIdentity)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle));
		impl_->retainNativeGroup(handle);
		return {};
	} catch (...) {
		return unexpectedError(
			::FlowUi::detail::currentExceptionError(ErrorSite::ResourceValidateHandle));
	}
}

void FlowStorageSystem::releaseNativeGroupRegistration(RendererObjectHandle handle,
													   SubmissionSerial lastUse) {
	std::scoped_lock lock(impl_->mutex);
	impl_->releaseNativeGroupReference(handle, lastUse);
}

} // namespace FlowUi::detail::storage

namespace FlowUi::detail::storage {
FlowStorageSystem::PreparedUpload::~PreparedUpload() noexcept {
	if (owner_) {
		const auto aborted = owner_->abortUpload(std::move(*this));
		if (!aborted)
			::FlowUi::detail::reportErrorEvent(
				{.error = aborted.error(), .kind = ErrorEventKind::Reported});
	}
}
FlowStorageSystem::PreparedUpload::PreparedUpload(PreparedUpload&& other) noexcept
	: owner_(std::exchange(other.owner_, nullptr)),
	  payload_(std::exchange(other.payload_, nullptr)),
	  submission_(std::exchange(other.submission_, {})),
	  admission_(std::exchange(other.admission_, nullptr)) {}
FlowStorageSystem::PreparedUpload&
FlowStorageSystem::PreparedUpload::operator=(PreparedUpload&& other) noexcept {
	if (this != &other) {
		if (owner_) {
			const auto aborted = owner_->abortUpload(std::move(*this));
			if (!aborted)
				::FlowUi::detail::reportErrorEvent(
					{.error = aborted.error(), .kind = ErrorEventKind::Reported});
		}
		owner_ = std::exchange(other.owner_, nullptr);
		payload_ = std::exchange(other.payload_, nullptr);
		submission_ = std::exchange(other.submission_, {});
		admission_ = std::exchange(other.admission_, nullptr);
	}
	return *this;
}
void FlowStorageSystem::stopSubmissionAdmission() noexcept {
	impl_->admissionProtocolFailed.store(true, std::memory_order_release);
	impl_->acceptancePending.store(true, std::memory_order_release);
}
uint64_t FlowStorageSystem::queuedUploadCount() const noexcept {
	std::scoped_lock lock(impl_->mutex);
	return impl_->uploads.size();
}
bool FlowStorageSystem::hasPendingUploads() const noexcept {
	std::scoped_lock lock(impl_->mutex);
	return !impl_->uploads.empty() ||
		   std::any_of(impl_->pendingTransferJobs.begin(), impl_->pendingTransferJobs.end(),
					   [](const auto& job) noexcept { return !job->terminallyResolved; });
}
Result<std::optional<FlowStorageSystem::PreparedUpload>>
FlowStorageSystem::prepareUpload() noexcept {
	std::unique_ptr<Impl::PendingTransferJob> candidate;
	std::unique_lock lock(impl_->mutex);
	Impl::UploadRecord upload{};
	bool removedFromQueue = false;
	bool retirementReserved = false;
	try {
		impl_->requireInitialized();
		impl_->requireSharedMutationPhase();
		if (impl_->uploads.empty())
			return std::optional<PreparedUpload>{};
		if (impl_->submissionAdmissionStopped || impl_->uploadFlushActive)
			return unexpectedError(
				makeError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceFlushUploads));
		for (const auto& pending : impl_->pendingTransferJobs) {
			const auto* reserved = impl_->findSubmission(pending->submission);
			if (reserved && reserved->state == Impl::SubmissionState::Reserved)
				return unexpectedError(makeError(ErrorCode::StoragePublicationFailed,
												 ErrorSite::ResourceFlushUploads));
		}
		upload = impl_->uploads.front();
		impl_->reserveRetirements(2);
		retirementReserved = true;
		impl_->pendingTransferJobs.reserve(impl_->pendingTransferJobs.size() + 1);
		impl_->submissions.reserve(impl_->submissions.size() + 1);
		if (impl_->nextSubmissionSerial == 0 || impl_->nextSubmissionSerial == UINT64_MAX)
			storageError(ErrorCode::IdentitySpaceExhausted, ErrorSite::StorageNoteSubmission);
		if (upload.request.byteCount > impl_->gpuSoftBudgetBytes ||
			impl_->gpuLiveBytes + impl_->gpuRetiredBytes >
				impl_->gpuSoftBudgetBytes - upload.request.byteCount)
			storageError(ErrorCode::StorageBudgetExceeded, ErrorSite::ResourceFlushUploads);
		candidate = std::make_unique<Impl::PendingTransferJob>();
		candidate->upload = upload;
		const auto bytes = readBlob(upload.request.source)
							   .subspan(static_cast<size_t>(upload.request.sourceOffset),
										static_cast<size_t>(upload.request.byteCount));
		auto payload = impl_->resourceOps.prepareTransfer(
			upload.request, bytes,
			upload.request.destination == UploadDestination::Buffer
				? &impl_->buffers[upload.request.destinationBuffer.index].native
				: nullptr,
			upload.request.destination == UploadDestination::Image
				? &impl_->images[upload.request.destinationImage.index].native
				: nullptr);
		if (!payload)
			throw FlowUiException(payload.error());
		candidate->payload = std::move(*payload);
		candidate->allocation = impl_->resourceOps.allocationFacts(candidate->payload);
		if (candidate->allocation.allocatedBytes > impl_->gpuSoftBudgetBytes ||
			impl_->gpuLiveBytes + impl_->gpuRetiredBytes >
				impl_->gpuSoftBudgetBytes - candidate->allocation.allocatedBytes)
			storageError(ErrorCode::StorageBudgetExceeded, ErrorSite::ResourceFlushUploads);
		candidate->submission = {.window = InvalidWindowId,
								 .serial = impl_->nextSubmissionSerial,
								 .frameSlot = InvalidFrameSlot,
								 .domainIdentity = impl_->domainIdentity,
								 .domainEpoch = 1,
								 .completionLane = 0,
								 .scope = FrameScope::TransferJob};
		auto* admission = impl_->acquireAdmission(candidate->submission, upload.ticket.value,
												  &candidate->payload);
		impl_->submissions.emplace_back(Impl::SubmissionRecord{.token = candidate->submission,
															   .leaseId = upload.ticket.value,
															   .retirementCapacity = 2,
															   .admission = admission});
		++impl_->nextSubmissionSerial;
		impl_->reservedRetirementCapacity += 2;
		impl_->gpuLiveBytes += candidate->allocation.allocatedBytes;
		impl_->updateGpuPeak();
#if FLOWUI_CONFIG_DEV_MODE
		if (candidate->allocation.allocatedBytes) {
			++impl_->telemetry.gpuCreateCount;
			impl_->telemetry.cumulativeGpuCreatedBytes += candidate->allocation.allocatedBytes;
		}
#endif
		PreparedUpload prepared{};
		prepared.owner_ = this;
		prepared.payload_ = &candidate->payload;
		prepared.submission_ = candidate->submission;
		prepared.admission_ = admission;
		impl_->pendingTransferJobs.emplace_back(std::move(candidate));
		impl_->uploads.pop_front();
		removedFromQueue = true;
		impl_->uploadStates[upload.ticket.value] = ResourceState::Uploading;
		return std::optional<PreparedUpload>{std::move(prepared)};
	} catch (...) {
		const auto error = ::FlowUi::detail::currentExceptionError(ErrorSite::ResourceFlushUploads);
		if (upload.ticket && retirementReserved && !removedFromQueue) {
			impl_->finishUploadDestination(upload.request, false, false);
			if (!impl_->uploads.empty() &&
				impl_->uploads.front().ticket.value == upload.ticket.value)
				impl_->uploads.pop_front();
			impl_->uploadStates[upload.ticket.value] = ResourceState::Failed;
			if (upload.request.destination == UploadDestination::Buffer) {
				impl_->buffers[upload.request.destinationBuffer.index].state =
					ResourceState::Failed;
				impl_->releaseBufferReference(upload.request.destinationBuffer, 0);
			} else {
				impl_->images[upload.request.destinationImage.index].state = ResourceState::Failed;
				impl_->refreshTexturesForImage(upload.request.destinationImage);
				impl_->releaseImageReference(upload.request.destinationImage, 0);
			}
			releaseBlob(upload.request.source, 0);
			if (upload.request.releaseSourceWhenComplete)
				releaseBlob(upload.request.source, 0);
#if FLOWUI_CONFIG_DEV_MODE
			impl_->telemetry.queuedUploadBytes -=
				std::min(impl_->telemetry.queuedUploadBytes, upload.request.byteCount);
#endif
		}
		return unexpectedError(error);
	}
}
Status FlowStorageSystem::commitUpload(PreparedUpload&& prepared,
									   SubmissionToken receipt) noexcept {
	PreparedUpload owned(std::move(prepared));
	auto* cell = owned.admission_;
	const auto token = owned.submission_;
	const auto* payload = owned.payload_;
	if (owned.owner_ && owned.owner_ != this) {
		auto* originalOwner = owned.owner_;
		originalOwner->quarantineUpload(std::move(owned));
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
	}
	const bool ownedHere = owned.owner_ == this;
	owned.disarm();
	// A failed post-native commit consumes the owner without inventing a no-work abort.
	if (!ownedHere || token.domainIdentity != impl_->domainIdentity ||
		!impl_->admissionRegistryOpen.load(std::memory_order_acquire))
		return unexpectedError(makeError(ErrorCode::StorageSubmissionProtocolViolation,
										 ErrorSite::StorageNoteSubmission));
	return impl_->publishAdmission(cell, token, receipt, cell ? cell->leaseId : 0, payload);
}

Status FlowStorageSystem::abortUpload(PreparedUpload&& prepared) noexcept {
	if (prepared.owner_ &&
		(prepared.owner_ != this || prepared.submission_.domainIdentity != impl_->domainIdentity))
		return unexpectedError(makeError(ErrorCode::StorageSubmissionProtocolViolation,
										 ErrorSite::StorageNoteSubmission));
	PreparedUpload owned(std::move(prepared));
	const auto token = owned.submission_;
	auto* cell = owned.admission_;
	const auto* owner = owned.owner_;
	owned.disarm();
	if (!owner)
		return {};
	if (owner != this)
		return unexpectedError(makeError(ErrorCode::StorageSubmissionProtocolViolation,
										 ErrorSite::StorageNoteSubmission));
	{
		std::scoped_lock lock(impl_->mutex);
		const auto* record = impl_->findSubmission(token);
		if (!cell || !record || record->admission != cell ||
			record->state != Impl::SubmissionState::Reserved)
			return unexpectedError(makeError(ErrorCode::StorageSubmissionProtocolViolation,
											 ErrorSite::StorageNoteSubmission));
	}
	return finishUpload(token, false);
}

void FlowStorageSystem::quarantineUpload(PreparedUpload&& prepared) noexcept {
	PreparedUpload owned(std::move(prepared));
	auto* cell = owned.admission_;
	const auto token = owned.submission_;
	const auto* payload = owned.payload_;
	if (owned.owner_ && owned.owner_ != this) {
		auto* originalOwner = owned.owner_;
		originalOwner->quarantineUpload(std::move(owned));
		return;
	}
	const bool ownedHere = owned.owner_ == this;
	owned.disarm();
	if (!ownedHere || token.domainIdentity != impl_->domainIdentity ||
		!impl_->admissionRegistryOpen.load(std::memory_order_acquire))
		return;
	if (!impl_->publishAdmission(cell, token, token, cell ? cell->leaseId : 0, payload,
								 SubmissionAdmissionDisposition::Quarantined))
		return;
}

Status FlowStorageSystem::finishUpload(SubmissionToken token, bool completed) noexcept {
	std::unique_ptr<Impl::PendingTransferJob> detached;
	std::unique_lock lock(impl_->mutex);
	auto* record = impl_->findSubmission(token);
	const auto found =
		std::find_if(impl_->pendingTransferJobs.begin(), impl_->pendingTransferJobs.end(),
					 [token](const auto& job) noexcept { return job->submission == token; });
	if (!record || token.scope != FrameScope::TransferJob ||
		found == impl_->pendingTransferJobs.end() ||
		record->state !=
			(completed ? Impl::SubmissionState::Accepted : Impl::SubmissionState::Reserved))
		return unexpectedError(makeError(ErrorCode::StorageSubmissionProtocolViolation,
										 ErrorSite::StorageNoteCompletion));
	auto& job = **found;
	const bool retainNativePayload = impl_->terminalAdmissionStopped;
	if (retainNativePayload) {
		// Completion truth may advance during preparation. The existing stable job slot
		// retains its native staging owner until scoped, certified disposal consumes it.
		job.terminallyResolved = true;
	} else {
		detached = std::move(*found);
		impl_->pendingTransferJobs.erase(found);
	}
	const auto& upload = job.upload;
	impl_->reservedRetirementCapacity -= record->retirementCapacity;
	record->retirementCapacity = 0;
	record->state =
		completed ? Impl::SubmissionState::Completed : Impl::SubmissionState::ResolvedNoWork;
	impl_->uploadStates[upload.ticket.value] =
		completed ? ResourceState::Ready : ResourceState::Failed;
	impl_->finishUploadDestination(upload.request, completed, completed);
	if (upload.request.destination == UploadDestination::Buffer) {
		impl_->releaseBufferReference(upload.request.destinationBuffer, token.serial);
	} else {
		impl_->refreshTexturesForImage(upload.request.destinationImage);
		impl_->releaseImageReference(upload.request.destinationImage, token.serial);
	}
	releaseBlob(upload.request.source, token.serial);
	if (upload.request.releaseSourceWhenComplete)
		releaseBlob(upload.request.source, token.serial);
	if (!retainNativePayload)
		impl_->gpuLiveBytes -= std::min(impl_->gpuLiveBytes, job.allocation.allocatedBytes);
#if FLOWUI_CONFIG_DEV_MODE
	impl_->telemetry.queuedUploadBytes -=
		std::min(impl_->telemetry.queuedUploadBytes, upload.request.byteCount);
	if (completed)
		impl_->telemetry.completedUploadBytes += upload.request.byteCount;
	if (!retainNativePayload && job.allocation.allocatedBytes) {
		++impl_->telemetry.gpuDestroyCount;
		impl_->telemetry.cumulativeGpuDestroyedBytes += job.allocation.allocatedBytes;
	}
#endif
	impl_->advanceCompletionWatermark();
#if FLOWUI_CONFIG_DEV_MODE
	impl_->telemetry.completedSubmissionSerial = impl_->completedWatermark;
#endif
	lock.unlock();
	detached.reset();
	return {};
}
} // namespace FlowUi::detail::storage

namespace FlowUi::detail::storage {
Result<NativeTextureSource>
FlowStorageSystem::nativeTextureSource(TextureHandle texture) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (!impl_->usableTexture(texture))
		return unexpectedError(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceResolveTexture));
	const auto& cold = impl_->textureCold[texture.index];
	if (!impl_->usableImageView(cold.desc.imageView))
		return unexpectedError(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceResolveTexture));
	const auto& view = impl_->imageViews[cold.desc.imageView.index];
	if (!impl_->usableImage(view.image))
		return unexpectedError(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceResolveTexture));
	const auto& image = impl_->images[view.image.index];
	return NativeTextureSource{.nativeAccess = impl_->resourceOps.nativeView(image.native),
							   .imageDesc = image.desc,
							   .viewDesc = view.desc,
							   .image = view.image,
							   .imageView = cold.desc.imageView,
							   .sampler = cold.desc.sampler,
							   .publicationRevision = impl_->textureHot[texture.index].revision,
							   .pendingTransfers = image.pendingTransferCount,
							   .unacceptedTransfers = image.unacceptedTransferCount,
							   .state = image.state};
}
void FlowStorageSystem::commitImageAccess(
	ImageHandle image, renderer::ActiveGraphicsTypes::ImageAccessState access) noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (impl_->validImage(image))
		impl_->resourceOps.commitImageAccess(impl_->images[image.index].native, access);
}
FlowStorageSystem::PreparedJob::~PreparedJob() noexcept {
	if (owner_) {
		const auto status = owner_->abortJob(std::move(*this));
		if (!status)
			::FlowUi::detail::reportErrorEvent(
				{.error = status.error(), .kind = ErrorEventKind::Reported});
	}
}
FlowStorageSystem::PreparedJob::PreparedJob(PreparedJob&& other) noexcept
	: owner_(std::exchange(other.owner_, nullptr)),
	  submission_(std::exchange(other.submission_, {})),
	  admission_(std::exchange(other.admission_, nullptr)) {}
FlowStorageSystem::PreparedJob&
FlowStorageSystem::PreparedJob::operator=(PreparedJob&& other) noexcept {
	if (this != &other) {
		if (owner_) {
			const auto status = owner_->abortJob(std::move(*this));
			if (!status)
				::FlowUi::detail::reportErrorEvent(
					{.error = status.error(), .kind = ErrorEventKind::Reported});
		}
		owner_ = std::exchange(other.owner_, nullptr);
		submission_ = std::exchange(other.submission_, {});
		admission_ = std::exchange(other.admission_, nullptr);
	}
	return *this;
}
Result<FlowStorageSystem::PreparedJob>
FlowStorageSystem::reserveJob(std::span<const ResourceUse> resources,
							  WindowId resourceOwner) noexcept {
	std::unique_ptr<Impl::IndependentJob> candidate;
	std::unique_lock lock(impl_->mutex);
	size_t retained = 0;
	try {
		impl_->requireInitialized();
		impl_->requireSharedMutationPhase();
		if (impl_->submissionAdmissionStopped || impl_->nextSubmissionSerial == 0 ||
			impl_->nextSubmissionSerial == UINT64_MAX)
			return unexpectedError(
				makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
		if (resourceOwner != InvalidWindowId)
			impl_->requireWindow(resourceOwner);
		candidate = std::make_unique<Impl::IndependentJob>();
		candidate->uses.reserve(resources.size());
		for (const auto resource : resources) {
			if (!resource.packedHandle || (resource.kind == ResourceKind::RendererObject &&
										   !matchesNativeGroupDomain(resource)))
				return unexpectedError(
					makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle));
			if (std::any_of(candidate->uses.begin(), candidate->uses.end(),
							[resource](const auto use) noexcept {
								return use.kind == resource.kind &&
									   use.packedHandle == resource.packedHandle;
							}))
				continue;
			impl_->requireTransferAcceptance({resource.kind, resource.packedHandle}, true, true);
			candidate->uses.emplace_back(UsedResource{resource.kind, resource.packedHandle});
		}
		impl_->independentJobs.reserve(impl_->independentJobs.size() + 1);
		impl_->submissions.reserve(impl_->submissions.size() + 1);
		impl_->reserveRetirements(candidate->uses.size());
		for (const auto resource : resources) {
			if (std::none_of(candidate->uses.begin(),
							 candidate->uses.begin() + static_cast<std::ptrdiff_t>(retained),
							 [resource](const auto use) noexcept {
								 return use.kind == resource.kind &&
										use.packedHandle == resource.packedHandle;
							 })) {
				impl_->retainNativeDependency(resource, resourceOwner);
				++retained;
			}
		}
		candidate->submission = {.window = InvalidWindowId,
								 .serial = impl_->nextSubmissionSerial,
								 .frameSlot = InvalidFrameSlot,
								 .domainIdentity = impl_->domainIdentity,
								 .domainEpoch = 1,
								 .completionLane = 0,
								 .scope = FrameScope::IndependentJob};
		auto* admission =
			impl_->acquireAdmission(candidate->submission, candidate->submission.serial);
		impl_->submissions.emplace_back(
			Impl::SubmissionRecord{.token = candidate->submission,
								   .leaseId = candidate->submission.serial,
								   .retirementCapacity = candidate->uses.size(),
								   .admission = admission});
		++impl_->nextSubmissionSerial;
		impl_->reservedRetirementCapacity += candidate->uses.size();
		PreparedJob prepared{};
		prepared.owner_ = this;
		prepared.submission_ = candidate->submission;
		prepared.admission_ = admission;
		impl_->independentJobs.emplace_back(std::move(candidate));
		return prepared;
	} catch (...) {
		if (candidate)
			for (size_t index = 0; index < retained; ++index)
				impl_->releaseUsed(candidate->uses[index], 0);
		return unexpectedError(
			::FlowUi::detail::currentExceptionError(ErrorSite::StorageNoteSubmission));
	}
}
Status FlowStorageSystem::commitJob(PreparedJob&& prepared, SubmissionToken receipt) noexcept {
	PreparedJob owned(std::move(prepared));
	auto* cell = owned.admission_;
	const auto token = owned.submission_;
	if (owned.owner_ && owned.owner_ != this) {
		auto* originalOwner = owned.owner_;
		originalOwner->quarantineJob(std::move(owned));
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
	}
	const bool ownedHere = owned.owner_ == this;
	owned.disarm();
	if (!ownedHere || token.domainIdentity != impl_->domainIdentity ||
		!impl_->admissionRegistryOpen.load(std::memory_order_acquire))
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
	return impl_->publishAdmission(cell, token, receipt, token.serial);
}

Status FlowStorageSystem::abortJob(PreparedJob&& prepared) noexcept {
	if (prepared.owner_ &&
		(prepared.owner_ != this || prepared.submission_.domainIdentity != impl_->domainIdentity))
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
	PreparedJob owned(std::move(prepared));
	std::scoped_lock lock(impl_->mutex);
	if (!owned.owner_)
		return {};
	auto* record = impl_->findSubmission(owned.submission_);
	const auto found = std::find_if(
		impl_->independentJobs.begin(), impl_->independentJobs.end(),
		[&owned](const auto& job) noexcept { return job->submission == owned.submission_; });
	if (owned.owner_ != this || !record || record->state != Impl::SubmissionState::Reserved ||
		!owned.admission_ || record->admission != owned.admission_ ||
		found == impl_->independentJobs.end()) {
		owned.disarm();
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageNoteSubmission));
	}
	impl_->reservedRetirementCapacity -= record->retirementCapacity;
	record->retirementCapacity = 0;
	for (const auto use : (*found)->uses)
		impl_->releaseUsed(use, 0);
	impl_->independentJobs.erase(found);
	record->state = Impl::SubmissionState::ResolvedNoWork;
	impl_->advanceCompletionWatermark();
	owned.disarm();
	return {};
}
void FlowStorageSystem::quarantineJob(PreparedJob&& prepared) noexcept {
	PreparedJob owned(std::move(prepared));
	auto* cell = owned.admission_;
	const auto token = owned.submission_;
	if (owned.owner_ && owned.owner_ != this) {
		auto* originalOwner = owned.owner_;
		originalOwner->quarantineJob(std::move(owned));
		return;
	}
	const bool ownedHere = owned.owner_ == this;
	owned.disarm();
	if (!ownedHere || token.domainIdentity != impl_->domainIdentity ||
		!impl_->admissionRegistryOpen.load(std::memory_order_acquire))
		return;
	if (!impl_->publishAdmission(cell, token, token, token.serial, nullptr,
								 SubmissionAdmissionDisposition::Quarantined))
		return;
}
} // namespace FlowUi::detail::storage

namespace FlowUi::detail::storage {
Result<TextureHandle> FlowStorageSystem::pinTextureForReadback(TextureHandle source,
															   uint32_t* sourceRevision) noexcept {
	std::scoped_lock lock(impl_->mutex);
	try {
		impl_->requireInitialized();
		impl_->requireMutationAdmission();
		impl_->requireSharedMutationPhase();
		if (!impl_->usableTexture(source))
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceResolveTexture));
		const auto view = impl_->textureCold[source.index].desc.imageView;
		if (!impl_->usableImageView(view))
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceResolveTexture));
		const auto image = impl_->imageViews[view.index].image;
		if (!impl_->usableImage(image) ||
			impl_->images[image.index].state == ResourceState::Failed ||
			impl_->images[image.index].readbackPinCount == UINT32_MAX)
			return unexpectedError(
				makeError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceResolveTexture));
		impl_->readbackPins.reserve(impl_->readbackPins.size() + 1);
		impl_->reserveRetirements(1);
		auto snapshot = snapshotTextureImpl(source, false);
		if (!snapshot)
			return unexpectedError(snapshot.error());
		impl_->readbackPins.emplace_back(*snapshot);
		++impl_->reservedRetirementCapacity;
		++impl_->images[image.index].readbackPinCount;
		if (sourceRevision)
			*sourceRevision = impl_->textureHot[source.index].revision;
		return *snapshot;
	} catch (...) {
		return unexpectedError(
			::FlowUi::detail::currentExceptionError(ErrorSite::ResourceResolveTexture));
	}
}
void FlowStorageSystem::releaseReadbackPin(TextureHandle snapshot) noexcept {
	std::scoped_lock lock(impl_->mutex);
	const auto found = std::find(impl_->readbackPins.begin(), impl_->readbackPins.end(), snapshot);
	if (found == impl_->readbackPins.end())
		return;
	--impl_->reservedRetirementCapacity;
	if (impl_->validTexture(snapshot)) {
		const auto view = impl_->textureCold[snapshot.index].desc.imageView;
		if (impl_->validImageView(view)) {
			const auto image = impl_->imageViews[view.index].image;
			if (impl_->validImage(image) && impl_->images[image.index].readbackPinCount)
				--impl_->images[image.index].readbackPinCount;
		}
		impl_->releaseTextureReference(snapshot, 0);
	}
	impl_->readbackPins.erase(found);
}
bool FlowStorageSystem::imageSnapshotPinned(ImageHandle image) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	return impl_->validImage(image) && impl_->images[image.index].snapshotPinCount != 0;
}
bool FlowStorageSystem::imageReadbackPinned(ImageHandle image) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	return impl_->validImage(image) && impl_->images[image.index].readbackPinCount != 0;
}
} // namespace FlowUi::detail::storage
