#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/VulkanRendererService.hpp"
#include "FlowUi/Private/renderer/RendererCompletionProof.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/VulkanRendererReadback.hpp"

#include "FlowUi/Private/ApiBoundary.hpp"

#include "FlowUi/Public/defaults/TextureDefaults.hpp"

#if FLOW_UI_AGENTIC_WORKFLOW
#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/VulkanAgenticFrameCapture.hpp"
#endif

#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>
#if FLOW_UI_DEV_MODE
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#endif
#if FLOW_UI_AGENTIC_WORKFLOW
#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/VulkanAgenticFrameCapture.hpp"
#endif

namespace FlowUi::detail::renderer {
namespace {

[[nodiscard]] constexpr ErrorCode nativeFailureCode(VkResult result) noexcept {
	if (result == VK_ERROR_DEVICE_LOST)
		return ErrorCode::VulkanDeviceLost;
	if (result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY)
		return ErrorCode::AllocationFailed;
	return ErrorCode::VulkanNativeCallFailed;
}

[[nodiscard]] Status invalidState() noexcept {
	return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::AppInitialize));
}
} // namespace

VulkanRendererService::VulkanRendererService() noexcept : resourceOps_(context_) {
	context_.nativeLossOwner = this;
	context_.nativeLossObserver = [](void* owner) noexcept {
		static_cast<VulkanRendererService*>(owner)->nativeLossPending_.store(
			true, std::memory_order_release);
	};
}
void VulkanRendererService::adoptPendingNativeLoss() noexcept {
	if (nativeLossPending_.load(std::memory_order_acquire) &&
		nativeLossPending_.exchange(false, std::memory_order_acq_rel))
		markLost();
}

Status VulkanRendererService::configureOptions(const Manifest::Options& options) noexcept try {
	if (snapshot_.state != RendererDomainState::Uninitialized ||
		context_.instance != VK_NULL_HANDLE)
		return unexpectedError(
			makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::AppInitialize));
	for (const auto& extension : options.requiredDeviceExtensions)
		if (extension.empty() || extension.find('\0') != std::string::npos)
			return unexpectedError(
				makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppInitialize));
	std::array<VkBool32, sizeof(VkPhysicalDeviceFeatures) / sizeof(VkBool32)> featureValues{};
	std::memcpy(featureValues.data(), &options.requiredFeatures, sizeof(options.requiredFeatures));
	for (const auto feature : featureValues)
		if (feature > VK_TRUE)
			return unexpectedError(
				makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppInitialize));
	Manifest::Options candidate(options);
	context_.options = std::move(candidate);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppInitialize));
}

VulkanRendererService::~VulkanRendererService() {
	// Storage is an explicitly ordered borrower. App owns its teardown before this owner.
	if (storage_ == nullptr) {
#if FLOW_UI_DEV_MODE
		releaseDiagnostics();
#endif
		context_.destroy();
	}
}

Status VulkanRendererService::initializeDevice(const AppConfig& configuration,
											   VkSurfaceKHR bootstrapSurface) noexcept {
	if (snapshot_.state != RendererDomainState::Uninitialized ||
		context_.instance == VK_NULL_HANDLE || bootstrapSurface == VK_NULL_HANDLE)
		return invalidState();
	auto lifecycle = workReports_.reserve(5);
	if (!lifecycle)
		return unexpectedError(lifecycle.error());
	domainLifecycleReports_ = std::move(*lifecycle);
	domainLifecycleReports_.publish(
		RuntimeEvent{.graphicsDomainIdentity = resourceOps_.domainIdentity(),
					 .deviceEpoch = resourceOps_.deviceEpoch(),
					 .domainState = RendererDomainState::Initializing,
					 .kind = RuntimeEventKind::DomainState});
	try {
		context_.pickPhysicalDevice(configuration, bootstrapSurface);
		if (!context_.supportsPresentation(bootstrapSurface))
			return unexpectedError(
				makeError(ErrorCode::WindowPresentationUnsupported, ErrorSite::AppInitialize));
		context_.createDevice(configuration);
		snapshot_ = {.domainIdentity = resourceOps_.domainIdentity(),
					 .deviceEpoch = resourceOps_.deviceEpoch(),
					 .state = RendererDomainState::Ready,
					 .storageAttached = false};
		domainLifecycleReports_.publish(
			RuntimeEvent{.graphicsDomainIdentity = snapshot_.domainIdentity,
						 .deviceEpoch = snapshot_.deviceEpoch,
						 .domainState = snapshot_.state,
						 .kind = RuntimeEventKind::DomainState});
		return {};
	} catch (...) {
		return unexpectedError(detail::currentExceptionError(ErrorSite::AppInitialize));
	}
}

RendererRuntimeSnapshot VulkanRendererService::runtimeSnapshot() const noexcept {
	auto snapshot = snapshot_;
	if (nativeLossPending_.load(std::memory_order_acquire))
		snapshot.state = RendererDomainState::Lost;
	return snapshot;
}
VulkanRendererService::DeviceContext& VulkanRendererService::deviceContext() noexcept {
	return context_;
}
VulkanRendererService::ResourceOps& VulkanRendererService::resourceOps() noexcept {
	return resourceOps_;
}
SharedUiByteResources& VulkanRendererService::sharedUiResources() noexcept {
	return sharedUiResources_;
}

