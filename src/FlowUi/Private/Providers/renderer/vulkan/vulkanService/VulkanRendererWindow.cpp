#include "FlowUi/Private/Core/Service/errorManagement/ErrorReporting.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererCompletionProof.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererConfigurationValidation.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTeardownAuthority.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.hpp"
#include "VulkanCpuTiming.hpp"
#include <algorithm>
#include <utility>
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanAgenticFrameCapture.hpp"
#endif

namespace FlowUi::detail::renderer {
namespace {
[[nodiscard]] constexpr VkExtent2D nativeExtent(PixelExtent extent) noexcept {
	return {extent.width, extent.height};
}
[[nodiscard]] bool
hasNativeWindowOwnership(const VulkanRendererService::WindowState& window) noexcept {
	return window.surface != VK_NULL_HANDLE || window.registered ||
		   window.graphicsDomainIdentity != 0 || window.deviceEpoch != 0 ||
		   !window.frames.frames.empty() || !window.retiredSwapchains.empty() ||
		   window.swapchain.swapchain.swapchain != VK_NULL_HANDLE ||
		   window.pendingPreparations != 0 || window.pendingOutputs != 0 ||
		   window.acquisitionCapability != nullptr;
}
template <typename OnLoss>
void requireNativeCompletion(VkResult result, ErrorSite site, WindowId windowId, OnLoss&& onLoss) {
	if (result == VK_ERROR_DEVICE_LOST)
		onLoss();
	if (result != VK_SUCCESS)
		throw FlowUiException(makeError(result == VK_ERROR_DEVICE_LOST
											? ErrorCode::VulkanDeviceLost
											: ErrorCode::VulkanNativeCallFailed,
										site, windowId, 0, static_cast<std::uint32_t>(result)));
}
template <typename OnLoss>
void requireNativeRetirement(VkResult result, bool terminalRelease, ErrorSite site,
							 WindowId windowId, OnLoss&& onLoss) {
	// Logical loss does not retire host WSI operations. Always attempt their exact wait.
	// A real VK_ERROR_DEVICE_LOST permits native lifetime cleanup, but supplies no
	// successful storage completion proof (Vulkan's Lost Device lifetime rules).
	if (terminalRelease && result == VK_ERROR_DEVICE_LOST) {
		onLoss();
		return;
	}
	requireNativeCompletion(result, site, windowId, std::forward<OnLoss>(onLoss));
}
} // namespace

Status VulkanRendererService::validateWindowDomain(const WindowState& window) noexcept {
	adoptPendingNativeLoss();
	if (!window.registered || window.windowId == InvalidWindowId ||
		window.graphicsDomainIdentity != resourceOps_.domainIdentity() ||
		window.deviceEpoch != snapshot_.deviceEpoch)
		return unexpectedError(makeError(ErrorCode::RendererGenerationStale,
										 ErrorSite::AppAccessWindow, window.windowId));
	return {};
}

Status VulkanRendererService::createWindow(
	WindowState& window, WindowId windowId, const WindowConfig& nativeConfig,
	const RendererConfig& rendererConfig, const UiConfig& uiConfig, const ResourceConfig& resources,
	PixelExtent extent, std::uint64_t instanceBytes, std::uint32_t descriptorCapacity,
	bool allowGrowth) noexcept {
	if (const auto valid = validateRendererConfiguration(rendererConfig); !valid)
		return valid;
	if (!storage_ || snapshot_.state != RendererDomainState::Ready ||
		window.surface == VK_NULL_HANDLE)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::AppCreateWindow, windowId));
	if (window.targetGeneration == UINT64_MAX)
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::AppCreateWindow, windowId));
	if (window.registered || !window.frames.frames.empty() ||
		window.swapchain.swapchain.swapchain != VK_NULL_HANDLE)
		return unexpectedError(
			makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::AppCreateWindow, windowId));
	if (const auto owned = registerOwnedWindow(window); !owned)
		return owned;
	window.windowId = windowId;
	auto lifecycle = workReports_.reserve(3);
	if (!lifecycle)
		return unexpectedError(lifecycle.error());
	window.lifecycleReports = std::move(*lifecycle);
	try {
		activeWindows_.reserve(activeWindows_.size() + 1);
		if (!context_.supportsPresentation(window.surface))
			throw FlowUiException(makeError(ErrorCode::WindowPresentationUnsupported,
											ErrorSite::AppCreateWindow, windowId));
		VkSurfaceCapabilitiesKHR capabilities{};
		requireNativeCompletion(
			vkGetPhysicalDeviceSurfaceCapabilitiesKHR(context_.phys, window.surface, &capabilities),
			ErrorSite::AppCreateWindow, windowId, [this]() noexcept {
				context_.observeNativeResult(VK_ERROR_DEVICE_LOST, ErrorSite::AppCreateWindow);
				markLost();
			});
		std::uint32_t formatCount = 0;
		requireNativeCompletion(vkGetPhysicalDeviceSurfaceFormatsKHR(context_.phys, window.surface,
																	 &formatCount, nullptr),
								ErrorSite::AppCreateWindow, windowId, [this]() noexcept {
									context_.observeNativeResult(VK_ERROR_DEVICE_LOST,
																 ErrorSite::AppCreateWindow);
									markLost();
								});
		std::uint32_t modeCount = 0;
		requireNativeCompletion(vkGetPhysicalDeviceSurfacePresentModesKHR(
									context_.phys, window.surface, &modeCount, nullptr),
								ErrorSite::AppCreateWindow, windowId, [this]() noexcept {
									context_.observeNativeResult(VK_ERROR_DEVICE_LOST,
																 ErrorSite::AppCreateWindow);
									markLost();
								});
		if (formatCount == 0 || modeCount == 0)
			throw FlowUiException(makeError(ErrorCode::WindowPresentationUnsupported,
											ErrorSite::AppCreateWindow, windowId));
		window.swapchain.create(nativeConfig, rendererConfig, context_, window.surface,
								nativeExtent(extent));
		window.frames.create(rendererConfig.framesInFlight, context_);
		window.renderer.init(rendererConfig, uiConfig, context_, window.swapchain.swapchain.format,
							 *storage_, windowId, sharedUiResources_, instanceBytes,
							 descriptorCapacity, allowGrowth, resources);
		window.windowId = windowId;
		window.graphicsDomainIdentity = resourceOps_.domainIdentity();
		window.deviceEpoch = snapshot_.deviceEpoch;
		window.registered = true;
		window.requestedExtent = extent;
		++window.targetGeneration;
		window.swapchain.targetGeneration = window.targetGeneration;
		window.referencesReleased = false;
		window.terminalRetired = false;
		window.requiresTargetReplacement = false;
		activeWindows_.emplace_back(&window);
		window.lifecycleReports.publish(
			RuntimeEvent{.graphicsDomainIdentity = snapshot_.domainIdentity,
						 .deviceEpoch = snapshot_.deviceEpoch,
						 .targetGeneration = window.targetGeneration,
						 .window = windowId,
						 .targetState = TargetAvailability::Ready,
						 .kind = RuntimeEventKind::WindowState});
		return {};
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::AppCreateWindow);
		const auto rollback = releaseWindow(window, windowId, 0);
		if (!rollback)
			reportErrorEvent(
				ErrorEventView{.error = rollback.error(), .kind = ErrorEventKind::Reported});
		return unexpectedError(error);
	}
}

