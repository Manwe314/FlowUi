#include "devSystems/devMonitoringAndReporting/memory/DevEnvironmentMemoryProbe.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <limits>
#include <mutex>


#if defined(__linux__)
#include <sys/resource.h>
#include <unistd.h>
#elif defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace FlowUi::devSystems {
namespace {

uint64_t steadyNowNs() noexcept {
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count());
}

void mark(ProcessMemorySnapshot& result, ProcessMemoryFieldBit field) noexcept {
	result.availableFields |= static_cast<uint32_t>(field);
}

ProcessMemorySnapshot sampleProcessMemory(uint64_t capturedAtNs) noexcept {
	ProcessMemorySnapshot result{};
	result.capturedAtNs = capturedAtNs;
	const uint64_t begin = steadyNowNs();
#if defined(__linux__)
	if (FILE* statm = std::fopen("/proc/self/statm", "r")) {
		unsigned long long virtualPages = 0u;
		unsigned long long residentPages = 0u;
		unsigned long long sharedPages = 0u;
		if (std::fscanf(statm, "%llu %llu %llu", &virtualPages, &residentPages, &sharedPages) == 3) {
			const uint64_t pageSize = static_cast<uint64_t>(std::max<long>(1, ::sysconf(_SC_PAGESIZE)));
			result.virtualBytes = virtualPages * pageSize;
			result.residentBytes = residentPages * pageSize;
			result.sharedBytes = sharedPages * pageSize;
			mark(result, ProcessMemoryFieldBit::VirtualBytes);
			mark(result, ProcessMemoryFieldBit::ResidentBytes);
			mark(result, ProcessMemoryFieldBit::SharedBytes);
		}
		std::fclose(statm);
	}
	struct rusage usage{};
	if (::getrusage(RUSAGE_SELF, &usage) == 0) {
		result.peakResidentBytes = static_cast<uint64_t>(std::max<long>(0, usage.ru_maxrss)) * 1024u;
		result.pageFaultCount = static_cast<uint64_t>(usage.ru_minflt) + static_cast<uint64_t>(usage.ru_majflt);
		mark(result, ProcessMemoryFieldBit::PeakResidentBytes);
		mark(result, ProcessMemoryFieldBit::PageFaultCount);
	}
#elif defined(_WIN32)
	PROCESS_MEMORY_COUNTERS_EX counters{};
	if (GetProcessMemoryInfo(GetCurrentProcess(),
		reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters))) {
		result.residentBytes = counters.WorkingSetSize;
		result.peakResidentBytes = counters.PeakWorkingSetSize;
		result.privateBytes = counters.PrivateUsage;
		result.pageFaultCount = counters.PageFaultCount;
		mark(result, ProcessMemoryFieldBit::ResidentBytes);
		mark(result, ProcessMemoryFieldBit::PeakResidentBytes);
		mark(result, ProcessMemoryFieldBit::PrivateBytes);
		mark(result, ProcessMemoryFieldBit::PageFaultCount);
	}
#elif defined(__APPLE__)
	mach_task_basic_info_data_t info{};
	mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
	if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO,
		reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS) {
		result.virtualBytes = info.virtual_size;
		result.residentBytes = info.resident_size;
		mark(result, ProcessMemoryFieldBit::VirtualBytes);
		mark(result, ProcessMemoryFieldBit::ResidentBytes);
	}
	struct rusage usage{};
	if (::getrusage(RUSAGE_SELF, &usage) == 0) {
		result.peakResidentBytes = static_cast<uint64_t>(std::max<long long>(0, usage.ru_maxrss));
		result.pageFaultCount = static_cast<uint64_t>(usage.ru_minflt) + static_cast<uint64_t>(usage.ru_majflt);
		mark(result, ProcessMemoryFieldBit::PeakResidentBytes);
		mark(result, ProcessMemoryFieldBit::PageFaultCount);
	}
#endif
	result.sampleDurationNs = steadyNowNs() - begin;
	result.accuracy = result.availableFields == 0u ? MemoryAccuracy::Unavailable : MemoryAccuracy::Estimate;
	return result;
}


} // namespace

