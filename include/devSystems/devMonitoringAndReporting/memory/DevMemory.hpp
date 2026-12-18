#pragma once
#include "FlowUi/Private/Core/Runtime/memory/capacity/MemoryDemandPeaks.hpp"

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include <memory>
#include <vector>

#include "devSystems/devMonitoringAndReporting/memory/DevMemoryProbe.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemoryRecorder.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"

namespace FlowUi::detail::storage {
class StorageBinding;
}

namespace FlowUi::devSystems {
struct GpuMemoryProbeBinding;

/**
 * @brief Owns memory source and probe registration, operation recording and environment sampling.
 *
 * Remove probes before destroying their borrowed owners.
 */
class DevMemory {
public:
	/** @brief Create the monitoring service and its fixed-capacity producer recorder. */
	explicit DevMemory(DevMemoryConfig config = {});
	/** @brief Destroy the recorder and registrations; detach borrowed source owners before their destruction. */
	~DevMemory();

	/** One service owns the source registry and operation recorder. */
	DevMemory(const DevMemory&) = delete;
	/** A live service cannot replace its registrations by copy. */
	DevMemory& operator=(const DevMemory&) = delete;

	/**
	 * @brief Apply normalized runtime levels and sampling controls; producer event capacity remains fixed at
	 * construction.
	 */
	void setConfig(const DevMemoryConfig& config) noexcept;
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** @brief Stable gate whose lifetime matches this monitoring service. */
	[[nodiscard]] const ::FlowUi::detail::MemoryDemandControl* demand_control() const noexcept;
#endif
	/** @brief Copy normalized runtime configuration. */
	[[nodiscard]] DevMemoryConfig config() const noexcept;
	/** @brief Return the maximum memory instrumentation level present in this build. */
	[[nodiscard]] MemoryMonitoringLevel compiledLevel() const noexcept;

	/**
	 * @brief Copy source metadata; return false for invalid identity/name or a conflicting registration.
	 * Identical registration is accepted.
	 */
	[[nodiscard]] bool registerSource(const StaticMemorySourceDescriptor& descriptor);
	/** @brief Copy a capacity target; return false for invalid bounds/identity or incompatible existing metadata. */
	[[nodiscard]] bool registerTuningTarget(const MemoryTuningTargetDescriptor& descriptor);
	/** @brief Register a borrowed owner/callback; return false for invalid or conflicting registration. */
	[[nodiscard]] bool registerProbe(const RegisteredMemoryProbe& probe);
	/** @brief Remove the matching source/owner probe before destroying its borrowed owner. */
	void unregisterProbe(MemorySourceId source, const void* owner) noexcept;

	/** @brief Return an owned copy of registered source metadata. */
	[[nodiscard]] std::vector<MemorySourceDescriptor> descriptorSnapshot() const;
	/** @brief Return whether external acquire/release events supply this source's live bytes. */
	[[nodiscard]] bool tracksExternalLifetime(MemorySourceId source) const noexcept;
	/** @brief Return an owned copy of registered capacity target metadata. */
	[[nodiscard]] std::vector<MemoryTuningTargetDescriptor> tuningTargetSnapshot() const;
	/** @brief Copy probe registrations; copied owner pointers remain borrowed and do not extend owner lifetimes. */
	[[nodiscard]] std::vector<RegisteredMemoryProbe> probeSnapshot() const;
	/** @brief Borrow the producer recorder for this service lifetime. */
	[[nodiscard]] DevMemoryRecorder& recorder() noexcept;
	/** @brief Borrow the producer recorder as const for this service lifetime. */
	[[nodiscard]] const DevMemoryRecorder& recorder() const noexcept;
	/** @brief Copy cumulative recorder and registration quality counters. */
	[[nodiscard]] MemoryQualitySnapshot qualitySnapshot() const noexcept;
	/** @brief Attach borrowed runtime storage for sampling, or null to detach; storage must outlive attached use. */
	void setStorageSystem(::FlowUi::detail::storage::StorageBinding* storage) noexcept;
	/**
	 * @brief Append a storage checkpoint to destination; return false when storage is detached or snapshot
	 * acquisition fails.
	 */
	[[nodiscard]] bool appendStorageSnapshot(
		const ::FlowUi::detail::storage::StorageMemorySnapshotRequest& request,
		::FlowUi::detail::storage::StorageMemorySnapshot& destination) const noexcept;
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
	/** @brief Attach the selected GPU memory producer; its borrowed owner must remain alive. */
	[[nodiscard]] Status initializeEnvironmentProbes(const GpuMemoryProbeBinding& binding) noexcept;
	/** @brief Detach GPU observations before their selected producer is released. */
	void detachEnvironmentProbes() noexcept;
	/** @brief Forward the active frame index to GPU allocation-budget sampling. */
	void advanceGpuFrameIndex(uint32_t frameIndex) noexcept;
	/**
	 * @brief Return an owned process/GPU sample using monotonic nowNs and safely attributable CPU bytes.
	 * force bypasses configured sampling intervals.
	 */
	[[nodiscard]] MemoryEnvironmentSnapshot sampleEnvironment(
		uint64_t nowNs,
		uint64_t safelyAttributableFlowUiCpuBytes,
		bool force = false) noexcept;
#endif

private:
	struct Impl;
	std::unique_ptr<Impl> impl_{};
};

} // namespace FlowUi::devSystems

#endif
