#include "RecordingRendererService.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ErrorReporting.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererConfigurationValidation.hpp"
#include "FlowUi/Private/Core/Service/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/StorageBinding.hpp"
#include "FlowUi/Public/Core/Service/defaults/TextureDefaults.hpp"
#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevGpuTiming.hpp"
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
#include "devSystems/devAgenticWorkflow/frameCapture/AgenticFrameCaptureTypes.hpp"
#endif

namespace FlowUi::test::recording_resources {
namespace {
thread_local bool rejectNextRecording = false;
}
/** Inject a proven no-work recording rejection in the selected CPU test provider. */
void rejectNextRecordingForTest() noexcept {
	rejectNextRecording = true;
}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
namespace {
void accumulateTraceMemory(devSystems::DevContainerMemoryAccumulator& memory,
						   const CommandTrace& trace) noexcept {
	memory.liveBytes += sizeof(CommandTrace);
	memory.capacityBytes += sizeof(CommandTrace);
	++memory.objectCount;
	++memory.capacityCount;
	memory.add(trace.primitives);
	memory.add(trace.clipIntervals);
	memory.add(trace.resources);
}
}

void RendererService::appendDomainMemorySamples(devSystems::MemorySampleSink& sink) const noexcept {
	devSystems::DevContainerMemoryAccumulator memory;
	memory.add(windows_);
	memory.add(ownedWindows_);
	memory.add(traces_);
	memory.add(pendingViewportTraces_);
	memory.add(pendingTransfers_);
	for (const auto& trace : traces_)
		accumulateTraceMemory(memory, *trace);
	for (const auto& trace : pendingViewportTraces_)
		accumulateTraceMemory(memory, *trace);
	devSystems::appendManagerSample(sink, devSystems::memory_sources::kRenderer.id, memory);
	(void)sink.append(devSystems::MemoryValueSample{
		.source = devSystems::memory_sources::kRecordingReportQueue.id,
		.logicalLiveBytes =
			static_cast<uint64_t>(workReports_.pendingReports()) * sizeof(renderer::RuntimeEvent),
		.backingAllocatedBytes = sizeof(workReports_),
		.objectCount = workReports_.pendingReports(),
		.capacityCount = renderer::WorkReportQueue::capacity,
		.flags = devSystems::MemorySampleFlag::TuningAggregate,
		.value_fields = uint16_t(devSystems::MemoryValueField::LogicalLive) |
						uint16_t(devSystems::MemoryValueField::Backing) |
						uint16_t(devSystems::MemoryValueField::Objects) |
						uint16_t(devSystems::MemoryValueField::Capacity),
	});
}

void RendererService::appendWindowMemorySamples(
	const WindowState& window, devSystems::MemorySampleSink& sink,
	const PreparedFrame* prepared) const noexcept {
	devSystems::DevContainerMemoryAccumulator memory{};
	memory.add(window.frames);
	memory.add(window.bindings);
	for (const auto& binding : window.bindings)
		memory.add(binding);
	if (window.recorded)
		accumulateTraceMemory(memory, *window.recorded);
	devSystems::appendManagerSample(sink, devSystems::memory_sources::kRenderer.id, memory,
									window.windowId);
	window.encoder.appendDevMemorySamples(sink, prepared);
}

void RecordingUiEncoder::appendDevMemorySamples(
	devSystems::MemorySampleSink& sink,
	const RecordingViewportPreparedFrame* prepared) const noexcept {
	if (const auto* frame = prepared) {
		devSystems::MemoryValueSample payload{
			.source = devSystems::memory_sources::kRendererFramePayload.id,
			.window = windowId,
			.logicalLiveBytes = frame->packet.primitives.size_bytes() +
								frame->packet.clipIntervals.size_bytes() +
								frame->packet.resources.size_bytes(),
			.objectCount = frame->packet.primitives.size(),
			.flags = devSystems::MemorySampleFlag::TuningAggregate,
		};
		payload.value_fields = uint16_t(devSystems::MemoryValueField::LogicalLive) |
							   uint16_t(devSystems::MemoryValueField::Objects);
		const auto appended = sink.append(payload);
		if (!appended)
			return;
	}
}
#endif
namespace {
[[nodiscard]] FlowUiError errorAt(ErrorCode code, ErrorSite site,
								  WindowId window = InvalidWindowId) noexcept {
	return makeError(code, site, window);
}
} // namespace
RendererService::RendererService() noexcept {
	active_ = this;
	operations_.setFailureCountdown(std::exchange(nextResourceFailureCountdown_, 0));
}
RendererService::~RendererService() {
	if (snapshot_.state != renderer::RendererDomainState::Destroyed) {
		const auto destroyed = destroyDrained();
		if (!destroyed)
			detail::terminateForFatalError(destroyed.error());
	}
	if (active_ == this)
		active_ = nullptr;
}

void RendererService::traceLifecycle(LifecycleEventKind kind,
									 const WindowState* window) const noexcept {
	recordLifecycleEvent({.domainIdentity = operations_.domainIdentity(),
						  .deviceEpoch = operations_.deviceEpoch(),
						  .window = window ? window->windowId : InvalidWindowId,
						  .generation = window ? window->generation : 0,
						  .attempt = terminalAttempt_,
						  .kind = kind});
}
void RendererService::setTerminalFault(TerminalBoundary boundary, uint32_t failures,
									   WindowId window, uint32_t successfulCalls) noexcept {
	const auto index = static_cast<size_t>(boundary);
	if (index < terminalFaults_.size())
		terminalFaults_[index] = {window, failures, successfulCalls};
}
void RendererService::clearTerminalFaults() noexcept {
	terminalFaults_ = {};
}
Status RendererService::setTerminalAttemptForTesting(uint64_t attempt) noexcept {
	if (attempt < terminalState_.binding().attemptIdentity)
		return unexpectedError(
			errorAt(ErrorCode::FramePhaseViolation, ErrorSite::AppDestroyWindow));
	const auto invalidated = renderer::TerminalReleaseAuthority::beginPreparation(terminalState_);
	if (!invalidated)
		return invalidated;
	terminalAttempt_ = attempt;
	return {};
}
void RendererService::setRetirementAssuranceForTesting(
	renderer::RetirementAssurance assurance) noexcept {
	if (terminalPreparing_ || terminalDisposing_ ||
		(assurance != renderer::RetirementAssurance::Exact &&
		 assurance != renderer::RetirementAssurance::Compatibility))
		return;
	retirementAssurance_ = assurance;
	for (auto* window : ownedWindows_)
		window->retirementAssurance = assurance;
}
Status RendererService::setWindowRetirementAssuranceForTesting(
	WindowId id, renderer::RetirementAssurance assurance) noexcept {
	if (terminalPreparing_ || terminalDisposing_ ||
		(assurance != renderer::RetirementAssurance::Exact &&
		 assurance != renderer::RetirementAssurance::Compatibility))
		return unexpectedError(
			errorAt(ErrorCode::FramePhaseViolation, ErrorSite::AppDestroyWindow, id));
	for (auto* window : ownedWindows_)
		if (window->windowId == id) {
			window->retirementAssurance = assurance;
			return {};
		}
	return unexpectedError(
		errorAt(ErrorCode::RendererGenerationStale, ErrorSite::AppDestroyWindow, id));
}
Status RendererService::terminalBoundary(TerminalBoundary boundary, WindowId window) noexcept {
	auto& calls = terminalBoundaryCalls_[static_cast<size_t>(boundary)];
	if (calls != UINT64_MAX)
		++calls;
	auto& fault = terminalFaults_[static_cast<size_t>(boundary)];
	if (fault.failures == 0 || (fault.window != InvalidWindowId && fault.window != window))
		return {};
	if (fault.successfulCalls != 0) {
		--fault.successfulCalls;
		return {};
	}
	if (fault.failures != UINT32_MAX)
		--fault.failures;
	traceLifecycle(LifecycleEventKind::Fault);
	return unexpectedError(errorAt(ErrorCode::ResourceInUse, ErrorSite::AppDestroyWindow, window));
}
Status RendererService::trackOwnedWindow(WindowState& window) noexcept try {
	if (terminalPreparing_ || terminalDisposing_ || ownedWindowRevision_ == UINT64_MAX)
		return unexpectedError(errorAt(ErrorCode::FramePhaseViolation, ErrorSite::AppCreateWindow));
	if (std::find(ownedWindows_.begin(), ownedWindows_.end(), &window) != ownedWindows_.end())
		return {};
	ownedWindows_.reserve(ownedWindows_.size() + 1);
	ownedWindows_.emplace_back(&window);
	window.retirementAssurance = retirementAssurance_;
	++ownedWindowRevision_;
	traceLifecycle(LifecycleEventKind::WindowOwned, &window);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppCreateWindow));
}
void RendererService::observeNativeLossForTesting(FlowUiError cause) noexcept {
	nativeLossObserved_ = true;
	markLost(cause);
}
renderer::TerminalReleaseSnapshot RendererService::terminalReleaseSnapshot() const noexcept {
	auto observed = terminalSnapshot_;
	observed.phase = terminalState_.phase();
	observed.authoritativeNativeLoss = nativeLossObserved_;
	observed.ownedWindows = static_cast<uint32_t>(ownedWindows_.size());
	observed.readyWindows = static_cast<uint32_t>(windows_.size());
	observed.pendingPreparations = observed.pendingOutputs = observed.pendingAcquisitions = 0;
	observed.pendingGenerations = 0;
	for (const auto* window : ownedWindows_) {
		observed.pendingPreparations += window->preparedOwners;
		observed.pendingOutputs += window->pendingOutputs;
		observed.pendingAcquisitions += window->acquisitionCapability != nullptr;
		observed.pendingGenerations += window->pendingPresentations;
		for (const auto& frame : window->frames)
			observed.pendingAcquisitions += frame.acquisitionPending;
	}
	observed.pendingTransfers = static_cast<uint32_t>(
		std::count_if(pendingTransfers_.begin(), pendingTransfers_.end(),
					  [](const auto& transfer) { return !transfer.terminalRetired; }));
	observed.pendingCpuPublishers = storage_ ? storage_->terminalCpuBorrowerCount() : 0;
	return observed;
}
Result<renderer::TerminalReleasePermit> RendererService::prepareTerminalRelease() noexcept try {
	if (const auto prepared = renderer::TerminalReleaseAuthority::beginPreparation(terminalState_);
		!prepared)
		return unexpectedError(prepared.error());
	terminalPreparing_ = true;
	beginShutdown();
	if (terminalAttempt_ == UINT64_MAX) {
		terminalSnapshot_.stage = renderer::TerminalReleaseStage::Authorization;
		terminalSnapshot_.binding = {.provider = this,
									 .graphicsDomainIdentity = operations_.domainIdentity(),
									 .deviceEpoch = operations_.deviceEpoch(),
									 .storageIdentity =
										 storage_ ? storage_->storageDomainIdentity() : 0,
									 .storageAttachmentGeneration = storageAttachmentGeneration_,
									 .attemptIdentity = terminalAttempt_,
									 .ownedWindowRevision = ownedWindowRevision_};
		terminalSnapshot_.error =
			errorAt(ErrorCode::IdentitySpaceExhausted, ErrorSite::AppDestroyWindow);
		return unexpectedError(terminalSnapshot_.error);
	}
	++terminalAttempt_;
	terminalSnapshot_.binding = {.provider = this,
								 .graphicsDomainIdentity = operations_.domainIdentity(),
								 .deviceEpoch = operations_.deviceEpoch(),
								 .storageIdentity =
									 storage_ ? storage_->storageDomainIdentity() : 0,
								 .storageAttachmentGeneration = storageAttachmentGeneration_,
								 .attemptIdentity = terminalAttempt_,
								 .ownedWindowRevision = ownedWindowRevision_};
	const auto fail = [&](FlowUiError error) -> Result<renderer::TerminalReleasePermit> {
		terminalSnapshot_.error = error;
		return unexpectedError(error);
	};
	terminalSnapshot_.stage = renderer::TerminalReleaseStage::CpuQuiescence;
	if (storage_ && !storage_->terminalReleaseQuiescent())
		return fail(errorAt(ErrorCode::ResourceInUse, ErrorSite::StorageShutdown));
	terminalSnapshot_.stage = renderer::TerminalReleaseStage::CapabilityReturn;
	for (const auto* window : ownedWindows_)
		if (window->preparedOwners || window->pendingOutputs || window->acquisitionCapability) {
			terminalSnapshot_.failingWindow = window->windowId;
			terminalSnapshot_.failingGeneration = window->generation;
			return fail(
				errorAt(ErrorCode::ResourceInUse, ErrorSite::AppDestroyWindow, window->windowId));
		}
	if (!graphicsRetirementProven_) {
		terminalSnapshot_.stage = renderer::TerminalReleaseStage::Graphics;
		if (const auto retired = terminalBoundary(TerminalBoundary::Graphics); !retired)
			return fail(retired.error());
		const bool successfulWork =
			!nativeLossObserved_ && snapshot_.state != renderer::RendererDomainState::Lost;
		for (auto* window : ownedWindows_)
			for (auto& frame : window->frames) {
				if (!frame.pending)
					continue;
				if (successfulWork && storage_) {
					storage_->noteCompleted(
						renderer::CompletionProofAuthority::observe(frame.receipt));
					for (auto& trace : traces_)
						if (trace->receipt == frame.receipt)
							trace->completed = true;
					frame.report.outcome = renderer::WorkReportOutcome::Completed;
					frame.report.stage = renderer::WorkReportStage::Completion;
					frame.reports.publish(frame.report);
				}
				frame.reports.reset();
				frame.pending = false;
				--pendingFrameCount_;
			}
		for (auto& transfer : pendingTransfers_) {
			if (transfer.terminalRetired)
				continue;
			if (successfulWork && storage_) {
				storage_->noteCompleted(
					renderer::CompletionProofAuthority::observe(transfer.receipt));
				recordLifecycleEvent({.domainIdentity = operations_.domainIdentity(),
									  .deviceEpoch = operations_.deviceEpoch(),
									  .generation = transfer.receipt.serial,
									  .kind = LifecycleEventKind::TransferCompleted});
				transfer.report.outcome = renderer::WorkReportOutcome::Completed;
				transfer.report.stage = renderer::WorkReportStage::Completion;
				transfer.reports.publish(transfer.report);
			}
			transfer.reports.reset();
			transfer.terminalRetired = true;
		}
		graphicsRetirementProven_ = true;
		traceLifecycle(LifecycleEventKind::GraphicsRetired);
	}
	for (auto* window : ownedWindows_) {
		terminalSnapshot_.failingWindow = window->windowId;
		terminalSnapshot_.failingGeneration = window->generation;
		terminalSnapshot_.stage = renderer::TerminalReleaseStage::Acquisition;
		if (!window->acquisitionRetirementProven) {
			if (const auto retired =
					terminalBoundary(TerminalBoundary::Acquisition, window->windowId);
				!retired)
				return fail(retired.error());
			for (auto& frame : window->frames) {
				frame.acquisitionPending = false;
				frame.acquired = false;
			}
			window->acquisitionRetirementProven = true;
			traceLifecycle(LifecycleEventKind::AcquisitionRetired, window);
		}
		terminalSnapshot_.stage = renderer::TerminalReleaseStage::Presentation;
		if (!window->presentationRetirementProven) {
			if (const auto retired =
					terminalBoundary(TerminalBoundary::Presentation, window->windowId);
				!retired)
				return fail(retired.error());
			for (auto& frame : window->frames)
				if (frame.presentationPending)
					completePresentation(*window, frame);
			window->retiredGeneration = 0;
			window->presentationRetirementProven = true;
			traceLifecycle(LifecycleEventKind::PresentationRetired, window);
		}
	}
	terminalSnapshot_.stage = renderer::TerminalReleaseStage::Authorization;
	terminalSnapshot_.disposition = nativeLossObserved_ ? renderer::TerminalDisposition::DeviceLost
									: nativeWorkMayHaveEscaped_
										? renderer::TerminalDisposition::Drained
										: renderer::TerminalDisposition::NoNativeWork;
	terminalSnapshot_.assurance = renderer::RetirementAssurance::NotApplicable;
	for (const auto* window : ownedWindows_) {
		if (!window->attachment)
			continue;
		if (window->retirementAssurance == renderer::RetirementAssurance::Compatibility)
			terminalSnapshot_.assurance = renderer::RetirementAssurance::Compatibility;
		else if (terminalSnapshot_.assurance == renderer::RetirementAssurance::NotApplicable)
			terminalSnapshot_.assurance = renderer::RetirementAssurance::Exact;
	}
	auto permit = renderer::TerminalReleaseAuthority::prepare(
		terminalState_, terminalSnapshot_.binding, terminalSnapshot_.disposition,
		terminalSnapshot_.assurance);
	if (!permit)
		return fail(permit.error());
	terminalSnapshot_.error = {};
	terminalSnapshot_.failingWindow = InvalidWindowId;
	terminalSnapshot_.failingGeneration = 0;
	traceLifecycle(LifecycleEventKind::PermitIssued);
	return permit;
} catch (...) {
	terminalSnapshot_.error = detail::currentExceptionError(ErrorSite::AppDestroyWindow);
	return unexpectedError(terminalSnapshot_.error);
}
Status RendererService::beginTerminalDisposal(renderer::TerminalReleasePermit&& permit) noexcept {
	auto binding = terminalSnapshot_.binding;
	binding.ownedWindowRevision = ownedWindowRevision_;
	binding.storageIdentity = storage_ ? storage_->storageDomainIdentity() : 0;
	binding.storageAttachmentGeneration = storageAttachmentGeneration_;
	const auto consumed = renderer::TerminalReleaseAuthority::beginDisposal(
		terminalState_, std::move(permit), binding);
	if (!consumed)
		return consumed;
	terminalDisposing_ = true;
	traceLifecycle(LifecycleEventKind::PermitConsumed);
	return {};
}
Result<renderer::TerminalDisposalAccess> RendererService::terminalDisposalAccess() const noexcept {
	return renderer::TerminalReleaseAuthority::access(terminalState_);
}
Status RendererService::releaseWindowReferences(WindowState& window, WindowId id,
												storage::SubmissionSerial lastUse) noexcept {
	terminalSnapshot_.stage = renderer::TerminalReleaseStage::ProducerRelease;
	const bool terminalUseCovered = terminalDisposing_ &&
		terminalState_.disposition() != renderer::TerminalDisposition::NoNativeWork;
	if (!terminalDisposing_ || window.preparedOwners || window.pendingOutputs ||
		window.acquisitionCapability ||
		(window.lastSubmissionSerial > lastUse && !terminalUseCovered))
		return unexpectedError(errorAt(ErrorCode::ResourceInUse, ErrorSite::AppDestroyWindow, id));
	if (window.referencesReleased)
		return {};
	if (const auto released = terminalBoundary(TerminalBoundary::WindowReferences, id); !released)
		return released;
	window.recorded.reset();
	window.bindings.clear();
	window.referencesReleased = true;
	traceLifecycle(LifecycleEventKind::WindowReferencesReleased, &window);
	return {};
}
Status RendererService::releaseTerminalChildren() noexcept {
	terminalSnapshot_.stage = renderer::TerminalReleaseStage::ProducerRelease;
	if (!terminalDisposing_)
		return unexpectedError(errorAt(ErrorCode::ResourceInUse, ErrorSite::AppDestroyWindow));
	if (terminalChildrenReleased_)
		return {};
	if (const auto released = terminalBoundary(TerminalBoundary::ProviderChildren); !released)
		return released;
	for (const auto& transfer : pendingTransfers_)
		if (!transfer.terminalRetired)
			return unexpectedError(errorAt(ErrorCode::ResourceInUse, ErrorSite::AppDestroyWindow));
	pendingTransfers_.clear();
	pendingViewportTraces_.clear();
	terminalChildrenReleased_ = true;
	traceLifecycle(LifecycleEventKind::ProviderChildrenReleased);
	return {};
}

