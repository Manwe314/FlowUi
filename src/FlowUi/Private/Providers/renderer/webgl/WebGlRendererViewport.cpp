#include "FlowUi/Private/Core/Service/managers/viewports/ViewportManagerAccess.hpp"
#include "FlowUi/Private/Providers/renderer/webgl/WebGlRendererService.hpp"

#include <GLES3/gl3.h>
#include <algorithm>
#include <cmath>

namespace FlowUi::detail::webgl {

renderer::RendererViewportCapabilities RendererService::viewportCapabilities() const noexcept {
	if (snapshot_.state != renderer::RendererDomainState::Ready || !storage_)
		return {};
	GLint maximumTextureSize = 0;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maximumTextureSize);
	// A square four-channel target must also fit ResourceOps' 256 MiB backing limit.
	const auto limit = static_cast<uint32_t>(std::clamp(maximumTextureSize, 0, 8192));
	return {.maximumExtent = {limit, limit},
			.rectangles = true,
			.sampledImages = true,
			.positionedGlyphs = true,
			.axisAlignedTransforms = true,
			.rectangularClips = true};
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
		if (!std::isfinite(channel) || channel < 0 || channel > settings.clearColor[3] ||
			channel > 1)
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
	auto* controller = renderer::ViewportManagerAccess::registry(manager);
	if (!controller || controller->window != frame.window)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare));
	for (auto& [key, record] : controller->records)
		controller->prepareEncoder(record, window.encoder);
	return {};
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ViewportPrepare));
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
	return unexpectedError(currentExceptionError(ErrorSite::ViewportPrepare));
}

Status RendererService::recordViewport(ViewPortManager& manager,
									   const ViewportRecordingContext& context) noexcept try {
	if (snapshot_.state != renderer::RendererDomainState::Ready || context.service != this ||
		context.window == InvalidWindowId)
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportRecord));
	auto commands = context;
	renderer::ViewportManagerAccess::record(manager, context_, &commands, context.frameSlot);
	return {};
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ViewportRecord));
}

Status RendererService::drawViewport(const render::RenderPacket& packet,
									 const std::array<float, 4>& clearColor,
									 storage::ImageHandle destination) noexcept try {
	if (!storage_ || packet.domainIdentity != storage_->storageDomainIdentity())
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportRecord));
	const auto target = storage_->nativeImage(destination);
	if (!target.nativeImage || target.width != packet.targetExtent.width ||
		target.height != packet.targetExtent.height ||
		target.format != storage::PixelFormat::Rgba8Srgb)
		return unexpectedError(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportRecord));

	// The viewport packet can reference both UI color textures and array atlas publications.
	// All source owners were retained by trackUses during encodeCommon.
	std::size_t bindingCount = 0;
	for (const auto& resource : packet.resources) {
		if (!resource.texture || resource.texture.index == UINT32_MAX)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportRecord));
		bindingCount = std::max(bindingCount, std::size_t{resource.texture.index} + 1);
	}
	std::vector<storage::BindingHotRecord> bindings(bindingCount);
	for (const auto& resource : packet.resources) {
		const auto source = storage_->nativeTextureSource(resource.texture);
		if (!source)
			return unexpectedError(source.error());
		if (source->state != storage::ResourceState::Ready || source->pendingTransfers != 0 ||
			source->image == destination)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportRecord));
		auto& binding = bindings[resource.texture.index];
		binding = {.textureGeneration = resource.texture.generation,
				   .textureRevision = source->publicationRevision,
				   .state = source->state,
				   .format = source->viewDesc.format,
				   .nativeImageView = storage_->nativeImageView(source->imageView).nativeImageView,
				   .nativeSampler = storage_->nativeSampler(source->sampler).nativeSampler};
		if (!binding.nativeImageView || !binding.nativeSampler)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportRecord));
	}
	return canvas_.drawOffscreen(packet, bindings, clearColor, *target.nativeImage.resource);
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ViewportRecord));
}

void RendererService::cancelViewport(ViewPortManager& manager, uint64_t epoch) noexcept {
	renderer::ViewportManagerAccess::cancel(manager, epoch);
}

StepResult<true> RendererService::initializeViewportManager(ViewPortManager& manager,
															storage::StorageBinding& binding,
															WindowId window, uint32_t frames,
															MissingVisualPolicy policy) noexcept
	try {
	renderer::ViewportManagerAccess::initialize(manager, binding, context_, window, frames, policy);
	return RuntimeStep::Ready;
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ViewportManagerInitialize));
}

Status RendererService::beginViewportFrame(ViewPortManager& manager, uint32_t slot) noexcept try {
	renderer::ViewportManagerAccess::beginFrame(manager, context_, slot);
	return {};
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ViewportPrepare));
}

Status RendererService::destroyViewportManager(ViewPortManager& manager) noexcept try {
	renderer::ViewportManagerAccess::destroy(manager, context_);
	return {};
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ViewportDestroy));
}

static_assert(renderer::RendererViewportConcept<RendererService, storage::ActiveStorageSystem>);
} // namespace FlowUi::detail::webgl

namespace FlowUi {
void ViewPortManager::recordFramePasses(detail::renderer::ActiveDeviceContext& context,
										detail::renderer::ActiveCommandBuffer commands,
										uint32_t frameSlot) {
	if (!controller_ || !commands || !commands->service ||
		commands->window != controller_->window || commands->frameSlot != frameSlot ||
		context.domainIdentity != controller_->storage->graphicsDomainIdentity() ||
		context.deviceEpoch != controller_->storage->graphicsDeviceEpoch())
		throw FlowUiException(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::ViewportRecord));
	for (auto* record : controller_->recordOrder) {
		if (record->state.native || !record->commonPreparedValid ||
			record->commonPrepared.epoch != controller_->currentFrameEpoch ||
			record->commonPrepared.originatingFrameSlot != frameSlot ||
			frameSlot >= record->active.images.size())
			throw FlowUiException(
				makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
		auto& image = record->active.images[frameSlot];
		const auto& clearColor = record->productionInput ? record->productionInput->clearColor
														 : record->state.clearColor;
		if (auto status = commands->service->drawViewport(record->commonPrepared.packet, clearColor,
														  image.image);
			!status)
			throw FlowUiException(status.error());
		image.pendingLayout = decltype(image.layout)::Sampled;
		image.pendingFrameEpoch = controller_->currentFrameEpoch;
	}
}
} // namespace FlowUi
