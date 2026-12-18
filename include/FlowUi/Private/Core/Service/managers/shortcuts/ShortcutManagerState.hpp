#pragma once
#include "FlowUi/Private/Core/Runtime/memory/capacity/MemoryDemandPeaks.hpp"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include <clay.h>

#include "FlowUi/Public/Core/Service/managers/types/ShortcutTypes.hpp"

namespace FlowUi::detail::manager_storage {

struct ShortcutRegistrationRecord {
	ShortcutCallback callback{};
	AppActionCall action{};
	uint64_t name = 0;
	ShortcutId id = 0;
	uint64_t registrationOrder = 0;
	ShortcutScope scope = ShortcutScope::Global;
	int32_t priority = 0;
	uint32_t packedChord = 0;
	ShortcutHandling handling = ShortcutHandling::Consume;
	bool tombstoned = false;
};

using ShortcutRegistration = std::shared_ptr<ShortcutRegistrationRecord>;
using ShortcutBucket = std::vector<ShortcutRegistration>;
using PublishedShortcutBucket = std::shared_ptr<const ShortcutBucket>;

struct ShortcutManagerState {
	::FlowUi::detail::MemoryDemandPeaks capacity_demand{};
	std::unordered_map<uint32_t, PublishedShortcutBucket> chordBuckets{};
	std::unordered_map<ShortcutId, ShortcutRegistration> registrationsById{};
	std::unordered_map<uint64_t, ShortcutId> registrationsByName{};
	std::unordered_map<int, uint32_t> registeredKeyRefCount{};
	uint64_t nextShortcutId = 1;
	uint64_t nextRegistrationOrder = 1;
	uint64_t registrationEpoch = 1;
	Clay_ElementId focusedElementId{};
};

} // namespace FlowUi::detail::manager_storage