Status VulkanRendererService::attachStorage(storage::ActiveStorageSystem& storageSystem) noexcept {
	if (snapshot_.state != RendererDomainState::Ready || storage_ != nullptr ||
		!storageSystem.usesResourceOps(resourceOps_))
		return invalidState();
	storage_ = &storageSystem;
	snapshot_.storageAttached = true;
	return {};
}

void VulkanRendererService::detachStorage() noexcept {
	storage_ = nullptr;
	snapshot_.storageAttached = false;
}

void VulkanRendererService::beginShutdown() noexcept {
	adoptPendingNativeLoss();
	if (snapshot_.state == RendererDomainState::Ready) {
		snapshot_.state = RendererDomainState::Draining;
		domainLifecycleReports_.publish(
			RuntimeEvent{.graphicsDomainIdentity = snapshot_.domainIdentity,
						 .deviceEpoch = snapshot_.deviceEpoch,
						 .domainState = snapshot_.state,
						 .kind = RuntimeEventKind::DomainState});
	}
}

Status VulkanRendererService::destroyDrained() noexcept {
	if (storage_ != nullptr || !activeWindows_.empty() ||
		(!pendingTransfers_.empty() && snapshot_.state != RendererDomainState::Lost))
		return invalidState();

#if FLOW_UI_DEV_MODE
	releaseDiagnostics();
#endif
	for (const auto& pending : pendingTransfers_)
		if (pending.fence)
			vkDestroyFence(context_.device, pending.fence, nullptr);
	pendingTransfers_.clear();
	context_.destroy();
	snapshot_.state = RendererDomainState::Destroyed;
	domainLifecycleReports_.publish(RuntimeEvent{.graphicsDomainIdentity = snapshot_.domainIdentity,
												 .deviceEpoch = snapshot_.deviceEpoch,
												 .domainState = snapshot_.state,
												 .kind = RuntimeEventKind::DomainState});
	domainLifecycleReports_.reset();
	return {};
}

void VulkanRendererService::markLost() noexcept {
	if (snapshot_.state == RendererDomainState::Lost ||
		snapshot_.state == RendererDomainState::Destroyed)
		return;
	snapshot_.state = RendererDomainState::Lost;
	if (storage_)
		storage_->stopSubmissionAdmission();
	domainLifecycleReports_.publish(RuntimeEvent{.graphicsDomainIdentity = snapshot_.domainIdentity,
												 .deviceEpoch = snapshot_.deviceEpoch,
												 .domainState = snapshot_.state,
												 .kind = RuntimeEventKind::DomainState});
	for (auto* window : activeWindows_) {
		window->lifecycleReports.publish(
			RuntimeEvent{.graphicsDomainIdentity = snapshot_.domainIdentity,
						 .deviceEpoch = snapshot_.deviceEpoch,
						 .targetGeneration = window->targetGeneration,
						 .window = window->windowId,
						 .targetState = TargetAvailability::Lost,
						 .kind = RuntimeEventKind::WindowState});
		for (auto& frame : window->frames.frames)
			if (frame.workReports) {
				frame.workReport.outcome = WorkReportOutcome::Lost;
				frame.workReport.stage = WorkReportStage::Domain;
				frame.workReport.error = makeError(ErrorCode::VulkanDeviceLost,
												   ErrorSite::AppSubmitFrame, window->windowId);
				frame.workReports.publish(frame.workReport);
				frame.workReports.reset();
			}
	}
	for (auto& pending : pendingTransfers_)
		if (pending.reports) {
			pending.report.outcome = WorkReportOutcome::Lost;
			pending.report.stage = WorkReportStage::Domain;
			pending.report.error =
				makeError(ErrorCode::VulkanDeviceLost, ErrorSite::ResourceFlushUploads);
			pending.reports.publish(pending.report);
			pending.reports.reset();
		}
	for (auto& record : readbacks_)
		if (record->state == ReadbackState::Pending) {
			record->state = ReadbackState::Failed;
			record->error = makeError(ErrorCode::VulkanDeviceLost, ErrorSite::ResourceFlushUploads);
			record->reports.publish(WorkReport{.receipt = record->receipt,
											   .error = record->error,
											   .graphicsDomainIdentity = snapshot_.domainIdentity,
											   .deviceEpoch = snapshot_.deviceEpoch,
											   .window = record->resourceOwner,
											   .scope = storage::FrameScope::IndependentJob,
											   .operation = WorkOperation::Observation,
											   .outcome = WorkReportOutcome::Lost,
											   .stage = WorkReportStage::Domain});
			record->reports.reset();
		}
}

VulkanRendererService::PresentableOutput::~PresentableOutput() noexcept {
	if (owner_ != nullptr) {
		if (window_ != nullptr && window_->pendingOutputs != 0)
			--window_->pendingOutputs;
		owner_->beginShutdown();
	}
}

VulkanRendererService::PresentableOutput::PresentableOutput(PresentableOutput&& other) noexcept
	: owner_(std::exchange(other.owner_, nullptr)), window_(std::exchange(other.window_, nullptr)),
	  submission_(std::exchange(other.submission_, {})), imageIndex_(other.imageIndex_),
	  targetGeneration_(other.targetGeneration_), deviceEpoch_(other.deviceEpoch_) {}

