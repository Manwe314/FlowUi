#pragma once

#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#if FLOW_UI_DEV_MODE
#include "devSystems/devMonitoringAndReporting/timing/DevTimingTypes.hpp"
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace FlowUi::devSystems {
class DevTiming;
/** Semantic measurement points; native stage flag encodings remain provider-owned. */
enum class GpuTimingStage : uint8_t { Unknown = 0, CommandStart = 1, CommandEnd = 2 };

/** Bitmask describing GPU query completion and calibration quality. */
enum class GpuTimingRecordFlag : uint16_t {
	/** No flags or entity attribution. */
	None = 0u,
	/** Measurement completed normally. */
	Completed = 1u << 0u,
	/** Device timestamp lacks CPU clock alignment. */
	Uncalibrated = 1u << 1u,
	/** Capture capacity omitted some nested detail. */
	DetailTruncated = 1u << 2u,
};

/** Work scope for a timestamp span, independent of the frame used to present it. */
enum class GpuTimingScope : uint8_t {
	WindowFrame,
	ViewportJob,
	Transfer,
	Readback,
};

/** Return the underlying integer representation of GPU timing flags. */
[[nodiscard]] constexpr uint16_t gpuTimingRecordFlags(GpuTimingRecordFlag flag) noexcept {
	return static_cast<uint16_t>(flag);
}

/**
 * Resolved GPU timestamp span. Raw device ticks and period are retained alongside nanosecond
 * duration and optional CPU clock alignment.
 */
struct GpuTimingRecord {
	/** Raw device timestamp at the beginning of the GPU span. */
	uint64_t startTick = 0u;
	/** GPU timestamp delta after valid-bit wrapping. */
	uint64_t durationTicks = 0u;
	/** Measured duration in nanoseconds. */
	uint64_t durationNs = 0u;
	/** Device timestamp period in nanoseconds per tick. */
	double timestamp_period_ns = 0;
	/** Number of valid bits in raw device timestamps. */
	uint32_t timestamp_valid_bits = 64;
	/** Calibrated GPU start on the CPU clock, in nanoseconds; unavailable when uncalibrated. */
	uint64_t cpuAlignedStartNs = 0u;
	/** Maximum calibration uncertainty in nanoseconds. */
	uint64_t calibrationMaximumDeviationNs = 0u;
	/** Renderer submission sequence associated with this evidence. */
	uint64_t submissionSerial = 0u;
	/** @var GpuTimingRecord::device_identity
	 * Opaque device identity used to distinguish GPU timelines.
	 */
	/** @var GpuTimingRecord::queue_identity
	 * Opaque queue identity used to distinguish GPU timelines.
	 */
	uint64_t device_identity = 0, queue_identity = 0;
	/** Stable timing descriptor identity; zero is unassigned. */
	TimingZoneTypeId typeId = 0u;
	/** Window and frame sequence associated with this evidence. */
	WindowFrameKey frame{};
	/** Application tick associated with this evidence; zero means unassigned. */
	AppTickId appTick = 0u;
	/** Primary numeric entity identity interpreted by entityKind. */
	uint64_t primaryEntityId = 0u;
	/** Secondary numeric entity identity interpreted by entityKind. */
	uint64_t secondaryEntityId = 0u;
	/** Identity of the clock calibration used for CPU alignment. */
	uint64_t calibrationId = 0u;
	/** Index of this zone within its submission plan; UINT32_MAX means unavailable. */
	uint32_t zone_index = UINT32_MAX;
	/** Parent zone index within the submission plan; UINT32_MAX means root. */
	uint32_t parentZoneIndex = UINT32_MAX;
	/** Provider queue group index; UINT32_MAX means unavailable. */
	uint32_t queueFamilyIndex = UINT32_MAX;
	/** Semantic point at which the beginning timestamp is measured. */
	GpuTimingStage beginStage = GpuTimingStage::CommandStart;
	/** Semantic point at which the ending timestamp is measured. */
	GpuTimingStage endStage = GpuTimingStage::CommandEnd;
	/** Entity tag that defines the meaning of the numeric entity identities. */
	TimingEntityKind entityKind = TimingEntityKind::None;
	/** Zero-based nesting depth within the producer stack or frame-slot plan. */
	uint8_t depth = 0u;
	/** Bitmask of completion, provenance and capture-quality conditions. */
	uint16_t flags = gpuTimingRecordFlags(GpuTimingRecordFlag::Completed) |
		gpuTimingRecordFlags(GpuTimingRecordFlag::Uncalibrated);
	/** Owning window for application-tick work with no presented frame. */
	WindowId window = InvalidWindowId;
	/** The provider's lifetime and work coordinates, when available. */
	uint64_t deviceEpoch = 0u;
	uint64_t targetGeneration = 0u;
	uint64_t frameEpoch = 0u;
	uint64_t attemptIdentity = 0u;
	/** Completion lane of the exact accepted receipt. */
	uint32_t completionLane = 0u;
	GpuTimingScope scope = GpuTimingScope::WindowFrame;
};

/**
 * GPU capability and query-quality snapshot. Uncalibrated timestamps cannot be placed directly on
 * the CPU timeline.
 */
struct GpuTimingQualitySnapshot {
	/** Number of resolved submissions. */
	uint64_t resolvedSubmissions = 0u;
	/** Number of recorded zones. */
	uint64_t recordedZones = 0u;
	/** Number of truncated zones. */
	uint64_t truncatedZones = 0u;
	/** Number of unavailable queries. */
	uint64_t unavailableQueries = 0u;
	/** Number of query pool failures. */
	uint64_t queryPoolFailures = 0u;
	/** Number of query read failures. */
	uint64_t queryReadFailures = 0u;
	/** Number of dropped records. */
	uint64_t droppedRecords = 0u;
	/** Whether the renderer queue supports timestamp capture. */
	bool supported = false;
	/** Whether the selected producer supports ordered timestamp recording. */
	bool timestampCommandsAvailable = false;
	/** Whether device timestamps can be aligned with the CPU capture clock. */
	bool calibrated = false;
	/** Number of valid bits in raw device timestamps. */
	uint32_t timestampValidBits = 0u;
	/** Device timestamp period in nanoseconds per tick. */
	double timestampPeriodNs = 0.0;
};

/** Neutral record storage shared by the collector and its selected timestamp producer. */
struct GpuTimingProducerState {
	DevTiming* timing_ = nullptr;
	bool supported_ = false;
	bool timestampCommandsAvailable_ = false;
	bool calibratedTimestampsAvailable_ = false;
	uint32_t timestampValidBits_ = 0u;
	double timestampPeriodNs_ = 0.0;
	mutable std::mutex recordsMutex_{};
	std::vector<GpuTimingRecord> completedRecords_{};
	std::atomic<uint64_t> resolvedSubmissions_{0u};
	std::atomic<uint64_t> recordedZones_{0u};
	std::atomic<uint64_t> truncatedZones_{0u};
	std::atomic<uint64_t> unavailableQueries_{0u};
	std::atomic<uint64_t> queryPoolFailures_{0u};
	std::atomic<uint64_t> queryReadFailures_{0u};
	std::atomic<uint64_t> droppedRecords_{0u};
};
struct GpuTimingProviderAccess;

/** Collects provider timestamp observations without importing a graphics SDK. */
class DevGpuTiming {
public:
	explicit DevGpuTiming(DevTiming& timing) noexcept;
	~DevGpuTiming();
	DevGpuTiming(const DevGpuTiming&) = delete;
	DevGpuTiming& operator=(const DevGpuTiming&) = delete;
	/** Whether the selected producer reported timestamp support. */
	[[nodiscard]] bool supported() const noexcept;
	/** Whether timestamp capture is supported and currently enabled. */
	[[nodiscard]] bool enabled() const noexcept;
	/** Append measured records and consume them from the producer queue. */
	void drain_completed_records_into(std::vector<GpuTimingRecord>& destination);
	/** Transfer all measured records into an owned vector. */
	[[nodiscard]] std::vector<GpuTimingRecord> drainCompletedRecords();
	/** Observe capability and quality counters without consuming records. */
	[[nodiscard]] GpuTimingQualitySnapshot qualitySnapshot() const noexcept;

private:
	friend struct GpuTimingProviderAccess;
	GpuTimingProducerState state_{};
};

/** Typed producer-authoring access; every published record remains owned by the collector. */
struct GpuTimingProviderAccess {
	[[nodiscard]] static GpuTimingProducerState& state(DevGpuTiming& collector) noexcept {
		return collector.state_;
	}
};

namespace gpu_timing_zones {

/** Immutable built-in timing descriptor for submission. */
inline constexpr TimingZoneDescriptor kSubmission = makeBuiltinTimingDescriptor(
	0xf0d64f3b1a7c2901ull, TimingCategory::Gpu, TimingZoneRole::GpuWork,
	CpuTimingLevel::OnlyFrameTime, "flowui.gpu.submission");
/** Immutable built-in timing descriptor for viewport pass. */
inline constexpr TimingZoneDescriptor kViewportPass = makeBuiltinTimingDescriptor(
	0xf0d64f3b1a7c2902ull, TimingCategory::Gpu, TimingZoneRole::GpuWork,
	CpuTimingLevel::OnlyFrameTime, "flowui.gpu.viewport_pass");
/** Immutable built-in timing descriptor for ui pass. */
inline constexpr TimingZoneDescriptor kUiPass = makeBuiltinTimingDescriptor(
	0xf0d64f3b1a7c2903ull, TimingCategory::Gpu, TimingZoneRole::GpuWork,
	CpuTimingLevel::OnlyFrameTime, "flowui.gpu.ui_pass");

} // namespace gpu_timing_zones
} // namespace FlowUi::devSystems
#endif