struct DevEnvironmentMemoryProbe::Impl {
	std::mutex mutex{};
	DevMemoryConfig config{};
	GpuMemoryProbeBinding gpuProbe{};
	ProcessMemorySnapshot process{};
	GpuMemorySnapshot gpu{};
	uint64_t lastProcessNs = 0u;
	uint64_t lastGpuNs = 0u;
	uint64_t gpuSampleCount = 0u;
};

DevEnvironmentMemoryProbe::DevEnvironmentMemoryProbe() : impl_(std::make_unique<Impl>()) {}
DevEnvironmentMemoryProbe::~DevEnvironmentMemoryProbe() = default;

Status DevEnvironmentMemoryProbe::bindGpuProbe(GpuMemoryProbeBinding binding) noexcept {
	if (!binding.owner || !binding.sample)
		return unexpectedError(
			makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::StorageInitialize));
	std::scoped_lock lock(impl_->mutex);
	impl_->gpuProbe = binding;
	impl_->gpu = {};
	impl_->lastGpuNs = 0;
	impl_->gpuSampleCount = 0;
	return {};
}
void DevEnvironmentMemoryProbe::detachGpuProbe() noexcept {
	std::scoped_lock lock(impl_->mutex);
	impl_->gpuProbe = {};
	impl_->gpu = {};
}

void DevEnvironmentMemoryProbe::setConfig(const DevMemoryConfig& config) noexcept {
	std::scoped_lock lock(impl_->mutex);
	impl_->config = config;
}

void DevEnvironmentMemoryProbe::advanceGpuFrameIndex(uint32_t frameIndex) noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (impl_->config.gpuMemory && impl_->gpuProbe.owner && impl_->gpuProbe.advanceFrameIndex)
		impl_->gpuProbe.advanceFrameIndex(impl_->gpuProbe.owner, frameIndex);
}

MemoryEnvironmentSnapshot DevEnvironmentMemoryProbe::sample(
	uint64_t nowNs,
	uint64_t safelyAttributableFlowUiCpuBytes,
	bool force) noexcept {
	std::scoped_lock lock(impl_->mutex);
	if (impl_->config.processMemory && (force || impl_->lastProcessNs == 0u ||
		nowNs - impl_->lastProcessNs >= impl_->config.processSampleIntervalNs)) {
		impl_->process = sampleProcessMemory(nowNs);
		impl_->lastProcessNs = nowNs;
	}
	if (impl_->config.gpuMemory && impl_->gpuProbe.owner && impl_->gpuProbe.sample &&
		(force || impl_->lastGpuNs == 0u ||
		 nowNs - impl_->lastGpuNs >= impl_->config.gpuBudgetSampleIntervalNs)) {
		const bool detailed =
			impl_->config.detailedGpuStatistics ||
			(impl_->config.detailedGpuStatsEverySamples != 0u &&
			 impl_->gpuSampleCount % impl_->config.detailedGpuStatsEverySamples == 0u);
		const auto sampled = impl_->gpuProbe.sample(impl_->gpuProbe.owner, impl_->config, nowNs,
													detailed, impl_->gpu);
		if (!sampled)
			impl_->gpu.available = false;
		impl_->lastGpuNs = nowNs;
		++impl_->gpuSampleCount;
	}

	MemoryEnvironmentSnapshot result{};
	result.process = impl_->process;
	result.gpu = impl_->gpu;
	result.safelyAttributableFlowUiCpuBytes = safelyAttributableFlowUiCpuBytes;
	if ((result.process.availableFields & static_cast<uint32_t>(ProcessMemoryFieldBit::ResidentBytes)) != 0u) {
		if (result.process.residentBytes >= safelyAttributableFlowUiCpuBytes) {
			const uint64_t positive = result.process.residentBytes - safelyAttributableFlowUiCpuBytes;
			result.signedResidentDiscrepancy = positive > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())
				? std::numeric_limits<int64_t>::max() : static_cast<int64_t>(positive);
			result.unattributedResidentResidual = positive;
		} else {
			const uint64_t negative = safelyAttributableFlowUiCpuBytes - result.process.residentBytes;
			result.signedResidentDiscrepancy = negative > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())
				? std::numeric_limits<int64_t>::min() : -static_cast<int64_t>(negative);
		}
	} else {
		result.residualFlags = result.residualFlags | MemorySampleFlag::Unsupported;
	}
	return result;
}

} // namespace FlowUi::devSystems

#endif