VulkanRendererService::PresentableOutput&
VulkanRendererService::PresentableOutput::operator=(PresentableOutput&& other) noexcept {
	if (this != &other) {
		if (owner_ != nullptr) {
			if (window_ != nullptr && window_->pendingOutputs != 0)
				--window_->pendingOutputs;
			owner_->beginShutdown();
		}
		owner_ = std::exchange(other.owner_, nullptr);
		window_ = std::exchange(other.window_, nullptr);
		submission_ = std::exchange(other.submission_, {});
		imageIndex_ = other.imageIndex_;
		targetGeneration_ = other.targetGeneration_;
		deviceEpoch_ = other.deviceEpoch_;
	}
	return *this;
}

Result<VulkanRendererService::AcceptedSubmission>
VulkanRendererService::submit(WindowState& window, PreparedSubmission&& prepared,
							  std::uint32_t imageIndex) noexcept {
	PreparedSubmission owned(std::move(prepared));
	const auto& lease = owned.lease_;
	if (const auto valid = validateWindowDomain(window); !valid)
		return unexpectedError(valid.error());
	if (snapshot_.state != RendererDomainState::Ready || storage_ == nullptr || !lease ||
		lease.frame.scope != storage::FrameScope::WindowFrame || owned.owner_ != this ||
		owned.window_ != &window || owned.jobsOnly_ ||
		owned.targetGeneration_ != window.targetGeneration ||
		owned.deviceEpoch_ != snapshot_.deviceEpoch ||
		lease.frame.frameSlot >= window.frames.frames.size() ||
		imageIndex >= window.swapchain.renderFinished.size() || !window.recordingPrepared ||
		!window.acquiredForAttempt || !window.acquisitionCapability ||
		window.acquisitionCapability->imageIndex != imageIndex ||
		lease.frame.frameSlot != window.frames.currentFrame ||
		window.recordingImageIndex != imageIndex)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppSubmitFrame));
	auto& frame = window.frames.frames[lease.frame.frameSlot];
	auto reserved = storage_->reserveSubmission(lease);
	if (!reserved)
		return unexpectedError(reserved.error());
	auto reservation = std::move(*reserved);
	const storage::SubmissionToken receipt = reservation.submission();
	owned.report_.receipt = receipt;
	const VkResult resetResult = vkResetFences(context_.device, 1, &frame.inFlight);
	if (resetResult != VK_SUCCESS) {
		owned.report_.outcome = WorkReportOutcome::RejectedNoWork;
		owned.report_.error = makeError(nativeFailureCode(resetResult), ErrorSite::AppSubmitFrame,
										lease.frame.window, 0, static_cast<uint32_t>(resetResult));
		owned.reports_.publish(owned.report_);
		owned.reports_.reset();
		const auto aborted = storage_->abortSubmission(std::move(reservation));
		if (resetResult == VK_ERROR_DEVICE_LOST)
			markLost();
		if (!aborted)
			return unexpectedError(aborted.error());
		return unexpectedError(makeError(nativeFailureCode(resetResult), ErrorSite::AppSubmitFrame,
										 lease.frame.window, 0,
										 static_cast<std::uint32_t>(resetResult)));
	}
	const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	const VkSemaphore presentSemaphore = window.swapchain.renderFinished[imageIndex];
	VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
	submitInfo.waitSemaphoreCount = 1;
	submitInfo.pWaitSemaphores = &frame.imageAvailable;
	submitInfo.pWaitDstStageMask = &waitStage;
	submitInfo.commandBufferCount = 1;
	submitInfo.pCommandBuffers = &frame.cmd;
	submitInfo.signalSemaphoreCount = 1;
	submitInfo.pSignalSemaphores = &presentSemaphore;
	const VkResult nativeResult = vkQueueSubmit(context_.graphicsQ, 1, &submitInfo, frame.inFlight);
	if (nativeResult != VK_SUCCESS) {
		owned.report_.outcome = WorkReportOutcome::Quarantined;
		owned.report_.error = makeError(nativeFailureCode(nativeResult), ErrorSite::AppSubmitFrame,
										receipt.window, 0, static_cast<uint32_t>(nativeResult));
		owned.reports_.publish(owned.report_);
		storage_->quarantineSubmission(std::move(reservation));
		owned.disarm();
		markLost();
		return unexpectedError(makeError(nativeFailureCode(nativeResult), ErrorSite::AppSubmitFrame,
										 receipt.window, 0,
										 static_cast<std::uint32_t>(nativeResult)));
	}
	owned.report_.outcome = WorkReportOutcome::Accepted;
	owned.report_.stage = WorkReportStage::Submission;
	owned.reports_.publish(owned.report_);
	frame.workReport = owned.report_;
	frame.workReports = std::move(owned.reports_);
	frame.submissionPending = true;
	const Status committed = storage_->commitSubmission(std::move(reservation), receipt);
	if (!committed) {
		owned.disarm();
		markLost();
		return unexpectedError(committed.error());
	}
	frame.storageSubmission = receipt;
	window.acceptedFrameEpoch = lease.frame.epoch;
	consumeAcquisition(window);
	window.swapchain.layouts[imageIndex] = window.prospectiveLayout;
	window.swapchain.lastGraphicsUse = std::max(window.swapchain.lastGraphicsUse, receipt.serial);
	window.recordingPrepared = false;
	AcceptedSubmission accepted{};
	accepted.receipt = receipt;
	accepted.output.owner_ = this;
	accepted.output.window_ = &window;
	accepted.output.submission_ = receipt;
	accepted.output.imageIndex_ = imageIndex;
	accepted.output.targetGeneration_ = window.targetGeneration;
	accepted.output.deviceEpoch_ = snapshot_.deviceEpoch;
	++window.pendingOutputs;
	owned.disarm();
	return accepted;
}

