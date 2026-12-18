#include "FlowUi/Private/Core/Service/managers/themes/ThemeStorageController.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/StorageBinding.hpp"
#include "FlowUi/Private/Core/Runtime/memory/capacity/InitialMemoryCapacity.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#endif
#include <cstdio>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>

namespace FlowUi::detail::manager_storage {
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void ThemeStorageController::appendDevMemorySamples(
	::FlowUi::devSystems::MemorySampleSink& sink) const noexcept {
	try {
		std::scoped_lock lock(mutex_);
		devSystems::DevContainerMemoryAccumulator memory{};
		memory.addNodeContainer(typeRegistry_);
		devSystems::append_capacity_demand(sink,
										   FlowUi::detail::InitialCapacityTarget::themes_types,
										   typeRegistry_, detail::MemoryDemandPeaks{});
		uint64_t variant_maximum = 0;
		for (const auto& [type_id, type] : typeRegistry_)
			variant_maximum = std::max<uint64_t>(variant_maximum, type.variants.size());
		(void)sink.append(devSystems::MemoryValueSample{
			.source =
				FlowUi::detail::initial_capacity_definitions
					[static_cast<size_t>(FlowUi::detail::InitialCapacityTarget::themes_variants)]
						.id(),
			.objectCount = variant_maximum,
			.flags = devSystems::MemorySampleFlag::TuningAggregate,
			.value_fields = uint16_t(devSystems::MemoryValueField::Objects)});
		for (const auto& [typeId, type] : typeRegistry_) {
			memory.addNodeContainer(type.variants);
			for (const auto& [variantId, variant] : type.variants) {
				const auto bytes = (variant.authored ? variant.authored->devOwnedBytes() : 0u) +
								   (variant.startup ? variant.startup->devOwnedBytes() : 0u);
				memory.liveBytes += bytes;
				memory.capacityBytes += bytes;
			}
		}
		memory.add(stagedMutations_);
		devSystems::appendManagerSample(sink, devSystems::memory_sources::kThemes.id, memory);
	} catch (...) {}
}
#endif

void ThemeStorageController::init(storage::StorageBinding& storage) {
	std::lock_guard<std::mutex> lock(mutex_);
	storage_ = &storage;
	::FlowUi::detail::reserve_initial_capacity(
		typeRegistry_, storage.system().initial_memory_capacity(
						   FlowUi::detail::InitialCapacityTarget::themes_types));
	typeRegistry_.clear();
	stagedMutations_.clear();
}

void ThemeStorageController::shutdown() noexcept {
	bool incomplete = false;
	try {
		std::lock_guard<std::mutex> lock(mutex_);
		if (!storage_) return;
		for (auto& [typeHash, record] : typeRegistry_) {
			for (auto& [variantId, variant] : record.variants) {
				try {
					storage_->system().removeManagerRecord(variant.resourceKey,
														   storage::ResourceKind::UiTheme);
				} catch (...) {
					// Storage retains the record when admission/revision validation fails.
					incomplete = true;
				}
			}
		}
		typeRegistry_.clear();
		stagedMutations_.clear();
	} catch (...) {
		incomplete = true;
	}
	storage_ = nullptr;
	if (incomplete)
		std::fputs("FlowUi theme cleanup incomplete; storage retains remaining records\n", stderr);
}

storage::ResourceKey ThemeStorageController::makeThemeResourceKey(
    uint64_t typeHash,
																  uint64_t variantNameId) const {
	return storage::ResourceKey{.domain = storage::ResourceDomain::Theme,
								.name = variantNameId,
								.window = InvalidWindowId,
								.qualifier = typeHash};
}

void ThemeStorageController::applyStagedMutations() {
	std::vector<StagedThemeMutation> pending;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (stagedMutations_.empty()) return;
		storage_->system().noteManagerMutation(InvalidWindowId);
		pending.swap(stagedMutations_);
	}

	for (const auto& mutation : pending) {
		storage::ManagerRecordHandle handle{};
		{
			std::lock_guard<std::mutex> lock(mutex_);
			auto it = typeRegistry_.find(mutation.typeHash);
			if (it == typeRegistry_.end()) continue;
			auto varIt = it->second.variants.find(mutation.variantNameId);
			if (varIt == it->second.variants.end()) continue;
			handle = varIt->second.handle;
		}

		void* rawRecord =
			storage_->system().managerRecordData(handle, storage::ResourceKind::UiTheme);
		if (!rawRecord) continue;
		auto* header = reinterpret_cast<storage::ThemeRecordHeader*>(rawRecord);
		++header->revision;
		mutation.mutator(header->payload());
	}

}

