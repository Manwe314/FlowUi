#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/timing/DevTimingTypes.hpp"
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace FlowUi::devSystems {
class DevTiming;
/** @brief Semantic timestamp boundaries independent of native stage flag values. */
enum class GpuTimingStage : uint8_t {
	Unknown = 0, /**< The provider could not map this boundary to a known stage. */
	CommandStart = 1, /**< Beginning of the measured command range. */
	CommandEnd = 2 /**< End of the measured command range. */
};

/** @brief Bitmask describing GPU query completion and calibration quality. */
enum class GpuTimingRecordFlag : uint16_t {
	/** No completion or calibration flags set. */
	None = 0u,
	/** Measurement completed normally. */
	Completed = 1u << 0u,
	/** Device timestamp lacks CPU clock alignment. */
	Uncalibrated = 1u << 1u,
	/** Capture capacity omitted some nested detail. */
	DetailTruncated = 1u << 2u,
};

/** @brief Work measured by a span, independent of the frame that presents its output. */
enum class GpuTimingScope : uint8_t {
	/** Rendering work for a window frame. */
	WindowFrame,
	/** A separately submitted viewport production job. */
	ViewportJob,
	/** A resource transfer submission. */
	Transfer,
	/** An observation submission that copies results for host access. */
	Readback,
};

/** @brief Return the underlying integer representation of GPU timing flags. */
[[nodiscard]] constexpr uint16_t gpuTimingRecordFlags(GpuTimingRecordFlag flag) noexcept {
	return static_cast<uint16_t>(flag);
}

/**
 * @brief A completed device timestamp span and its submission identity.
 *
 * Device ticks wrap at the reported bit width. The provider converts the wrapped difference using
 * the period in nanoseconds per tick. When Uncalibrated is set, duration remains useful but the
 * start cannot be placed on the CPU timeline.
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
	uint64_t device_identity = 0, /**< Logical graphics domain identifying this device timeline. */
		queue_identity = 0; /**< Logical queue ID. Vulkan uses the completion lane plus one. */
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
	/** Window associated with the accepted work, or InvalidWindowId for unassociated work. */
	WindowId window = InvalidWindowId;
	/** Device lifetime associated with the work. Zero means no epoch was supplied. */
	uint64_t deviceEpoch = 0u;
	/** Render target generation used by this work, when it targets a particular surface. */
	uint64_t targetGeneration = 0u;
	/** Recording frame epoch carried by the work report. Zero means unspecified. */
	uint64_t frameEpoch = 0u;
	/**
	 * Identity of this work attempt, independent of frame and submission numbers. Zero means
	 * unspecified.
	 */
	uint64_t attemptIdentity = 0u;
	/** Completion lane of the exact accepted receipt. */
	uint32_t completionLane = 0u;
	/** Operation associated with the accepted submission. */
	GpuTimingScope scope = GpuTimingScope::WindowFrame;
};

/**
 * @brief Timestamp support and cumulative loss counters for this collector.
 *
 * Draining records leaves counters intact. Calibration support does not guarantee that any given
 * span was calibrated. Check each record’s flags before aligning clocks.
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

/**
 * @brief State shared by the collector and the selected timestamp producer.
 *
 * Set capabilities before concurrent use. Protect every queue access with recordsMutex_. Counters
 * accumulate from collector construction and survive drains. Individual atomic reads can observe
 * different instants.
 */
struct GpuTimingProducerState {
	/** Borrowed timing owner supplying capture settings and descriptor registration. */
	DevTiming* timing_ = nullptr;
	/** Whether the selected queue supports usable device timestamps. */
	bool supported_ = false;
	/** Whether the provider can record ordered timestamp commands. */
	bool timestampCommandsAvailable_ = false;
	/** Whether the provider can attempt to align device ticks with the CPU clock. */
	bool calibratedTimestampsAvailable_ = false;
	/** Valid low bits per device timestamp, from 1 to 64. Zero indicates no valid width. */
	uint32_t timestampValidBits_ = 0u;
	/** Nanoseconds per device tick, or zero when unavailable. */
	double timestampPeriodNs_ = 0.0;
	/** Serializes publication and consumption of completedRecords_. */
	mutable std::mutex recordsMutex_{};
	/** Resolved records awaiting the next drain, bounded by the producer record capacity. */
	std::vector<GpuTimingRecord> completedRecords_{};
	/** Submissions whose timestamp queries were processed. */
	std::atomic<uint64_t> resolvedSubmissions_{0u};
	/** Resolved zones before applying the output queue capacity. */
	std::atomic<uint64_t> recordedZones_{0u};
	/** Zones omitted when the query plan ran out of capacity. */
	std::atomic<uint64_t> truncatedZones_{0u};
	/** Zones missing a usable beginning or ending query result. */
	std::atomic<uint64_t> unavailableQueries_{0u};
	/** Failures while preparing timestamp query resources. */
	std::atomic<uint64_t> queryPoolFailures_{0u};
	/** Failures while reading back query results. */
	std::atomic<uint64_t> queryReadFailures_{0u};
	/** Records lost during resolution or because the completed queue was full. */
	std::atomic<uint64_t> droppedRecords_{0u};
};
struct GpuTimingProviderAccess;

/**
 * @brief Collects resolved timestamp records for a single timing owner.
 * Drains consume only completed records and leave quality counters intact.
 */
class DevGpuTiming {
public:
	/** @brief Register built-in GPU zones and borrow timing for the collector’s lifetime. */
	explicit DevGpuTiming(DevTiming& timing) noexcept;
	/** @brief Discard undrained records. Stop producer access before destroying the collector. */
	~DevGpuTiming();
	/** A collector owns a single producer queue. */
	DevGpuTiming(const DevGpuTiming&) = delete;
	/** Copy assignment would replace pending records and provider state. */
	DevGpuTiming& operator=(const DevGpuTiming&) = delete;
	/** @brief Whether the selected producer reported timestamp support. */
	[[nodiscard]] bool supported() const noexcept;
	/** @brief Whether timestamp capture is supported and currently enabled. */
	[[nodiscard]] bool enabled() const noexcept;
	/**
	 * @brief Append completed records to caller-owned storage and clear the queue under its lock.
	 */
	void drain_completed_records_into(std::vector<GpuTimingRecord>& destination);
	/** @brief Transfer all completed records to an owned vector under the queue lock. */
	[[nodiscard]] std::vector<GpuTimingRecord> drainCompletedRecords();
	/**
	 * @brief Read current capabilities and cumulative quality counters without draining the queue.
	 */
	[[nodiscard]] GpuTimingQualitySnapshot qualitySnapshot() const noexcept;

private:
	friend struct GpuTimingProviderAccess;
	GpuTimingProducerState state_{};
};

/** @brief Access for the selected renderer’s timestamp producer. */
struct GpuTimingProviderAccess {
	/**
	 * @brief Borrow producer state for at most the lifetime of the collector.
	 * Only the selected timestamp producer should publish through this interface. Hold
	 * recordsMutex_ while appending records. Consumers use the collector’s drain and quality
	 * queries.
	 */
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