Result<PresentationResult> VulkanRendererService::present(WindowState& window,
														  PresentableOutput&& output) noexcept {
	adoptPendingNativeLoss();
	VulkanRendererService* owner = std::exchange(output.owner_, nullptr);
	WindowState* outputWindow = std::exchange(output.window_, nullptr);
	const auto submission = std::exchange(output.submission_, {});
	const std::uint32_t imageIndex = output.imageIndex_;
	if (outputWindow != nullptr && outputWindow->pendingOutputs != 0)
		--outputWindow->pendingOutputs;
	if (owner != this || outputWindow != &window || !submission ||
		snapshot_.state != RendererDomainState::Ready ||
		output.targetGeneration_ != window.targetGeneration ||
		output.deviceEpoch_ != snapshot_.deviceEpoch ||
		imageIndex >= window.swapchain.renderFinished.size()) {
		if (owner != nullptr)
			owner->beginShutdown();
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::AppPresent));
	}
	const VkSemaphore semaphore = window.swapchain.renderFinished[imageIndex];
	VkPresentInfoKHR presentInfo{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
	presentInfo.waitSemaphoreCount = 1;
	presentInfo.pWaitSemaphores = &semaphore;
	presentInfo.swapchainCount = 1;
	presentInfo.pSwapchains = &window.swapchain.swapchain.swapchain;
	presentInfo.pImageIndices = &imageIndex;
	VkSwapchainPresentFenceInfoEXT fenceInfo{};
	VkPresentIdKHR idInfo{};
	std::uint64_t presentId = 0;
	if (context_.wsiRetirementMode == WsiRetirementMode::PresentFence) {
		VkFence& fence = window.swapchain.presentComplete[imageIndex];
		if (window.swapchain.presentPending[imageIndex] != 0) {
			const VkResult waited =
				vkWaitForFences(context_.device, 1, &fence, VK_TRUE, UINT64_MAX);
			if (waited != VK_SUCCESS) {
				markLost();
				return unexpectedError(makeError(ErrorCode::PresentationFailed,
												 ErrorSite::AppPresent, submission.window, 0,
												 static_cast<std::uint32_t>(waited)));
			}
			window.swapchain.presentPending[imageIndex] = 0;
		}
		const VkResult reset = vkResetFences(context_.device, 1, &fence);
		if (reset != VK_SUCCESS) {
			if (reset == VK_ERROR_DEVICE_LOST)
				markLost();
			return unexpectedError(makeError(
				reset == VK_ERROR_DEVICE_LOST ? ErrorCode::VulkanDeviceLost
											  : ErrorCode::PresentationFailed,
				ErrorSite::AppPresent, submission.window, 0, static_cast<std::uint32_t>(reset)));
		}
		fenceInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT;
		fenceInfo.swapchainCount = 1;
		fenceInfo.pFences = &fence;
		presentInfo.pNext = &fenceInfo;
	} else if (context_.wsiRetirementMode == WsiRetirementMode::PresentWait) {
		if (window.swapchain.lastPresentId == std::numeric_limits<std::uint64_t>::max())
			return unexpectedError(
				makeError(ErrorCode::PresentIdSpaceExhausted, ErrorSite::AppPresent));
		presentId = window.swapchain.lastPresentId + 1;
		idInfo.sType = VK_STRUCTURE_TYPE_PRESENT_ID_KHR;
		idInfo.swapchainCount = 1;
		idInfo.pPresentIds = &presentId;
		presentInfo.pNext = &idInfo;
	}
	const VkResult result = vkQueuePresentKHR(context_.presentQ, &presentInfo);
	// These presentation-engine rejections still enqueue the semaphore waits and fence.
	const bool queuedPresentation = result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR ||
									result == VK_ERROR_OUT_OF_DATE_KHR ||
									result == VK_ERROR_SURFACE_LOST_KHR ||
									result == VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT
#ifdef VK_EXT_present_timing
									|| result == VK_ERROR_PRESENT_TIMING_QUEUE_FULL_EXT
#endif
		;
	if (queuedPresentation) {
		window.swapchain.presentPending[imageIndex] = 1;
		if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR &&
			context_.wsiRetirementMode != WsiRetirementMode::PresentFence)
			window.swapchain.presentIdleRequired = true;
	}
	if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR) {
		if (presentId != 0)
			window.swapchain.lastPresentId = presentId;
		return PresentationResult{result == VK_SUCCESS ? PresentationState::Presented
													   : PresentationState::Suboptimal,
								  static_cast<std::uint32_t>(result)};
	}
	if (result == VK_ERROR_OUT_OF_DATE_KHR)
		return PresentationResult{PresentationState::OutOfDate, static_cast<std::uint32_t>(result)};
	if (result == VK_ERROR_DEVICE_LOST)
		markLost();
	return unexpectedError(makeError(ErrorCode::PresentationFailed, ErrorSite::AppPresent,
									 submission.window, 0, static_cast<std::uint32_t>(result)));
}

