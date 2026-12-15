#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererRuntimeTypes.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"

#include <array>
#include <utility>

namespace FlowUi::detail::renderer {

/** Observed outcome, independent of native completion proof ownership. */
enum class WorkReportOutcome : uint8_t {
	Accepted,
	Completed,
	RejectedNoWork,
	Quarantined,
	Cancelled,
	Lost
};
enum class WorkReportStage : uint8_t {
	Preparation,
	Recording,
	Submission,
	Completion,
	Presentation,
	Domain
};
enum class WorkOperation : uint8_t { WindowFrame, ViewportJob, Transfer, Observation };
/** Attributed durable execution observation. Receipt acceptance alone never proves completion. */
struct WorkReport {
	storage::SubmissionToken receipt{};
	FlowUiError error{};
	uint64_t graphicsDomainIdentity = 0;
	uint64_t deviceEpoch = 0;
	uint64_t attemptIdentity = 0;
	uint64_t frameEpoch = 0;
	uint64_t targetGeneration = 0;
	WindowId window = InvalidWindowId;
	storage::FrameScope scope = storage::FrameScope::WindowFrame;
	WorkOperation operation = WorkOperation::WindowFrame;
	WorkReportOutcome outcome = WorkReportOutcome::Accepted;
	WorkReportStage stage = WorkReportStage::Submission;
};
enum class RuntimeEventKind : uint8_t {
	Work,
	DomainState,
	WindowState,
	/** A pending presentation reached the host. Report withdrawals as Work with stage Presentation
	 * and outcome Cancelled. Both carry the original receipt, graphics identity, epoch, generation
	 * and window through later report collection. Keep progress pending until delivery or final
	 * retirement. Immediate presentations return their result directly. None proves GPU completion.
	 */
	Presented
};
/** Cold runtime event; sequence identifies exactly-once accepted sink delivery. */
struct RuntimeEvent {
	WorkReport work{};
	uint64_t sequence = 0;
	uint64_t graphicsDomainIdentity = 0;
	uint64_t deviceEpoch = 0;
	uint64_t targetGeneration = 0;
	WindowId window = InvalidWindowId;
	RendererDomainState domainState = RendererDomainState::Uninitialized;
	TargetAvailability targetState = TargetAvailability::Unavailable;
	RuntimeEventKind kind = RuntimeEventKind::Work;
};
/** Returning false retains the exact front event for a later retry; callbacks must not reenter
 * progress. */
struct RuntimeEventSink {
	void* state = nullptr;
	bool (*accept)(void*, const RuntimeEvent&) noexcept = nullptr;
};

class WorkReportQueue;
/** Affine reservation guaranteeing report space before native acceptance can occur. */
class WorkReportReservation {
public:
	WorkReportReservation() noexcept = default;
	~WorkReportReservation() noexcept { reset(); }
	WorkReportReservation(const WorkReportReservation&) = delete;
	WorkReportReservation& operator=(const WorkReportReservation&) = delete;
	WorkReportReservation(WorkReportReservation&& other) noexcept { moveFrom(other); }
	WorkReportReservation& operator=(WorkReportReservation&& other) noexcept {
		if (this != &other) {
			reset();
			moveFrom(other);
		}
		return *this;
	}
	[[nodiscard]] explicit operator bool() const noexcept { return queue_ && remaining_ != 0; }
	[[nodiscard]] uint64_t attemptIdentity() const noexcept { return attemptIdentity_; }
	/** Publish into pre-reserved backing without allocation, user calls or failure. */
	void publish(WorkReport report) noexcept;
	void publish(RuntimeEvent event) noexcept;
	void reset() noexcept;

private:
	friend class WorkReportQueue;
	void moveFrom(WorkReportReservation& other) noexcept {
		queue_ = std::exchange(other.queue_, nullptr);
		slots_ = other.slots_;
		remaining_ = std::exchange(other.remaining_, 0);
		attemptIdentity_ = other.attemptIdentity_;
	}
	WorkReportQueue* queue_ = nullptr;
	std::array<uint32_t, 8> slots_{};
	uint32_t remaining_ = 0;
	uint64_t attemptIdentity_ = 0;
};

/** Bounded cold FIFO. Reserved completion space remains independent of sink backpressure and
 * storage proof. */
class WorkReportQueue {
public:
	static constexpr uint32_t capacity = 4096;
	WorkReportQueue() noexcept {
		for (uint32_t index = 0; index < capacity; ++index)
			free_[index] = capacity - index - 1;
	}
	WorkReportQueue(const WorkReportQueue&) = delete;
	WorkReportQueue& operator=(const WorkReportQueue&) = delete;
	[[nodiscard]] Result<WorkReportReservation> reserve(uint32_t reports = 2) noexcept {
		if (!reports || reports > 8 || freeCount_ < reports ||
			nextSequence_ >= UINT64_MAX - capacity || nextAttempt_ == UINT64_MAX)
			return unexpectedError(
				makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::RendererProgress));
		WorkReportReservation result{};
		result.queue_ = this;
		result.remaining_ = reports;
		result.attemptIdentity_ = nextAttempt_++;
		for (uint32_t index = 0; index < reports; ++index)
			result.slots_[index] = free_[--freeCount_];
		return result;
	}
	[[nodiscard]] ProgressReport collect(ProgressBudget budget, RuntimeEventSink& sink) noexcept {
		ProgressReport report{};
		if (delivering_) {
			report.remaining = queued_ != 0;
			return report;
		}
		delivering_ = true;
		while (queued_ != 0 && report.deliveredReports < budget.maximumCompletions) {
			const uint32_t slot = ready_[head_];
			if (!sink.accept || !sink.accept(sink.state, events_[slot]))
				break;
			head_ = (head_ + 1) % capacity;
			--queued_;
			events_[slot] = {};
			free_[freeCount_++] = slot;
			++report.deliveredReports;
		}
		delivering_ = false;
		report.remaining = queued_ != 0;
		return report;
	}
	[[nodiscard]] uint32_t pendingReports() const noexcept { return queued_; }
	[[nodiscard]] uint32_t reservedReports() const noexcept {
		return capacity - freeCount_ - queued_;
	}

private:
	friend class WorkReportReservation;
	void publish(uint32_t slot, RuntimeEvent event) noexcept {
		event.sequence = nextSequence_++;
		events_[slot] = std::move(event);
		ready_[(head_ + queued_) % capacity] = slot;
		++queued_;
	}
	std::array<RuntimeEvent, capacity> events_{};
	std::array<uint32_t, capacity> free_{}, ready_{};
	uint64_t nextSequence_ = 1, nextAttempt_ = 1;
	uint32_t freeCount_ = capacity, queued_ = 0, head_ = 0;
	bool delivering_ = false;
};
inline void WorkReportReservation::publish(WorkReport report) noexcept {
	if (!*this)
		return;
	if (!report.attemptIdentity)
		report.attemptIdentity = attemptIdentity_;
	RuntimeEvent event{.work = report,
					   .graphicsDomainIdentity = report.graphicsDomainIdentity,
					   .deviceEpoch = report.deviceEpoch,
					   .targetGeneration = report.targetGeneration,
					   .window = report.window};
	publish(std::move(event));
}
inline void WorkReportReservation::publish(RuntimeEvent event) noexcept {
	if (!*this)
		return;
	queue_->publish(slots_[--remaining_], std::move(event));
}
inline void WorkReportReservation::reset() noexcept {
	if (queue_)
		while (remaining_ != 0)
			queue_->free_[queue_->freeCount_++] = slots_[--remaining_];
	queue_ = nullptr;
}
} // namespace FlowUi::detail::renderer
