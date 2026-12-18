#pragma once

#include <cstdint>

#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererTypesSelection.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

namespace FlowUi::detail::storage {

inline constexpr uint32_t storageContractRevision = 6u;
inline constexpr uint32_t currentStorageInterfaceVersion = 12u;

[[nodiscard]] constexpr uint64_t storageCapabilityMask(StorageCapability capability) noexcept {
	return static_cast<uint64_t>(capability);
}

/** Test every requested bit; an empty request succeeds. */
[[nodiscard]] constexpr bool supportsStorageCapabilities(uint64_t supported,
														 StorageCapability requested) noexcept {
	const uint64_t requestedMask = storageCapabilityMask(requested);
	return (supported & requestedMask) == requestedMask;
}

inline constexpr uint64_t requiredStorageCapabilities =
	storageCapabilityMask(StorageCapability::WindowScopes) |
	storageCapabilityMask(StorageCapability::WorkerArenas) |
	storageCapabilityMask(StorageCapability::GenerationalHandles) |
	storageCapabilityMask(StorageCapability::BatchedBindingResolution) |
	storageCapabilityMask(StorageCapability::DeferredRetirement) |
	storageCapabilityMask(StorageCapability::HostScratchBufferWrites) |
	storageCapabilityMask(StorageCapability::BindingWriteBatches) |
	storageCapabilityMask(StorageCapability::FrameReadLeases) |
	storageCapabilityMask(StorageCapability::ResourceBindingTargets) |
	storageCapabilityMask(StorageCapability::ManagerRecords) |
	storageCapabilityMask(StorageCapability::ManagerFrameSnapshots) |
	storageCapabilityMask(StorageCapability::PersistentRecords) |
	storageCapabilityMask(StorageCapability::AccountedTransfers) |
	storageCapabilityMask(StorageCapability::CpuWriteProtocol) |
	storageCapabilityMask(StorageCapability::NativeObjectGroups)
#if FLOWUI_CONFIG_DEV_MODE
	| storageCapabilityMask(StorageCapability::DevelopmentTelemetry)
#endif
	;

// Semantic required capabilities are independent of optional native/write strategies.
inline constexpr uint64_t flowStorageSupportedCapabilities =
	requiredStorageCapabilities | storageCapabilityMask(StorageCapability::RuntimeGrowth) |
	(renderer::ActiveGraphicsTypes::supportsDirectMappedWrites
		 ? storageCapabilityMask(StorageCapability::DirectMappedWrites)
		 : 0) |
	(renderer::nativeViewportExtensionEnabled<renderer::ActiveRendererManifest>
		 ? storageCapabilityMask(StorageCapability::NativeGraphicsInterop)
		 : 0);

} // namespace FlowUi::detail::storage