Result<ProgressReport> VulkanRendererService::progress(WindowState& window,
													   ProgressBudget budget) noexcept {
	if (const auto valid = validateWindowDomain(window); !valid)
		return unexpectedError(valid.error());
	if (storage_ == nullptr)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::AppSubmitFrame));
	try {
		ProgressReport report{};
		for (auto& frame : window.frames.frames) {
			if (!frame.submissionPending || !frame.storageSubmission)
				continue;
			if (report.deliveredCompletions == budget.maximumCompletions) {
				report.remaining = true;
				break;
			}
			const VkResult status = vkGetFenceStatus(context_.device, frame.inFlight);
			if (status == VK_NOT_READY) {
				report.remaining = true;
				continue;
			}
			if (status != VK_SUCCESS) {
				markLost();
				return unexpectedError(makeError(
					ErrorCode::VulkanDeviceLost, ErrorSite::AppSubmitFrame,
					frame.storageSubmission.window, 0, static_cast<std::uint32_t>(status)));
			}
#if FLOW_UI_DEV_MODE
			if (monitoring_ != nullptr)
				gpuTiming_->resolveCompleted(context_, frame.gpuTiming);
#endif
#if FLOW_UI_AGENTIC_WORKFLOW
			devSystems::agentic::frame_capture::complete_slot(context_, window.windowId,
															  frame.storageSubmission.frameSlot);
#endif
			adoptPendingNativeLoss();
			if (snapshot_.state == RendererDomainState::Lost)
				return unexpectedError(makeError(ErrorCode::VulkanDeviceLost,
												 ErrorSite::AppSubmitFrame, window.windowId));
			storage_->noteCompleted(CompletionProofAuthority::observe(frame.storageSubmission));
			frame.workReport.outcome = WorkReportOutcome::Completed;
			frame.workReport.stage = WorkReportStage::Completion;
			frame.workReports.publish(frame.workReport);
			frame.workReports.reset();
			frame.storageSubmission = {};
			frame.submissionPending = false;
			++report.deliveredCompletions;
		}
		return report;
	} catch (...) {
		return unexpectedError(detail::currentExceptionError(ErrorSite::AppSubmitFrame));
	}
}

Result<ProgressReport> VulkanRendererService::collectWorkReports(ProgressBudget budget,
																 RuntimeEventSink& sink) noexcept {
	adoptPendingNativeLoss();
	return workReports_.collect(budget, sink);
}
Result<ProgressReport> VulkanRendererService::progress(ProgressBudget budget,
													   RuntimeEventSink& sink) noexcept {
	adoptPendingNativeLoss();
	ProgressReport report = workReports_.collect(budget, sink);
	uint32_t remaining = budget.maximumCompletions;
	const size_t windowsToPoll =
		std::min(activeWindows_.size(), static_cast<size_t>(budget.maximumCompletions));
	for (size_t examined = 0; examined < windowsToPoll; ++examined) {
		auto* window = activeWindows_[windowProgressCursor_++ % activeWindows_.size()];
		if (remaining == 0) {
			report.remaining = true;
			break;
		}
		const auto progressed = progress(*window, {.maximumCompletions = 1});
		if (!progressed)
			return unexpectedError(progressed.error());
		report.deliveredCompletions += progressed->deliveredCompletions;
		remaining -= progressed->deliveredCompletions;
		report.remaining = report.remaining || progressed->remaining;
	}
	if (windowsToPoll < activeWindows_.size())
		report.remaining =
			report.remaining ||
			std::any_of(activeWindows_.begin(), activeWindows_.end(),
						[](const auto* window) noexcept {
							return std::any_of(
								window->frames.frames.begin(), window->frames.frames.end(),
								[](const auto& frame) noexcept { return frame.submissionPending; });
						});
	if (remaining != 0 && storage_ &&
		(snapshot_.state == RendererDomainState::Ready ||
		 snapshot_.state == RendererDomainState::Draining)) {
		const auto transfers = progressTransfers({.maximumCompletions = remaining});
		if (!transfers)
			return unexpectedError(transfers.error());
		report.deliveredCompletions += transfers->deliveredCompletions;
		report.remaining = report.remaining || transfers->remaining;
	}
	const auto delivered = workReports_.collect(
		{.maximumCompletions = budget.maximumCompletions - report.deliveredReports}, sink);
	report.deliveredReports += delivered.deliveredReports;
	report.remaining = report.remaining || delivered.remaining;
	return report;
}

#if FLOW_UI_DEV_MODE
Result<std::uint64_t> VulkanRendererService::progressObservations(
	WindowState& window, WindowId windowId, devSystems::DevGpuTiming& timing,
	std::uint64_t firstAppTick, std::uint64_t endAppTickExclusive, bool collectTimings,
	bool completeReadbacks) noexcept {
	adoptPendingNativeLoss();
	if (snapshot_.state == RendererDomainState::Lost)
		return unexpectedError(
			makeError(ErrorCode::VulkanDeviceLost, ErrorSite::AppSubmitFrame, windowId));
	if (!monitoring_ || &timing != &monitoring_->gpuTiming() || !gpuTiming_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::AppSubmitFrame, windowId));

