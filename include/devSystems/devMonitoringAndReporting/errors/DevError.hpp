#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include <memory>
#include <optional>
#include <string_view>
#include <string>
#include "FlowUi/Public/Core/Service/identificationTypes/ResourceKey.hpp"
#include <vector>

#include "devSystems/devMonitoringAndReporting/errors/DevErrorRecorder.hpp"

namespace FlowUi::devSystems {

/**
 * @brief Owned resource request text linked to a recorded diagnostic occurrence.
 *
 * The producer copies the spelling and qualifiers separately. A recorded occurrence can lack this
 * evidence if the producer exhausts its record or text budget.
 */
struct DevResourceRequestEvidence {
	/** Owned copy of the key’s diagnostic spelling, empty if the caller supplied none. */
	std::string requestedName{};
	/** Owned request details that distinguish uses of the same key. Empty if omitted. */
	std::string qualifiers{};
	/** Error recorded when this resource request failed. */
	FlowUiError error{};
	/** Requested numeric key with its borrowed debugName cleared. Zero denotes no key. */
	ResourceKey key{};
	/** Join key for the associated error record. Zero means no occurrence was assigned. */
	DevErrorOccurrenceId occurrence = 0;
};

/**
 * @brief Producer counts at a consumer safe point. Additional recorders require their own barrier.
 */
struct DevErrorProducerScope {
	/** Number of events recorded by the shared fallback producer. */
	uint64_t fallback_events = 0;
	/** Number of registered thread-specific producer recorders. */
	uint32_t recorder_count = 0;
	/** Whether the current thread is the sole registered thread-specific producer. */
	bool current_thread_only = false;
};

/**
 * @brief Collects bounded diagnostic records, causal steps and deferred snapshots.
 *
 * Release thread attachments and unregister borrowed snapshot providers before destruction.
 */
class DevErrorMonitoring {
public:
	/** @brief Create diagnostic producers with the requested evidence levels and capacities. */
	explicit DevErrorMonitoring(DevErrorConfig config = {});
	/** @brief Release owned monitoring state after dependent recorders, attachments and scopes are finished. */
	~DevErrorMonitoring();
	/** Copying is disabled to preserve ownership and producer identity. */
	DevErrorMonitoring(const DevErrorMonitoring&) = delete;
	/** Copying is disabled to preserve ownership and producer identity. */
	DevErrorMonitoring& operator=(const DevErrorMonitoring&) = delete;

