#pragma once

#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"

#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 1

#include "FlowUi/Public/Core/errorManagement/Result.hpp"
#include <concepts>
#include <memory>

#include "devSystems/devMonitoringAndReporting/memory/DevMemoryTypes.hpp"


namespace FlowUi::devSystems {

/** Borrowed CPU producer callbacks; these are not native graphics handles. */
struct GpuMemoryProbeBinding {
	void* owner = nullptr;
	Status (*sample)(void*, const DevMemoryConfig&, uint64_t, bool,
					 GpuMemorySnapshot&) noexcept = nullptr;
	void (*advanceFrameIndex)(void*, uint32_t) noexcept = nullptr;
};
/** Typed selected producer contract for optional GPU memory observations. */
template <class Provider>
concept GpuMemoryProbeConcept =
	requires(Provider& provider, const DevMemoryConfig& config, uint64_t nowNs, bool detailed,
			 GpuMemorySnapshot& result, uint32_t frameIndex) {
		{ provider.binding() } noexcept -> std::same_as<GpuMemoryProbeBinding>;
		{ provider.sample(config, nowNs, detailed, result) } noexcept -> std::same_as<Status>;
		{ provider.advanceFrameIndex(frameIndex) } noexcept -> std::same_as<void>;
	};

/** Process observations and selected GPU memory probes. Sampling never waits for graphics. */
class DevEnvironmentMemoryProbe {
public:
	/** Create detached platform/GPU probes. */
	DevEnvironmentMemoryProbe();
	/** Destroy probe state without owning its borrowed GPU producer. */
	~DevEnvironmentMemoryProbe();
	DevEnvironmentMemoryProbe(const DevEnvironmentMemoryProbe&) = delete;
	DevEnvironmentMemoryProbe& operator=(const DevEnvironmentMemoryProbe&) = delete;

	/** Attach a complete selected CPU producer binding; its owner must outlive attachment. */
	[[nodiscard]] Status bindGpuProbe(GpuMemoryProbeBinding binding) noexcept;
	/** Detach the borrowed producer and explicitly mark GPU observations unavailable. */
	void detachGpuProbe() noexcept;
	/** Apply process/GPU sampling intervals and detail controls. */
	void setConfig(const DevMemoryConfig& config) noexcept;
	/** Advance the selected producer's frame sampling hint. */
	void advanceGpuFrameIndex(uint32_t frameIndex) noexcept;
	/**
	 * Return an owned environment sample at monotonic nowNs. Cached process/GPU values obey configured
	 * intervals unless force is true; attributable bytes qualify the residual estimate.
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