#if !FLOW_UI_AGENTIC_WORKFLOW
	if (completeReadbacks)
		return unexpectedError(
			makeError(ErrorCode::UnsupportedBuildFeature, ErrorSite::AppSubmitFrame));
#endif
	std::uint64_t pendingTimings = 0;
	for (std::uint32_t frameSlot = 0; frameSlot < window.frames.frames.size(); ++frameSlot) {
		auto& frame = window.frames.frames[frameSlot];
		auto& timingSlot = frame.gpuTiming;
		const bool timingRequested = collectTimings && timingSlot.submitted &&
									 timingSlot.appTick >= firstAppTick &&
									 timingSlot.appTick < endAppTickExclusive;
		if (!timingRequested && !completeReadbacks)
			continue;
		const auto nativeResult = vkGetFenceStatus(context_.device, frame.inFlight);
		if (nativeResult == VK_NOT_READY) {
			if (timingRequested)
				++pendingTimings;
			continue;
		}
		if (nativeResult != VK_SUCCESS) {
			markLost();
			return unexpectedError(makeError(ErrorCode::VulkanDeviceLost, ErrorSite::AppSubmitFrame,
											 windowId, 0,
											 static_cast<std::uint32_t>(nativeResult)));
		}
		if (timingRequested)
			gpuTiming_->resolveCompleted(context_, timingSlot);
#if FLOW_UI_AGENTIC_WORKFLOW
		if (completeReadbacks)
			devSystems::agentic::frame_capture::complete_slot(context_, windowId, frameSlot);
#endif
		adoptPendingNativeLoss();
		if (snapshot_.state == RendererDomainState::Lost)
			return unexpectedError(
				makeError(ErrorCode::VulkanDeviceLost, ErrorSite::AppSubmitFrame, windowId));
	}
	return pendingTimings;
}
#endif
#if FLOW_UI_AGENTIC_WORKFLOW
RendererReadbackSnapshot VulkanRendererService::readbackSnapshot() const noexcept {
	return {devSystems::agentic::frame_capture::pending_bytes(context_),
			devSystems::agentic::frame_capture::failure_count(context_)};
}
#endif

} // namespace FlowUi::detail::renderer

namespace FlowUi::detail::renderer {
Status VulkanRendererService::initializeSharedResources() noexcept {
	if (storage_ == nullptr || snapshot_.state != RendererDomainState::Ready)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::RendererInitialize));
	try {
		initSharedUiByteResources(*storage_, sharedUiResources_);
		const auto transferred = drainTransfers();
		if (!transferred)
			return transferred;
		const auto missing = defaults::missing_texture();
		const auto fallback = storage_->publishTexture(
			storage::ResourceKey{.domain = storage::ResourceDomain::Internal,
								 .name = storage_->intern("flowui.ui.fallback"),
								 .window = InvalidWindowId},
			storage::TextureViewDesc{.imageView = sharedUiResources_.placeholderUiView,
									 .sampler = sharedUiResources_.missing_texture_sampler,
									 .sourceWidth = static_cast<std::int32_t>(missing.width),
									 .sourceHeight = static_cast<std::int32_t>(missing.height)});
		storage_->setFallbackTexture(fallback);
		return {};
	} catch (...) {
		return unexpectedError(detail::currentExceptionError(ErrorSite::RendererInitialize));
	}
}
void VulkanRendererService::releaseSharedResources() noexcept {
#if FLOW_UI_AGENTIC_WORKFLOW
	// Failed drain retains no trustworthy pixels. Drop observer ownership before storage teardown;
	// accepted/quarantined registry interests remain until their proof or terminal domain cleanup.
	devSystems::agentic::frame_capture::discard_device(context_);
#endif
	releaseReadbacks();
	if (storage_ != nullptr)
		destroySharedUiByteResources(*storage_, sharedUiResources_);
}
Status VulkanRendererService::drainDomain() noexcept {
	adoptPendingNativeLoss();
	if (context_.device == VK_NULL_HANDLE)
		return {};
	if (storage_ && snapshot_.state != RendererDomainState::Lost) {
		const auto transfers = drainTransfers();
		if (!transfers)
			return transfers;
		const auto observations = drainReadbacks();
		if (!observations)
			return observations;
	}
	const VkResult result = vkDeviceWaitIdle(context_.device);
	if (result == VK_SUCCESS) {
		if (snapshot_.state == RendererDomainState::Lost) {
#if FLOW_UI_AGENTIC_WORKFLOW
			devSystems::agentic::frame_capture::discard_device(context_);
#endif
			return unexpectedError(
				makeError(ErrorCode::VulkanDeviceLost, ErrorSite::AppSubmitFrame));
		}
#if FLOW_UI_AGENTIC_WORKFLOW
		devSystems::agentic::frame_capture::release_device(context_);
#endif
		return {};
	}
#if FLOW_UI_AGENTIC_WORKFLOW
	devSystems::agentic::frame_capture::discard_device(context_);
#endif
	markLost();
	return unexpectedError(makeError(nativeFailureCode(result), ErrorSite::AppSubmitFrame,
									 InvalidWindowId, 0, static_cast<std::uint32_t>(result)));
}
} // namespace FlowUi::detail::renderer