RendererService::PreparedSubmission::~PreparedSubmission() noexcept {
	if (owner_) {
		const auto canceled = owner_->cancelOwner(*this);
		if (!canceled)
			detail::terminateForFatalError(canceled.error());
	}
}
RendererService::PreparedSubmission::PreparedSubmission(PreparedSubmission&& other) noexcept
	: RecordingPreparedFrame(std::move(other)), owner_(std::exchange(other.owner_, nullptr)),
	  window_(std::exchange(other.window_, nullptr)),
	  viewports_(std::exchange(other.viewports_, nullptr)), frame_(std::exchange(other.frame_, {})),
	  lease_(std::exchange(other.lease_, {})),
	  targetGeneration_(std::exchange(other.targetGeneration_, 0)),
	  deviceEpoch_(std::exchange(other.deviceEpoch_, 0)),
	  jobsOnly_(std::exchange(other.jobsOnly_, false)), reports_(std::move(other.reports_)),
	  report_(std::exchange(other.report_, {})), layers_(std::move(other.layers_)) {}
RendererService::PreparedSubmission&
RendererService::PreparedSubmission::operator=(PreparedSubmission&& other) noexcept {
	if (this != &other) {
		if (owner_) {
			const auto canceled = owner_->cancelOwner(*this);
			if (!canceled)
				detail::terminateForFatalError(canceled.error());
		}
		RecordingPreparedFrame::operator=(std::move(other));
		owner_ = std::exchange(other.owner_, nullptr);
		window_ = std::exchange(other.window_, nullptr);
		viewports_ = std::exchange(other.viewports_, nullptr);
		frame_ = std::exchange(other.frame_, {});
		lease_ = std::exchange(other.lease_, {});
		targetGeneration_ = std::exchange(other.targetGeneration_, 0);
		deviceEpoch_ = std::exchange(other.deviceEpoch_, 0);
		jobsOnly_ = std::exchange(other.jobsOnly_, false);
		reports_ = std::move(other.reports_);
		report_ = std::exchange(other.report_, {});
		layers_ = std::move(other.layers_);
	}
	return *this;
}
Result<renderer::FrameRecordingResult>
RendererService::recordingFailure(const PreparedFrame& prepared, FlowUiError error) noexcept {
	if (prepared.owner_ == this) {
		prepared.report_.error = error;
		prepared.report_.outcome = renderer::WorkReportOutcome::RejectedNoWork;
		prepared.report_.stage = renderer::WorkReportStage::Recording;
	}
	return unexpectedError(error);
}
Status RendererService::cancelOwner(PreparedSubmission& owner) noexcept {
	if (!owner.owner_)
		return {};
	if (owner.window_ && owner.viewports_ && owner.frame_ &&
		owner.report_.outcome != renderer::WorkReportOutcome::Quarantined) {
		const auto canceled = cancelFrame(*owner.window_, owner.frame_, *owner.viewports_);
		if (!canceled)
			return canceled;
	}
	owner.owner_ = nullptr;
	if (owner.window_ && owner.window_->preparedOwners != 0)
		--owner.window_->preparedOwners;
	if (snapshot_.state == renderer::RendererDomainState::Lost &&
		owner.report_.outcome != renderer::WorkReportOutcome::Quarantined) {
		owner.report_.outcome = renderer::WorkReportOutcome::Lost;
		owner.report_.stage = renderer::WorkReportStage::Domain;
	}
	owner.reports_.publish(owner.report_);
	owner.reports_.reset();
	owner.window_ = nullptr;
	owner.viewports_ = nullptr;
	owner.frame_ = {};
	owner.lease_ = {};
	owner.epoch = 0;
	owner.packet = {};
	owner.layers_.clear();
	return {};
}
Status RendererService::cancelPrepared(PreparedSubmission&& candidate) noexcept {
	return cancelOwner(candidate);
}