Status VulkanRendererService::drainWindow(WindowState& window, WindowId windowId
#if FLOWUI_CONFIG_DEV_MODE
										  ,
										  devSystems::DevGpuTiming* timing
#endif
										  ) noexcept try {
	if (window.registered) {
		if (const auto domain = validateWindowDomain(window); !domain)
			return domain;
		if (window.windowId != windowId)
			return unexpectedError(makeError(ErrorCode::RendererGenerationStale,
											 ErrorSite::AppAcquireFrame, windowId));
	}
	for (auto& frame : window.frames.frames) {
		if (frame.acquisitionPending) {
			requireNativeCompletion(
				FLOWUI_VULKAN_WAIT(timingRecorder_, windowId, "flowui.wait.drain_acquire_fence",
					vkWaitForFences(context_.device, 1, &frame.imageAcquired, VK_TRUE, UINT64_MAX)),
				ErrorSite::AppAcquireFrame, windowId, [this]() noexcept {
					context_.observeNativeResult(VK_ERROR_DEVICE_LOST, ErrorSite::AppAcquireFrame);
					markLost();
				});
			frame.acquisitionPending = false;
		}
		if (frame.submissionPending) {
			requireNativeCompletion(
				FLOWUI_VULKAN_WAIT(timingRecorder_, windowId, "flowui.wait.drain_frame_fence",
					vkWaitForFences(context_.device, 1, &frame.inFlight, VK_TRUE, UINT64_MAX)),
				ErrorSite::AppSubmitFrame, windowId, [this]() noexcept {
					context_.observeNativeResult(VK_ERROR_DEVICE_LOST, ErrorSite::AppSubmitFrame);
					markLost();
				});
			frame.submissionPending = false;
		}
#if FLOWUI_CONFIG_DEV_MODE
		if (timing && monitoring_ && timing != &monitoring_->gpuTiming())
			return unexpectedError(
				makeError(ErrorCode::RendererGenerationStale, ErrorSite::AppSubmitFrame, windowId));
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		if (gpuTiming_) {
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder_, devSystems::TimingCategory::DevTool,
				devSystems::TimingZoneRole::DevToolWork, "flowui.dev.resolve_gpu_timing");
			gpuTiming_->resolveCompleted(context_, frame.gpuTiming);
		}
#endif
#endif
		adoptPendingNativeLoss();
		if (snapshot_.state == RendererDomainState::Lost)
			return unexpectedError(
				makeError(ErrorCode::VulkanDeviceLost, ErrorSite::AppSubmitFrame, windowId));
		if (storage_ && frame.storageSubmission) {
			storage_->noteCompleted(CompletionProofAuthority::observe(frame.storageSubmission));
			context_.nativeViewportUses.complete(frame.storageSubmission);
			frame.workReport.outcome = WorkReportOutcome::Completed;
			frame.workReport.stage = WorkReportStage::Completion;
			frame.workReports.publish(frame.workReport);
			frame.workReports.reset();
			frame.storageSubmission = {};
		}
	}
	return {};
} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::AppSubmitFrame);
	if (error.code == ErrorCode::VulkanDeviceLost)
		markLost();
	return unexpectedError(error);
}