namespace FlowUi::detail::renderer {
Result<storage::SubmissionToken>
VulkanRendererService::submitJobs(WindowState& window, PreparedFrame&& prepared) noexcept {
	PreparedSubmission owned(std::move(prepared));
	if (const auto valid = validateWindowDomain(window); !valid)
		return unexpectedError(valid.error());
	const auto& lease = owned.lease_;
	if (!storage_ || snapshot_.state != RendererDomainState::Ready || !owned.jobsOnly_ || !lease ||
		lease.frame.scope != storage::FrameScope::OffscreenJob || owned.owner_ != this ||
		owned.window_ != &window || owned.deviceEpoch_ != snapshot_.deviceEpoch ||
		owned.targetGeneration_ != window.targetGeneration ||
		lease.frame.frameSlot != window.frames.currentFrame ||
		lease.frame.frameSlot >= window.frames.frames.size() || !window.recordingPrepared ||
		window.acquiredForAttempt)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppSubmitFrame, window.windowId));
	auto& frame = window.frames.frames[lease.frame.frameSlot];
	auto reserved = storage_->reserveSubmission(lease);
	if (!reserved)
		return unexpectedError(reserved.error());
	auto reservation = std::move(*reserved);
	const auto receipt = reservation.submission();
	owned.report_.receipt = receipt;
	const VkResult reset = vkResetFences(context_.device, 1, &frame.inFlight);
	if (reset != VK_SUCCESS) {
		owned.report_.outcome = WorkReportOutcome::RejectedNoWork;
		owned.report_.error = makeError(nativeFailureCode(reset), ErrorSite::AppSubmitFrame,
										receipt.window, 0, static_cast<uint32_t>(reset));
		owned.reports_.publish(owned.report_);
		owned.reports_.reset();
		const auto aborted = storage_->abortSubmission(std::move(reservation));
		if (reset == VK_ERROR_DEVICE_LOST)
			markLost();
		if (!aborted)
			return unexpectedError(aborted.error());
		return unexpectedError(makeError(nativeFailureCode(reset), ErrorSite::AppSubmitFrame,
										 receipt.window, 0, static_cast<uint32_t>(reset)));
	}
	VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
	submitInfo.commandBufferCount = 1;
	submitInfo.pCommandBuffers = &frame.cmd;
	const VkResult submitted = vkQueueSubmit(context_.graphicsQ, 1, &submitInfo, frame.inFlight);
	if (submitted != VK_SUCCESS) {
		owned.report_.outcome = WorkReportOutcome::Quarantined;
		owned.report_.error = makeError(nativeFailureCode(submitted), ErrorSite::AppSubmitFrame,
										receipt.window, 0, static_cast<uint32_t>(submitted));
		owned.reports_.publish(owned.report_);
		storage_->quarantineSubmission(std::move(reservation));
		owned.disarm();
		markLost();
		return unexpectedError(makeError(nativeFailureCode(submitted), ErrorSite::AppSubmitFrame,
										 receipt.window, 0, static_cast<uint32_t>(submitted)));
	}
	owned.report_.outcome = WorkReportOutcome::Accepted;
	owned.report_.stage = WorkReportStage::Submission;
	owned.reports_.publish(owned.report_);
	frame.workReport = owned.report_;
	frame.workReports = std::move(owned.reports_);
	frame.submissionPending = true;
	const auto committed = storage_->commitSubmission(std::move(reservation), receipt);
	if (!committed) {
		owned.disarm();
		markLost();
		return unexpectedError(committed.error());
	}
	frame.storageSubmission = receipt;
	window.acceptedFrameEpoch = lease.frame.epoch;
	window.recordingPrepared = false;
	owned.disarm();
	return receipt;
}
} // namespace FlowUi::detail::renderer