void RendererService::PresentableOutput::reset() noexcept {
	if (owner_ && window_) {
		if (window_->pendingOutputs != 0)
			--window_->pendingOutputs;
		if (receipt_.frameSlot < window_->frames.size() &&
			window_->generation == targetGeneration_ && window_->deviceEpoch == deviceEpoch_)
			window_->frames[receipt_.frameSlot].acquired = false;
		if (!presented_)
			owner_->beginShutdown();
	}
	owner_ = nullptr;
	window_ = nullptr;
	receipt_ = {};
	targetGeneration_ = 0;
	deviceEpoch_ = 0;
	presented_ = false;
}
RendererService::PresentableOutput::~PresentableOutput() noexcept {
	reset();
}
RendererService::PresentableOutput::PresentableOutput(PresentableOutput&& other) noexcept
	: owner_(std::exchange(other.owner_, nullptr)), window_(std::exchange(other.window_, nullptr)),
	  receipt_(std::exchange(other.receipt_, {})),
	  targetGeneration_(std::exchange(other.targetGeneration_, 0)),
	  deviceEpoch_(std::exchange(other.deviceEpoch_, 0)),
	  presented_(std::exchange(other.presented_, false)) {}
RendererService::PresentableOutput&
RendererService::PresentableOutput::operator=(PresentableOutput&& other) noexcept {
	if (this != &other) {
		reset();
		owner_ = std::exchange(other.owner_, nullptr);
		window_ = std::exchange(other.window_, nullptr);
		receipt_ = std::exchange(other.receipt_, {});
		targetGeneration_ = std::exchange(other.targetGeneration_, 0);
		deviceEpoch_ = std::exchange(other.deviceEpoch_, 0);
		presented_ = std::exchange(other.presented_, false);
	}
	return *this;
}
Status RendererService::validateWindow(const WindowState& window, WindowId id) const noexcept {
	if (!window.registered || id == InvalidWindowId || id != window.windowId ||
		window.domainIdentity != operations_.domainIdentity() ||
		window.deviceEpoch != operations_.deviceEpoch())
		return unexpectedError(
			errorAt(ErrorCode::RendererGenerationStale, ErrorSite::AppAccessWindow, id));
	return {};
}
Result<renderer::DomainInitializationState> RendererService::pollInitialization() noexcept {
	if (snapshot_.state == renderer::RendererDomainState::Ready)
		return renderer::DomainInitializationState::Ready;
	if (snapshot_.state != renderer::RendererDomainState::Initializing || !pendingWindow_ ||
		!pendingPlatform_ || !pendingAttachment_)
		return unexpectedError(errorAt(ErrorCode::ObjectNotInitialized, ErrorSite::AppInitialize));
	if (const auto valid = pendingPlatform_->validatePresentationTarget(pendingTarget_); !valid)
		return unexpectedError(valid.error());
	pendingWindow_->attachment = std::move(pendingAttachment_);
	pendingWindow_ = nullptr;
	pendingPlatform_ = nullptr;
	pendingTarget_ = {};
	snapshot_.state = renderer::RendererDomainState::Ready;
	publishDomainEvent();
	return renderer::DomainInitializationState::Ready;
}
Status RendererService::cancelInitialization() noexcept {
	if (snapshot_.state != renderer::RendererDomainState::Initializing)
		return unexpectedError(errorAt(ErrorCode::ObjectNotInitialized, ErrorSite::AppInitialize));
	RecordingPlatformBridge bridge;
	bridge.release(pendingAttachment_, {context_.domainIdentity, context_.deviceEpoch, false});
	if (pendingWindow_ && std::erase(ownedWindows_, pendingWindow_) != 0)
		++ownedWindowRevision_;
	pendingWindow_ = nullptr;
	pendingPlatform_ = nullptr;
	pendingTarget_ = {};
	snapshot_.state = renderer::RendererDomainState::Uninitialized;
	publishDomainEvent();
	domainLifecycle_.reset();
	return {};
}
Status RendererService::attachStorage(storage::ActiveStorageSystem& storageSystem) noexcept {
	if (snapshot_.state != renderer::RendererDomainState::Ready || storage_ ||
		!storageSystem.usesResourceOps(operations_))
		return unexpectedError(
			errorAt(ErrorCode::ObjectNotInitialized, ErrorSite::StorageInitialize));
	if (std::exchange(nextStorageAttachFailure_, false))
		return unexpectedError(errorAt(ErrorCode::AllocationFailed, ErrorSite::StorageInitialize));
	if (storageAttachmentGeneration_ == UINT64_MAX)
		return unexpectedError(
			errorAt(ErrorCode::IdentitySpaceExhausted, ErrorSite::StorageInitialize));
	++storageAttachmentGeneration_;
	storage_ = &storageSystem;
	storage_->setTransferExecutor({this, &executeTransfer});
	snapshot_.storageAttached = true;
	return {};
}
void RendererService::detachStorage() noexcept {
	if (!ownedWindows_.empty() || fallbackImage_ || !pendingTransfers_.empty() ||
		(storage_ && !storage_->terminalDisposalComplete()))
		detail::terminateForFatalError(
			errorAt(ErrorCode::ResourceInUse, ErrorSite::StorageShutdown));
	if (storage_)
		storage_->setTransferExecutor({});
	storage_ = nullptr;
	snapshot_.storageAttached = false;
	traceLifecycle(LifecycleEventKind::StorageDetached);
}
renderer::TransferExecutionResult
RendererService::executeTransfer(void* owner, TransferPayload& payload,
								 storage::SubmissionToken receipt) noexcept {
	auto& service = *static_cast<RendererService*>(owner);
	if (service.terminalPreparing_ || !receipt ||
		(service.snapshot_.state != renderer::RendererDomainState::Ready &&
		 service.snapshot_.state != renderer::RendererDomainState::Draining))
		return {
			errorAt(ErrorCode::StorageSubmissionProtocolViolation, ErrorSite::ResourceFlushUploads),
			renderer::TransferExecutionState::RejectedNoWork};
	service.nativeWorkMayHaveEscaped_ = true;
	const auto executed = service.operations_.executeTransfer(payload);
	return {executed ? FlowUiError{} : executed.error(),
			executed ? renderer::TransferExecutionState::Completed
					 : renderer::TransferExecutionState::RejectedNoWork};
}
Status RendererService::initializeSharedResources() noexcept try {
	if (!storage_ || fallbackImage_)
		return unexpectedError(
			errorAt(ErrorCode::ObjectAlreadyInitialized, ErrorSite::RendererInitialize));
	const auto pixels = defaults::missing_texture();
	fallbackImage_ = storage_->createImage(
		{.width = pixels.width,
		 .height = pixels.height,
		 .format = storage::PixelFormat::Rgba8Unorm,
		 .usage = storage::ImageUsage::Sampled | storage::ImageUsage::TransferDestination,
		 .sharing = storage::ResourceSharing::AppShared});
	fallbackView_ =
		storage_->createImageView(fallbackImage_, {.format = storage::PixelFormat::Rgba8Unorm});
	fallbackSampler_ = storage_->acquireSampler(
		{.minFilter = storage::FilterMode::Nearest, .magFilter = storage::FilterMode::Nearest});
	fallbackUploadBlob_ =
		storage_->createBlob(pixels.bytes, storage_->intern("flowui.recording.fallback.upload"));
	const auto upload = storage_->enqueueUpload({.byteCount = pixels.bytes.size(),
												 .imageRegion = {.width = pixels.width,
																 .height = pixels.height,
																 .depth = 1,
																 .layerCount = 1},
												 .source = fallbackUploadBlob_,
												 .destinationImage = fallbackImage_,
												 .destination = storage::UploadDestination::Image,
												 .releaseSourceWhenComplete = true});
	fallbackUploadBlob_ = {};
	if (std::exchange(nextInitialUploadFailure_, false)) {
		const auto admitted = progressTransfers({1});
		if (!admitted)
			return unexpectedError(admitted.error());
		if (pendingTransfers_.empty())
			return unexpectedError(errorAt(ErrorCode::StorageSubmissionProtocolViolation,
										   ErrorSite::RendererInitialize));
		return unexpectedError(errorAt(ErrorCode::AllocationFailed, ErrorSite::RendererInitialize));
	}
	if (const auto transferred = drainTransfers(); !transferred) {
		releaseSharedResources();
		return transferred;
	}
	if (storage_->uploadState(upload) != storage::ResourceState::Ready) {
		releaseSharedResources();
		return unexpectedError(
			errorAt(ErrorCode::StoragePublicationFailed, ErrorSite::RendererInitialize));
	}
	fallbackTexture_ =
		storage_->publishTexture({.domain = storage::ResourceDomain::Internal,
								  .name = storage_->intern("flowui.ui.fallback"),
								  .window = InvalidWindowId},
								 {.imageView = fallbackView_,
								  .sampler = fallbackSampler_,
								  .sourceWidth = static_cast<int32_t>(pixels.width),
								  .sourceHeight = static_cast<int32_t>(pixels.height)});
	storage_->setFallbackTexture(fallbackTexture_);
	return {};
} catch (...) {
	releaseSharedResources();
	return unexpectedError(detail::currentExceptionError(ErrorSite::RendererInitialize));
}
void RendererService::releaseSharedResources() noexcept {
	if (!storage_)
		return;
	try {
		if (fallbackUploadBlob_) {
			storage_->releaseBlob(fallbackUploadBlob_);
			fallbackUploadBlob_ = {};
		}
		// The registered fallback publication stays valid until storage shutdown owns its final
		// release.
		fallbackTexture_ = {};
		if (fallbackView_) {
			storage_->releaseImageView(fallbackView_);
			fallbackView_ = {};
		}
		if (fallbackImage_) {
			storage_->releaseImage(fallbackImage_);
			fallbackImage_ = {};
		}
		if (fallbackSampler_) {
			storage_->releaseSampler(fallbackSampler_);
			fallbackSampler_ = {};
		}
	} catch (...) {
		markLost(detail::currentExceptionError(ErrorSite::AppDestroyWindow));
	}
}
void RendererService::beginShutdown() noexcept {
	if (snapshot_.state == renderer::RendererDomainState::Initializing) {
		const auto canceled = cancelInitialization();
		if (!canceled)
			markLost(canceled.error());
	}
	if (snapshot_.state == renderer::RendererDomainState::Ready) {
		snapshot_.state = renderer::RendererDomainState::Draining;
		publishDomainEvent();
	}
	traceLifecycle(LifecycleEventKind::AdmissionStopped);
}
void RendererService::markLost(FlowUiError cause) noexcept {
	if (snapshot_.state == renderer::RendererDomainState::Lost ||
		snapshot_.state == renderer::RendererDomainState::Destroyed)
		return;
	snapshot_.lossCause = cause;
	snapshot_.state = renderer::RendererDomainState::Lost;
	if (storage_)
		storage_->stopSubmissionAdmission();
	publishDomainEvent();
	for (auto* window : windows_) {
		for (auto& frame : window->frames)
			if (frame.pending && frame.reports) {
				frame.report.outcome = renderer::WorkReportOutcome::Lost;
				frame.report.stage = renderer::WorkReportStage::Domain;
				frame.reports.publish(frame.report);
				frame.reports.reset();
			}
		publishWindowEvent(*window, renderer::TargetAvailability::Lost);
	}
	for (auto& transfer : pendingTransfers_)
		if (transfer.reports) {
			transfer.report.outcome = renderer::WorkReportOutcome::Lost;
			transfer.report.stage = renderer::WorkReportStage::Domain;
			transfer.reports.publish(transfer.report);
			transfer.reports.reset();
		}
}
Status RendererService::destroyDrained() noexcept {
	terminalSnapshot_.stage = renderer::TerminalReleaseStage::Roots;
	if (snapshot_.state == renderer::RendererDomainState::Destroyed)
		return {};
	if (pendingAttachment_ || storage_ || !ownedWindows_.empty() || !windows_.empty() ||
		!pendingTransfers_.empty() || pendingFrameCount_ || pendingPresentationCount_ ||
		operations_.privateObjectCount() != 0 ||
		std::any_of(operations_.counters().live.begin(), operations_.counters().live.end(),
					[](uint64_t count) { return count != 0; }) ||
		(nativeWorkMayHaveEscaped_ && !terminalDisposing_))
		return unexpectedError(errorAt(ErrorCode::ResourceInUse, ErrorSite::AppDestroyWindow));
	if (const auto released = terminalBoundary(TerminalBoundary::RootRelease); !released)
		return released;
	snapshot_.state = renderer::RendererDomainState::Destroyed;
	publishDomainEvent();
	domainLifecycle_.reset();
	context_ = {};
	renderer::TerminalReleaseAuthority::finish(terminalState_);
	traceLifecycle(LifecycleEventKind::RootsDestroyed);
#if FLOWUI_CONFIG_DEV_MODE
	monitoring_ = nullptr;
	timingRecorder_ = nullptr;
#endif
	return {};
}