#if FLOWUI_CONFIG_DEV_MODE
bool ThemeStorageController::clone_dev_variant(std::uint64_t type, ResourceKey source,
											   ResourceKey destination) {
	if (!source || !destination || destination.value == ResourceKey{"*"}.value)
		return false;
	const auto sourceKey = source;
	const auto sourceValue = source.value;
	const auto destinationKey =
		managerStorage::retainResourceKey(destination.withDomain(ResourceDomain::Theme));
	const auto destinationValue = destination.value;
	decltype(TypeRegistrationRecord::clone_variant) clone = nullptr;
	{
		std::lock_guard lock(mutex_);
		const auto found = typeRegistry_.find(type);
		if (found == typeRegistry_.end() || !found->second.variants.contains(sourceValue) ||
			found->second.variants.contains(destinationValue))
			return false;
		clone = found->second.clone_variant;
	}
	if (!clone)
		return false;
	(void)clone(*this, sourceKey, destinationKey);
	return true;
}

bool ThemeStorageController::set_dev_active_variant(std::uint64_t type,
                                                   ResourceKey variant) noexcept {
	try {
		std::lock_guard lock(mutex_);
		if (!storage_)
			return false;
		const auto found = typeRegistry_.find(type);
		if (found == typeRegistry_.end() || !found->second.variants.contains(variant.value))
			return false;
		storage_->system().noteManagerMutation(InvalidWindowId);
		found->second.activeVariantNameId = variant.value;
		return true;
	} catch (...) { return false; }
}

bool ThemeStorageController::visitDevPayloads(
	void* userData,
	DevPayloadVisitor visitor) const noexcept {
	if (!visitor) return false;
	try {
		std::lock_guard<std::mutex> lock(mutex_);
		if (!storage_) return false;
		for (const auto& [typeHash, type] : typeRegistry_) {
			for (const auto& [variantId, variant] : type.variants) {
				void* rawRecord = storage_->system().managerRecordData(
					variant.handle, storage::ResourceKind::UiTheme);
				if (!rawRecord) continue;
				const auto* header =
					reinterpret_cast<const storage::ThemeRecordHeader*>(rawRecord);
				if (!visitor(
						userData,
						DevPayloadView{
							.variantKey = variant.variantKey,
							.type = typeHash,
							.typeName = storage_->system().string(type.typeNameId),
							.variant = variant.variantKey.debugName,
							.payload = header->payload(),
							.authored = variant.authored ? variant.authored->payload() : nullptr,
							.startup = variant.startup ? variant.startup->payload() : nullptr,
							.payloadSize = header->dataSize,
							.revision = header->revision,
							.active = type.activeVariantNameId == variantId,
						}))
					return false;
			}
		}
		return true;
	} catch (...) {
		return false;
	}
}

std::size_t ThemeStorageController::devPayloadCount() const noexcept {
	try {
		std::lock_guard<std::mutex> lock(mutex_);
		std::size_t count = 0;
		for (const auto& [_, type] : typeRegistry_) count += type.variants.size();
		return count;
	} catch (...) {
		return 0;
	}
}

devSystems::tooling::DevValueOperationStatus ThemeStorageController::assignDevField(
	std::uint64_t type,
	std::string_view variant,
	std::span<const devSystems::tooling::DevFieldOps* const> ownerPath,
	const devSystems::tooling::DevFieldOps& field,
	const void* source,
	ResourceKey variantKey) noexcept {
	if (!field.assignMemberFromCopy) return devSystems::tooling::DevValueOperationStatus::Unsupported;
	try {
		std::lock_guard<std::mutex> lock(mutex_);
		if (!storage_) return devSystems::tooling::DevValueOperationStatus::NullDestination;
		const auto typeIt = typeRegistry_.find(type);
		if (typeIt == typeRegistry_.end()) return devSystems::tooling::DevValueOperationStatus::Unsupported;
		bool assigned = false;
		for (const auto& [variantId, registration] : typeIt->second.variants) {
			if ((variant != "*" || variantKey) &&
				variantId != (variantKey ? variantKey.value : ResourceKey::fromName(variant).value))
				continue;
			void* rawRecord = storage_->system().managerRecordData(registration.handle,
																   storage::ResourceKind::UiTheme);
			if (!rawRecord) return devSystems::tooling::DevValueOperationStatus::NullDestination;
			auto* header = reinterpret_cast<storage::ThemeRecordHeader*>(rawRecord);
			void* owner = header->payload();
			for (const devSystems::tooling::DevFieldOps* path : ownerPath) {
				owner = path && path->mutableAddress ? path->mutableAddress(owner) : nullptr;
				if (!owner) return devSystems::tooling::DevValueOperationStatus::NullDestination;
			}
			storage_->system().noteManagerMutation(InvalidWindowId);
			++header->revision;
			const devSystems::tooling::DevValueOperationStatus status =
				field.assignMemberFromCopy(owner, source);
			if (status != devSystems::tooling::DevValueOperationStatus::Success)
				return status;
			assigned = true;
		}
		return assigned ? devSystems::tooling::DevValueOperationStatus::Success
						: devSystems::tooling::DevValueOperationStatus::Unsupported;
	} catch (...) {
		return devSystems::tooling::DevValueOperationStatus::Failed;
	}
}
#endif

} // namespace FlowUi::detail::manager_storage
