#include "FlowUi/Private/ErrorReporting.hpp"
#include "FlowUi/Private/renderer/RendererCompletionProof.hpp"
#include "FlowUi/Private/renderer/RendererConfigurationValidation.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/VulkanRendererService.hpp"
#include <algorithm>
#include <utility>
#if FLOW_UI_DEV_MODE
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#endif
#if FLOW_UI_AGENTIC_WORKFLOW
#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/VulkanAgenticFrameCapture.hpp"
#endif

namespace FlowUi::detail::renderer {
namespace {
[[nodiscard]] constexpr VkExtent2D nativeExtent(PixelExtent extent) noexcept {
	return {extent.width, extent.height};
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
			ErrorSite::AppCreateWindow, windowId, [this]() noexcept { markLost(); });
		std::uint32_t formatCount = 0;
		requireNativeCompletion(vkGetPhysicalDeviceSurfaceFormatsKHR(context_.phys, window.surface,
																	 &formatCount, nullptr),
								ErrorSite::AppCreateWindow, windowId,
								[this]() noexcept { markLost(); });
		std::uint32_t modeCount = 0;
		requireNativeCompletion(vkGetPhysicalDeviceSurfacePresentModesKHR(
									context_.phys, window.surface, &modeCount, nullptr),
								ErrorSite::AppCreateWindow, windowId,
								[this]() noexcept { markLost(); });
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
#if FLOW_UI_DEV_MODE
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
				vkWaitForFences(context_.device, 1, &frame.imageAcquired, VK_TRUE, UINT64_MAX),
				ErrorSite::AppAcquireFrame, windowId, [this]() noexcept { markLost(); });
			frame.acquisitionPending = false;
		}
		if (frame.submissionPending) {
			requireNativeCompletion(
				vkWaitForFences(context_.device, 1, &frame.inFlight, VK_TRUE, UINT64_MAX),
				ErrorSite::AppSubmitFrame, windowId, [this]() noexcept { markLost(); });
			frame.submissionPending = false;
		}
#if FLOW_UI_DEV_MODE
		if (timing && monitoring_ && timing != &monitoring_->gpuTiming())
			return unexpectedError(
				makeError(ErrorCode::RendererGenerationStale, ErrorSite::AppSubmitFrame, windowId));
		if (gpuTiming_)
			gpuTiming_->resolveCompleted(context_, frame.gpuTiming);
#endif
		adoptPendingNativeLoss();
		if (snapshot_.state == RendererDomainState::Lost)
			return unexpectedError(
				makeError(ErrorCode::VulkanDeviceLost, ErrorSite::AppSubmitFrame, windowId));
		if (storage_ && frame.storageSubmission) {
			storage_->noteCompleted(CompletionProofAuthority::observe(frame.storageSubmission));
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

Status VulkanRendererService::collectRetiredTargets(WindowState& window, WindowId windowId) noexcept
	try {
	if (window.registered) {
		if (const auto domain = validateWindowDomain(window); !domain)
			return domain;
	}
	adoptPendingNativeLoss();
	const bool terminalRelease = snapshot_.state == RendererDomainState::Lost ||
								 snapshot_.state == RendererDomainState::Draining;
	for (auto& generation : window.retiredSwapchains) {
		requireNativeRetirement(generation.waitForPresentCompletion(context_), terminalRelease,
								ErrorSite::VulkanSwapchainPresent, windowId,
								[this]() noexcept { markLost(); });
		generation.destroy(context_);
	}
	window.retiredSwapchains.clear();
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppRecreateWindow));
}

Status VulkanRendererService::releaseWindow(WindowState& window, WindowId windowId,
											storage::SubmissionSerial lastUse) noexcept try {
	if (window.pendingOutputs != 0 || window.pendingPreparations != 0 ||
		window.acquisitionCapability != nullptr)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppDestroyWindow, windowId));
	adoptPendingNativeLoss();
	const bool terminalRelease = snapshot_.state == RendererDomainState::Lost ||
								 snapshot_.state == RendererDomainState::Draining;
	// Acquisition is a host WSI operation too: device idle does not observe this fence.
	// Keep this separate from submission receipts and never publish GPU completion here.
	for (auto& frame : window.frames.frames) {
		if (!frame.acquisitionPending || frame.imageAcquired == VK_NULL_HANDLE)
			continue;
		const VkResult acquired =
			vkWaitForFences(context_.device, 1, &frame.imageAcquired, VK_TRUE, UINT64_MAX);
		requireNativeRetirement(acquired, terminalRelease, ErrorSite::AppAcquireFrame, windowId,
								[this]() noexcept { markLost(); });
		if (acquired == VK_SUCCESS)
			frame.acquisitionPending = false;
	}
	if (const auto retired = collectRetiredTargets(window, windowId); !retired)
		return retired;
	requireNativeRetirement(window.swapchain.waitForPresentCompletion(context_), terminalRelease,
							ErrorSite::VulkanSwapchainPresent, windowId,
							[this]() noexcept { markLost(); });
#if FLOW_UI_AGENTIC_WORKFLOW
	if (snapshot_.state == RendererDomainState::Lost)
		devSystems::agentic::frame_capture::discard_device(context_);
	else
		devSystems::agentic::frame_capture::release_window(context_, windowId);
#endif
	if (storage_)
		window.renderer.destroy(context_, *storage_, lastUse);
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
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppDestroyWindow));
}

Result<bool> VulkanRendererService::requestTargetConfiguration(
	WindowState& window, WindowId windowId, const WindowConfig& nativeConfig,
	const RendererConfig& rendererConfig, PixelExtent extent, storage::SubmissionSerial lastUse
#if FLOW_UI_DEV_MODE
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
#if FLOW_UI_DEV_MODE
										 ,
										 timing
#endif
		);
		!drained)
		return unexpectedError(drained.error());
	if (context_.wsiRetirementMode == WsiRetirementMode::PresentWait)
		requireNativeCompletion(window.swapchain.waitForPresentCompletion(context_),
								ErrorSite::VulkanSwapchainPresent, windowId,
								[this]() noexcept { markLost(); });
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