VkResult VulkanRendererService::waitForTargetPresentation(SwapchainGeneration& generation,
														  [[maybe_unused]] WindowId window) noexcept {
	return generation.waitForPresentCompletion(context_
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
												, timingRecorder_, window
#endif
	);
}

Status VulkanRendererService::collectRetiredTargets(WindowState& window, WindowId windowId) noexcept
	try {
	if (terminalPreparing_)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppDestroyWindow, windowId));
	if (window.registered) {
		if (const auto domain = validateWindowDomain(window); !domain)
			return domain;
	}
	adoptPendingNativeLoss();
	const bool terminalRelease = snapshot_.state == RendererDomainState::Lost ||
								 snapshot_.state == RendererDomainState::Draining;
	for (auto& generation : window.retiredSwapchains) {
		requireNativeRetirement(waitForTargetPresentation(generation, windowId), terminalRelease,
								ErrorSite::VulkanSwapchainPresent, windowId, [this]() noexcept {
									context_.observeNativeResult(VK_ERROR_DEVICE_LOST,
																 ErrorSite::VulkanSwapchainPresent);
									markLost();
								});
		generation.destroy(context_);
	}
	window.retiredSwapchains.clear();
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppRecreateWindow));
}

Status VulkanRendererService::retireWindow(WindowState& window, WindowId windowId,
										   bool terminalRelease) noexcept try {
	if (window.pendingOutputs != 0 || window.pendingPreparations != 0 ||
		window.acquisitionCapability != nullptr)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppDestroyWindow, windowId));
	adoptPendingNativeLoss();
	terminalSnapshot_.failingWindow = windowId;
	terminalSnapshot_.failingGeneration = window.targetGeneration;
	terminalSnapshot_.stage = TerminalReleaseStage::Acquisition;
	// Acquisition is a host WSI operation too: device idle does not observe this fence.
	// Keep this separate from submission receipts and never publish GPU completion here.
	for (auto& frame : window.frames.frames) {
		if (!frame.acquisitionPending)
			continue;
		if (frame.imageAcquired == VK_NULL_HANDLE)
			return unexpectedError(makeError(ErrorCode::InternalInvariantBroken,
											 ErrorSite::AppAcquireFrame, windowId));
		const VkResult acquired = FLOWUI_VULKAN_WAIT(timingRecorder_, windowId,
			"flowui.wait.retire_acquire_fence",
			vkWaitForFences(context_.device, 1, &frame.imageAcquired, VK_TRUE, UINT64_MAX));
		context_.observeNativeResult(acquired, ErrorSite::AppAcquireFrame);
		requireNativeRetirement(
			acquired, terminalRelease, ErrorSite::AppAcquireFrame, windowId, [this]() noexcept {
				context_.observeNativeResult(VK_ERROR_DEVICE_LOST, ErrorSite::AppAcquireFrame);
				markLost();
			});
		frame.acquisitionPending = false;
	}
	consumeAcquisition(window);
	terminalSnapshot_.stage = TerminalReleaseStage::Presentation;
	for (auto& generation : window.retiredSwapchains) {
		terminalSnapshot_.failingGeneration = generation.targetGeneration;
		requireNativeRetirement(waitForTargetPresentation(generation, windowId), terminalRelease,
								ErrorSite::VulkanSwapchainPresent, windowId, [this]() noexcept {
									context_.observeNativeResult(VK_ERROR_DEVICE_LOST,
																 ErrorSite::VulkanSwapchainPresent);
									markLost();
								});
	}
	terminalSnapshot_.failingGeneration = window.targetGeneration;
	requireNativeRetirement(waitForTargetPresentation(window.swapchain, windowId), terminalRelease,
							ErrorSite::VulkanSwapchainPresent, windowId, [this]() noexcept {
								context_.observeNativeResult(VK_ERROR_DEVICE_LOST,
															 ErrorSite::VulkanSwapchainPresent);
								markLost();
							});
	window.terminalRetired = true;
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppDestroyWindow));
}