void RendererService::advanceCompletions(uint32_t maximum) noexcept {
	uint32_t revealed = 0;
	while (revealedTraceCount_ < traces_.size() && revealed < maximum) {
		const auto serial = traces_[revealedTraceCount_]->receipt.serial;
		readyThroughSerial_ = std::max(readyThroughSerial_, serial);
		do {
			++revealedTraceCount_;
		} while (revealedTraceCount_ < traces_.size() &&
				 traces_[revealedTraceCount_]->receipt.serial == serial);
		++revealed;
	}
}
Status RendererService::drainDomain() noexcept {
	const bool lost = snapshot_.state == renderer::RendererDomainState::Lost;
	if (!lost)
		advanceCompletions();
	for (auto* window : windows_) {
		const auto drained = drainWindow(*window, window->windowId);
		if (!drained)
			return drained;
	}
	if (lost) {
		// Terminal teardown releases provider bookkeeping; storage retains accepted interests
		// until its domain shutdown. No completion proof is manufactured after loss.
		return unexpectedError(
			errorAt(ErrorCode::RendererGenerationStale, ErrorSite::RendererProgress));
	}
	return drainTransfers();
}

Result<renderer::ProgressReport>
RendererService::progressTransfers(renderer::ProgressBudget budget) noexcept try {
	if (!storage_)
		return renderer::ProgressReport{};
	if (terminalPreparing_ || (snapshot_.state != renderer::RendererDomainState::Ready &&
							   snapshot_.state != renderer::RendererDomainState::Draining))
		return unexpectedError(errorAt(ErrorCode::StorageSubmissionProtocolViolation,
									   ErrorSite::ResourceFlushUploads));
	renderer::ProgressReport result;
	const size_t completed = std::min<size_t>(pendingTransfers_.size(), budget.maximumCompletions);
	for (size_t index = 0; index < completed; ++index) {
		storage_->noteCompleted(
			renderer::CompletionProofAuthority::observe(pendingTransfers_[index].receipt));
		auto& transfer = pendingTransfers_[index];
		recordLifecycleEvent({.domainIdentity = operations_.domainIdentity(),
							  .deviceEpoch = operations_.deviceEpoch(),
							  .generation = transfer.receipt.serial,
							  .kind = LifecycleEventKind::TransferCompleted});
		transfer.report.outcome = renderer::WorkReportOutcome::Completed;
		transfer.report.stage = renderer::WorkReportStage::Completion;
		transfer.reports.publish(transfer.report);
		++result.deliveredCompletions;
	}
	pendingTransfers_.erase(pendingTransfers_.begin(), pendingTransfers_.begin() + completed);
	for (uint32_t admitted = 0; admitted < budget.maximumCompletions; ++admitted) {
		auto next = storage_->prepareUpload();
		if (!next)
			return unexpectedError(next.error());
		if (!*next)
			break;
		auto prepared = std::move(**next);
		const auto receipt = prepared.submission();
		auto reporting = workReports_.reserve();
		if (!reporting) {
			const auto aborted = storage_->abortUpload(std::move(prepared));
			if (!aborted)
				return unexpectedError(aborted.error());
			return unexpectedError(reporting.error());
		}
		renderer::WorkReport report{.receipt = receipt,
									.graphicsDomainIdentity = operations_.domainIdentity(),
									.deviceEpoch = operations_.deviceEpoch(),
									.scope = receipt.scope,
									.operation = renderer::WorkOperation::Transfer,
									.outcome = renderer::WorkReportOutcome::RejectedNoWork,
									.stage = renderer::WorkReportStage::Submission};
		pendingTransfers_.reserve(pendingTransfers_.size() + 1);
		auto* payload = prepared.payload();
		if (!payload || !receipt || receipt.scope != storage::FrameScope::TransferJob) {
			const auto aborted = storage_->abortUpload(std::move(prepared));
			if (!aborted)
				return unexpectedError(aborted.error());
			return unexpectedError(errorAt(ErrorCode::StorageSubmissionProtocolViolation,
										   ErrorSite::ResourceFlushUploads));
		}
		nativeWorkMayHaveEscaped_ = true;
		const auto executed = operations_.executeTransfer(*payload);
		if (!executed) {
			storage_->quarantineUpload(std::move(prepared));
			report.outcome = renderer::WorkReportOutcome::Quarantined;
			report.error = executed.error();
			reporting->publish(report);
			markLost(executed.error());
			return unexpectedError(executed.error());
		}
		const auto committed = storage_->commitUpload(std::move(prepared), receipt);
		if (!committed) {
			report.outcome = renderer::WorkReportOutcome::Quarantined;
			report.error = committed.error();
			reporting->publish(report);
			markLost(committed.error());
			return unexpectedError(committed.error());
		}
		report.outcome = renderer::WorkReportOutcome::Accepted;
		reporting->publish(report);
		pendingTransfers_.emplace_back(PendingTransfer{std::move(*reporting), report, receipt});
		recordLifecycleEvent({.domainIdentity = operations_.domainIdentity(),
							  .deviceEpoch = operations_.deviceEpoch(),
							  .generation = receipt.serial,
							  .kind = LifecycleEventKind::TransferAccepted});
	}
	result.remaining = !pendingTransfers_.empty() || storage_->hasPendingUploads();
	return result;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ResourceFlushUploads));
}

Status RendererService::drainTransfers() noexcept {
	while (storage_ && (storage_->hasPendingUploads() || !pendingTransfers_.empty())) {
		const auto previousQueued = storage_->queuedUploadCount();
		const auto previousPending = pendingTransfers_.size();
		const auto progressed = progressTransfers({UINT32_MAX});
		if (!progressed)
			return unexpectedError(progressed.error());
		if (progressed->remaining && progressed->deliveredCompletions == 0 &&
			previousQueued == storage_->queuedUploadCount() &&
			previousPending == pendingTransfers_.size())
			return unexpectedError(
				errorAt(ErrorCode::ResourceInUse, ErrorSite::ResourceFlushUploads));
	}
	return {};
}
Result<renderer::ReadbackTicket>
RendererService::requestReadback(const renderer::ReadbackRequest& request) noexcept {
	return unexpectedError(errorAt(ErrorCode::UnsupportedBuildFeature,
								   ErrorSite::ResourceFlushUploads,
								   request.source.handle.packed()));
}
Result<renderer::ReadbackPoll>
RendererService::pollReadback(renderer::ReadbackTicket ticket) noexcept {
	return unexpectedError(errorAt(ErrorCode::ResourceHandleInvalid,
								   ErrorSite::ResourceFlushUploads, ticket.identity));
}
Status RendererService::cancelReadback(renderer::ReadbackTicket ticket) noexcept {
	return unexpectedError(errorAt(ErrorCode::ResourceHandleInvalid,
								   ErrorSite::ResourceFlushUploads, ticket.identity));
}
Status RendererService::releaseReadback(renderer::ReadbackTicket ticket) noexcept {
	return unexpectedError(errorAt(ErrorCode::ResourceHandleInvalid,
								   ErrorSite::ResourceFlushUploads, ticket.identity));
}
renderer::RendererHardwareSnapshot RendererService::hardwareSnapshot() const noexcept {
	renderer::RendererHardwareSnapshot result;
	constexpr char identity[] = "FlowUi recording CPU trace device";
	std::copy_n(identity, sizeof(identity), result.deviceName.begin());
	result.driverVersion = 1;
	return result;
}
void RendererService::configureDiagnostics(bool, bool gpuMemory) noexcept {
	gpuMemoryRequested_ = gpuMemory;
}
Status RendererService::createWindow(WindowState& window, WindowId id,
									 const WindowConfig& nativeConfig,
									 const RendererConfig& rendererConfig, const UiConfig& uiConfig,
									 const ResourceConfig& resources, PixelExtent extent,
									 uint64_t instanceBytes, uint32_t descriptorCapacity,
									 bool allowGrowth) noexcept try {
	if (const auto configured = renderer::validateRendererConfiguration(rendererConfig);
		!configured)
		return configured;
	RecordingPlatformBridge bridge;
	const auto attachment = bridge.nativeView(window.attachment);
	if (snapshot_.state != renderer::RendererDomainState::Ready || !storage_ || window.registered ||
		!window.attachment || attachment.identity.window != id ||
		attachment.domainIdentity != context_.domainIdentity || nativeConfig.width <= 0 ||
		nativeConfig.height <= 0 || rendererConfig.framesInFlight == 0 ||
		rendererConfig.framesInFlight > maximumRendererFramesInFlight || descriptorCapacity == 0 ||
		instanceBytes == 0 ||
		!std::isfinite(uiConfig.primitive_antialiasing.coverage_width_scale) ||
		uiConfig.primitive_antialiasing.coverage_width_scale <= 0)
		return unexpectedError(
			errorAt(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppCreateWindow, id));
	if (const auto fault = terminalBoundary(TerminalBoundary::WindowCreation, id); !fault)
		return fault;
	windows_.reserve(windows_.size() + 1);
	auto lifecycle = workReports_.reserve(3);
	if (!lifecycle)
		return unexpectedError(lifecycle.error());
	window.lifecycleReports = std::move(*lifecycle);
	window.frames.resize(rendererConfig.framesInFlight);
	window.bindings.resize(rendererConfig.framesInFlight);
	for (auto& slot : window.bindings)
		slot.reserve(descriptorCapacity);
	window.windowId = id;
	window.domainIdentity = context_.domainIdentity;
	window.deviceEpoch = context_.deviceEpoch;
	window.extent = extent;
	window.requestedExtent = extent;
	window.currentFrame = 0;
	window.generation = 1;
	window.presentMode = rendererConfig.presentMode;
	window.initialInstanceBytes = instanceBytes;
	window.descriptorCapacity = descriptorCapacity;
	window.allowGrowth = allowGrowth;
	window.resourceRootCount = static_cast<uint32_t>(resources.roots.size());
	window.useBuildResources = resources.use_build_directory;
	window.analyticCoverage = uiConfig.primitive_antialiasing.enabled;
	window.coverageWidthScale = uiConfig.primitive_antialiasing.coverage_width_scale;
	window.registered = true;
	window.encoder.windowId = id;
	windows_.emplace_back(&window);
	publishWindowEvent(window, renderer::TargetAvailability::Ready);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppCreateWindow));
}
Status RendererService::drainWindow(WindowState& window, WindowId id
#if FLOWUI_CONFIG_DEV_MODE
									,
									devSystems::DevGpuTiming* timing
#endif
									) noexcept try {
	if (window.registered) {
		const auto valid = validateWindow(window, id);
		if (!valid)
			return valid;
	}
#if FLOWUI_CONFIG_DEV_MODE
	if (timing && timing->supported())
		return unexpectedError(
			errorAt(ErrorCode::RendererGenerationStale, ErrorSite::AppSubmitFrame, id));
#endif
	for (auto& frame : window.frames) {
		if (frame.acquisitionPending) {
			if (const auto retired = terminalBoundary(TerminalBoundary::Acquisition, id); !retired)
				return retired;
			frame.acquisitionPending = false;
		}
		if (frame.presentationPending) {
			if (const auto retired = terminalBoundary(TerminalBoundary::Presentation, id); !retired)
				return retired;
			completePresentation(window, frame);
		}
		if (!window.acquisitionCapability && window.pendingOutputs == 0)
			frame.acquired = false;
		if (!frame.pending)
			continue;
		if (snapshot_.state == renderer::RendererDomainState::Lost) {
			frame.pending = false;
			--pendingFrameCount_;
			frame.receipt = {};
			continue;
		}
		storage_->noteCompleted(renderer::CompletionProofAuthority::observe(frame.receipt));
		for (auto& trace : traces_)
			if (trace->receipt == frame.receipt)
				trace->completed = true;
		frame.report.outcome = renderer::WorkReportOutcome::Completed;
		frame.report.stage = renderer::WorkReportStage::Completion;
		frame.reports.publish(frame.report);
		frame.reports.reset();
		frame.pending = false;
		--pendingFrameCount_;
		frame.receipt = {};
	}
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppSubmitFrame));
}
Status RendererService::collectRetiredTargets(WindowState& window, WindowId id) noexcept {
	if (window.registered) {
		const auto valid = validateWindow(window, id);
		if (!valid)
			return valid;
	}
	if (window.retiredGeneration != 0) {
		for (const auto& frame : window.frames)
			if (frame.pending &&
				traces_[frame.traceIndex]->targetGeneration == window.retiredGeneration)
				return unexpectedError(
					errorAt(ErrorCode::ResourceInUse, ErrorSite::AppRecreateWindow, id));
		window.retiredGeneration = 0;
	}
	return {};
}
Status RendererService::releaseWindow(WindowState& window, WindowId id,
									  storage::SubmissionSerial lastUse) noexcept {
	terminalSnapshot_.stage = renderer::TerminalReleaseStage::TargetRelease;
	const bool terminalUseCovered = terminalDisposing_ &&
		terminalState_.disposition() != renderer::TerminalDisposition::NoNativeWork;
	if (window.acquisitionCapability || window.pendingOutputs != 0 ||
		window.pendingPresentations != 0 || window.preparedOwners != 0 ||
		(window.lastSubmissionSerial > lastUse && !terminalUseCovered) ||
		std::any_of(window.frames.begin(), window.frames.end(), [](const auto& frame) {
			return frame.pending || frame.acquired || frame.acquisitionPending;
		}))
		return unexpectedError(errorAt(ErrorCode::ResourceInUse, ErrorSite::AppDestroyWindow, id));
	if (terminalDisposing_) {
		if (!window.referencesReleased)
			return unexpectedError(
				errorAt(ErrorCode::ResourceInUse, ErrorSite::AppDestroyWindow, id));
	} else if (const auto retired = collectRetiredTargets(window, id); !retired)
		return retired;
	if (const auto released = terminalBoundary(TerminalBoundary::TargetRelease, id); !released)
		return released;
	if (ownedWindowRevision_ == UINT64_MAX)
		return unexpectedError(
			errorAt(ErrorCode::IdentitySpaceExhausted, ErrorSite::AppDestroyWindow, id));
	window.recorded.reset();
	window.frames.clear();
	window.bindings.clear();
	RecordingPlatformBridge bridge;
	bridge.release(window.attachment,
				   {context_.domainIdentity, context_.deviceEpoch, nativeLossObserved_});
	std::erase(windows_, &window);
	const auto removed = std::erase(ownedWindows_, &window);
	if (removed) {
		++ownedWindowRevision_;
		if (terminalDisposing_) {
			const auto advanced = renderer::TerminalReleaseAuthority::advanceOwnedWindowRevision(
				terminalState_, ownedWindowRevision_);
			if (!advanced)
				return advanced;
		}
	}
	window.registered = false;
	publishWindowEvent(window, renderer::TargetAvailability::Unavailable);
	window.lifecycleReports.reset();
	window.windowId = InvalidWindowId;
	window.domainIdentity = 0;
	window.extent = {};
	window.requestedExtent = {};
	return {};
}

