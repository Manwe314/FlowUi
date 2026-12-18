#pragma once
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevPerformanceCapture.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevTimingReporting.hpp"
#include <filesystem>
#include <ostream>
namespace FlowUi::devSystems {
/**
 * @brief Write one versioned CSV row per retained timing record to the supplied stream.
 *
 * Missing values stay empty. Integer durations and identities retain their exact values.
 * @return A failure status if serialization or the stream write fails.
 */
[[nodiscard]] Status
write_performance_capture_csv(std::ostream& output, const TimingCaptureSnapshot& snapshot,
							  const TimingReportingStatus& reporting_status,
							  const PerformanceCaptureStatus& capture_status) noexcept;
/**
 * @brief Export a sealed capture generation to a timestamped CSV.
 *
 * Pass a nonzero generation with retained ticks. An empty directory selects the executable
 * directory. The operation releases the reporting view before disk I/O.
 * @return The completed file path or an error if the generation is unavailable or writing fails.
 */
[[nodiscard]] Result<std::filesystem::path>
export_performance_capture_csv(DevTimingReporting& reporting, uint64_t expected_generation,
							   const PerformanceCaptureStatus& capture_status,
							   const std::filesystem::path& directory = {}) noexcept;
} // namespace FlowUi::devSystems
#endif