Status VulkanRendererService::releaseWindowReferences(WindowState& window, WindowId windowId,
													  storage::SubmissionSerial lastUse) noexcept
	try {
	if (ownerThread_ != std::this_thread::get_id())
		return unexpectedError(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppDestroyWindow, windowId));
	if (std::find(ownedWindows_.begin(), ownedWindows_.end(), &window) == ownedWindows_.end()) {
		if (hasNativeWindowOwnership(window))
			return unexpectedError(makeError(ErrorCode::RendererGenerationStale,
											 ErrorSite::AppDestroyWindow, windowId));
		window.referencesReleased = true;
		window.terminalRetired = true;
		return {};
	}
	if (window.registered && (window.graphicsDomainIdentity != resourceOps_.domainIdentity() ||
							  window.deviceEpoch != resourceOps_.deviceEpoch()))
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::AppDestroyWindow, windowId));
	if (window.referencesReleased)
		return {};
	if (window.pendingOutputs || window.pendingPreparations || window.acquisitionCapability)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppDestroyWindow, windowId));
	const bool certified = TerminalReleaseAuthority::disposing(terminalState_);
	if ((terminalPreparing_ && !certified) || (certified && !window.terminalRetired))
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppDestroyWindow, windowId));
	if (!certified)
		for (const auto& frame : window.frames.frames)
			if (frame.submissionPending || frame.storageSubmission)
				return unexpectedError(makeError(ErrorCode::FramePhaseViolation,
												 ErrorSite::AppDestroyWindow, windowId));
	if (storage_)
		window.renderer.destroy(context_, *storage_, lastUse);
	window.referencesReleased = true;
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppDestroyWindow));
}

Status VulkanRendererService::releaseWindow(WindowState& window, WindowId windowId,
											storage::SubmissionSerial lastUse) noexcept try {
	if (ownerThread_ != std::this_thread::get_id())
		return unexpectedError(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppDestroyWindow, windowId));
	if (std::find(ownedWindows_.begin(), ownedWindows_.end(), &window) == ownedWindows_.end()) {
		if (hasNativeWindowOwnership(window))
			return unexpectedError(makeError(ErrorCode::RendererGenerationStale,
											 ErrorSite::AppDestroyWindow, windowId));
		return {};
	}
	if (ownedWindowRevision_ == UINT64_MAX)
		return unexpectedError(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppDestroyWindow, windowId));
	if (window.registered && (window.graphicsDomainIdentity != resourceOps_.domainIdentity() ||
							  window.deviceEpoch != resourceOps_.deviceEpoch()))
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::AppDestroyWindow, windowId));
	const bool certified = TerminalReleaseAuthority::disposing(terminalState_);
	if (certified) {
		if (!window.terminalRetired || !window.referencesReleased || !terminalChildrenReleased_)
			return unexpectedError(
				makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppDestroyWindow, windowId));
	} else {
		if (terminalPreparing_)
			return unexpectedError(
				makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppDestroyWindow, windowId));
		if (const auto retired = retireWindow(window, windowId, false); !retired)
			return retired;
		if (const auto references = releaseWindowReferences(window, windowId, lastUse); !references)
			return references;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		devSystems::agentic::frame_capture::release_window(context_, windowId);
