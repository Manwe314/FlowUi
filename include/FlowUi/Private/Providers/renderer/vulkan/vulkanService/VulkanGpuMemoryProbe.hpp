#pragma once
#include "devSystems/devMonitoringAndReporting/memory/DevEnvironmentMemoryProbe.hpp"
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
struct VulkanContext;
namespace FlowUi::detail::renderer {
/** Selected allocator/heap observations; this CPU object borrows the renderer's live roots. */
class VulkanGpuMemoryProbe final {
public:
	explicit VulkanGpuMemoryProbe(const VulkanContext& context) noexcept : context_(context) {}
	/** Borrow semantic callback operations while this producer remains alive. */
	[[nodiscard]] devSystems::GpuMemoryProbeBinding binding() noexcept;
	/** Collect actual native heap statistics without waiting for graphics. */
	[[nodiscard]] Status sample(const devSystems::DevMemoryConfig& config, uint64_t nowNs,
								bool detailed, devSystems::GpuMemorySnapshot& result) noexcept;
	/** Supply the current frame index to the selected allocator's budget estimator. */
	void advanceFrameIndex(uint32_t frameIndex) noexcept;

private:
	const VulkanContext& context_;
	devSystems::GpuMemorySnapshot candidate_{};
};
static_assert(devSystems::GpuMemoryProbeConcept<VulkanGpuMemoryProbe>);
} // namespace FlowUi::detail::renderer
#endif