Result<bool> RendererService::requestTargetConfiguration(WindowState& window, WindowId id,
														 const WindowConfig& nativeConfig,
														 const RendererConfig& rendererConfig,
														 PixelExtent extent,
														 storage::SubmissionSerial lastUse
#if FLOWUI_CONFIG_DEV_MODE
														 ,
														 devSystems::DevGpuTiming* timing
#endif
														 ) noexcept {
	if (const auto valid = validateWindow(window, id); !valid)
		return unexpectedError(valid.error());
	if (const auto configured = renderer::validateRendererConfiguration(rendererConfig);
		!configured)
		return unexpectedError(configured.error());
	if (nativeConfig.width <= 0 || nativeConfig.height <= 0 ||
		rendererConfig.framesInFlight != window.frames.size() ||
		lastUse < window.lastSubmissionSerial || window.generation == UINT64_MAX)
		return unexpectedError(
			errorAt(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppRecreateWindow, id));
	auto reporting = workReports_.reserve(1);
	if (!reporting)
		return unexpectedError(reporting.error());
	if (window.acquisitionCapability || window.pendingOutputs != 0 ||
		window.preparedOwners != 0)
		return unexpectedError(errorAt(ErrorCode::ResourceInUse, ErrorSite::AppRecreateWindow, id));
	if (!extent.drawable() || window.pendingPresentations) {
		// Retain the latest request while the previous generation still owns presentation.
		window.pendingConfiguration = extent.drawable() ? std::optional{rendererConfig.presentMode}
													 : std::nullopt;
		window.requestedExtent = extent;
		reporting->publish(
			renderer::RuntimeEvent{.graphicsDomainIdentity = operations_.domainIdentity(),
								   .deviceEpoch = window.deviceEpoch,
								   .targetGeneration = window.generation,
								   .window = id,
								   .domainState = snapshot_.state,
								   .targetState = renderer::TargetAvailability::Unavailable,
								   .kind = renderer::RuntimeEventKind::WindowState});
		return false;
	}
	if (const auto drained = drainWindow(window, id
#if FLOWUI_CONFIG_DEV_MODE
										 ,
										 timing
#endif
		);
		!drained)
		return unexpectedError(drained.error());
	window.requestedExtent = extent;
	if (const auto applied = applyConfiguration(window, rendererConfig.presentMode, *reporting); !applied)
		return unexpectedError(applied.error());
	return true;
}

Status RendererService::applyConfiguration(WindowState& window, PresentMode mode,
										   renderer::WorkReportReservation& reporting) noexcept {
	window.retiredGeneration = window.generation++;
	window.extent = window.requestedExtent;
	window.pendingConfiguration.reset();
	window.presentMode = mode;
	window.recorded.reset();
	window.attemptEpoch = 0;
	if (const auto collected = collectRetiredTargets(window, window.windowId); !collected)
		return unexpectedError(collected.error());
	reporting.publish(
		renderer::RuntimeEvent{.graphicsDomainIdentity = operations_.domainIdentity(),
							   .deviceEpoch = window.deviceEpoch,
							   .targetGeneration = window.generation,
							   .window = window.windowId,
							   .domainState = snapshot_.state,
							   .targetState = renderer::TargetAvailability::Ready,
							   .kind = renderer::RuntimeEventKind::WindowState});
	return {};
}
RendererService::WindowState* RendererService::windowForTesting(WindowId id) noexcept {
	const auto found = std::find_if(windows_.begin(), windows_.end(),
									[id](const auto* window) { return window->windowId == id; });
	return found == windows_.end() ? nullptr : *found;
}
uint32_t RendererService::pendingPresentationCount() const noexcept {
	return pendingPresentationCount_;
}
void RendererService::advancePresentations() noexcept {
	for (auto* window : windows_)
		for (auto& frame : window->frames)
			if (frame.presentationPending)
				frame.presentationReady = true;
}
void RendererService::completePresentation(WindowState& window, FrameState& frame) noexcept {
	renderer::RuntimeEvent event{.work = frame.report,
								 .graphicsDomainIdentity = frame.report.graphicsDomainIdentity,
								 .deviceEpoch = frame.report.deviceEpoch,
								 .targetGeneration = frame.report.targetGeneration,
								 .window = window.windowId,
								 .domainState = snapshot_.state,
								 .targetState = targetSnapshot(window).availability,
								 .kind = renderer::RuntimeEventKind::Work};
	event.work.receipt = frame.presentationReceipt;
	event.work.stage = renderer::WorkReportStage::Presentation;
	event.work.outcome = renderer::WorkReportOutcome::Cancelled;
	event.work.attemptIdentity = frame.reports.attemptIdentity();
	// Retirement can consume a pending presentation without its host ever showing the frame.
	if (frame.presentationReady && !nativeLossObserved_ &&
		snapshot_.state != renderer::RendererDomainState::Lost && window.registered &&
		window.extent.drawable() && frame.presentationReceipt &&
		frame.report.receipt == frame.presentationReceipt) {
		event.work.outcome = renderer::WorkReportOutcome::Completed;
		event.kind = renderer::RuntimeEventKind::Presented;
		for (auto& trace : traces_)
			if (trace->receipt == frame.presentationReceipt)
				trace->presented = true;
	}
	frame.presentationReport.publish(event);
	frame.presentationReport.reset();
	frame.presentationReceipt = {};
	frame.presentationPending = false;
	frame.presentationReady = false;
	--window.pendingPresentations;
	--pendingPresentationCount_;
}
void RendererService::publishDomainEvent() noexcept {
	domainLifecycle_.publish(
		renderer::RuntimeEvent{.graphicsDomainIdentity = operations_.domainIdentity(),
							   .deviceEpoch = operations_.deviceEpoch(),
							   .domainState = snapshot_.state,
							   .kind = renderer::RuntimeEventKind::DomainState});
}
void RendererService::publishWindowEvent(WindowState& window,
										 renderer::TargetAvailability availability) noexcept {
	window.lifecycleReports.publish(
		renderer::RuntimeEvent{.graphicsDomainIdentity = operations_.domainIdentity(),
							   .deviceEpoch = window.deviceEpoch,
							   .targetGeneration = window.generation,
							   .window = window.windowId,
							   .domainState = snapshot_.state,
							   .targetState = availability,
							   .kind = renderer::RuntimeEventKind::WindowState});
}
Result<renderer::ProgressReport>
RendererService::progress(renderer::ProgressBudget budget,
						  renderer::RuntimeEventSink& sink) noexcept {
	renderer::ProgressReport result;
	if (snapshot_.state == renderer::RendererDomainState::Initializing) {
		if (budget.maximumCompletions == 0)
			result.remaining = true;
		else {
			const auto initialized = pollInitialization();
			if (!initialized)
				return unexpectedError(initialized.error());
			result.remaining = *initialized == renderer::DomainInitializationState::Pending;
			result.deliveredCompletions = result.remaining ? 0 : 1;
		}
		const auto delivered = workReports_.collect(budget, sink);
		result.deliveredReports = delivered.deliveredReports;
		result.remaining = result.remaining || delivered.remaining;
		return result;
	}
	const auto transfers = progressTransfers(budget);
	if (!transfers)
		return unexpectedError(transfers.error());
	result.deliveredCompletions += transfers->deliveredCompletions;
	result.remaining |= transfers->remaining;
	const uint32_t availableBudget = budget.maximumCompletions > result.deliveredCompletions
										 ? budget.maximumCompletions - result.deliveredCompletions
										 : 0;
	const size_t checkedWindows = std::min<size_t>(windows_.size(), availableBudget);
	for (size_t checked = 0; checked < checkedWindows; ++checked) {
		const size_t index = windowProgressCursor_ % windows_.size();
		windowProgressCursor_ = (index + 1) % windows_.size();
		const auto advanced = progress(*windows_[index], {1});
		if (!advanced)
			return unexpectedError(advanced.error());
		result.deliveredCompletions += advanced->deliveredCompletions;
		result.remaining |= advanced->remaining;
	}
	if (pendingFrameCount_ != 0 || pendingPresentationCount() != 0)
		result.remaining = true;
	const auto reports = workReports_.collect(budget, sink);
	result.deliveredReports = reports.deliveredReports;
	result.remaining |= reports.remaining;
	return result;
}
renderer::RendererTargetSnapshot
RendererService::targetSnapshot(const WindowState& window) const noexcept {
	renderer::RendererTargetSnapshot result{
		.targetGeneration = window.generation,
		.deviceEpoch = window.deviceEpoch,
		.requestedExtent = window.requestedExtent,
		.activeExtent = window.extent,
		.framesInFlight = static_cast<uint32_t>(window.frames.size()),
		.actualPresentMode = window.presentMode,
		.availability = renderer::TargetAvailability::Unavailable,
		.colorProfile = renderer::OutputColorProfile::Srgb};
	if (snapshot_.state == renderer::RendererDomainState::Lost)
		result.availability = renderer::TargetAvailability::Lost;
	else if (snapshot_.state == renderer::RendererDomainState::Draining ||
			 snapshot_.state == renderer::RendererDomainState::Destroyed)
		result.availability = renderer::TargetAvailability::Closing;
	else if (drawable(window))
		result.availability = renderer::TargetAvailability::Ready;
	return result;
}
Status RendererService::advanceFrame(WindowState& window) noexcept {
	if (const auto valid = validateWindow(window, window.windowId); !valid)
		return valid;
	if (snapshot_.state != renderer::RendererDomainState::Ready || window.frames.empty())
		return unexpectedError(
			errorAt(ErrorCode::FramePhaseViolation, ErrorSite::AppBeginFrame, window.windowId));
	if (window.acquisitionCapability || window.preparedOwners || window.pendingOutputs)
		return unexpectedError(
			errorAt(ErrorCode::ResourceInUse, ErrorSite::AppBeginFrame, window.windowId));
	window.currentFrame = (window.currentFrame + 1) % window.frames.size();
	return {};
}
Status RendererService::beginFrame(WindowState& window) noexcept {
	if (const auto valid = validateWindow(window, window.windowId); !valid)
		return valid;
	auto progressed = progress(window, {static_cast<uint32_t>(window.frames.size())});
	if (!progressed)
		return unexpectedError(progressed.error());
	const auto& frame = window.frames[window.currentFrame];
	if (frame.pending || frame.acquired || frame.presentationPending)
		return unexpectedError(
			errorAt(ErrorCode::FrameNotReady, ErrorSite::AppAcquireFrame, window.windowId));
	return {};
}
Result<renderer::FrameAcquisition> RendererService::acquireFrame(WindowState& window,
																 WindowId id) noexcept {
	if (const auto valid = validateWindow(window, id); !valid)
		return unexpectedError(valid.error());
	if (snapshot_.state != renderer::RendererDomainState::Ready)
		return unexpectedError(
			errorAt(ErrorCode::FramePhaseViolation, ErrorSite::AppAcquireFrame, id));
	if (!drawable(window))
		return renderer::FrameAcquisition{0, 0, renderer::FrameAcquisitionState::OutOfDate};
	auto& frame = window.frames[window.currentFrame];
	if (window.acquisitionCapability || frame.pending || frame.acquired ||
		frame.presentationPending)
		return unexpectedError(
			errorAt(ErrorCode::FramePhaseViolation, ErrorSite::AppAcquireFrame, id));
	const auto state = std::exchange(nextAcquisitionState_, renderer::FrameAcquisitionState::Ready);
	if (state == renderer::FrameAcquisitionState::Skipped ||
		state == renderer::FrameAcquisitionState::OutOfDate)
		return renderer::FrameAcquisition{0, 0, state};
	if (state != renderer::FrameAcquisitionState::Ready &&
		state != renderer::FrameAcquisitionState::Suboptimal &&
		state != renderer::FrameAcquisitionState::Pending)
		return unexpectedError(
			errorAt(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppAcquireFrame, id));
	nativeWorkMayHaveEscaped_ = true;
	window.acquisitionRetirementProven = false;
	frame.acquired = true;
	frame.acquisitionPending = true;
	frame.acquisitionReady = state != renderer::FrameAcquisitionState::Pending;
	renderer::FrameAcquisition acquisition{window.currentFrame, 0, state};
	window.acquisitionOwner = this;
	renderer::RendererAcquisitionAccess::attach(acquisition, &window, &acquisitionLifetime);
	return acquisition;
}
void RendererService::acquisitionLifetime(void* context,
										  const renderer::FrameAcquisition* acquisition,
										  renderer::AcquisitionLifetimeAction action) noexcept {
	auto& window = *static_cast<WindowState*>(context);
	if (action == renderer::AcquisitionLifetimeAction::Relocated) {
		window.acquisitionCapability = acquisition;
		return;
	}
	if (window.acquisitionCapability == acquisition && window.acquisitionOwner)
		window.acquisitionOwner->cancelAcquisition(window);
}
void RendererService::cancelAcquisition(WindowState& window) noexcept {
	if (window.acquisitionCapability)
		renderer::RendererAcquisitionAccess::consume(*window.acquisitionCapability);
	window.acquisitionCapability = nullptr;
	window.acquisitionOwner = nullptr;
	if (window.currentFrame < window.frames.size() && !window.frames[window.currentFrame].pending) {
		auto& frame = window.frames[window.currentFrame];
		if (frame.acquired)
			++acquisitionCleanupCount_;
		frame.acquired = false;
		frame.acquisitionReady = false;
	}
}
Status RendererService::cancelFrame(WindowState& window, const storage::FrameToken& frame,
									ViewPortManager& viewports) noexcept try {
	if (frame && (!window.registered || !storage_ || frame.window != window.windowId ||
				  frame.domainIdentity != storage_->storageDomainIdentity() ||
				  (frame.scope != storage::FrameScope::WindowFrame &&
				   frame.scope != storage::FrameScope::OffscreenJob)))
		return unexpectedError(
			errorAt(ErrorCode::RendererGenerationStale, ErrorSite::AppDrawFrame, frame.window));
	if (!frame) {
		return {};
	}
	if (frame.epoch == window.canceledFrameEpoch)
		return {};
	if (const auto fault = terminalBoundary(TerminalBoundary::Cancellation, window.windowId);
		!fault)
		return fault;
	if (frameWorkEscaped(window, frame) || frame.epoch < window.canceledFrameEpoch ||
		frame.frameSlot != window.currentFrame ||
		(window.attemptEpoch != 0 && frame.epoch != window.attemptEpoch))
		return unexpectedError(errorAt(ErrorCode::StorageSubmissionProtocolViolation,
									   ErrorSite::AppSubmitFrame, frame.window));
	cancelAcquisition(window);
	cancelViewport(viewports, frame.epoch);
	window.recorded.reset();
	window.attemptEpoch = 0;
	if (!window.frames.empty() && !window.frames[window.currentFrame].pending)
		window.frames[window.currentFrame].acquired = false;
	if (storage_)
		storage_->cancelFrame(frame);
	window.canceledFrameEpoch = frame.epoch;
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppDrawFrame));
}

