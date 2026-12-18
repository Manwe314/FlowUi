#pragma once
#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"
#include <cstdint>
namespace FlowUi {
/**
 * @brief Renderer events delivered across all windows of one managed run.
 *
 * AppService::rendererDiagnostics() returns a copy and requires a ready service. A new
 * run starts with zero counts. Reads never reset them. Counters saturate at UINT64_MAX.
 * Serial maxima summarize reports and cannot prove completion of an individual use.
 */
struct RendererDiagnosticsSnapshot {
	FlowUiError lastError{}; /**< Latest work error, with ErrorCode::None until one is reported. */
	/** @brief Work accepted for execution, including work still in flight. */
	uint64_t acceptedSubmissionCount = 0;
	uint64_t completedSubmissionCount = 0; /**< Work reported complete by the renderer. */
	uint64_t rejectedSubmissionCount = 0; /**< Submissions rejected before any work ran. */
	uint64_t quarantinedSubmissionCount = 0; /**< Submissions whose execution could not be ruled out. */
	/** @brief Work attempts canceled before completion, excluding withdrawn presentations. */
	uint64_t canceledAttemptCount = 0;
	uint64_t lostEventCount = 0; /**< Work reports signaling renderer loss. */
	uint64_t lastEventSequence = 0; /**< Latest delivered event number, zero before the first event. */
	uint64_t highestAcceptedSerial = 0; /**< Largest accepted submission serial, zero if none. */
	uint64_t highestCompletedSerial = 0; /**< Largest completed submission serial, zero if none. */
	uint64_t graphicsDomainIdentity = 0; /**< Graphics domain of the latest event, zero if absent. */
	uint64_t deviceEpoch = 0; /**< Device generation of the latest event, zero if absent. */
	/** @brief Window of the latest event, InvalidWindowId if unscoped or absent. */
	WindowId lastWindow = InvalidWindowId;
	bool lost = false; /**< True after a loss report or while the current graphics domain is lost. */
};
} // namespace FlowUi
