#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include "devSystems/devMonitoringAndReporting/reporting/DevErrorReporting.hpp"
#include <string>

namespace FlowUi::devSystems {

/** @brief Owned registered source text, independent of recorder/catalogue storage. */
struct DevDiagnosticsSource {
	std::string name{}, /**< Owned name text, independent of recorder storage. */
		file{}, /**< Owned file text, independent of recorder storage. */
		function{}; /**< Owned function text, independent of recorder storage. */
	/** Stable identity of this retained entity; zero means unassigned. */
	uint64_t id = 0;
	uint32_t line = 0, /**< Source line number, or zero if unavailable. */
		column = 0; /**< Source column number, or zero if unavailable. */
};

/** @brief Owned breadcrumb descriptor without a source location. */
struct DevDiagnosticsBreadcrumbDescriptor {
	/** Display name for this source, track or descriptor. */
	std::string name{};
	/** Stable identity of this retained entity; zero means unassigned. */
	uint64_t id = 0;
};

/** @brief Searchable context from every retained step, excluding native/evidence payloads. */
struct DevDiagnosticsStepReference {
	/** Producer context copied when this evidence was captured. */
	DevErrorContext context{};
	uint64_t source_id = 0, /**< Registered source identity referenced by this diagnostic step. */
		sequence = 0; /**< Monotonic capture sequence used to order retained records. */
	/** Producer thread track recorded with this diagnostic step. */
	uint32_t thread_track = 0;
};

/** @brief One retained occurrence start, irrespective of its number of captured steps. */
struct DevDiagnosticsOccurrenceRow {
	/** Owned retained causal steps or their compact searchable references. */
	std::vector<DevDiagnosticsStepReference> steps{};
	/** Production error contract and compact payload captured for this occurrence. */
	FlowUiError error{};
	uint64_t id = 0, /**< Stable identity of this retained entity, or zero if unassigned. */
		first_app_tick = 0, /**< First application tick associated with the occurrence. */
		last_app_tick = 0; /**< Last application tick associated with the occurrence. */
	uint64_t first_timestamp_ns = 0, /**< First observed occurrence timestamp in nanoseconds. */
		last_timestamp_ns = 0; /**< Last observed occurrence timestamp in nanoseconds. */
	/** Resolution applied or reported for the error contract. */
	ErrorResolution resolution = ErrorResolution::None;
	/** Retention, correlation or collection state of this record. */
	DevErrorOccurrenceState state = DevErrorOccurrenceState::Open;
	/** Bitmask of completion, provenance and capture-quality conditions. */
	DevErrorRecordFlag flags = DevErrorRecordFlag::None;
};

/**
 * @brief A coherent copy of retained diagnostic summaries.
 *
 * Timestamps bound the observed records. Missing records can leave gaps inside that interval.
 */
struct DevDiagnosticsSnapshot {
	/** Owned chronological diagnostic occurrence rows. */
	std::vector<DevDiagnosticsOccurrenceRow> rows{};
	/** Owned diagnostic source metadata independent of recorder storage. */
	std::vector<DevDiagnosticsSource> sources{};
	/** Owned breadcrumb names and identities. */
	std::vector<DevDiagnosticsBreadcrumbDescriptor> breadcrumb_descriptors{};
	/** Availability or quality state of this capture result. */
	DevErrorReportingStatus status{};
	/** Reporting retention configuration observed with this dataset. */
	DevErrorReportingConfig config{};
	/** Diagnostic producer capture configuration observed with this dataset. */
	DevErrorConfig capture_config{};
	/** Revision identifying the observed metadata, report or safe-point state. */
	uint64_t revision = 0;
	/**
	 * True when the caller supplied a stack provider override. The platform provider can collect
	 * stacks even when this flag is false.
	 */
	bool stack_provider_available = false;
};

/**
 * @brief Owns the text backing advice views in occurrence and advice order.
 * Rebind the views after copying or replacing the stored strings.
 */
struct DevDiagnosticsAdviceText {
	std::string title{}, /**< Advice heading. */
		explanation{}, /**< Explanation of the diagnostic. */
		suggested_action{}, /**< Suggested next step. */
		configuration_key{}, /**< Related configuration setting. */
		documentation{}, /**< Related documentation reference. */
		limitation{}; /**< Limits of the available evidence. */
};

/** @brief Complete bounded dataset shared by Freeze and both export formats. */
struct DevDiagnosticsInvestigation {
	/** Owned list view and metadata captured consistently with the investigation. */
	DevDiagnosticsSnapshot snapshot{};
	/** Owned retained diagnostic occurrences and their full bounded evidence. */
	std::vector<DevErrorOccurrence> occurrences{};
	/** Owned raw stack traces referenced by the retained occurrences. */
	std::vector<DevErrorStackTrace> stacks{};
	/** Owned error-triggered evidence captures. */
	std::vector<DevErrorTriggeredCapture> captures{};
	/** Owned advice prose used to rebind occurrence advice views after copying. */
	std::vector<DevDiagnosticsAdviceText> advice_text{};
	/** Optional owned allocation-free evidence from a fatal boundary. */
	std::optional<DevErrorFatalCapsule> fatal_capsule{};
	/** Optional exact retained occurrence selected for the investigation. */
	std::optional<DevErrorOccurrenceId> selected_id{};
	/** Estimated owned storage footprint in bytes. */
	uint64_t owned_bytes = 0;

	/** Construct an empty owned investigation dataset. */
	DevDiagnosticsInvestigation() noexcept = default;
	/**
	 * @brief Copy or move owned evidence and ensure descriptor or advice views refer to this dataset's
	 * owned text.
	 */
	DevDiagnosticsInvestigation(const DevDiagnosticsInvestigation& other);
	/**
	 * @brief Copy or move owned evidence and ensure descriptor or advice views refer to this dataset's
	 * owned text.
	 */
	DevDiagnosticsInvestigation(DevDiagnosticsInvestigation&& other) noexcept;
	/** @brief Assign owned state, transferring moves or rebinding borrowed views after a copy as required. */
	DevDiagnosticsInvestigation& operator=(const DevDiagnosticsInvestigation& other);
	/** @brief Assign owned state, transferring moves or rebinding borrowed views after a copy as required. */
	DevDiagnosticsInvestigation& operator=(DevDiagnosticsInvestigation&& other) noexcept;
	/** @brief Rebind captured advice views after materialization or copying owned text. */
	void bind_advice_text() noexcept;
};

/**
 * @brief Estimate owned bytes in vector capacities, descriptors and advice text, excluding recorder
 * pointers.
 */
[[nodiscard]] uint64_t
diagnostics_owned_bytes(const DevDiagnosticsInvestigation& investigation) noexcept;

/**
 * @brief Select one exact occurrence from an owned investigation without querying live reporting.
 * @return An owned investigation or an error if the ID is unavailable.
 */
[[nodiscard]] Result<DevDiagnosticsInvestigation>
select_diagnostics_investigation(const DevDiagnosticsInvestigation& investigation,
								 DevErrorOccurrenceId occurrence_id) noexcept;

} // namespace FlowUi::devSystems

#endif