Status RendererService::applyBindings(WindowState& window,
									  const storage::PreparedTextureBindings& bindings) noexcept
	try {
	if (const auto valid = validateWindow(window, window.windowId); !valid)
		return valid;
	if (snapshot_.state != renderer::RendererDomainState::Ready)
		return unexpectedError(errorAt(ErrorCode::RendererGenerationStale,
									   ErrorSite::ResourcePrepareTextureBindings, window.windowId));
	if (bindings.epoch == 0 || bindings.requiredDescriptorCapacity > window.descriptorCapacity)
		return unexpectedError(errorAt(ErrorCode::RendererCapacityExceeded,
									   ErrorSite::ResourcePrepareTextureBindings, window.windowId));
	window.bindings[window.currentFrame].assign(bindings.bindingsByTextureIndex.begin(),
												bindings.bindingsByTextureIndex.end());
	window.boundEpoch = bindings.epoch;
	return {};
} catch (...) {
	return unexpectedError(
		detail::currentExceptionError(ErrorSite::ResourcePrepareTextureBindings));
}
Result<RendererService::PreparedFrame>
RendererService::prepare(WindowState& window, ViewPortManager& viewports,
						 const storage::FrameToken& frame, const render::PacketTarget& expected,
						 render::RenderInput input
#if FLOWUI_CONFIG_DEV_MODE
						 ,
						 devSystems::DevTimingRecorder*
#endif
						 ) noexcept try {
	if (const auto valid = validateWindow(window, frame.window); !valid)
		return unexpectedError(valid.error());
	if (snapshot_.state != renderer::RendererDomainState::Ready || !storage_ ||
		window.preparedOwners != 0 || frame.scope != storage::FrameScope::WindowFrame ||
		frame.frameSlot != window.currentFrame || expected.frameEpoch != frame.epoch ||
		expected.window != frame.window || expected.domainIdentity != frame.domainIdentity ||
		expected.extent != window.extent ||
		frame.domainIdentity != storage_->storageDomainIdentity())
		return unexpectedError(errorAt(ErrorCode::PreparedFrameStale,
									   ErrorSite::RendererConvertCommands, frame.window));
	size_t primitiveCount = 0;
	size_t resourceCount = 0;
	for (const auto& layer : input.layers) {
		if (const auto valid = render::validatePacketTarget(layer.view(), expected); !valid)
			return unexpectedError(valid.error());
		if (layer.view().primitives.size() > UINT32_MAX - primitiveCount ||
			layer.view().resources.size() > UINT32_MAX - resourceCount)
			return unexpectedError(errorAt(ErrorCode::RendererCapacityExceeded,
										   ErrorSite::RendererConvertCommands, frame.window));
		primitiveCount += layer.view().primitives.size();
		resourceCount += layer.view().resources.size();
	}
	if (!window.allowGrowth &&
		primitiveCount > window.initialInstanceBytes / sizeof(render::RenderPrimitive))
		return unexpectedError(errorAt(ErrorCode::RendererCapacityExceeded,
									   ErrorSite::RendererConvertCommands, frame.window));
	if (const auto transferred = drainTransfers(); !transferred)
		return unexpectedError(transferred.error());
	std::vector<TextureHandle> colorTextures;
	colorTextures.reserve(resourceCount);
	for (const auto& layer : input.layers) {
		for (const auto& resource : layer.view().resources) {
			if (resource.role == render::PacketResourceRole::ColorTexture) {
				colorTextures.emplace_back(resource.texture);
				continue;
			}
			const auto source = storage_->nativeTextureSource(resource.texture);
			if (!source || source->state != storage::ResourceState::Ready ||
				source->pendingTransfers != 0u ||
				source->viewDesc.arrayLayerCount < resource.logicalLayerCount ||
				source->viewDesc.type != storage::ImageType::Image2DArray ||
				source->viewDesc.format != storage::PixelFormat::Rgba8Unorm)
				return unexpectedError(errorAt(ErrorCode::ResourceHandleInvalid,
											   ErrorSite::RendererConvertCommands, frame.window));
			const std::array uses{storage::useOf(resource.texture)};
			storage_->trackUses(frame, uses);
		}
	}
	const auto bindings = storage_->prepareTextureBindings(frame, colorTextures);
	if (const auto applied = applyBindings(window, bindings); !applied)
		return unexpectedError(applied.error());
	storage_->acknowledgeTextureBindings(frame, bindings.dirtyBindings);
	auto reporting = workReports_.reserve();
	if (!reporting)
		return unexpectedError(reporting.error());
	PreparedFrame prepared;
	prepared.reports_ = std::move(*reporting);
	prepared.report_ = {.graphicsDomainIdentity = operations_.domainIdentity(),
						.deviceEpoch = operations_.deviceEpoch(),
						.frameEpoch = frame.epoch,
						.targetGeneration = window.generation,
						.window = frame.window,
						.scope = frame.scope,
						.operation = frame.scope == storage::FrameScope::OffscreenJob
										 ? renderer::WorkOperation::ViewportJob
										 : renderer::WorkOperation::WindowFrame,
						.outcome = renderer::WorkReportOutcome::Cancelled,
						.stage = renderer::WorkReportStage::Preparation};
	prepared.owner_ = this;
	prepared.window_ = &window;
	prepared.viewports_ = &viewports;
	prepared.frame_ = frame;
	prepared.targetGeneration_ = window.generation;
	prepared.deviceEpoch_ = window.deviceEpoch;
	++window.preparedOwners;
	prepared.layers_.reserve(input.layers.size());
	for (const auto& layer : input.layers)
		prepared.layers_.emplace_back(layer.view());
	if (!prepared.layers_.empty())
		prepared.packet = prepared.layers_.front();
	prepared.epoch = frame.epoch;
	prepared.instanceCount = static_cast<uint32_t>(primitiveCount);
	prepared.originatingFrameSlot = frame.frameSlot;
	window.attemptEpoch = frame.epoch;
	++window.encoder.preparedFrames;
	window.encoder.preparedPrimitives += prepared.instanceCount;
	for (const auto& layer : prepared.layers_)
		window.encoder.preparedClipIntervals += layer.clipIntervals.size();
	prepared.lease_ = storage_->sealFrame(frame);
	return prepared;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::RendererConvertCommands));
}

