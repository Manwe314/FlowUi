#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.hpp"

#include "FlowUi/Private/Core/Service/managers/viewports/ViewportManagerAccess.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/ViewportStorageController.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp"

#include <cmath>

namespace FlowUi::detail::renderer {
Status VulkanRendererService::initializeViewportManager(ViewPortManager& viewports,
														storage::StorageBinding& binding,
														WindowId window, uint32_t frames,
														MissingVisualPolicy policy) noexcept try {
	ViewportManagerAccess::initialize(viewports, binding, context_, window, frames, policy);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	ViewportManagerAccess::registry(viewports)->bindTimingRecorder(timingRecorder_);
#endif
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportManagerInitialize));
}
Status VulkanRendererService::beginViewportFrame(ViewPortManager& viewports,
												 uint32_t frameSlot) noexcept try {
	ViewportManagerAccess::beginFrame(viewports, context_, frameSlot);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
}
Status VulkanRendererService::destroyViewportManager(ViewPortManager& viewports) noexcept try {
	if (context_.authoritativeDeviceLost()) {
		if (auto* registry = ViewportManagerAccess::registry(viewports))
			for (auto& [key, record] : registry->records)
				if (auto* producer = record.state.nativeBinding.get<VulkanViewportProducer>())
					producer->setReleaseReason(
						NativeViewportReleaseReason::DeviceLost);
	}
	ViewportManagerAccess::destroy(viewports, context_);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportDestroy));
}
RendererViewportCapabilities VulkanRendererService::viewportCapabilities() const noexcept {
	RendererViewportCapabilities capabilities{};
	if (snapshot_.state != RendererDomainState::Ready || !context_.phys || !context_.device)
		return capabilities;
	VkPhysicalDeviceProperties properties{};
	vkGetPhysicalDeviceProperties(context_.phys, &properties);
	capabilities.maximumExtent = {properties.limits.maxImageDimension2D,
								  properties.limits.maxImageDimension2D};
	capabilities.rectangles = capabilities.sampledImages = true;
	capabilities.positionedGlyphs = capabilities.axisAlignedTransforms =
		capabilities.rectangularClips = true;
	capabilities.nativeViewports = FLOWUI_CONFIG_VIEWPORT_INTEROP && snapshot_.storageAttached &&
		context_.nativeViewportAdmissionOpen && context_.dynamicRenderingEnabled &&
		!context_.authoritativeDeviceLost();
	return capabilities;
}
Status VulkanRendererService::validateViewport(const ViewPortCreateInfo& settings,
											   PixelExtent extent) const noexcept {
	const auto capabilities = viewportCapabilities();
	if (settings.preparationLimits.maximumPrimitives == 0 ||
		settings.preparationLimits.maximumPrimitives > 1048576 ||
		settings.preparationLimits.maximumResources == 0 ||
		settings.preparationLimits.maximumResources > 65536 || !extent.drawable() ||
		extent.width > capabilities.maximumExtent.width ||
		extent.height > capabilities.maximumExtent.height ||
		!std::isfinite(settings.logicalExtent.width) ||
		!std::isfinite(settings.logicalExtent.height) || settings.logicalExtent.width < 0 ||
		settings.logicalExtent.height < 0 ||
		((settings.logicalExtent.width == 0) != (settings.logicalExtent.height == 0)))
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	const auto& transform = settings.view.worldToLogical;
	if (!std::isfinite(transform.xx) || !std::isfinite(transform.xy) ||
		!std::isfinite(transform.yx) || !std::isfinite(transform.yy) ||
		!std::isfinite(transform.tx) || !std::isfinite(transform.ty) || transform.xy != 0 ||
		transform.yx != 0 || transform.xx < 0 || transform.yy < 0)
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	for (const auto channel : settings.clearColor)
		if (!std::isfinite(channel) || channel < 0 || channel > 1)
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	for (size_t channel = 0; channel < 3; ++channel)
		if (settings.clearColor[channel] > settings.clearColor[3])
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	return {};
}
Status VulkanRendererService::prepareCommonViewport(WindowState& window, ViewPortManager& viewports,
													const storage::FrameToken& frame) noexcept try {
	FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder_, devSystems::TimingCategory::RendererCpu,
		devSystems::TimingZoneRole::Work, "flowui.viewport.prepare_native_encoder");
	if (const auto valid = validateWindowDomain(window); !valid)
		return valid;
	if (snapshot_.state != RendererDomainState::Ready || !storage_ ||
		frame.window != window.windowId ||
		frame.domainIdentity != storage_->storageDomainIdentity())
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare));
	const auto admittedArena = storage_->frameArena(frame, storage::MemoryClass::FrameTransient);
	if (admittedArena.epoch != frame.epoch || admittedArena.allocateFunction == nullptr)
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportPrepare));
	const auto observations = [&] {
		FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder_, devSystems::TimingCategory::DevTool,
			devSystems::TimingZoneRole::DevToolWork, "flowui.dev.progress_independent_readbacks");
		return progressReadbacks({.maximumCompletions = 64});
	}();
	if (!observations)
		return unexpectedError(observations.error());
	if (auto* registry = ViewportManagerAccess::registry(viewports))
		for (auto* selected : registry->recordOrder)
			if (!selected->state.native &&
				selected->flags.has_flag(
					manager_storage::ViewportRecordFlag::referenced_this_frame))
				registry->prepareEncoder(*selected, window.renderer);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
}
Status VulkanRendererService::encodeCommonViewport(ViewPortManager& viewports,
												   const storage::FrameToken& frame) noexcept try {
	FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder_, devSystems::TimingCategory::RendererCpu,
		devSystems::TimingZoneRole::Work, "flowui.viewport.encode_common");
	if (snapshot_.state != RendererDomainState::Ready || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare));
	while (storage_->queuedUploadCount() != 0u) {
		const auto submitted = progressTransfers({.maximumCompletions = 32});
		if (!submitted)
			return unexpectedError(submitted.error());
	}
	ViewportManagerAccess::encodeCommon(viewports, frame);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
}

Status VulkanRendererService::recordViewport(ViewPortManager& viewports,
											 const ViewportRecordingContext& recording) noexcept
	try {
	if (snapshot_.state != RendererDomainState::Ready || !storage_ || !recording.commandBuffer)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportRecord));
	ViewportManagerAccess::record(viewports, context_, recording.commandBuffer, recording.frameSlot
#if FLOWUI_CONFIG_DEV_MODE
								  ,
								  recording.timing, recording.gpuTiming
#endif
	);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportRecord));
}
void VulkanRendererService::cancelViewport(ViewPortManager& viewports,
										   uint64_t frameEpoch) noexcept {
	ViewportManagerAccess::cancel(viewports, frameEpoch);
}
static_assert(RendererViewportConcept<VulkanRendererService, storage::ActiveStorageSystem>);
} // namespace FlowUi::detail::renderer