#endif
	}
	terminalSnapshot_.stage = TerminalReleaseStage::TargetRelease;
	for (auto& generation : window.retiredSwapchains)
		generation.destroy(context_);
	window.retiredSwapchains.clear();
	window.frames.destroy(context_);
	window.swapchain.destroy(context_);
	if (window.surface != VK_NULL_HANDLE && context_.instance != VK_NULL_HANDLE) {
		vkDestroySurfaceKHR(context_.instance, window.surface, nullptr);
		window.surface = VK_NULL_HANDLE;
	}
	if (window.registered) {
		window.lifecycleReports.publish(
			RuntimeEvent{.graphicsDomainIdentity = window.graphicsDomainIdentity,
						 .deviceEpoch = window.deviceEpoch,
						 .targetGeneration = window.targetGeneration,
						 .window = window.windowId,
						 .targetState = TargetAvailability::Unavailable,
						 .kind = RuntimeEventKind::WindowState});
		window.lifecycleReports.reset();
		std::erase(activeWindows_, &window);
		window.registered = false;
		window.windowId = InvalidWindowId;
		window.graphicsDomainIdentity = 0;
		window.deviceEpoch = 0;
	}
	if (std::find(ownedWindows_.begin(), ownedWindows_.end(), &window) != ownedWindows_.end()) {
		std::erase(ownedWindows_, &window);
		++ownedWindowRevision_;
		if (certified)
			return TerminalReleaseAuthority::advanceOwnedWindowRevision(terminalState_,
																		ownedWindowRevision_);
	}
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppDestroyWindow));
}

Result<bool> VulkanRendererService::requestTargetConfiguration(
	WindowState& window, WindowId windowId, const WindowConfig& nativeConfig,
	const RendererConfig& rendererConfig, PixelExtent extent, storage::SubmissionSerial lastUse
#if FLOWUI_CONFIG_DEV_MODE
	,
	devSystems::DevGpuTiming* timing
#endif
	) noexcept try {
	if (const auto valid = validateRendererConfiguration(rendererConfig); !valid)
		return unexpectedError(valid.error());
	if (const auto domain = validateWindowDomain(window); !domain)
		return unexpectedError(domain.error());
	if (window.windowId != windowId)
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::AppRecreateWindow, windowId));
	if (window.pendingOutputs != 0 || window.pendingPreparations != 0 ||
		window.acquisitionCapability != nullptr)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppRecreateWindow, windowId));
	if (window.targetGeneration == UINT64_MAX)
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::AppRecreateWindow, windowId));
	auto reporting = workReports_.reserve(1);
	if (!reporting)
		return unexpectedError(reporting.error());
	window.requestedExtent = extent;
	if (context_.device == VK_NULL_HANDLE || window.surface == VK_NULL_HANDLE ||
		!extent.drawable()) {
		reporting->publish(RuntimeEvent{.graphicsDomainIdentity = snapshot_.domainIdentity,
										.deviceEpoch = snapshot_.deviceEpoch,
										.targetGeneration = window.targetGeneration,
										.window = windowId,
										.targetState = TargetAvailability::Unavailable,
										.kind = RuntimeEventKind::WindowState});
		return false;
	}
	if (const auto drained = drainWindow(window, windowId
#if FLOWUI_CONFIG_DEV_MODE
										 ,
										 timing
#endif
		);
		!drained)
		return unexpectedError(drained.error());
	if (context_.wsiRetirementMode == WsiRetirementMode::PresentWait)
		requireNativeCompletion(waitForTargetPresentation(window.swapchain, windowId),
								ErrorSite::VulkanSwapchainPresent, windowId, [this]() noexcept {
									context_.observeNativeResult(VK_ERROR_DEVICE_LOST,
																 ErrorSite::VulkanSwapchainPresent);
									markLost();
								});
	SwapchainGeneration replacement;
	try {
		replacement.create(nativeConfig, rendererConfig, context_, window.surface,
						   nativeExtent(extent), window.swapchain.swapchain.swapchain);
		window.retiredSwapchains.reserve(window.retiredSwapchains.size() + 1u);
		window.renderer.onSwapchainFormatChanged(context_, replacement.swapchain.format, lastUse);
	} catch (...) {
		replacement.destroy(context_);
		throw;
	}
	window.retiredSwapchains.emplace_back(std::move(window.swapchain));
	window.swapchain = std::move(replacement);
	++window.targetGeneration;
	window.swapchain.targetGeneration = window.targetGeneration;
	window.requiresTargetReplacement = false;
	reporting->publish(RuntimeEvent{.graphicsDomainIdentity = snapshot_.domainIdentity,
									.deviceEpoch = snapshot_.deviceEpoch,
									.targetGeneration = window.targetGeneration,
									.window = windowId,
									.targetState = TargetAvailability::Ready,
									.kind = RuntimeEventKind::WindowState});
	if (const auto collected = collectRetiredTargets(window, windowId); !collected)
		return unexpectedError(collected.error());
	return true;
} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::AppRecreateWindow);
	if (error.code == ErrorCode::VulkanDeviceLost)
		markLost();
	return unexpectedError(error);
}
} // namespace FlowUi::detail::renderer