Result<renderer::FrameRecordingResult>
RendererService::recordFrame(WindowState& window, WindowId id, uint32_t imageIndex,
							 const PreparedFrame& prepared, ViewPortManager& viewports
#if FLOWUI_CONFIG_DEV_MODE
							 ,
							 devSystems::DevMonitoringAndReporting& monitoring,
							 devSystems::WindowFrameKey timingFrame, devSystems::AppTickId tick
#endif
							 ) noexcept try {
	if (const auto valid = validateWindow(window, id); !valid)
		return recordingFailure(prepared, valid.error());
	if (snapshot_.state != renderer::RendererDomainState::Ready || prepared.owner_ != this ||
		prepared.window_ != &window || prepared.viewports_ != &viewports ||
		prepared.targetGeneration_ != window.generation ||
		prepared.deviceEpoch_ != window.deviceEpoch || prepared.jobsOnly_ ||
		imageIndex != window.currentFrame || !window.frames[imageIndex].acquired ||
		!window.frames[imageIndex].acquisitionReady || prepared.epoch == 0 ||
		prepared.epoch != window.attemptEpoch ||
		prepared.originatingFrameSlot != window.currentFrame)
		return recordingFailure(
			prepared, errorAt(ErrorCode::PreparedFrameStale, ErrorSite::AppDrawFrame, id));
#if FLOWUI_CONFIG_DEV_MODE
	if (timingFrame.window != 0 && timingFrame.window != id)
		return recordingFailure(
			prepared, errorAt(ErrorCode::RendererGenerationStale, ErrorSite::AppDrawFrame, id));
	if (monitoring.gpuTiming().supported())
		return recordingFailure(
			prepared, errorAt(ErrorCode::RendererGenerationStale, ErrorSite::AppDrawFrame, id));
#endif
	if (std::exchange(rejectNextRecording, false))
		return recordingFailure(
			prepared, errorAt(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord, id));

	auto trace = std::make_unique<CommandTrace>();
	trace->primitives.reserve(prepared.instanceCount);
	size_t resourceCount = 0;
	size_t intervalCount = 0;
	for (const auto& layer : prepared.layers_) {
		resourceCount += layer.resources.size();
		intervalCount += layer.clipIntervals.size();
	}
	trace->resources.reserve(resourceCount);
	trace->clipIntervals.reserve(intervalCount);
	for (const auto& layer : prepared.layers_) {
		const auto primitiveBase = static_cast<uint32_t>(trace->primitives.size());
		const auto resourceBase = static_cast<uint32_t>(trace->resources.size());
		for (auto primitive : layer.primitives) {
			if (primitive.resourceIndex != render::noPacketResource)
				primitive.resourceIndex += resourceBase;
			trace->primitives.emplace_back(primitive);
		}
		for (auto interval : layer.clipIntervals) {
			interval.firstPrimitive += primitiveBase;
			trace->clipIntervals.emplace_back(interval);
		}
		trace->resources.insert(trace->resources.end(), layer.resources.begin(),
								layer.resources.end());
	}
	trace->window = id;
#if FLOWUI_CONFIG_DEV_MODE
	trace->appTick = tick;
#endif
	trace->extent = window.extent;
	trace->frameEpoch = prepared.epoch;
	trace->targetGeneration = window.generation;
	trace->coverageWidthScale = window.coverageWidthScale;
	trace->analyticCoverage = window.analyticCoverage;
	trace->resourceRootCount = window.resourceRootCount;
	trace->useBuildResources = window.useBuildResources;
	traces_.reserve(traces_.size() + 1);
	window.recorded = std::move(trace);
	if (const auto viewportsRecorded = recordViewport(viewports, {this, id, window.currentFrame});
		!viewportsRecorded)
		return recordingFailure(prepared, viewportsRecorded.error());
	prepared.report_.error = {};
	prepared.report_.outcome = renderer::WorkReportOutcome::Cancelled;
	prepared.report_.stage = renderer::WorkReportStage::Recording;
	return renderer::FrameRecordingResult{};
} catch (...) {
	return recordingFailure(prepared, detail::currentExceptionError(ErrorSite::AppDrawFrame));
}
Result<RendererService::PreparedFrame>
RendererService::prepareJobs(WindowState& window, ViewPortManager& viewports,
							 const storage::FrameToken& frame) noexcept try {
	if (const auto valid = validateWindow(window, frame.window); !valid)
		return unexpectedError(valid.error());
	if (const auto transferred = drainTransfers(); !transferred)
		return unexpectedError(transferred.error());
	if (snapshot_.state != renderer::RendererDomainState::Ready || !storage_ || !frame ||
		frame.scope != storage::FrameScope::OffscreenJob ||
		frame.frameSlot != window.currentFrame || window.frames[window.currentFrame].pending ||
		window.frames[window.currentFrame].acquired || window.preparedOwners != 0)
		return unexpectedError(errorAt(ErrorCode::StorageFrameProtocolViolation,
									   ErrorSite::ViewportPrepare, frame.window));
	auto reporting = workReports_.reserve();
	if (!reporting)
		return unexpectedError(reporting.error());
	PreparedFrame prepared;
	prepared.reports_ = std::move(*reporting);
	prepared.report_ = {.graphicsDomainIdentity = operations_.domainIdentity(),
						.deviceEpoch = operations_.deviceEpoch(),
						.frameEpoch = frame.epoch,
						.targetGeneration = window.generation,
						.window = frame.window,
						.scope = frame.scope,
						.operation = frame.scope == storage::FrameScope::OffscreenJob
										 ? renderer::WorkOperation::ViewportJob
										 : renderer::WorkOperation::WindowFrame,
						.outcome = renderer::WorkReportOutcome::Cancelled,
						.stage = renderer::WorkReportStage::Preparation};
	prepared.owner_ = this;
	prepared.window_ = &window;
	prepared.viewports_ = &viewports;
	prepared.frame_ = frame;
	prepared.targetGeneration_ = window.generation;
	prepared.deviceEpoch_ = window.deviceEpoch;
	prepared.jobsOnly_ = true;
	++window.preparedOwners;
	prepared.epoch = frame.epoch;
	prepared.originatingFrameSlot = frame.frameSlot;
	window.attemptEpoch = frame.epoch;
	++window.encoder.preparedFrames;
	prepared.lease_ = storage_->sealJob(frame);
	return prepared;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
}

Result<renderer::FrameRecordingResult>
RendererService::recordJobs(WindowState& window, const PreparedFrame& prepared,
							ViewPortManager& viewports) noexcept try {
	if (const auto valid = validateWindow(window, prepared.readLease().frame.window); !valid)
		return recordingFailure(prepared, valid.error());
	if (snapshot_.state != renderer::RendererDomainState::Ready || !prepared.jobsOnly_ ||
		prepared.owner_ != this || prepared.window_ != &window ||
		prepared.viewports_ != &viewports || prepared.epoch == 0 ||
		prepared.epoch != window.attemptEpoch ||
		prepared.originatingFrameSlot != window.currentFrame ||
		prepared.targetGeneration_ != window.generation ||
		prepared.deviceEpoch_ != window.deviceEpoch ||
		window.frames[window.currentFrame].acquired || window.frames[window.currentFrame].pending)
		return recordingFailure(prepared, errorAt(ErrorCode::PreparedFrameStale,
												  ErrorSite::ViewportRecord, window.windowId));
	auto trace = std::make_unique<CommandTrace>();
	trace->window = window.windowId;
	trace->extent = window.extent;
	trace->frameEpoch = prepared.epoch;
	trace->targetGeneration = window.generation;
	trace->offscreen = true;
	traces_.reserve(traces_.size() + 1);
	window.recorded = std::move(trace);
	if (const auto recorded =
			recordViewport(viewports, {this, window.windowId, window.currentFrame});
		!recorded)
		return recordingFailure(prepared, recorded.error());
	prepared.report_.error = {};
	prepared.report_.outcome = renderer::WorkReportOutcome::Cancelled;
	prepared.report_.stage = renderer::WorkReportStage::Recording;
	return renderer::FrameRecordingResult{};
} catch (...) {
	return recordingFailure(prepared, detail::currentExceptionError(ErrorSite::ViewportRecord));
}

Result<storage::SubmissionToken> RendererService::submitJobs(WindowState& window,
															 PreparedFrame&& candidate) noexcept {
	PreparedFrame consumed(std::move(candidate));
	const auto& lease = consumed.readLease();
	consumed.report_.outcome = renderer::WorkReportOutcome::RejectedNoWork;
	consumed.report_.stage = renderer::WorkReportStage::Submission;
	consumed.report_.error =
		errorAt(ErrorCode::PreparedFrameStale, ErrorSite::AppSubmitFrame, window.windowId);
	if (const auto valid = validateWindow(window, lease.frame.window); !valid) {
		consumed.report_.error = valid.error();
		return unexpectedError(valid.error());
	}
	if (snapshot_.state != renderer::RendererDomainState::Ready || !consumed.jobsOnly_ ||
		consumed.owner_ != this || consumed.window_ != &window ||
		consumed.targetGeneration_ != window.generation ||
		consumed.deviceEpoch_ != window.deviceEpoch || !storage_ || !window.recorded ||
		lease.frame.epoch != window.recorded->frameEpoch ||
		lease.frame.frameSlot != window.currentFrame ||
		window.frames[window.currentFrame].pending || window.frames[window.currentFrame].acquired)
		return unexpectedError(
			errorAt(ErrorCode::PreparedFrameStale, ErrorSite::AppSubmitFrame, window.windowId));
	auto reservation = storage_->reserveSubmission(lease);
	if (!reservation) {
		consumed.report_.error = reservation.error();
		return unexpectedError(reservation.error());
	}
	const auto receipt = reservation->submission();
	nativeWorkMayHaveEscaped_ = true;
	if (const auto submitted = terminalBoundary(TerminalBoundary::Submission, window.windowId);
		!submitted) {
		storage_->quarantineSubmission(std::move(*reservation));
		window.uncertainFrameEpoch = lease.frame.epoch;
		consumed.report_.receipt = receipt;
		consumed.report_.error = submitted.error();
		consumed.report_.outcome = renderer::WorkReportOutcome::Quarantined;
		markLost(submitted.error());
		return unexpectedError(submitted.error());
	}
	const auto committed = storage_->commitSubmission(std::move(*reservation), receipt);
	if (!committed) {
		consumed.report_.error = committed.error();
		consumed.report_.outcome = renderer::WorkReportOutcome::Quarantined;
		window.uncertainFrameEpoch = lease.frame.epoch;
		markLost(committed.error());
		return unexpectedError(committed.error());
	}
	auto& frame = window.frames[window.currentFrame];
	consumed.report_.error = {};
	consumed.report_.receipt = receipt;
	consumed.report_.outcome = renderer::WorkReportOutcome::Accepted;
	consumed.report_.stage = renderer::WorkReportStage::Submission;
	consumed.reports_.publish(consumed.report_);
	frame.report = consumed.report_;
	frame.reports = std::move(consumed.reports_);
	frame.receipt = receipt;
	frame.pending = true;
	++pendingFrameCount_;
	frame.traceIndex = traces_.size();
	window.recorded->receipt = receipt;
	traces_.emplace_back(std::move(window.recorded));
	window.lastSubmissionSerial = receipt.serial;
	window.acceptedFrameEpoch = lease.frame.epoch;
	window.attemptEpoch = 0;
	acceptViewportTraces(window.windowId, lease.frame.epoch, receipt);
	consumed.owner_ = nullptr;
	if (window.preparedOwners != 0)
		--window.preparedOwners;
	consumed.window_ = nullptr;
	consumed.viewports_ = nullptr;
	consumed.frame_ = {};
	consumed.lease_ = {};
	return receipt;
}

