#pragma once
#include "FlowUi/Public/Core/errorManagement/Error.hpp"
#include "FlowUi/Public/Core/identificationTypes/WindowId.hpp"
#include <cstdint>
namespace FlowUi {
/** Aggregated delivered renderer events. Acceptance counts never imply completion. */
struct RendererDiagnosticsSnapshot {
	FlowUiError lastError{};
	uint64_t acceptedSubmissionCount = 0;
	uint64_t completedSubmissionCount = 0;
	uint64_t rejectedSubmissionCount = 0;
	uint64_t quarantinedSubmissionCount = 0;
	uint64_t canceledAttemptCount = 0;
	uint64_t lostEventCount = 0;
	uint64_t lastEventSequence = 0;
	uint64_t highestAcceptedSerial = 0;
	uint64_t highestCompletedSerial = 0;
	uint64_t graphicsDomainIdentity = 0;
	uint64_t deviceEpoch = 0;
	WindowId lastWindow = InvalidWindowId;
	bool lost = false;
};
} // namespace FlowUi
