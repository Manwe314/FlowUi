#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1

#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include <concepts>
#include <memory>

#include "devSystems/devMonitoringAndReporting/memory/DevMemoryTypes.hpp"


namespace FlowUi::devSystems {

/**
 * @brief Borrowed GPU memory provider callbacks.
 *
 * Callbacks run synchronously on the calling thread under the probe lock. Avoid reentering the
 * probe or waiting for the GPU. Keep the provider alive until detachment, replacement or probe
 * destruction.
 */
struct GpuMemoryProbeBinding {
	/** Required provider context passed unchanged to each callback. */
	void* owner = nullptr;
	/**
	 * Required callback receiving the owner, current settings, monotonic time in nanoseconds,
	 * detail request and output snapshot. A failed Status marks the sample unavailable. Check
	 * GpuMemorySnapshot::available even on success.
	 */
	Status (*sample)(void*, const DevMemoryConfig&, uint64_t, bool,
					 GpuMemorySnapshot&) noexcept = nullptr;
	/**
	 * Optional frame hint. The runtime passes the low 32 bits of the application tick when GPU
	 * sampling is enabled. A null callback skips the hint.
	 */
	void (*advanceFrameIndex)(void*, uint32_t) noexcept = nullptr;
};
/** @brief Typed selected producer contract for optional GPU memory observations. */
template <class Provider>
concept GpuMemoryProbeConcept =
	requires(Provider& provider, const DevMemoryConfig& config, uint64_t nowNs, bool detailed,
			 GpuMemorySnapshot& result, uint32_t frameIndex) {
		{ provider.binding() } noexcept -> std::same_as<GpuMemoryProbeBinding>;
		{ provider.sample(config, nowNs, detailed, result) } noexcept -> std::same_as<Status>;
		{ provider.advanceFrameIndex(frameIndex) } noexcept -> std::same_as<void>;
	};

/**
 * @brief Collect process memory and selected GPU memory samples without waiting for graphics.
 *
 * Provider callbacks run synchronously under the probe lock. Detach the provider before its owner
 * is destroyed.
 */
class DevEnvironmentMemoryProbe {
public:
	/** @brief Create detached platform/GPU probes. */
	DevEnvironmentMemoryProbe();
	/** @brief Destroy probe state without owning its borrowed GPU producer. */
	~DevEnvironmentMemoryProbe();
	/** The probe owns its cached samples and borrows its provider. */
	DevEnvironmentMemoryProbe(const DevEnvironmentMemoryProbe&) = delete;
	/** Rebind a provider explicitly instead of copying a probe. */
	DevEnvironmentMemoryProbe& operator=(const DevEnvironmentMemoryProbe&) = delete;

	/**
	 * @brief Bind a borrowed provider and clear the previous GPU sample.
	 * A null owner or sample callback fails without replacing the current binding.
	 */
	[[nodiscard]] Status bindGpuProbe(GpuMemoryProbeBinding binding) noexcept;
	/** @brief Detach the borrowed producer and explicitly mark GPU observations unavailable. */
	void detachGpuProbe() noexcept;
	/** @brief Apply process/GPU sampling intervals and detail controls. */
	void setConfig(const DevMemoryConfig& config) noexcept;
	/** @brief Forward the low 32 bits of the application tick to the optional provider callback. */
	void advanceGpuFrameIndex(uint32_t frameIndex) noexcept;
	/**
	 * @brief Read process and GPU memory at monotonic nowNs and estimate unattributed residency.
	 *
	 * Unless force is true, each enabled probe reuses cached data until its own sampling interval
	 * elapses. Check the returned availability flags before interpreting missing measurements.
	 */
	[[nodiscard]] MemoryEnvironmentSnapshot sample(
		uint64_t nowNs,
		uint64_t safelyAttributableFlowUiCpuBytes,
		bool force = false) noexcept;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_{};
};

} // namespace FlowUi::devSystems

#endif