Result<RendererService::AcceptedSubmission> RendererService::submit(WindowState& window,
																	PreparedSubmission&& candidate,
																	uint32_t imageIndex) noexcept {
	PreparedSubmission consumed(std::move(candidate));
	const auto& lease = consumed.readLease();
	consumed.report_.outcome = renderer::WorkReportOutcome::RejectedNoWork;
	consumed.report_.stage = renderer::WorkReportStage::Submission;
	consumed.report_.error =
		errorAt(ErrorCode::PreparedFrameStale, ErrorSite::AppSubmitFrame, window.windowId);
	if (lease.frame.scope != storage::FrameScope::WindowFrame || consumed.jobsOnly_ ||
		consumed.owner_ != this || consumed.window_ != &window ||
		consumed.targetGeneration_ != window.generation ||
		consumed.deviceEpoch_ != window.deviceEpoch)
		return unexpectedError(
			errorAt(ErrorCode::PreparedFrameStale, ErrorSite::AppSubmitFrame, window.windowId));
	if (const auto valid = validateWindow(window, lease.frame.window); !valid) {
		consumed.report_.error = valid.error();
		return unexpectedError(valid.error());
	}
	consumed.report_.error = errorAt(ErrorCode::StorageSubmissionProtocolViolation,
									 ErrorSite::AppSubmitFrame, window.windowId);
	if (snapshot_.state != renderer::RendererDomainState::Ready || !storage_ || !window.recorded ||
		imageIndex != window.currentFrame || lease.frame.epoch != window.recorded->frameEpoch ||
		window.frames[imageIndex].pending || !window.frames[imageIndex].acquired ||
		!window.frames[imageIndex].acquisitionReady)
		return unexpectedError(errorAt(ErrorCode::StorageSubmissionProtocolViolation,
									   ErrorSite::AppSubmitFrame, window.windowId));
	auto reservation = storage_->reserveSubmission(lease);
	if (!reservation) {
		consumed.report_.error = reservation.error();
		return unexpectedError(reservation.error());
	}
	const auto receipt = reservation->submission();
	nativeWorkMayHaveEscaped_ = true;
	if (const auto submitted = terminalBoundary(TerminalBoundary::Submission, window.windowId);
		!submitted) {
		storage_->quarantineSubmission(std::move(*reservation));
		window.uncertainFrameEpoch = lease.frame.epoch;
		consumed.report_.receipt = receipt;
		consumed.report_.error = submitted.error();
		consumed.report_.outcome = renderer::WorkReportOutcome::Quarantined;
		markLost(submitted.error());
		return unexpectedError(submitted.error());
	}
	const auto committed = storage_->commitSubmission(std::move(*reservation), receipt);
	if (!committed) {
		consumed.report_.error = committed.error();
		consumed.report_.outcome = renderer::WorkReportOutcome::Quarantined;
		window.uncertainFrameEpoch = lease.frame.epoch;
		markLost(committed.error());
		return unexpectedError(committed.error());
	}
	auto& frame = window.frames[imageIndex];
	if (window.acquisitionCapability)
		renderer::RendererAcquisitionAccess::consume(*window.acquisitionCapability);
	window.acquisitionCapability = nullptr;
	window.acquisitionOwner = nullptr;
	consumed.report_.error = {};
	consumed.report_.receipt = receipt;
	consumed.report_.outcome = renderer::WorkReportOutcome::Accepted;
	consumed.report_.stage = renderer::WorkReportStage::Submission;
	consumed.reports_.publish(consumed.report_);
	frame.report = consumed.report_;
	frame.reports = std::move(consumed.reports_);
	frame.receipt = receipt;
	frame.pending = true;
	++pendingFrameCount_;
	frame.traceIndex = traces_.size();
	window.recorded->receipt = receipt;
	traces_.emplace_back(std::move(window.recorded));
	window.lastSubmissionSerial = receipt.serial;
	window.acceptedFrameEpoch = lease.frame.epoch;
	window.attemptEpoch = 0;
	acceptViewportTraces(window.windowId, lease.frame.epoch, receipt);
	consumed.owner_ = nullptr;
	if (window.preparedOwners != 0)
		--window.preparedOwners;
	consumed.window_ = nullptr;
	consumed.viewports_ = nullptr;
	consumed.frame_ = {};
	consumed.lease_ = {};
	AcceptedSubmission accepted;
	accepted.receipt = receipt;
	accepted.output.owner_ = this;
	accepted.output.window_ = &window;
	accepted.output.receipt_ = receipt;
	accepted.output.targetGeneration_ = window.generation;
	accepted.output.deviceEpoch_ = window.deviceEpoch;
	++window.pendingOutputs;
	return accepted;
}
Result<renderer::PresentationResult> RendererService::present(WindowState& window,
															  PresentableOutput&& output) noexcept {
	PresentableOutput consumed(std::move(output));
	if (consumed.owner_ != this || consumed.window_ != &window ||
		snapshot_.state != renderer::RendererDomainState::Ready ||
		consumed.targetGeneration_ != window.generation ||
		consumed.deviceEpoch_ != window.deviceEpoch ||
		consumed.receipt_.frameSlot >= window.frames.size())
		return unexpectedError(
			errorAt(ErrorCode::RendererGenerationStale, ErrorSite::AppPresent, window.windowId));
	auto& frame = window.frames[consumed.receipt_.frameSlot];
	if (frame.traceIndex >= traces_.size() ||
		traces_[frame.traceIndex]->receipt != consumed.receipt_)
		return unexpectedError(errorAt(ErrorCode::StorageSubmissionProtocolViolation,
									   ErrorSite::AppPresent, window.windowId));
	if (!drawable(window)) {
		consumed.presented_ = true;
		return renderer::PresentationResult{.state = renderer::PresentationState::OutOfDate};
	}
	window.presentationRetirementProven = false;
	if (std::exchange(deferNextPresentation_, false)) {
		auto reporting = workReports_.reserve(1);
		if (!reporting)
			return unexpectedError(reporting.error());
		frame.presentationReport = std::move(*reporting);
		frame.presentationReceipt = consumed.receipt_;
		frame.presentationPending = true;
		frame.presentationReady = false;
		++window.pendingPresentations;
		++pendingPresentationCount_;
		consumed.presented_ = true;
		return renderer::PresentationResult{.state = renderer::PresentationState::Pending};
	}
	for (auto& trace : traces_)
		if (trace->receipt == consumed.receipt_)
			trace->presented = true;
	consumed.presented_ = true;
	return renderer::PresentationResult{};
}
Result<renderer::ProgressReport> RendererService::progress(WindowState& window,
														   renderer::ProgressBudget budget) noexcept
	try {
	if (snapshot_.state == renderer::RendererDomainState::Initializing) {
		if (budget.maximumCompletions == 0)
			return renderer::ProgressReport{0, true};
		const auto initialized = pollInitialization();
		if (!initialized)
			return unexpectedError(initialized.error());
		return renderer::ProgressReport{0, *initialized ==
											   renderer::DomainInitializationState::Pending};
	}
	if (const auto valid = validateWindow(window, window.windowId); !valid)
		return unexpectedError(valid.error());
	if (snapshot_.state != renderer::RendererDomainState::Ready &&
		snapshot_.state != renderer::RendererDomainState::Draining)
		return unexpectedError(errorAt(ErrorCode::RendererGenerationStale,
									   ErrorSite::AppSubmitFrame, window.windowId));
	renderer::ProgressReport report;
	for (auto& frame : window.frames) {
		if (frame.presentationPending) {
			if (frame.presentationReady &&
				report.deliveredCompletions < budget.maximumCompletions) {
				completePresentation(window, frame);
				++report.deliveredCompletions;
			} else
				report.remaining = true;
		}
		if (!frame.pending)
			continue;
		if (frame.receipt.serial > readyThroughSerial_ ||
			report.deliveredCompletions == budget.maximumCompletions) {
			report.remaining = true;
			continue;
		}
		storage_->noteCompleted(renderer::CompletionProofAuthority::observe(frame.receipt));
		for (auto& trace : traces_)
			if (trace->receipt == frame.receipt)
				trace->completed = true;
		frame.report.outcome = renderer::WorkReportOutcome::Completed;
		frame.report.stage = renderer::WorkReportStage::Completion;
		frame.reports.publish(frame.report);
		frame.reports.reset();
		frame.pending = false;
		--pendingFrameCount_;
		frame.receipt = {};
		++report.deliveredCompletions;
	}
	if (window.pendingConfiguration && !report.remaining) {
		if (report.deliveredCompletions == budget.maximumCompletions) {
			report.remaining = true;
		} else {
			auto reporting = workReports_.reserve(1);
			if (!reporting)
				return unexpectedError(reporting.error());
			const auto applied = applyConfiguration(window, *window.pendingConfiguration, *reporting);
			if (!applied)
				return unexpectedError(applied.error());
			++report.deliveredCompletions;
		}
	}
	return report;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppSubmitFrame));
}

#if FLOWUI_CONFIG_DEV_MODE
Status RendererService::initializeDiagnostics(devSystems::DevMonitoringAndReporting& monitoring,
											  devSystems::DevTimingRecorder& recorder) noexcept {
	if (snapshot_.state != renderer::RendererDomainState::Ready || monitoring_ || timingRecorder_)
		return unexpectedError(
			errorAt(ErrorCode::ObjectAlreadyInitialized, ErrorSite::AppInitialize));
	monitoring_ = &monitoring;
	timingRecorder_ = &recorder;
	auto& quality = devSystems::GpuTimingProviderAccess::state(monitoring.gpuTiming());
	quality.supported_ = false;
	quality.timestampCommandsAvailable_ = false;
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
	if (gpuMemoryRequested_)
		monitoring.memory().detachEnvironmentProbes();
#endif
	return {};
}
Status RendererService::markObservationSubmitted(
	WindowState& window, const storage::SubmissionToken& receipt,
	devSystems::DevMonitoringAndReporting& monitoring) noexcept {
	if (&monitoring != monitoring_ || !timingRecorder_ || !receipt ||
		receipt.frameSlot >= window.frames.size() ||
		window.frames[receipt.frameSlot].receipt != receipt)
		return unexpectedError(errorAt(ErrorCode::StorageSubmissionProtocolViolation,
									   ErrorSite::AppSubmitFrame, window.windowId));
	return {};
}
Result<uint64_t> RendererService::progressObservations(WindowState& window, WindowId id,
													   devSystems::DevGpuTiming& timing,
													   uint64_t firstTick, uint64_t endTick,
													   bool collectTimings,
													   bool completeReadbacks) noexcept {
	if (const auto valid = validateWindow(window, id); !valid)
		return unexpectedError(valid.error());
	if (!monitoring_ || &timing != &monitoring_->gpuTiming() ||
		(collectTimings && endTick < firstTick))
		return unexpectedError(
			errorAt(ErrorCode::RendererGenerationStale, ErrorSite::AppSubmitFrame, id));
	uint64_t pendingReadbacks = 0;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	// Admission rejects pixels explicitly; polling an empty accepted set still succeeds.
	if (completeReadbacks)
		pendingReadbacks = readbackSnapshot().pendingBytes != 0 ? 1 : 0;
#else
	if (completeReadbacks)
		return unexpectedError(
			errorAt(ErrorCode::UnsupportedBuildFeature, ErrorSite::AppDrawFrame, id));
#endif
	const auto observed = progress(window, {static_cast<uint32_t>(window.frames.size())});
	if (!observed)
		return unexpectedError(observed.error());
	// No GPU timestamp work was admitted: unavailable quality is reported by the collector.
	return pendingReadbacks;
}
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
Status RendererService::configureReadback(bool enabled) noexcept {
	if (enabled) {
		++readbackFailures_;
		return unexpectedError(
			errorAt(ErrorCode::UnsupportedBuildFeature, ErrorSite::AppInitialize));
	}
	readbackFailures_ = 0;
	return {};
}
Status RendererService::beginReadback(
	WindowState& window, WindowId id,
	const devSystems::agentic::frame_capture::AgenticFrameCaptureRequest& request) noexcept {
	if (const auto valid = validateWindow(window, id); !valid)
		return valid;
	if (!request.completed_image)
		return {};
	++readbackFailures_;
	return unexpectedError(
		errorAt(ErrorCode::UnsupportedBuildFeature, ErrorSite::AppDrawFrame, id));
}
void RendererService::cancelReadback(WindowId id, uint32_t frameSlot) noexcept {
	const auto found = std::find_if(windows_.begin(), windows_.end(),
									[id](const auto* window) { return window->windowId == id; });
	if (found == windows_.end() || frameSlot >= (*found)->frames.size())
		++readbackFailures_;
}
void RendererService::quarantineReadback(WindowState& window, WindowId id) noexcept {
	if (window.windowId != id || !window.registered)
		++readbackFailures_;
}
#endif
} // namespace FlowUi::test::recording_resources