namespace FlowUi::detail::renderer {
Result<ProgressReport> VulkanRendererService::progressTransfers(ProgressBudget budget) noexcept {
	adoptPendingNativeLoss();
	if (!storage_ || (snapshot_.state != RendererDomainState::Ready &&
					  snapshot_.state != RendererDomainState::Draining))
		return unexpectedError(makeError(snapshot_.state == RendererDomainState::Lost
											 ? ErrorCode::VulkanDeviceLost
											 : ErrorCode::ObjectNotInitialized,
										 ErrorSite::ResourceFlushUploads));
	try {
		ProgressReport report{};
		for (uint32_t observed = 0;
			 observed < budget.maximumCompletions && !pendingTransfers_.empty(); ++observed) {
			const size_t index = transferProgressCursor_ % pendingTransfers_.size();
			auto& pending = pendingTransfers_[index];
			const VkResult status = vkGetFenceStatus(context_.device, pending.fence);
			if (status == VK_NOT_READY) {
				transferProgressCursor_ = (index + 1u) % pendingTransfers_.size();
				continue;
			}
			if (status != VK_SUCCESS) {
				markLost();
				return unexpectedError(makeError(nativeFailureCode(status),
												 ErrorSite::ResourceFlushUploads, InvalidWindowId,
												 0, static_cast<uint32_t>(status)));
			}
			storage_->noteCompleted(CompletionProofAuthority::observe(pending.receipt));
			pending.report.outcome = WorkReportOutcome::Completed;
			pending.report.stage = WorkReportStage::Completion;
			pending.reports.publish(pending.report);
			pending.reports.reset();
			vkDestroyFence(context_.device, pending.fence, nullptr);
			pendingTransfers_.erase(pendingTransfers_.begin() + static_cast<std::ptrdiff_t>(index));
			transferProgressCursor_ =
				pendingTransfers_.empty() ? 0 : index % pendingTransfers_.size();
			++report.deliveredCompletions;
		}
		for (uint32_t admitted = 0;
			 admitted < budget.maximumCompletions && storage_->queuedUploadCount() != 0;
			 ++admitted) {
			// Every native completion record and fence is owned before submission can escape.
			auto reporting = workReports_.reserve();
			if (!reporting)
				return unexpectedError(reporting.error());
			pendingTransfers_.reserve(pendingTransfers_.size() + 1);
			auto preparation = storage_->prepareUpload();
			if (!preparation)
				return unexpectedError(preparation.error());
			if (!*preparation)
				break;
			auto prepared = std::move(**preparation);
			const auto receipt = prepared.submission();
			WorkReport work{.receipt = receipt,
							.graphicsDomainIdentity = snapshot_.domainIdentity,
							.deviceEpoch = snapshot_.deviceEpoch,
							.attemptIdentity = reporting->attemptIdentity(),
							.window = receipt.window,
							.scope = receipt.scope,
							.operation = WorkOperation::Transfer};
			VkFence completion = VK_NULL_HANDLE;
			VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
			const VkResult created =
				vkCreateFence(context_.device, &fenceInfo, nullptr, &completion);
			if (created != VK_SUCCESS) {
				work.outcome = WorkReportOutcome::RejectedNoWork;
				work.error = makeError(nativeFailureCode(created), ErrorSite::ResourceFlushUploads,
									   InvalidWindowId, 0, static_cast<uint32_t>(created));
				reporting->publish(work);
				const auto aborted = storage_->abortUpload(std::move(prepared));
				if (created == VK_ERROR_DEVICE_LOST)
					markLost();
				if (!aborted)
					return unexpectedError(aborted.error());
				return unexpectedError(makeError(nativeFailureCode(created),
												 ErrorSite::ResourceFlushUploads, InvalidWindowId,
												 0, static_cast<uint32_t>(created)));
			}
			const VkCommandBuffer command = prepared.payload()->commandBuffer();
			VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
			submitInfo.commandBufferCount = 1;
			submitInfo.pCommandBuffers = &command;
			const VkResult submitted =
				vkQueueSubmit(context_.graphicsQ, 1, &submitInfo, completion);
			work.outcome = submitted == VK_SUCCESS ? WorkReportOutcome::Accepted
												   : WorkReportOutcome::Quarantined;
			if (submitted != VK_SUCCESS)
				work.error =
					makeError(nativeFailureCode(submitted), ErrorSite::ResourceFlushUploads,
							  InvalidWindowId, 0, static_cast<uint32_t>(submitted));
			reporting->publish(work);
			// Capacity was reserved before native acceptance; no allocation follows a queue call.
			pendingTransfers_.emplace_back(
				PendingTransferCompletion{receipt, completion, std::move(*reporting), work});
			if (submitted != VK_SUCCESS) {
				storage_->quarantineUpload(std::move(prepared));
				markLost();
				return unexpectedError(makeError(nativeFailureCode(submitted),
												 ErrorSite::ResourceFlushUploads, InvalidWindowId,
												 0, static_cast<uint32_t>(submitted)));
			}
			const auto committed = storage_->commitUpload(std::move(prepared), receipt);
			if (!committed) {
				markLost();
				return unexpectedError(committed.error());
			}
		}
		const auto observations = progressReadbacks(
			{.maximumCompletions = budget.maximumCompletions - report.deliveredCompletions});
		if (!observations)
			return unexpectedError(observations.error());
		report.deliveredCompletions += observations->deliveredCompletions;
		report.remaining =
			storage_->hasPendingUploads() || !pendingTransfers_.empty() || observations->remaining;
		return report;
	} catch (...) {
		return unexpectedError(detail::currentExceptionError(ErrorSite::ResourceFlushUploads));
	}
}
Status VulkanRendererService::drainTransfers() noexcept {
	adoptPendingNativeLoss();
	if (!storage_)
		return {};
	while (storage_->hasPendingUploads() || !pendingTransfers_.empty()) {
		auto progressed = progressTransfers({.maximumCompletions = 32});
		if (!progressed)
			return unexpectedError(progressed.error());
		if (!pendingTransfers_.empty()) {
			const VkFence completion = pendingTransfers_.front().fence;
			const VkResult waited =
				vkWaitForFences(context_.device, 1, &completion, VK_TRUE, UINT64_MAX);
			if (waited != VK_SUCCESS) {
				markLost();
				return unexpectedError(makeError(nativeFailureCode(waited),
												 ErrorSite::ResourceFlushUploads, InvalidWindowId,
												 0, static_cast<uint32_t>(waited)));
			}
		}
	}
	return {};
}
} // namespace FlowUi::detail::renderer
