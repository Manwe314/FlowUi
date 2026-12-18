#pragma once
#include "FlowUi/Private/Core/Runtime/memory/capacity/MemoryDemandPeaks.hpp"

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"

namespace FlowUi::detail::manager_storage {

struct ActionManagerState {
	::FlowUi::detail::MemoryDemandPeaks capacity_demand{};
	std::unordered_map<std::uint64_t, storage::PersistentRecordHandle> bindings{};
	std::vector<storage::PersistentRecordHandle> deferredRemovals{};
};

} // namespace FlowUi::detail::manager_storage
