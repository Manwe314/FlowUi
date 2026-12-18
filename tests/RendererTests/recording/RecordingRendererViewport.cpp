#include "FlowUi/Private/Core/Service/managers/viewports/ViewportManagerAccess.hpp"
#include "RecordingRendererService.hpp"
#include "RecordingViewportController.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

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
			.rectangularClips = ready,
			.nativeViewports = ready && renderer::nativeViewportExtensionEnabled<Manifest>};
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
#if defined(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
namespace {
struct CpuNativeViewportBinding {
	std::vector<std::byte> pendingPixels;
	cpu::NativeViewportCallback callback;
	storage::ImageHandle destination{};
	PixelExtent extent{};
	size_t rowStride = 0;
	uint64_t pendingEpoch = 0;
	bool recorded = false;
	explicit CpuNativeViewportBinding(cpu::NativeViewportCallback owned) noexcept
		: callback(std::move(owned)) {}
};
} // namespace

bool RecordingViewportController::nativeViewportsAvailable() const noexcept {
	return context_->nativeViewportService &&
		context_->nativeViewportService->viewportCapabilities().nativeViewports;
}
Result<cpu::NativeResources> RecordingViewportController::nativeResources() const noexcept {
	if (!nativeViewportsAvailable() || !storage ||
		context_->domainIdentity != storage->graphicsDomainIdentity() ||
		context_->deviceEpoch != storage->graphicsDeviceEpoch())
		return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportLookup));
	return cpu::NativeResources{context_->domainIdentity, context_->deviceEpoch};
}
bool CpuNativeViewportApi::nativeViewportsAvailable() const noexcept {
	return service_.viewportCapabilities().nativeViewports;
}
Result<cpu::NativeResources>
CpuNativeViewportApi::getNativeResources(const ViewPortManager& manager) const noexcept {
	const auto resources = cpu::getNativeResources(manager);
	if (!resources)
		return unexpectedError(resources.error());
	const auto domain = service_.runtimeSnapshot();
	if (domain.domainIdentity != resources->graphicsDomainIdentity ||
		domain.deviceEpoch != resources->deviceEpoch)
		return unexpectedError(makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportLookup));
	return resources;
}

void RecordingViewportController::prepareNativeInputs(detail::manager_storage::ViewportRecord& record,
	const storage::FrameToken& frame, const detail::manager_storage::FontFrameView&, ImageManager&) {
	auto* binding = record.state.nativeBinding.get<CpuNativeViewportBinding>();
	if (!binding || !nativeViewportsAvailable() || frame.frameSlot >= record.active.images.size() ||
		binding->pendingEpoch)
		throw FlowUiException(makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportPrepare));
	const auto& image = record.active.images[frame.frameSlot];
	const auto rowBytes = static_cast<size_t>(image.width) * 4;
	binding->rowStride = (rowBytes + 15) & ~size_t{15};
	binding->pendingPixels.assign(binding->rowStride * image.height, std::byte{0xa5});
	for (uint32_t row = 0; row < image.height; ++row)
		std::fill_n(binding->pendingPixels.data() + row * binding->rowStride, rowBytes, std::byte{0});
	binding->destination = image.image;
	binding->extent = {image.width, image.height};
	binding->pendingEpoch = frame.epoch;
}
void RecordingViewportController::recordNativePixels(detail::manager_storage::ViewportRecord& record) {
	auto* binding = record.state.nativeBinding.get<CpuNativeViewportBinding>();
	if (!binding || binding->pendingEpoch != currentFrameEpoch || binding->recorded)
		throw FlowUiException(makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
	cpu::NativeViewportContext context{binding->pendingPixels, binding->rowStride, binding->extent};
	const bool previouslyPreparing = std::exchange(preparing, true);
	const auto status = binding->callback(context);
	preparing = previouslyPreparing;
	if (!status)
		throw FlowUiException(status.error());
	binding->recorded = true;
}
void RecordingViewportController::commitViewportWork(uint64_t epoch) noexcept {
	for (auto& [key, record] : records) {
		auto* binding = record.state.nativeBinding.get<CpuNativeViewportBinding>();
		if (!binding || binding->pendingEpoch != epoch)
			continue;
		const auto target = storage->nativeImage(binding->destination);
		if (!binding->recorded || !context_->nativeViewportService ||
			!context_->nativeViewportService->resourceOps().publishViewportPixels(target.nativeImage,
				binding->pendingPixels, binding->rowStride, binding->extent))
			detail::terminateForFatalError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportPublish));
		binding->pendingEpoch = 0;
		binding->recorded = false;
	}
}
void RecordingViewportController::cancelViewportWork(uint64_t epoch) noexcept {
	for (auto& [key, record] : records) {
		auto* binding = record.state.nativeBinding.get<CpuNativeViewportBinding>();
		if (binding && binding->pendingEpoch == epoch) {
			binding->pendingEpoch = 0;
			binding->recorded = false;
		}
	}
}
static_assert(renderer::NativeViewportApiConcept<CpuNativeViewportApi, RendererService>);
#endif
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
#if FLOWUI_CONFIG_DEV_MODE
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
#if FLOWUI_CONFIG_DEV_MODE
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
		if (record->state.native) {
#if defined(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
			controller_->recordNativePixels(*record);
#else
			throw FlowUiException(makeError(ErrorCode::UnsupportedBuildFeature, ErrorSite::ViewportRecord));
#endif
		} else {
			if (!record->commonPreparedValid || record->commonPrepared.epoch != controller_->currentFrameEpoch)
				throw FlowUiException(makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
			const auto status = commands->service->recordViewportTrace(
				record->commonPrepared.packet, record->state.id, record->active.generation);
			if (!status)
				throw FlowUiException(status.error());
		}
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		mark_agentic_recorded(record->state.id, frameSlot);
#endif
		const auto slot = frameSlot % record->active.images.size();
		auto& image = record->active.images[slot];
		image.pendingLayout = decltype(image.layout)::Sampled;
		image.pendingFrameEpoch = controller_->currentFrameEpoch;
	}
}
} // namespace FlowUi

#if defined(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
namespace FlowUi::cpu {
Result<NativeResources> getNativeResources(const ViewPortManager& manager) noexcept {
	const auto* controller = detail::renderer::ViewportManagerAccess::registry(manager);
	if (!controller)
		return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportLookup));
	return controller->nativeResources();
}
Result<bool> createNativeViewport(ViewPortManager& manager, ResourceKey key,
	const NativeViewportUiSettings& settings, NativeViewportCallback callback) noexcept try {
	if (const auto resources = getNativeResources(manager); !resources)
		return unexpectedError(resources.error());
	if (!callback)
		return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
	const ViewPortCreateInfo info{.inputs = settings.inputs, .pixelExtent = settings.pixelExtent,
		.sizingPolicy = settings.sizingPolicy, .limitPolicy = settings.limitPolicy,
		.resizeHysteresisPixels = settings.resizeHysteresisPixels};
	const detail::renderer::ViewportOutputConfiguration output{
		.format = detail::storage::PixelFormat::Rgba8Unorm, .native = true,
		.maximumExtent = {16384, 16384}};
	return detail::renderer::ViewportManagerAccess::registerNative(manager, key, info, output,
		detail::renderer::NativeViewportBinding::take(
			std::make_unique<test::recording_resources::CpuNativeViewportBinding>(std::move(callback))));
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportCreate));
}
} // namespace FlowUi::cpu
#endif
