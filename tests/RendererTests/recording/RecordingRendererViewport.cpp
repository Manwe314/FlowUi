#include "FlowUi/Private/Core/managers/viewports/ViewportManagerAccess.hpp"
#include "RecordingRendererService.hpp"
#include "RecordingViewportController.hpp"

#include <algorithm>
#include <cmath>

namespace FlowUi::test::recording_resources {
namespace render = FlowUi::detail::render;

renderer::RendererViewportCapabilities RendererService::viewportCapabilities() const noexcept {
	const bool ready =
		snapshot_.state == renderer::RendererDomainState::Ready && storage_ != nullptr;
	return {.maximumExtent = ready ? PixelExtent{16384, 16384} : PixelExtent{},
			.rectangles = ready,
			.sampledImages = ready,
			.positionedGlyphs = ready,
			.axisAlignedTransforms = ready,
			.rectangularClips = ready};
}
Status RendererService::validateViewport(const ViewPortCreateInfo& settings,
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
Status RendererService::prepareCommonViewport(WindowState& window, ViewPortManager& manager,
											  const storage::FrameToken& frame) noexcept try {
	if (snapshot_.state != renderer::RendererDomainState::Ready || !storage_ ||
		frame.window != window.windowId ||
		frame.domainIdentity != storage_->storageDomainIdentity())
		return unexpectedError(makeError(ErrorCode::RendererGenerationStale,
										 ErrorSite::ViewportPrepare, window.windowId));
	auto* registry = renderer::ViewportManagerAccess::registry(manager);
	if (!registry)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare));
	auto& controller = static_cast<RecordingViewportController&>(*registry);
	for (auto& [key, record] : controller.records)
		if (!record.state.native)
			controller.prepareEncoder(record, window.encoder);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
}
Status RendererService::encodeCommonViewport(ViewPortManager& manager,
											 const storage::FrameToken& frame) noexcept try {
	if (snapshot_.state != renderer::RendererDomainState::Ready)
		return unexpectedError(makeError(ErrorCode::RendererGenerationStale,
										 ErrorSite::ViewportPrepare, frame.window));
	if (const auto transferred = drainTransfers(); !transferred)
		return transferred;
	renderer::ViewportManagerAccess::encodeCommon(manager, frame);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
}
Status RendererService::recordViewport(ViewPortManager& manager,
									   const ViewportRecordingContext& context) noexcept try {
	if (snapshot_.state != renderer::RendererDomainState::Ready || context.service != this ||
		context.window == InvalidWindowId)
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportRecord));
	auto copied = context;
	renderer::ViewportManagerAccess::record(manager, context_, &copied, context.frameSlot
#if FLOW_UI_DEV_MODE
											,
											nullptr, nullptr
#endif
	);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportRecord));
}
void RendererService::cancelViewport(ViewPortManager& manager, uint64_t epoch) noexcept {
	auto* registry = renderer::ViewportManagerAccess::registry(manager);
	if (registry)
		cancelViewportTraces(registry->window, epoch);
	renderer::ViewportManagerAccess::cancel(manager, epoch);
}
Status RendererService::initializeViewportManager(ViewPortManager& manager,
												  storage::StorageBinding& binding, WindowId window,
												  uint32_t frames,
												  MissingVisualPolicy policy) noexcept try {
	renderer::ViewportManagerAccess::initialize(manager, binding, context_, window, frames, policy);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportManagerInitialize));
}
Status RendererService::beginViewportFrame(ViewPortManager& manager, uint32_t slot) noexcept try {
	renderer::ViewportManagerAccess::beginFrame(manager, context_, slot);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
}
Status RendererService::destroyViewportManager(ViewPortManager& manager) noexcept try {
	renderer::ViewportManagerAccess::destroy(manager, context_);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportDestroy));
}

Status RendererService::recordViewportTrace(const render::RenderPacket& packet, ViewportId viewport,
											uint64_t targetGeneration) noexcept try {
	auto trace = std::make_unique<CommandTrace>();
	trace->primitives.assign(packet.primitives.begin(), packet.primitives.end());
	trace->clipIntervals.assign(packet.clipIntervals.begin(), packet.clipIntervals.end());
	trace->resources.assign(packet.resources.begin(), packet.resources.end());
	trace->extent = packet.targetExtent;
	trace->window = packet.window;
	trace->targetGeneration = targetGeneration;
	trace->frameEpoch = packet.frameEpoch;
	trace->viewport = viewport;
	trace->offscreen = true;
	pendingViewportTraces_.reserve(pendingViewportTraces_.size() + 1);
	traces_.reserve(traces_.size() + pendingViewportTraces_.size() + 2);
	pendingViewportTraces_.emplace_back(std::move(trace));
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportRecord));
}
void RendererService::acceptViewportTraces(WindowId window, uint64_t epoch,
										   storage::SubmissionToken receipt) noexcept {
	for (auto& trace : pendingViewportTraces_) {
		if (!trace || trace->window != window || trace->frameEpoch != epoch)
			continue;
		trace->receipt = receipt;
		traces_.emplace_back(std::move(trace));
	}
	std::erase_if(pendingViewportTraces_, [](const auto& trace) { return !trace; });
}
void RendererService::cancelViewportTraces(WindowId window, uint64_t epoch) noexcept {
	std::erase_if(pendingViewportTraces_, [window, epoch](const auto& trace) {
		return trace && trace->window == window && trace->frameEpoch == epoch;
	});
}
static_assert(renderer::RendererViewportConcept<RendererService, storage::ActiveStorageSystem>);
} // namespace FlowUi::test::recording_resources

namespace FlowUi {
void ViewPortManager::recordFramePasses(detail::renderer::ActiveDeviceContext& context,
										detail::renderer::ActiveCommandBuffer commands,
										uint32_t frameSlot
#if FLOW_UI_DEV_MODE
										,
										devSystems::DevTimingRecorder*,
										devSystems::GpuTimingCommandContext*
#endif
) {
	if (!controller_ || !commands || !commands->service ||
		commands->window != controller_->window || commands->frameSlot != frameSlot ||
		context.domainIdentity == 0)
		throw FlowUiException(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportRecord));
	for (auto* record : controller_->recordOrder) {
		if (record->state.native || !record->commonPreparedValid ||
			record->commonPrepared.epoch != controller_->currentFrameEpoch)
			throw FlowUiException(
				makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
		const auto status = commands->service->recordViewportTrace(
			record->commonPrepared.packet, record->state.id, record->active.generation);
		if (!status)
			throw FlowUiException(status.error());
#if FLOW_UI_AGENTIC_WORKFLOW
		mark_agentic_recorded(record->state.id, frameSlot);
#endif
		const auto slot = frameSlot % record->active.images.size();
		auto& image = record->active.images[slot];
		image.pendingLayout = decltype(image.layout)::Sampled;
		image.pendingFrameEpoch = controller_->currentFrameEpoch;
	}
}
} // namespace FlowUi
