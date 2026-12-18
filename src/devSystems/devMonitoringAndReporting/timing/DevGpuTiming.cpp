#include "devSystems/devMonitoringAndReporting/timing/DevGpuTiming.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/timing/DevTiming.hpp"
namespace FlowUi::devSystems {
DevGpuTiming::DevGpuTiming(DevTiming& timing) noexcept {
	state_.timing_ = &timing;
	timing.registerDescriptor(gpu_timing_zones::kSubmission);
	timing.registerDescriptor(gpu_timing_zones::kViewportPass);
	timing.registerDescriptor(gpu_timing_zones::kUiPass);
}
DevGpuTiming::~DevGpuTiming() = default;
bool DevGpuTiming::supported() const noexcept {
	return state_.supported_;
}
bool DevGpuTiming::enabled() const noexcept {
	if (!state_.supported_ || !state_.timing_)
		return false;
	const auto config = state_.timing_->config();
	return config.gpuTimingEnabled &&
		   (config.enabledCategoryMask & timingCategoryBit(TimingCategory::Gpu)) != 0u;
}
void DevGpuTiming::drain_completed_records_into(std::vector<GpuTimingRecord>& destination) {
	std::lock_guard lock(state_.recordsMutex_);
	destination.insert(destination.end(), state_.completedRecords_.begin(),
					   state_.completedRecords_.end());
	state_.completedRecords_.clear();
}
std::vector<GpuTimingRecord> DevGpuTiming::drainCompletedRecords() {
	std::lock_guard lock(state_.recordsMutex_);
	std::vector<GpuTimingRecord> result;
	result.swap(state_.completedRecords_);
	return result;
}

GpuTimingQualitySnapshot DevGpuTiming::qualitySnapshot() const noexcept {
	return GpuTimingQualitySnapshot{
		.resolvedSubmissions = state_.resolvedSubmissions_.load(std::memory_order_relaxed),
		.recordedZones = state_.recordedZones_.load(std::memory_order_relaxed),
		.truncatedZones = state_.truncatedZones_.load(std::memory_order_relaxed),
		.unavailableQueries = state_.unavailableQueries_.load(std::memory_order_relaxed),
		.queryPoolFailures = state_.queryPoolFailures_.load(std::memory_order_relaxed),
		.queryReadFailures = state_.queryReadFailures_.load(std::memory_order_relaxed),
		.droppedRecords = state_.droppedRecords_.load(std::memory_order_relaxed),
		.supported = state_.supported_,
		.timestampCommandsAvailable = state_.timestampCommandsAvailable_,
		.calibrated = state_.calibratedTimestampsAvailable_,
		.timestampValidBits = state_.timestampValidBits_,
		.timestampPeriodNs = state_.timestampPeriodNs_,
	};
}


} // namespace FlowUi::devSystems
#endif