	/**
	 * @brief Attach a diagnostic recorder to the current thread.
	 *
	 * The recorder copies the track name. Destroy the attachment before the monitoring owner.
	 */
	[[nodiscard]] DevErrorThreadAttachment attachCurrentThread(std::string_view name);
	/**
	 * @brief Observe a production error event and append development evidence without changing production
	 * resolution or control flow.
	 */
	void observeProductionEvent(const ErrorEventView& event) noexcept;
	/** @brief Append a production boundary event to the specified diagnostic occurrence. */
	void recordProductionEvent(
		DevErrorOccurrenceId occurrence,
		const ErrorEventView& event,
		const DevErrorSourceDescriptor& source = {}) noexcept;
	/**
	 * @brief Begin a diagnostic occurrence and return its identity; native text is copied into bounded
	 * record storage.
	 */
	[[nodiscard]] DevErrorOccurrenceId recordRaised(
		FlowUiError error,
		const DevErrorSourceDescriptor& source,
		DevErrorRecordFlag flags = DevErrorRecordFlag::None,
		std::string_view nativeText = {}) noexcept;
	/** @brief Append one causal step and optional resolution to an existing occurrence. */
	void recordStep(
		DevErrorOccurrenceId occurrence,
		DevErrorStepKind kind,
		FlowUiError error = {},
		ErrorResolution resolution = ErrorResolution::None,
		const DevErrorSourceDescriptor& source = {}) noexcept;
	/**
	 * @brief Record a resource error and try to preserve its spelling and qualifiers.
	 * @return Zero if the occurrence could not be recorded. A nonzero ID can still lack request
	 * text. See droppedResourceRequests().
	 */
	[[nodiscard]] DevErrorOccurrenceId
	recordResourceRequest(FlowUiError error, ResourceKey key,
						  std::string_view qualifiers = {}) noexcept;
	/** @brief Copy retained resource evidence; owned strings survive monitoring mutations. */
	[[nodiscard]] std::vector<DevResourceRequestEvidence> resourceRequestSnapshot() const;
	/** @brief Release retained resource request text; previously copied snapshots remain owned. */
	void clearResourceRequests() noexcept;
	/** @brief Transfer pending request text to the consumer and reset its bounded producer budget. */
	void drainResourceRequestsInto(std::vector<DevResourceRequestEvidence>& output) noexcept;
	/** @brief Number of resource evidence records lost to capacity or allocation failure. */
	[[nodiscard]] uint64_t droppedResourceRequests() const noexcept;
	/** @brief Append a bounded immediate evidence block to an occurrence. */
	void recordEvidence(
		DevErrorOccurrenceId occurrence,
		const DevErrorEvidenceBlock& evidence,
		const DevErrorSourceDescriptor& source = {}) noexcept;
	/** @brief Append a breadcrumb with exact numeric values and optional occurrence attribution. */
	void recordBreadcrumb(
		const DevErrorBreadcrumbDescriptor& descriptor,
		uint64_t primaryValue = 0u,
		uint64_t secondaryValue = 0u,
		DevErrorOccurrenceId occurrence = 0u) noexcept;
	/**
	 * @brief Copy registered diagnostic source descriptors; their immutable text remains borrowed from
	 * registration storage.
	 */
	[[nodiscard]] std::vector<DevErrorSourceDescriptor> sourceSnapshot() const;
	/** @brief Copy registered breadcrumb descriptors; names remain borrowed from registration storage. */
	[[nodiscard]] std::vector<DevErrorBreadcrumbDescriptor> breadcrumbDescriptorSnapshot() const;
	/** @brief Copy retained raw stack traces into owned storage. */
	[[nodiscard]] std::vector<DevErrorStackTrace> stackSnapshot() const;
	/**
	 * @brief Register a borrowed nonzero source, owner and noexcept callback. The owner must remain alive
	 * until unregistered. Return false for invalid inputs or exhausted capacity.
	 */
	[[nodiscard]] bool registerSnapshotProvider(
		const DevErrorSnapshotProvider& provider) noexcept;
	/** @brief Remove the provider matching source and owner before destroying its borrowed owner. */
	void unregisterSnapshotProvider(
		DevErrorSnapshotSourceId source,
		const void* owner) noexcept;
	/**
	 * @brief Queue deferred capture for a nonzero occurrence/source at StackAndState detail or higher.
	 * Return false when disabled, invalid or out of capacity.
	 */
	[[nodiscard]] bool requestSnapshot(
		const DevErrorSnapshotRequest& request) noexcept;
	/**
	 * @brief Run queued provider callbacks at a consumer safe point and retain bounded results. The caller
	 * must ensure provider owners are safe to inspect.
	 */
	void captureDeferredSnapshots() noexcept;
	/** @brief Drain only newly produced data into reusable consumer storage. Each destination is cleared.
	 */
	void drain_snapshots_into(std::vector<DevErrorSnapshot>& destination);
	/** @brief Drain new records in sequence order without copying retained history. */
	void drain_records_into(std::vector<DevErrorRecord>& destination);
	/** @brief Drain new breadcrumbs in sequence order into reusable consumer storage. */
	void drain_breadcrumbs_into(std::vector<DevErrorBreadcrumb>& destination);
	/** @brief Consume newly captured snapshots into a new owned vector. */
	[[nodiscard]] std::vector<DevErrorSnapshot> drainSnapshots();
	/** @brief Consume newly produced diagnostic steps into a new owned vector. */
	[[nodiscard]] std::vector<DevErrorRecord> drainRecords();
	/** @brief Consume newly produced breadcrumbs into a new owned vector. */
	[[nodiscard]] std::vector<DevErrorBreadcrumb> drainBreadcrumbs();
	/** @brief Return cumulative capture capability and quality counters without consuming records. */
	[[nodiscard]] DevErrorQualitySnapshot qualitySnapshot() const noexcept;
	/** @brief Copy the most recent fixed fatal capsule, or return empty when none was captured. */
	[[nodiscard]] std::optional<DevErrorFatalCapsule> fatalCapsuleSnapshot() const noexcept;
	/**
	 * @brief Publish a fixed summary for later allocation-free fatal inspection at a synchronized safe
	 * point.
	 */
	void publishFatalSafePoint(const DevErrorFatalSafePointSummary& summary) noexcept;
	/**
	 * @brief Apply monitoring or reporting configuration; retained storage and pending work follow the
	 * owning service policy.
	 */
	void setConfig(const DevErrorConfig& config) noexcept;
	/** @brief Return a copy of the current effective configuration. */
	[[nodiscard]] DevErrorConfig config() const noexcept;
	/** @brief Identify when the current thread is the sole registered producer, without draining it. */
	[[nodiscard]] DevErrorProducerScope producer_scope() const noexcept;

private:
	friend class DevErrorRecorder;
	friend class DevErrorThreadAttachment;
	struct Impl;
	void detach(DevErrorRecorder& recorder) noexcept;
	std::unique_ptr<Impl> impl_{};
};

/**
 * @brief Record a development-only diagnostic through the active global monitoring owner. Copy native
 * text into bounded storage and preserve application control flow.
 */
void recordGlobalDevDiagnostic(
	FlowUiError error,
	const DevErrorSourceDescriptor& source,
	std::string_view nativeText = {}) noexcept;

/** @brief Record owned resource request evidence through the active monitoring owner. */
[[nodiscard]] DevErrorOccurrenceId
recordGlobalDevResourceRequest(FlowUiError error, ResourceKey key,
							   std::string_view qualifiers = {}) noexcept;

/** @brief Append a handled resource outcome to its existing occurrence when no application observer is active. */
void recordGlobalDevResourceOutcome(DevErrorOccurrenceId occurrence, const ErrorEventView& event,
									const DevErrorSourceDescriptor& source = {}) noexcept;

/** @brief Record a breadcrumb through the active global monitoring owner when one is available. */
void recordGlobalDevBreadcrumb(
	const DevErrorBreadcrumbDescriptor& descriptor,
	uint64_t primaryValue = 0u,
	uint64_t secondaryValue = 0u) noexcept;

} // namespace FlowUi::devSystems

#endif
