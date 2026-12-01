#include "FlowUi/Private/renderer/RendererViewportSelection.hpp"
#include "FlowUi/Private/resourceService/FontCatalogController.hpp"
#include "FlowUi/Private/storageSystem/ManagerStateAccess.hpp"
#include "FlowUi/Private/storageSystem/ResourceKeyNormalization.hpp"
#include "FlowUi/Private/storageSystem/StorageBinding.hpp"
#include "FlowUi/Public/managers/IconManager.hpp"
#include "FlowUi/Public/managers/ImageManager.hpp"
#if FLOW_UI_DEV_MODE
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#endif
#include <algorithm>
#include <cmath>
#include <string>
namespace FlowUi {
namespace manager_storage = detail::manager_storage;
namespace key_storage = detail::managerStorage;
namespace storage = detail::storage;
using detail::manager_storage::ViewportRecordFlag;
namespace {
template <typename Controller>
void commitNativeResources(Controller& controller, uint64_t epoch) noexcept {
	if constexpr (requires { controller.commitNativeAccesses(epoch); })
		controller.commitNativeAccesses(epoch);
}
template <typename Controller>
void cancelNativeResources(Controller& controller, uint64_t epoch) noexcept {
	if constexpr (requires { controller.cancelNativeAccesses(epoch); })
		controller.cancelNativeAccesses(epoch);
}
void synchronizeTargetFacade(detail::renderer::ActiveViewportController& controller,
							 manager_storage::ViewportRecord& record) noexcept {
	record.state.targetGeneration = record.active.generation;
	if (record.active.textures.empty() || record.active.images.empty()) {
		record.state.texture = {};
		record.state.width = record.state.height = 0;
		return;
	}
	const uint32_t slot = controller.currentFrameIndex % record.active.textures.size();
	record.state.texture = record.active.textures[slot];
	record.state.width = static_cast<int32_t>(record.active.images[slot].width);
	record.state.height = static_cast<int32_t>(record.active.images[slot].height);
}
} // namespace
namespace detail::renderer {
struct ViewportResourceResolver {
	storage::ActiveStorageSystem& storage;
	const storage::FrameToken& frame;
	const manager_storage::FontFrameView& fonts;
	ImageManager& images;
	IconManager* icons;
	CommonViewportCompiler& compiler;
	detail::renderer::ActiveViewportController& registry;
	manager_storage::ViewportRecord& owner;
	[[nodiscard]] Result<ViewportImageUse> resolveViewport(ViewportImageSource source) noexcept {
		if (source.window != frame.window || source.storageDomainIdentity != frame.domainIdentity ||
			!source.producer || source.producer.index >= registry.recordSlots.size())
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportConfigure));
		const auto* producer = registry.recordSlots[source.producer.index];
		if (!producer || producer->state.id != source.producer ||
			std::find(owner.state.inputs.begin(), owner.state.inputs.end(), source.producer) ==
				owner.state.inputs.end())
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
		return retainTexture(producer->facadeAddress->textureRef());
	}
	[[nodiscard]] Result<ViewportImageUse> resolveTexture(const TextureRef& reference) noexcept
		try {
		if ((reference.storageDomainIdentity != 0 &&
			 reference.storageDomainIdentity != frame.domainIdentity) ||
			(reference.handle && reference.storageDomainIdentity == 0))
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportConfigure));
		if (!reference.handle && !reference.sourceKey.empty()) {
			if (reference.sourceDomain == ResourceDomain::Viewport)
				return resolveImage(
					ResourceKey{.name = reference.sourceKey, .domain = ResourceDomain::Viewport},
					{}, false);
			if (reference.sourceDomain == ResourceDomain::Image)
				return resolveImage(
					ResourceKey{.name = reference.sourceKey, .domain = ResourceDomain::Image}, {},
					false);
		}
		const auto existing = registry.textureOwners.find(reference.handle.packed());
		if (existing != registry.textureOwners.end()) {
			const auto producer = registry.records.find(existing->second.key);
			if (producer == registry.records.end())
				return unexpectedError(
					makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportConfigure));
			return resolveViewport({frame.window, producer->second.state.id, frame.domainIdentity});
		}
		return retainTexture(reference);
	} catch (...) {
		return unexpectedError(currentExceptionError(ErrorSite::ViewportConfigure));
	}
	[[nodiscard]] Result<ViewportImageUse> retainTexture(const TextureRef& reference) noexcept try {
		if (!reference.handle)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportConfigure));
		const auto metadata = storage.textureMetadata(reference.handle);
		if (metadata.state == storage::ResourceState::Queued ||
			metadata.state == storage::ResourceState::Decoding ||
			metadata.state == storage::ResourceState::Uploading)
			return unexpectedError(makeError(ErrorCode::FrameNotReady, ErrorSite::ViewportPrepare));
		if (metadata.state != storage::ResourceState::Ready)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportConfigure));
		const std::array sampledUse{storage::useOf(reference.handle)};
		storage.trackUses(frame, sampledUse);
		return CommonViewportAccess::imageUse(reference, compiler.attemptIdentity());
	} catch (...) {
		return unexpectedError(currentExceptionError(ErrorSite::ViewportConfigure));
	}
	[[nodiscard]] Result<ViewportImageUse> resolveImage(ResourceKey key, PixelExtent extent,
														bool icon) noexcept try {
		if (!icon) {
			if (key.domain == ResourceDomain::Viewport) {
				const auto normalized = managerStorage::normalizeResourceKey(
					storage, key, ResourceDomain::Viewport,
					managerStorage::ResourceScope::WindowLocal, frame.window);
				if (normalized.window != frame.window)
					return unexpectedError(
						makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportConfigure));
				const auto producer = registry.records.find(std::string(key.name));
				if (producer == registry.records.end())
					return unexpectedError(
						makeError(ErrorCode::ViewportNotFound, ErrorSite::ViewportConfigure));
				return resolveViewport(
					{frame.window, producer->second.state.id, frame.domainIdentity});
			}
			const auto reference = images.getTexture(key);
			if (!reference)
				return unexpectedError(reference.error());
			if (!reference->handle)
				return unexpectedError(
					makeError(ErrorCode::ResourceNotFound, ErrorSite::ViewportConfigure));
			return resolveTexture(*reference);
		}
#if FLOWUI_INCLUDE_ICON_MANAGER
		if (!icons || !extent.drawable())
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
		auto reference = icons->textureRef(key);
		if (!reference)
			return unexpectedError(reference.error());
		Clay_RenderCommand command{};
		command.commandType = CLAY_RENDER_COMMAND_TYPE_IMAGE;
		command.boundingBox = {0, 0, static_cast<float>(extent.width),
							   static_cast<float>(extent.height)};
		command.renderData.image.imageData = &*reference;
		Clay_RenderCommandArray commands{.capacity = 1, .length = 1, .internalArray = &command};
		icons->prepareFrameTextures(commands, 1, 1);
		return resolveTexture(*reference);
#else
		return unexpectedError(
			makeError(ErrorCode::UnsupportedBuildFeature, ErrorSite::ViewportConfigure));
#endif
	} catch (...) {
		return unexpectedError(currentExceptionError(ErrorSite::ViewportConfigure));
	}
	[[nodiscard]] Result<ViewportFontUse> resolveFont(FontId face) noexcept {
		const auto* font = fonts.font(face);
		if (!font)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportConfigure));
		return CommonViewportAccess::fontUse(compiler.attemptIdentity(), font->metricsRevision,
											 face);
	}
	[[nodiscard]] Result<render::RenderPrimitive> resolveGlyph(const PositionedGlyph& positioned,
															   uint32_t color) noexcept {
		const auto* face = fonts.font(positioned.glyph.face);
		const auto* variant = face ? face->defaultVariant() : nullptr;
		if (!face || !variant || !fonts.managedGlyph(positioned.glyph) || face->atlasWidth == 0 ||
			face->atlasHeight == 0)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportConfigure));
		const auto& glyph = variant->glyphs[positioned.glyph.catalogueIndex];
		const float inverseWidth = 1.0f / static_cast<float>(face->atlasWidth);
		const float inverseHeight = 1.0f / static_cast<float>(face->atlasHeight);
		return render::RenderPrimitive{
			.uv = {(static_cast<float>(face->sourceAtlasX) + glyph.imageLeft) * inverseWidth,
				   (static_cast<float>(face->sourceAtlasY + face->sourceAtlasHeight) -
					glyph.imageTop) *
					   inverseHeight,
				   (static_cast<float>(face->sourceAtlasX) + glyph.imageRight) * inverseWidth,
				   (static_cast<float>(face->sourceAtlasY + face->sourceAtlasHeight) -
					glyph.imageBottom) *
					   inverseHeight},
			.colorRgba8 = color,
			.atlasLayer = face->atlasLayer,
			.distanceRange = variant->distanceRange > 0 ? variant->distanceRange : 2,
			.kind = render::PrimitiveKind::Glyph};
	}
	[[nodiscard]] Result<ViewportGlyphUse> resolveGlyphs(const PositionedGlyphRun& run) noexcept {
		for (const auto& glyph : run.glyphs) {
			const auto resolved = resolveGlyph(glyph, run.colorRgba8);
			if (!resolved)
				return unexpectedError(resolved.error());
		}
		return CommonViewportAccess::glyphUse(run, compiler.attemptIdentity());
	}
	[[nodiscard]] CommonViewportResolvers bindings() noexcept {
		return {
			.state = this,
			.atlasTexture = fonts.atlasTexture,
			.atlasLayerCount = std::max(1u, fonts.atlas.layersUsed),
			.image =
				[](void* state, ResourceKey key, PixelExtent extent, bool icon) noexcept {
					return static_cast<ViewportResourceResolver*>(state)->resolveImage(key, extent,
																					   icon);
				},
			.texture =
				[](void* state, const TextureRef& reference) noexcept {
					return static_cast<ViewportResourceResolver*>(state)->resolveTexture(reference);
				},
			.viewport =
				[](void* state, ViewportImageSource source) noexcept {
					return static_cast<ViewportResourceResolver*>(state)->resolveViewport(source);
				},
			.font =
				[](void* state, FontId face) noexcept {
					return static_cast<ViewportResourceResolver*>(state)->resolveFont(face);
				},
			.glyphs =
				[](void* state, const PositionedGlyphRun& run) noexcept {
					return static_cast<ViewportResourceResolver*>(state)->resolveGlyphs(run);
				},
			.glyph =
				[](void* state, const PositionedGlyph& glyph, uint32_t color) noexcept {
					return static_cast<ViewportResourceResolver*>(state)->resolveGlyph(glyph,
																					   color);
				}};
	}
};
} // namespace detail::renderer

std::span<const TextureHandle>
ViewPortManager::prepareCommonFrame(const detail::storage::FrameToken& frame,
									const detail::manager_storage::FontFrameView& fonts,
									ImageManager& images, IconManager* icons) {
	if (!controller_ || !storage_)
		throw FlowUiException(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare));
	if (controller_->preparing || !controller_->planningActive)
		throw FlowUiException(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
	struct PreparationGuard {
		bool& active;
		explicit PreparationGuard(bool& state) noexcept : active(state) { active = true; }
		~PreparationGuard() noexcept { active = false; }
	} guard(controller_->preparing);
	controller_->commonTextures.clear();
	controller_->currentFrameEpoch = frame.epoch;
	for (auto& production : controller_->productions)
		if (production.snapshot.state == ViewportProductionState::Pending &&
			production.plannedGeneration == controller_->planningGeneration)
			production.attemptEpoch = frame.epoch;
	controller_->commonTextures.reserve(controller_->records.size() * 2048);
	for (auto* selected : controller_->recordOrder) {
		auto& record = *selected;
		record.commonPreparedValid = false;
		record.commonPacket.reset();
		if (!record.flags.has_flag(ViewportRecordFlag::referenced_this_frame))
			continue;
		if (record.active.images.empty() || record.active.textures.empty())
			throw FlowUiException(
				makeError(ErrorCode::ViewportGenerationIncomplete, ErrorSite::ViewportPrepare));
		const auto targetSlot = frame.frameSlot % record.active.images.size();
		if (storage_->system().imageReadbackPinned(record.active.images[targetSlot].image))
			throw FlowUiException(makeError(ErrorCode::FrameNotReady, ErrorSite::ViewportPrepare));
		const std::array outputUse{storage::useOf(record.active.textures[targetSlot])};
		storage_->system().trackUses(frame, outputUse);
		controller_->prepareTargetCommands(record, frame);
		if (record.preservePreviousTargets) {
			for (size_t sourceSlot = 0; sourceSlot < record.previousTargets.images.size();
				 ++sourceSlot) {
				if (!record.previousTargets.images[sourceSlot].initialized)
					continue;
				const std::array copyUses{
					storage::useOf(record.previousTargets.textures[sourceSlot]),
					storage::useOf(record.active.textures[sourceSlot])};
				storage_->system().trackUses(frame, copyUses);
			}
		}
		const bool initialized = record.active.images[targetSlot].initialized ||
								 (record.preservePreviousTargets &&
								  record.previousTargets.images[targetSlot].initialized);
		const bool producesContent = !record.state.native || record.state.clearEveryFrame ||
									 record.state.nativeProducer || !initialized;
		if (producesContent && record.state.acceptedRevision == UINT64_MAX)
			throw FlowUiException(
				makeError(ErrorCode::StorageGenerationExhausted, ErrorSite::ViewportPrepare));
#if FLOW_UI_AGENTIC_WORKFLOW
		if (producesContent && record.agentic_next_content_revision == UINT64_MAX)
			throw FlowUiException(
				makeError(ErrorCode::StorageGenerationExhausted, ErrorSite::ViewportPrepare));
#endif
		if (record.state.native) {
			controller_->prepareNativeInputs(record, frame);
			continue;
		}
		detail::renderer::ViewportResourceResolver resolver{
			storage_->system(),	   frame,		 fonts, images, icons,
			record.commonCompiler, *controller_, record};
		const ViewportMetrics metrics = record.facadeAddress->metrics();
		const auto prepared = record.commonCompiler.prepare(
			record.state.prepareCallback, metrics, resolver.bindings(), frame.domainIdentity,
			frame.window, frame.epoch, fonts.publicationRevision);
		if (!prepared)
			throw FlowUiException(prepared.error());
		record.commonTarget = {.domainIdentity = frame.domainIdentity,
							   .window = frame.window,
							   .frameEpoch = frame.epoch,
							   .publicationRevision = fonts.publicationRevision,
							   .extent = metrics.pixelExtent};
		record.commonPacket = *prepared;
		for (const auto& resource : prepared->view().resources)
			if (std::find(controller_->commonTextures.begin(), controller_->commonTextures.end(),
						  resource.texture) == controller_->commonTextures.end())
				controller_->commonTextures.emplace_back(resource.texture);
	}
	return controller_->commonTextures;
}

void ViewPortManager::encodeCommonFrame(const detail::storage::FrameToken& frame) {
	if (!controller_)
		return;
	for (auto& [key, record] : controller_->records) {
		if (record.state.native ||
			!record.flags.has_flag(ViewportRecordFlag::referenced_this_frame))
			continue;
		controller_->encodeCommon(record, frame);
	}
}
void ViewPortManager::commitFrameLayouts(uint64_t frameEpoch) noexcept {
	if (!controller_)
		return;
	controller_->planningActive = false;
	commitNativeResources(*controller_, frameEpoch);
	for (auto& [key, record] : controller_->records) {
		for (auto& image : record.active.images) {
			if (image.pendingFrameEpoch != frameEpoch)
				continue;
			const bool copiedOnly = image.pendingPreservedContentRevision &&
									&image != &record.active.images[controller_->currentFrameIndex %
																	record.active.images.size()];
			const bool produced =
				!copiedOnly && (!record.state.native || record.state.clearEveryFrame ||
								record.state.nativeProducer ||
								(!image.initialized && !image.pendingPreservedContentRevision));
			if (produced)
				image.contentRevision = ++record.state.acceptedRevision;
			else if (image.pendingPreservedContentRevision)
				image.contentRevision = image.pendingPreservedContentRevision;
			image.layout = image.pendingLayout;
			image.initialized = true;
			storage_->system().commitImageAccess(image.image, image.pendingLayout);
			image.pendingFrameEpoch = 0;
			image.pendingPreservedContentRevision = 0;
		}
#if FLOW_UI_DEV_MODE
		auto& image = record.pending_capture.image;
		if (image.pendingFrameEpoch == frameEpoch) {
			image.layout = image.pendingLayout;
			storage_->system().commitImageAccess(image.image, image.pendingLayout);
			image.pendingFrameEpoch = 0;
		}
#endif
		if (!record.previousTargets.images.empty()) {
			for (const TextureHandle texture : record.previousTargets.textures)
				controller_->textureOwners.erase(texture.packed());
			controller_->retired.emplace_back(
				manager_storage::RetiredViewportGeneration{std::move(record.previousTargets)});
			record.previousTargets = {};
		}
		record.preservePreviousTargets = false;
	}
}
void ViewPortManager::cancelFrameLayouts(uint64_t frameEpoch) noexcept {
	if (!controller_)
		return;
	controller_->planningActive = false;
	cancelNativeResources(*controller_, frameEpoch);
	for (auto& production : controller_->productions)
		if (production.snapshot.state == ViewportProductionState::Pending &&
			production.attemptEpoch == frameEpoch)
			production.attemptEpoch = 0;
	for (auto& [key, record] : controller_->records) {
		for (auto& image : record.active.images) {
#if FLOW_UI_AGENTIC_WORKFLOW
			if (image.agentic_pending_frame_epoch == frameEpoch) {
				image.agentic_pending_frame_epoch = 0;
				image.agentic_pending_revision = 0;
				image.agentic_pending_app_tick = 0;
				image.agentic_pending_window_frame = 0;
			}
#endif
			if (image.pendingFrameEpoch != frameEpoch)
				continue;
			image.pendingFrameEpoch = 0;
			image.pendingPreservedContentRevision = 0;
#if FLOW_UI_AGENTIC_WORKFLOW
			image.agentic_pending_revision = 0;
			image.agentic_pending_app_tick = 0;
			image.agentic_pending_window_frame = 0;
#endif
		}
		record.commonPreparedValid = false;
		record.commonPacket.reset();
#if FLOW_UI_DEV_MODE
		auto& capture = record.pending_capture;
		if (capture.image.pendingFrameEpoch == frameEpoch) {
			capture.image.pendingFrameEpoch = 0;
			capture.recorded = false;
		}
#endif
		if (!record.previousTargets.images.empty()) {
			for (const TextureHandle texture : record.active.textures)
				controller_->textureOwners.erase(texture.packed());
			controller_->discardUnpublished(std::move(record.active));
			record.active = std::move(record.previousTargets);
			record.previousTargets = {};
			synchronizeTargetFacade(*controller_, record);
		}
		record.preservePreviousTargets = false;
	}
}

bool ViewPortManager::hasPendingProduction() const noexcept {
	return controller_ &&
		   std::any_of(controller_->productions.begin(), controller_->productions.end(),
					   [](const auto& production) noexcept {
						   return production.snapshot.state == ViewportProductionState::Pending;
					   });
}
Result<ViewportProductionTicket> ViewPortManager::requestProduction(ViewportImageSource source,
																	PixelExtent extent) noexcept
	try {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare));
	if (controller_->preparing)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
	if (source.window != windowId_ ||
		source.storageDomainIdentity != storage_->system().storageDomainIdentity() ||
		!source.producer || source.producer.index >= controller_->recordSlots.size())
		return unexpectedError(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
	const auto* producer = controller_->recordSlots[source.producer.index];
	if (!producer || producer->state.id != source.producer)
		return unexpectedError(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
	if ((extent.width == 0) != (extent.height == 0))
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
	if (!extent.drawable())
		extent = producer->facadeAddress->getSize();
	if (producer->state.sizingPolicy == ViewportSizingPolicy::FixedPixels &&
		(extent.width != producer->state.fixedExtent.width ||
		 extent.height != producer->state.fixedExtent.height))
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
	if (extent.width > controller_->maximumExtent.width ||
		extent.height > controller_->maximumExtent.height) {
		if (producer->state.limitPolicy == ViewportLimitPolicy::Reject)
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
		extent.width = std::min(extent.width, controller_->maximumExtent.width);
		extent.height = std::min(extent.height, controller_->maximumExtent.height);
	}
	if (controller_->productions.size() == 64)
		return unexpectedError(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportPrepare));
	if (controller_->nextProductionId == UINT64_MAX)
		return unexpectedError(
			makeError(ErrorCode::StorageGenerationExhausted, ErrorSite::ViewportPrepare));
	const ViewportProductionTicket ticket{controller_->nextProductionId,
										  storage_->system().storageDomainIdentity(), windowId_};
	controller_->productions.emplace_back(manager_storage::ViewportProductionRecord{
		.ticket = ticket, .snapshot = {.source = source}, .requestedExtent = extent});
	++controller_->nextProductionId;
	return ticket;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
}

Result<ViewportProductionSnapshot>
ViewPortManager::pollProduction(ViewportProductionTicket ticket) const noexcept {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportLookup));
	if (!ticket || ticket.window != windowId_ ||
		ticket.storageDomainIdentity != storage_->system().storageDomainIdentity())
		return unexpectedError(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportLookup));
	for (const auto& production : controller_->productions) {
		if (production.ticket.value != ticket.value)
			continue;
		auto snapshot = production.snapshot;
		if (snapshot.state == ViewportProductionState::Accepted &&
			snapshot.submissionSerial <= storage_->system().completedSerial())
			snapshot.state = ViewportProductionState::Completed;
		return snapshot;
	}
	return unexpectedError(makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportLookup));
}
Status ViewPortManager::cancelProduction(ViewportProductionTicket ticket) noexcept {
	const auto observed = pollProduction(ticket);
	if (!observed)
		return unexpectedError(observed.error());
	if (observed->state == ViewportProductionState::Canceled)
		return {};
	if (controller_->preparing || observed->state != ViewportProductionState::Pending)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
	for (auto& production : controller_->productions)
		if (production.ticket.value == ticket.value) {
			if (production.attemptEpoch != 0 ||
				(controller_->planningActive &&
				 production.plannedGeneration == controller_->planningGeneration))
				return unexpectedError(
					makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
			production.snapshot.state = ViewportProductionState::Canceled;
			return {};
		}
	return unexpectedError(makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
}
Status ViewPortManager::releaseProduction(ViewportProductionTicket ticket) noexcept {
	const auto observed = pollProduction(ticket);
	if (!observed)
		return unexpectedError(observed.error());
	if (controller_->preparing)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
	const auto found =
		std::find_if(controller_->productions.begin(), controller_->productions.end(),
					 [ticket](const auto& production) noexcept {
						 return production.ticket.value == ticket.value;
					 });
	if (found->snapshot.state == ViewportProductionState::Pending &&
		(found->attemptEpoch != 0 || (controller_->planningActive &&
									  found->plannedGeneration == controller_->planningGeneration)))
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
	controller_->productions.erase(found);
	return {};
}
void ViewPortManager::commitProduction(uint64_t frameEpoch,
									   const storage::SubmissionToken& receipt) noexcept {
	if (!controller_ || !storage_ ||
		receipt.domainIdentity != storage_->system().storageDomainIdentity() ||
		receipt.window != windowId_)
		return;
	for (auto& production : controller_->productions) {
		if (production.snapshot.state != ViewportProductionState::Pending ||
			production.attemptEpoch != frameEpoch)
			continue;
		const auto* producer = controller_->recordSlots[production.snapshot.source.producer.index];
		if (!producer || producer->state.id != production.snapshot.source.producer)
			continue;
		production.snapshot.extent = producer->facadeAddress->getSize();
		production.snapshot.targetGeneration = producer->state.targetGeneration;
		production.snapshot.contentRevision =
			producer->active.images[receipt.frameSlot % producer->active.images.size()]
				.contentRevision;
		production.snapshot.frameEpoch = frameEpoch;
		production.snapshot.submissionSerial = receipt.serial;
		production.snapshot.state = ViewportProductionState::Accepted;
		production.attemptEpoch = 0;
	}
}
void ViewPortManager::failProduction(uint64_t frameEpoch, FlowUiError error) noexcept {
	if (!controller_)
		return;
	for (auto& production : controller_->productions) {
		if (production.snapshot.state != ViewportProductionState::Pending ||
			(frameEpoch && production.attemptEpoch != frameEpoch))
			continue;
		production.snapshot.state = ViewportProductionState::Failed;
		production.snapshot.error = error;
		production.attemptEpoch = 0;
	}
}

#if FLOW_UI_AGENTIC_WORKFLOW
void ViewPortManager::set_agentic_frame_context(uint64_t appTick, uint64_t windowFrame) noexcept {
	if (!controller_)
		return;
	agentic_app_tick_ = appTick;
	agentic_window_frame_ = windowFrame;
	for (auto& [key, record] : controller_->records)
		for (auto& image : record.active.images)
			if (image.agentic_pending_frame_epoch != controller_->currentFrameEpoch) {
				image.agentic_pending_app_tick = 0;
				image.agentic_pending_window_frame = 0;
				image.agentic_pending_revision = 0;
				image.agentic_pending_frame_epoch = 0;
			}
}
void ViewPortManager::mark_agentic_recorded(ViewportId source, uint32_t frameSlot) noexcept {
	if (!controller_ || source.index >= controller_->recordSlots.size())
		return;
	auto* record = controller_->recordSlots[source.index];
	if (!record || record->state.id != source || record->active.images.empty())
		return;
	auto& image = record->active.images[frameSlot % record->active.images.size()];
	if (!record->state.clearEveryFrame &&
		(image.initialized || image.pendingPreservedContentRevision) &&
		!record->state.prepareCallback && !record->state.nativeProducer)
		return;
	image.agentic_pending_app_tick = agentic_app_tick_;
	image.agentic_pending_window_frame = agentic_window_frame_;
	image.agentic_pending_frame_epoch = controller_->currentFrameEpoch;
	image.agentic_pending_revision = record->agentic_next_content_revision++;
}
void ViewPortManager::mark_agentic_submitted(uint64_t submissionSerial) noexcept {
	if (!controller_)
		return;
	for (auto& [key, record] : controller_->records)
		for (auto& image : record.active.images)
			if (image.agentic_pending_revision &&
				image.agentic_pending_frame_epoch == controller_->currentFrameEpoch &&
				image.agentic_pending_window_frame == agentic_window_frame_) {
				image.agentic_producer_app_tick = image.agentic_pending_app_tick;
				image.agentic_producer_window_frame = image.agentic_pending_window_frame;
				image.agentic_producer_submission_serial = submissionSerial;
				image.agentic_content_revision = image.agentic_pending_revision;
				image.agentic_pending_revision = 0;
				image.agentic_pending_frame_epoch = 0;
			}
}
#endif

#if FLOW_UI_DEV_MODE
Result<bool> ViewPortManager::visitDevViewports(void* target,
												DevViewportVisitor visitor) const noexcept try {
	if (!controller_ || !visitor)
		return false;
	for (const auto& [key, record] : controller_->records) {
		const auto& pending = record.pending_capture;
		const auto& capture =
			pending.submission && pending.submission <= storage_->system().completedSerial()
				? pending
				: record.published_capture;
		const bool available =
			capture.texture &&
			!record.flags.has_flag(ViewportRecordFlag::capture_release_requested);
		const DevViewportView view{
			.key = key,
			.capture_texture = available ? capture.texture : TextureHandle{},
			.generation = record.active.generation,
			.captured_frame = available ? capture.source_frame : 0,
			.captured_generation = available ? capture.source_generation : 0,
			.captured_submission = available ? capture.submission : 0,
			.width = static_cast<uint32_t>(std::max(0, record.state.width)),
			.height = static_cast<uint32_t>(std::max(0, record.state.height)),
			.captured_width = available ? capture.image.width : 0,
			.captured_height = available ? capture.image.height : 0,
			.format = record.state.colorFormat,
			.captured_format = available ? capture.format : storage::PixelFormat::Undefined,
			.has_callback = static_cast<bool>(record.state.prepareCallback) ||
							static_cast<bool>(record.state.nativeProducer),
			.clear_every_frame = record.state.clearEveryFrame,
			.capture_supported = controller_->supports_dev_capture(record.state.colorFormat),
			.capture_pending =
				record.flags.has_flag(ViewportRecordFlag::capture_requested) ||
				(pending.texture && (!pending.submission ||
									 pending.submission > storage_->system().completedSerial())),
			.capture_failed = record.flags.has_flag(ViewportRecordFlag::capture_failed)};
		if (!visitor(target, view))
			return false;
	}
	return true;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportLookup));
}

Status ViewPortManager::request_dev_capture(std::string_view key) noexcept {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare));
	try {
		controller_->collect_dev_captures();
		const auto found = controller_->records.find(std::string(key));
		if (found == controller_->records.end())
			return unexpectedError(
				makeError(ErrorCode::ViewportNotFound, ErrorSite::ViewportPrepare));
		auto& record = found->second;
		if (!controller_->supports_dev_capture(record.state.colorFormat)) {
			record.flags.set_flag(ViewportRecordFlag::capture_failed, true);
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
		}
		const auto active_count = std::ranges::count_if(controller_->records, [](const auto& item) {
			const auto& candidate = item.second;
			return candidate.flags.has_flag(ViewportRecordFlag::capture_requested) ||
				   candidate.pending_capture.texture || candidate.published_capture.texture;
		});
		if (active_count >= 16 && !record.flags.has_flag(ViewportRecordFlag::capture_requested) &&
			!record.pending_capture.texture && !record.published_capture.texture)
			return unexpectedError(
				makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportPrepare));
		if (controller_->retired_dev_captures.capacity() < 64)
			controller_->retired_dev_captures.reserve(64);
		record.flags.set_flag(ViewportRecordFlag::capture_release_requested, false);
		record.flags.set_flag(ViewportRecordFlag::capture_failed, false);
		if (!record.pending_capture.texture)
			record.flags.set_flag(ViewportRecordFlag::capture_requested, true);
		return {};
	} catch (const FlowUiException& exception) {
		return unexpectedError(exception.error());
	} catch (...) {
		return unexpectedError(makeError(ErrorCode::AllocationFailed, ErrorSite::ViewportPrepare));
	}
}

void ViewPortManager::release_dev_capture(std::string_view key) noexcept {
	if (!controller_)
		return;
	try {
		const auto found = controller_->records.find(std::string(key));
		if (found == controller_->records.end())
			return;
		found->second.flags.set_flag(ViewportRecordFlag::capture_requested, false);
		found->second.flags.set_flag(ViewportRecordFlag::capture_release_requested, true);
		controller_->collect_dev_captures();
	} catch (...) {}
}

Result<TextureHandle> ViewPortManager::retain_dev_capture(std::string_view key,
														  TextureHandle expected_capture) noexcept {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPublish));
	try {
		const auto found = controller_->records.find(std::string(key));
		if (found == controller_->records.end())
			return unexpectedError(
				makeError(ErrorCode::ViewportNotFound, ErrorSite::ViewportPublish));
		const auto& record = found->second;
		const auto& pending = record.pending_capture;
		const auto& capture =
			pending.texture == expected_capture ? pending : record.published_capture;
		if (!capture.texture || capture.texture != expected_capture || !capture.submission ||
			capture.submission > storage_->system().completedSerial())
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPublish));
		return storage_->system().createAnonymousTexture(detail::storage::TextureViewDesc{
			.imageView = capture.image.view,
			.sampler = controller_->sampler,
			.sourceWidth = static_cast<int32_t>(capture.image.width),
			.sourceHeight = static_cast<int32_t>(capture.image.height)});
	} catch (const FlowUiException& exception) {
		return unexpectedError(exception.error());
	} catch (...) {
		return unexpectedError(makeError(ErrorCode::AllocationFailed, ErrorSite::ViewportPublish));
	}
}

void ViewPortManager::prepare_dev_captures(const detail::storage::FrameToken& frame) noexcept {
	if (!controller_)
		return;
	for (auto& [key, record] : controller_->records) {
		if (!record.flags.has_flag(ViewportRecordFlag::capture_requested) ||
			!record.flags.has_flag(ViewportRecordFlag::referenced_this_frame) ||
			record.pending_capture.texture)
			continue;
		try {
			const auto& source = record.active.images[controller_->currentFrameIndex];
			auto capture = controller_->create_dev_capture(source.width, source.height,
														   record.state.colorFormat);
			capture.source_generation = record.active.generation;
			capture.source_frame = frame.frameNumber;
			capture.frame_slot = frame.frameSlot;
			try {
				storage_->system().trackUse(frame, capture.image.image);
			} catch (...) {
				controller_->discard_dev_capture(capture);
				throw;
			}
			record.pending_capture = capture;
			record.flags.set_flag(ViewportRecordFlag::capture_requested, false);
		} catch (...) {
			record.flags.set_flag(ViewportRecordFlag::capture_failed, true);
			record.flags.set_flag(ViewportRecordFlag::capture_requested, false);
		}
	}
}

void ViewPortManager::mark_dev_captures_submitted(uint64_t serial) noexcept {
	if (!controller_)
		return;
	for (auto& [key, record] : controller_->records) {
		auto& pending = record.pending_capture;
		if (pending.recorded && !pending.submission &&
			pending.frame_slot == controller_->currentFrameIndex)
			pending.submission = serial;
	}
}
void ViewPortManager::collect_dev_captures() noexcept {
	if (controller_)
		controller_->collect_dev_captures();
}
#endif
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
void ViewPortManager::appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept {
	if (!controller_)
		return;
	try {
		devSystems::DevContainerMemoryAccumulator memory{};
		memory.addNodeContainer(controller_->records);
		memory.addNodeContainer(controller_->facades);
		memory.addNodeContainer(controller_->textureOwners);
		memory.add(controller_->retired);
		memory.add(controller_->commonTextures);
		memory.add(controller_->recordSlots);
		memory.add(controller_->slotGenerations);
		memory.add(controller_->freeRecordSlots);
		memory.add(controller_->productions);
		memory.add(controller_->recordOrder);
		devSystems::append_capacity_demand(
			sink, FlowUi::detail::InitialCapacityTarget::viewports_records, controller_->records,
			controller_->capacity_demand, windowId_);
		devSystems::append_capacity_demand(
			sink, FlowUi::detail::InitialCapacityTarget::viewports_facades, controller_->facades,
			controller_->capacity_demand, windowId_);
		devSystems::append_capacity_demand(
			sink, FlowUi::detail::InitialCapacityTarget::viewports_texture_owners,
			controller_->textureOwners, controller_->capacity_demand, windowId_);
		devSystems::append_capacity_demand(
			sink, FlowUi::detail::InitialCapacityTarget::viewports_retired, controller_->retired,
			controller_->capacity_demand, windowId_);

		for (const auto& [_, record] : controller_->records) {
			memory.add(record.state.key);
			memory.add(record.state.inputs);
			memory.add(record.active.images);
			memory.add(record.active.commands);
			memory.add(record.active.textures);
			memory.add(record.previousTargets.images);
			memory.add(record.previousTargets.commands);
			memory.add(record.previousTargets.textures);
			memory.liveBytes += record.commonCompiler.liveBytes();
			memory.capacityBytes += record.commonCompiler.capacityBytes();
			if (record.commonRenderer)
				record.commonRenderer->appendDevMemorySamples(sink, &record.commonPrepared);
		}
		for (const auto& generation : controller_->retired) {
			memory.add(generation.targets.images);
			memory.add(generation.targets.commands);
			memory.add(generation.targets.textures);
		}
		devSystems::appendManagerSample(sink, devSystems::memory_sources::kViewports.id, memory,
										windowId_);
	} catch (...) {}
}
#endif

static void ensureRenderTargetSize(detail::renderer::ActiveViewportController& controller,
								   storage::ActiveStorageSystem& storageSystem, WindowId window,
								   manager_storage::ViewportRecord& record);

static storage::ResourceKey viewportKey(storage::ActiveStorageSystem& storageSystem,
										ResourceKey key, WindowId window) {
	return key_storage::normalizeResourceKey(storageSystem, key, ResourceDomain::Viewport,
											 key_storage::ResourceScope::WindowLocal, window);
}

std::string_view ViewPort::getKey() const noexcept {
	return state_ ? std::string_view(state_->key) : std::string_view{};
}
bool ViewPort::hasValidSize() const noexcept {
	return state_ && state_->width > 0 && state_->height > 0;
}
PixelExtent ViewPort::getSize() const noexcept {
	return state_ ? PixelExtent{static_cast<uint32_t>(std::max(0, state_->width)),
								static_cast<uint32_t>(std::max(0, state_->height))}
				  : PixelExtent{};
}
TextureRef ViewPort::textureRef() const noexcept {
	return state_ ? TextureRef{.handle = state_->texture,
							   .storageDomainIdentity = state_->storage->storageDomainIdentity(),
							   .sourceWidth = state_->width,
							   .sourceHeight = state_->height}
				  : TextureRef{};
}
ViewportImageSource ViewPort::imageSource() const noexcept {
	return state_ ? ViewportImageSource{state_->window, state_->id,
										state_->storage->storageDomainIdentity()}
				  : ViewportImageSource{};
}
Status ViewPort::setInputs(ViewportInputSet inputs) noexcept try {
	if (!state_ || !state_->registry)
		return unexpectedError(
			makeError(ErrorCode::ViewportDetached, ErrorSite::ViewportConfigure));
	if (state_->native || *state_->preparing || state_->registry->planningActive ||
		state_->configurationRevision == UINT64_MAX)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportConfigure));
	auto& registry = *state_->registry;
	if (inputs.viewports.size() > 4096)
		return unexpectedError(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportConfigure));
	std::vector<ViewportId> candidate;
	candidate.reserve(inputs.viewports.size());
	for (const auto input : inputs.viewports) {
		if (input.window != state_->window ||
			input.storageDomainIdentity != state_->storage->storageDomainIdentity() ||
			!input.producer || input.producer.index >= registry.recordSlots.size() ||
			input.producer == state_->id)
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
		const auto* producer = registry.recordSlots[input.producer.index];
		if (!producer || producer->state.id != input.producer)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportConfigure));
		if (std::find(candidate.begin(), candidate.end(), input.producer) == candidate.end())
			candidate.emplace_back(input.producer);
	}
	std::vector<uint8_t> visited(registry.recordSlots.size(), 0);
	const auto acyclic = [&](auto&& self, ViewportId identity, uint32_t depth) -> bool {
		if (identity == state_->id || depth > 128)
			return false;
		if (identity.index >= registry.recordSlots.size())
			return false;
		const auto* producer = registry.recordSlots[identity.index];
		if (!producer || producer->state.id != identity || visited[identity.index] == 1)
			return false;
		if (visited[identity.index] == 2)
			return true;
		visited[identity.index] = 1;
		for (const auto dependency : producer->state.inputs)
			if (!self(self, dependency, depth + 1))
				return false;
		visited[identity.index] = 2;
		return true;
	};
	for (const auto producer : candidate)
		if (!acyclic(acyclic, producer, 0))
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	state_->storage->noteManagerMutation(state_->window);
	state_->inputs = std::move(candidate);
	++state_->configurationRevision;
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportConfigure));
}
ViewportMetrics ViewPort::metrics() const noexcept {
	if (!state_)
		return {};
	const auto extent = getSize();
	return {.view = state_->view,
			.logicalExtent = state_->logicalExtent.width > 0
								 ? state_->logicalExtent
								 : LogicalExtent2D{static_cast<float>(extent.width),
												   static_cast<float>(extent.height)},
			.pixelExtent = extent,
			.targetGeneration = state_->targetGeneration,
			.revision = state_->configurationRevision};
}
Result<ViewportInputPosition> ViewPort::mapInput(Point2D position,
												 LogicalExtent2D imageElementExtent,
												 TextureFitMode fit,
												 Point2D uiToPixelScale) const noexcept {
	if (!state_)
		return unexpectedError(
			makeError(ErrorCode::ViewportDetached, ErrorSite::ViewportConfigure));
	return mapViewportInput(metrics(), position, imageElementExtent, fit, uiToPixelScale);
}

Status
ViewPort::setPrepareCallbackOwned(detail::renderer::OwnedCommonViewportCallback&& callback) noexcept
	try {
	if (!state_)
		return unexpectedError(
			makeError(ErrorCode::ViewportDetached, ErrorSite::ViewportConfigure));
	if ((state_->preparing && *state_->preparing) ||
		(state_->registry && state_->registry->planningActive))
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportConfigure));
	if (state_->configurationRevision == UINT64_MAX)
		return unexpectedError(
			makeError(ErrorCode::StorageGenerationExhausted, ErrorSite::ViewportConfigure));
	if (state_->native || state_->colorFormat != storage::PixelFormat::Rgba8Srgb)
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	state_->storage->noteManagerMutation(state_->window);
	state_->prepareCallback = std::move(callback);
	state_->native = false;
	state_->clearEveryFrame = true;
	++state_->configurationRevision;
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportConfigure));
}
Status ViewPort::clearPrepareCallback() noexcept {
	return setPrepareCallbackOwned({});
}
bool ViewPort::hasPrepareCallback() const noexcept {
	return state_ && static_cast<bool>(state_->prepareCallback);
}
Status ViewPort::setView(const ViewportView& view) noexcept try {
	if (!state_)
		return unexpectedError(
			makeError(ErrorCode::ViewportDetached, ErrorSite::ViewportConfigure));
	if ((state_->preparing && *state_->preparing) ||
		(state_->registry && state_->registry->planningActive))
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportConfigure));
	if (state_->configurationRevision == UINT64_MAX)
		return unexpectedError(
			makeError(ErrorCode::StorageGenerationExhausted, ErrorSite::ViewportConfigure));
	const auto& transform = view.worldToLogical;
	if (!std::isfinite(transform.xx) || !std::isfinite(transform.xy) ||
		!std::isfinite(transform.yx) || !std::isfinite(transform.yy) ||
		!std::isfinite(transform.tx) || !std::isfinite(transform.ty) || transform.xy != 0 ||
		transform.yx != 0 || transform.xx < 0 || transform.yy < 0)
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	state_->storage->noteManagerMutation(state_->window);
	state_->view = view;
	++state_->configurationRevision;
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportConfigure));
}
Status ViewPort::setLogicalExtent(LogicalExtent2D extent) noexcept try {
	if (!state_)
		return unexpectedError(
			makeError(ErrorCode::ViewportDetached, ErrorSite::ViewportConfigure));
	if ((state_->preparing && *state_->preparing) ||
		(state_->registry && state_->registry->planningActive))
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportConfigure));
	if (state_->configurationRevision == UINT64_MAX)
		return unexpectedError(
			makeError(ErrorCode::StorageGenerationExhausted, ErrorSite::ViewportConfigure));
	if (!std::isfinite(extent.width) || !std::isfinite(extent.height) || extent.width < 0 ||
		extent.height < 0 || ((extent.width == 0) != (extent.height == 0)))
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	state_->storage->noteManagerMutation(state_->window);
	state_->logicalExtent = extent;
	++state_->configurationRevision;
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportConfigure));
}
Status ViewPort::setClearColor(float r, float g, float b, float a) {
	if (!state_)
		return unexpectedError(
			makeError(ErrorCode::ViewportDetached, ErrorSite::ViewportConfigure));
	if ((state_->preparing && *state_->preparing) ||
		(state_->registry && state_->registry->planningActive))
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportConfigure));
	if (state_->configurationRevision == UINT64_MAX)
		return unexpectedError(
			makeError(ErrorCode::StorageGenerationExhausted, ErrorSite::ViewportConfigure));
	if (!state_->native &&
		(!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b) || !std::isfinite(a) ||
		 r < 0 || g < 0 || b < 0 || a < 0 || a > 1 || r > a || g > a || b > a))
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	try {
		state_->storage->noteManagerMutation(state_->window);
	} catch (const FlowUiException& exception) {
		return unexpectedError(exception.error());
	}
	state_->clearColor = {r, g, b, a};
	++state_->configurationRevision;
	return {};
}
std::array<float, 4> ViewPort::clearColor() const noexcept {
	return state_ ? state_->clearColor : std::array<float, 4>{0, 0, 0, 0};
}
Status ViewPort::setClearEveryFrame(bool enabled) {
	if (!state_)
		return unexpectedError(
			makeError(ErrorCode::ViewportDetached, ErrorSite::ViewportConfigure));
	if ((state_->preparing && *state_->preparing) ||
		(state_->registry && state_->registry->planningActive))
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportConfigure));
	if (state_->configurationRevision == UINT64_MAX)
		return unexpectedError(
			makeError(ErrorCode::StorageGenerationExhausted, ErrorSite::ViewportConfigure));
	if (!state_->native && !enabled)
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	try {
		state_->storage->noteManagerMutation(state_->window);
	} catch (const FlowUiException& exception) {
		return unexpectedError(exception.error());
	}
	state_->clearEveryFrame = enabled;
	++state_->configurationRevision;
	return {};
}
bool ViewPort::clearEveryFrame() const noexcept {
	return !state_ || state_->clearEveryFrame;
}

void ViewPortManager::init(storage::StorageBinding& storageBinding,
						   detail::renderer::ActiveDeviceContext& context, WindowId window,
						   uint32_t framesInFlight, MissingVisualPolicy missingPolicy) {
	auto& storageSystem = storageBinding.system();
	destroyDrained(context);
	if (!window) {
		throw FlowUiException(
			makeError(ErrorCode::InvalidWindowId, ErrorSite::ViewportManagerInitialize, window));
	}
	const storage::StringId name = storageSystem.intern("flowui.viewport.controller");
	const storage::ResourceKey key{storage::ResourceDomain::Viewport, name, window};
	const storage::ManagerRecordHandle handle =
		manager_storage::createState<detail::renderer::ActiveViewportController>(
			storageSystem, key, storage::ResourceKind::Viewport, name, std::ref(storageSystem),
			std::ref(context), window, framesInFlight);
	storage_ = &storageBinding;
	missingPolicy_ = missingPolicy;
	windowId_ = window;
	controllerHandle_ = handle.packed();
	controller_ = manager_storage::state<detail::renderer::ActiveViewportController>(
		storage_, handle, storage::ResourceKind::Viewport);
	if (!controller_) {
		destroyDrained(context);
		throw FlowUiException(
			makeError(ErrorCode::ResourcePublicationFailed, ErrorSite::ViewportManagerInitialize));
	}
}

Result<bool> ViewPortManager::create(std::string_view key,
									 const ViewPortCreateInfo& createInfo) noexcept try {
	return create(ResourceKey{.name = key}, createInfo);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportCreate));
}

Result<bool> ViewPortManager::create(ResourceKey key, const ViewPortCreateInfo& createInfo) noexcept
	try {
	return createInternal(key, createInfo, nullptr);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportCreate));
}

Result<bool>
ViewPortManager::createInternal(ResourceKey key, const ViewPortCreateInfo& createInfo,
								const NativeViewportCreateInfo* nativeInfo,
								detail::renderer::OwnedCommonViewportCallback callback) noexcept
	try {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportCreate));
	if (controller_->preparing || controller_->planningActive)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportCreate));
	try {
		(void)viewportKey(storage_->system(), key, windowId_);
	} catch (const FlowUiException& exception) {
		return unexpectedError(exception.error());
	}
	const std::string keyString(key.name);
	if (controller_->records.size() >= 4096 || createInfo.inputs.viewports.size() > 4096)
		return unexpectedError(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportCreate));
	if (controller_->records.contains(keyString)) {
		return unexpectedError(
			makeError(ErrorCode::ViewportKeyCollision, ErrorSite::ViewportCreate));
	}
	const auto negotiated = controller_->viewportConfiguration(nativeInfo);
	if (!negotiated)
		return unexpectedError(negotiated.error());
	const bool native = negotiated->native;
	const auto format = negotiated->format;
	const auto extraUsage = negotiated->extraUsage;
	const auto& transform = createInfo.view.worldToLogical;
	if (!std::isfinite(transform.xx) || !std::isfinite(transform.xy) ||
		!std::isfinite(transform.yx) || !std::isfinite(transform.yy) ||
		!std::isfinite(transform.tx) || !std::isfinite(transform.ty) || transform.xy != 0 ||
		transform.yx != 0 || transform.xx < 0 || transform.yy < 0)
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
	if (!native) {
		if (createInfo.preparationLimits.maximumPrimitives == 0 ||
			createInfo.preparationLimits.maximumPrimitives > 1048576 ||
			createInfo.preparationLimits.maximumResources == 0 ||
			createInfo.preparationLimits.maximumResources > 65536)
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
		if (!createInfo.clearEveryFrame)
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
		for (const auto channel : createInfo.clearColor)
			if (!std::isfinite(channel) || channel < 0 || channel > 1)
				return unexpectedError(
					makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
		for (size_t channel = 0; channel < 3; ++channel)
			if (createInfo.clearColor[channel] > createInfo.clearColor[3])
				return unexpectedError(
					makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
	}
	if (!std::isfinite(createInfo.logicalExtent.width) ||
		!std::isfinite(createInfo.logicalExtent.height) || createInfo.logicalExtent.width < 0 ||
		createInfo.logicalExtent.height < 0 ||
		((createInfo.logicalExtent.width == 0) != (createInfo.logicalExtent.height == 0)))
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
	if ((createInfo.sizingPolicy != ViewportSizingPolicy::FollowLargestUiUse &&
		 createInfo.sizingPolicy != ViewportSizingPolicy::FixedPixels) ||
		(createInfo.limitPolicy != ViewportLimitPolicy::Reject &&
		 createInfo.limitPolicy != ViewportLimitPolicy::ClampToCapabilities) ||
		(createInfo.sizingPolicy == ViewportSizingPolicy::FixedPixels &&
		 !createInfo.pixelExtent.drawable()) ||
		(createInfo.sizingPolicy == ViewportSizingPolicy::FollowLargestUiUse &&
		 (createInfo.pixelExtent.width != 0 || createInfo.pixelExtent.height != 0)))
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
	PixelExtent initialExtent = createInfo.sizingPolicy == ViewportSizingPolicy::FixedPixels
									? createInfo.pixelExtent
									: PixelExtent{1, 1};
	if (initialExtent.width > controller_->maximumExtent.width ||
		initialExtent.height > controller_->maximumExtent.height) {
		if (createInfo.limitPolicy == ViewportLimitPolicy::Reject)
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
		initialExtent.width = std::min(initialExtent.width, controller_->maximumExtent.width);
		initialExtent.height = std::min(initialExtent.height, controller_->maximumExtent.height);
	}
	std::vector<ViewportId> declaredInputs;
	declaredInputs.reserve(createInfo.inputs.viewports.size());
	for (const auto input : createInfo.inputs.viewports) {
		if (input.window != windowId_ ||
			input.storageDomainIdentity != storage_->system().storageDomainIdentity() ||
			!input.producer || input.producer.index >= controller_->recordSlots.size())
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
		const auto* producer = controller_->recordSlots[input.producer.index];
		if (!producer || producer->state.id != input.producer)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportCreate));
		if (std::find(declaredInputs.begin(), declaredInputs.end(), input.producer) ==
			declaredInputs.end())
			declaredInputs.emplace_back(input.producer);
	}
	const bool reuseSlot = !controller_->freeRecordSlots.empty();
	if (!reuseSlot && controller_->recordSlots.size() >= UINT32_MAX)
		return unexpectedError(
			makeError(ErrorCode::StorageGenerationExhausted, ErrorSite::ViewportCreate));
	const uint32_t identityIndex = reuseSlot
									   ? controller_->freeRecordSlots.back()
									   : static_cast<uint32_t>(controller_->recordSlots.size());
	const ViewportId identity{identityIndex,
							  reuseSlot ? controller_->slotGenerations[identityIndex] + 1 : 1};
	if (!reuseSlot) {
		controller_->recordSlots.reserve(controller_->recordSlots.size() + 1);
		controller_->slotGenerations.reserve(controller_->slotGenerations.size() + 1);
	}
	storage_->system().noteManagerMutation(windowId_);
	manager_storage::ViewportTargetGeneration targets{};
	try {
		targets = controller_->buildTargets(initialExtent.width, initialExtent.height, format,
											extraUsage);
	} catch (const std::bad_alloc&) {
		throw;
	} catch (const FlowUiException& exception) {
		if (exception.error().descriptor().category == ErrorCategory::Fatal) {
			detail::terminateForFatalError(exception.error());
		}
		return unexpectedError(exception.error());
	} catch (...) {
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
	}
	bool facadeInserted = false;
	try {
		auto [facadeIt, inserted] = controller_->facades.emplace(keyString, ViewPort{});
		if (!inserted)
			throw FlowUiException(
				makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportCreate));
		facadeInserted = true;
		manager_storage::ViewportRecord record{};
		record.commonCompiler =
			detail::renderer::CommonViewportCompiler(createInfo.preparationLimits.maximumPrimitives,
													 createInfo.preparationLimits.maximumResources);
		record.state = manager_storage::ViewportFacadeState{
			.storage = &storage_->system(),
			.registry = controller_,
			.preparing = &controller_->preparing,
			.window = windowId_,
			.id = identity,
			.inputs = std::move(declaredInputs),
			.key = keyString,
			.width = static_cast<int32_t>(initialExtent.width),
			.height = static_cast<int32_t>(initialExtent.height),
			.colorFormat = format,
			.extraUsage = extraUsage,
			.clearColor = createInfo.clearColor,
			.clearEveryFrame = native ? createInfo.clearEveryFrame : true,
			.view = createInfo.view,
			.logicalExtent = createInfo.logicalExtent,
			.native = native,
		};
		record.state.fixedExtent = initialExtent;
		record.state.prepareCallback = std::move(callback);
		record.state.sizingPolicy = createInfo.sizingPolicy;
		record.state.limitPolicy = createInfo.limitPolicy;
		record.resizeHysteresisPixels = createInfo.resizeHysteresisPixels;
		record.active = std::move(targets);
		record.state.targetGeneration = record.active.generation;
		auto [recordIt, recordInserted] =
			controller_->records.emplace(keyString, std::move(record));
		if (!recordInserted)
			throw FlowUiException(
				makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportCreate));
		facadeIt->second.state_ = &recordIt->second.state;
		recordIt->second.facadeAddress = &facadeIt->second;
		const uint32_t activeSlot =
			controller_->currentFrameIndex % recordIt->second.active.textures.size();
		recordIt->second.state.texture = recordIt->second.active.textures[activeSlot];
		for (uint32_t slot = 0; slot < recordIt->second.active.textures.size(); ++slot) {
			controller_->textureOwners.emplace(
				recordIt->second.active.textures[slot].packed(),
				manager_storage::ViewportTextureOwner{keyString, slot});
		}
		storage_->system().clearDiagnosticMark(viewportKey(storage_->system(), key, windowId_), 1u);
		if (reuseSlot) {
			controller_->recordSlots[identity.index] = &recordIt->second;
			controller_->slotGenerations[identity.index] = identity.generation;
			controller_->freeRecordSlots.pop_back();
		} else {
			controller_->recordSlots.emplace_back(&recordIt->second);
			controller_->slotGenerations.emplace_back(identity.generation);
		}
		return true;
	} catch (const std::bad_alloc&) {
		if (facadeInserted)
			controller_->facades.erase(keyString);
		if (const auto it = controller_->records.find(keyString);
			it != controller_->records.end()) {
			targets = std::move(it->second.active);
			controller_->records.erase(it);
		}
		for (TextureHandle texture : targets.textures)
			controller_->textureOwners.erase(texture.packed());
		controller_->discardUnpublished(std::move(targets));
		throw;
	} catch (const FlowUiException& exception) {
		if (facadeInserted)
			controller_->facades.erase(keyString);
		if (const auto it = controller_->records.find(keyString);
			it != controller_->records.end()) {
			targets = std::move(it->second.active);
			controller_->records.erase(it);
		}
		for (TextureHandle texture : targets.textures)
			controller_->textureOwners.erase(texture.packed());
		controller_->discardUnpublished(std::move(targets));
		if (exception.error().descriptor().category == ErrorCategory::Fatal) {
			detail::terminateForFatalError(exception.error());
		}
		return unexpectedError(exception.error());
	} catch (...) {
		if (facadeInserted)
			controller_->facades.erase(keyString);
		if (const auto it = controller_->records.find(keyString);
			it != controller_->records.end()) {
			targets = std::move(it->second.active);
			controller_->records.erase(it);
		}
		for (TextureHandle texture : targets.textures)
			controller_->textureOwners.erase(texture.packed());
		controller_->discardUnpublished(std::move(targets));
		return unexpectedError(
			makeError(ErrorCode::ResourcePublicationFailed, ErrorSite::ViewportCreate));
	}
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportCreate));
}

Result<bool> ViewPortManager::remove(std::string_view key) noexcept try {
	return remove(ResourceKey{.name = key});
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportDestroy));
}
Result<bool> ViewPortManager::remove(ResourceKey key) noexcept try {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportDestroy));
	if (controller_->preparing || controller_->planningActive)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportDestroy));
	try {
		(void)viewportKey(storage_->system(), key, windowId_);
	} catch (const FlowUiException& exception) {
		return unexpectedError(exception.error());
	}
	const std::string keyString(key.name);
	const auto it = controller_->records.find(keyString);
	if (it == controller_->records.end())
		return false;
	if (it->second.state.id.generation != UINT32_MAX)
		controller_->freeRecordSlots.reserve(controller_->freeRecordSlots.size() + 1);
	storage_->system().noteManagerMutation(windowId_);
#if FLOW_UI_DEV_MODE
	if (it->second.pending_capture.texture && !it->second.pending_capture.submission)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportDestroy));
	if (!controller_->retire_dev_capture(it->second.pending_capture) ||
		!controller_->retire_dev_capture(it->second.published_capture))
		return unexpectedError(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportDestroy));
#endif
	controller_->reserveRetirement();
	controller_->destroyEncoder(it->second);
	for (auto& production : controller_->productions)
		if (production.snapshot.source.producer == it->second.state.id &&
			production.snapshot.state == ViewportProductionState::Pending) {
			production.snapshot.state = ViewportProductionState::Failed;
			production.snapshot.error =
				makeError(ErrorCode::ViewportNotFound, ErrorSite::ViewportDestroy);
			production.attemptEpoch = 0;
		}
	if (it->second.facadeAddress)
		it->second.facadeAddress->state_ = nullptr;
	controller_->retireTargets(std::move(it->second.active));
	controller_->recordSlots[it->second.state.id.index] = nullptr;
	if (it->second.state.id.generation != UINT32_MAX)
		controller_->freeRecordSlots.emplace_back(it->second.state.id.index);
	controller_->records.erase(it);
	controller_->facades.erase(keyString);
	return true;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportDestroy));
}

Result<bool> ViewPortManager::contains(std::string_view key) const noexcept try {
	return contains(ResourceKey{.name = key});
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportLookup));
}
Result<bool> ViewPortManager::contains(ResourceKey key) const noexcept try {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportLookup));
	(void)viewportKey(storage_->system(), key, windowId_);
	return controller_->records.contains(std::string(key.name));
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportLookup));
}
Result<ViewPort*> ViewPortManager::getViewPort(std::string_view key) noexcept try {
	return getViewPort(ResourceKey{.name = key});
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportLookup));
}
Result<ViewPort*> ViewPortManager::getViewPort(ResourceKey key) noexcept try {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportLookup));
	(void)viewportKey(storage_->system(), key, windowId_);
	const auto it = controller_->facades.find(std::string(key.name));
	return it == controller_->facades.end() ? nullptr : &it->second;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportLookup));
}
Result<const ViewPort*> ViewPortManager::getViewPort(std::string_view key) const noexcept try {
	return getViewPort(ResourceKey{.name = key});
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportLookup));
}
Result<const ViewPort*> ViewPortManager::getViewPort(ResourceKey key) const noexcept try {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportLookup));
	(void)viewportKey(storage_->system(), key, windowId_);
	const auto it = controller_->facades.find(std::string(key.name));
	return it == controller_->facades.end() ? nullptr : &it->second;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportLookup));
}
Result<TextureRef> ViewPortManager::getTexture(std::string_view key) const noexcept try {
	return getTexture(ResourceKey{.name = key});
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportLookup));
}
Result<TextureRef> ViewPortManager::getTexture(ResourceKey key) const noexcept try {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportLookup));
	const storage::ResourceKey normalized = viewportKey(storage_->system(), key, windowId_);
	const auto it = controller_->records.find(std::string(key.name));
	if (it == controller_->records.end()) {
		if (storage_->system().markDiagnosticOnce(normalized, 1u)) {
			detail::reportErrorEvent(ErrorEventView{
				.error = makeError(ErrorCode::ViewportNotFound, ErrorSite::ViewportLookup,
								   normalized.name),
				.kind = ErrorEventKind::Resolved,
				.resolution = missingPolicy_ == MissingVisualPolicy::SkipVisual
								  ? ErrorResolution::Skipped
								  : ErrorResolution::UsedFallback,
			});
		}
		return TextureRef{
			.skipIfUnavailable = missingPolicy_ == MissingVisualPolicy::SkipVisual,
		};
	}
	return it->second.facadeAddress ? it->second.facadeAddress->textureRef() : TextureRef{};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportLookup));
}

void ViewPortManager::onFrameStart(detail::renderer::ActiveDeviceContext&, uint32_t frameIndex) {
	if (!controller_)
		return;
#if FLOW_UI_DEV_MODE
	for (auto& [key, record] : controller_->records)
		if (record.pending_capture.texture && !record.pending_capture.submission)
			controller_->discard_dev_capture(record.pending_capture);
	controller_->collect_dev_captures();
#endif
	controller_->currentFrameIndex = frameIndex % controller_->framesInFlight;
	controller_->collectRetired();
	for (auto& [_, record] : controller_->records) {
		if (record.active.textures.empty())
			continue;
		const uint32_t slot = controller_->currentFrameIndex % record.active.textures.size();
		record.state.texture = record.active.textures[slot];
		record.state.width = static_cast<int32_t>(record.active.images[slot].width);
		record.state.height = static_cast<int32_t>(record.active.images[slot].height);
	}
}

void ViewPortManager::resetFrameTracking() {
	if (controller_->planningGeneration == UINT64_MAX)
		throw FlowUiException(
			makeError(ErrorCode::StorageGenerationExhausted, ErrorSite::ViewportPrepare));
	++controller_->planningGeneration;
	controller_->planningActive = true;
	for (auto& [_, record] : controller_->records) {
		record.flags.set_flag(ViewportRecordFlag::referenced_this_frame, false);
		record.desiredWidth = record.state.sizingPolicy == ViewportSizingPolicy::FixedPixels
								  ? record.state.fixedExtent.width
								  : 1;
		record.desiredHeight = record.state.sizingPolicy == ViewportSizingPolicy::FixedPixels
								   ? record.state.fixedExtent.height
								   : 1;
		record.planningVisit = 0;
	}
	controller_->recordOrder.clear();
}

void ViewPortManager::prepareFrameTargets(Clay_RenderCommandArray& commands, float scaleX,
										  float scaleY) {
	if (!controller_)
		throw FlowUiException(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare));
	resetFrameTracking();
	if (!std::isfinite(scaleX) || !std::isfinite(scaleY) || scaleX <= 0 || scaleY <= 0)
		throw FlowUiException(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
	const float sx = scaleX;
	const float sy = scaleY;

	struct ReferencedCommand {
		TextureRef* texture = nullptr;
		manager_storage::ViewportRecord* viewport = nullptr;
	};
	std::vector<ReferencedCommand> referencedCommands{};
	referencedCommands.reserve(static_cast<size_t>(std::max(0, commands.length)));

	for (int32_t i = 0; i < commands.length; ++i) {
		Clay_RenderCommand& command = commands.internalArray[i];
		if (command.commandType != CLAY_RENDER_COMMAND_TYPE_IMAGE)
			continue;
		auto* ref = reinterpret_cast<TextureRef*>(command.renderData.image.imageData);
		if (ref && ref->storageDomainIdentity != 0 &&
			ref->storageDomainIdentity != storage_->system().storageDomainIdentity())
			throw FlowUiException(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
		if (!ref || !ref->handle)
			continue;
		const auto owner = controller_->textureOwners.find(ref->handle.packed());
		if (owner == controller_->textureOwners.end())
			continue;
		const auto record = controller_->records.find(owner->second.key);
		if (record == controller_->records.end())
			continue;

		if (!record->second.flags.has_flag(ViewportRecordFlag::referenced_this_frame)) {
			record->second.flags.set_flag(ViewportRecordFlag::referenced_this_frame, true);
			if (record->second.state.sizingPolicy == ViewportSizingPolicy::FollowLargestUiUse) {
				record->second.desiredWidth = 0;
				record->second.desiredHeight = 0;
			}
		}

		if (record->second.state.sizingPolicy == ViewportSizingPolicy::FollowLargestUiUse) {
			const auto dimension = [&record](float logical, float scale,
											 uint32_t maximum) -> uint32_t {
				const double demand = std::ceil(static_cast<double>(logical) * scale);
				if (!std::isfinite(demand) || demand < 0)
					throw FlowUiException(makeError(ErrorCode::ViewportConfigurationInvalid,
													ErrorSite::ViewportPrepare));
				const double quantized = std::max(8.0, std::ceil(demand / 8) * 8);
				if (quantized > maximum) {
					if (record->second.state.limitPolicy ==
						ViewportLimitPolicy::ClampToCapabilities)
						return maximum;
					throw FlowUiException(makeError(ErrorCode::ViewportConfigurationInvalid,
													ErrorSite::ViewportPrepare));
				}
				return static_cast<uint32_t>(quantized);
			};
			record->second.desiredWidth =
				std::max(record->second.desiredWidth, dimension(command.boundingBox.width, sx,
																controller_->maximumExtent.width));
			record->second.desiredHeight = std::max(
				record->second.desiredHeight,
				dimension(command.boundingBox.height, sy, controller_->maximumExtent.height));
		}

		referencedCommands.emplace_back(ReferencedCommand{ref, &record->second});
	}

	controller_->recordOrder.reserve(controller_->records.size());
	for (auto& production : controller_->productions) {
		if (production.snapshot.state != ViewportProductionState::Pending)
			continue;
		production.plannedGeneration = controller_->planningGeneration;
		auto* producer = controller_->recordSlots[production.snapshot.source.producer.index];
		if (!producer || producer->state.id != production.snapshot.source.producer)
			throw FlowUiException(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
		producer->flags.set_flag(ViewportRecordFlag::referenced_this_frame, true);
		producer->desiredWidth = std::max(producer->desiredWidth, production.requestedExtent.width);
		producer->desiredHeight =
			std::max(producer->desiredHeight, production.requestedExtent.height);
	}
	const auto visit = [&](auto&& self, manager_storage::ViewportRecord& record,
						   uint32_t depth) -> void {
		if (depth > 128)
			throw FlowUiException(
				makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportPrepare));
		if (record.planningVisit == 1)
			throw FlowUiException(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
		const bool alreadyOrdered = record.planningVisit == 2;
		record.planningVisit = 1;
		for (const auto input : record.state.inputs) {
			if (input.index >= controller_->recordSlots.size())
				throw FlowUiException(
					makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
			auto* producer = controller_->recordSlots[input.index];
			if (!producer || producer->state.id != input)
				throw FlowUiException(
					makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
			const bool grew =
				producer->state.sizingPolicy == ViewportSizingPolicy::FollowLargestUiUse &&
				(producer->desiredWidth < record.desiredWidth ||
				 producer->desiredHeight < record.desiredHeight);
			if (grew) {
				const bool exceeds = record.desiredWidth > controller_->maximumExtent.width ||
									 record.desiredHeight > controller_->maximumExtent.height;
				if (exceeds && producer->state.limitPolicy == ViewportLimitPolicy::Reject)
					throw FlowUiException(makeError(ErrorCode::ViewportConfigurationInvalid,
													ErrorSite::ViewportPrepare));
				producer->desiredWidth =
					std::max(producer->desiredWidth,
							 std::min(record.desiredWidth, controller_->maximumExtent.width));
				producer->desiredHeight =
					std::max(producer->desiredHeight,
							 std::min(record.desiredHeight, controller_->maximumExtent.height));
			}
			producer->flags.set_flag(ViewportRecordFlag::referenced_this_frame, true);
			if (producer->planningVisit != 2 || grew)
				self(self, *producer, depth + 1);
		}
		record.planningVisit = 2;
		if (!alreadyOrdered)
			controller_->recordOrder.emplace_back(&record);
	};
	for (auto& [key, record] : controller_->records)
		if (record.flags.has_flag(ViewportRecordFlag::referenced_this_frame))
			visit(visit, record, 0);

	// Every selected output can replace at most one target generation in this attempt.
	controller_->retired.reserve(controller_->retired.size() + controller_->recordOrder.size());
	for (auto* selected : controller_->recordOrder) {
		auto& record = *selected;
		if (!record.active.images.empty()) {
			constexpr uint32_t kDefaultHysteresisPixels = 4u;
			const uint32_t hysteresis =
				std::max(record.resizeHysteresisPixels, kDefaultHysteresisPixels);
			const uint32_t currentWidth = record.active.images.front().width;
			const uint32_t currentHeight = record.active.images.front().height;
			const uint32_t widthDiff = currentWidth > record.desiredWidth
										   ? currentWidth - record.desiredWidth
										   : record.desiredWidth - currentWidth;
			const uint32_t heightDiff = currentHeight > record.desiredHeight
											? currentHeight - record.desiredHeight
											: record.desiredHeight - currentHeight;
			if (widthDiff <= hysteresis)
				record.desiredWidth = currentWidth;
			if (heightDiff <= hysteresis)
				record.desiredHeight = currentHeight;
		}
		ensureRenderTargetSize(*controller_, storage_->system(), windowId_, record);
	}

	const uint32_t frameSlot = controller_->currentFrameIndex % controller_->framesInFlight;
	for (const ReferencedCommand& command : referencedCommands) {
		if (!command.texture || !command.viewport || command.viewport->active.textures.empty())
			continue;
		const uint32_t slot = frameSlot % command.viewport->active.textures.size();
		command.texture->handle = command.viewport->active.textures[slot];
		command.texture->sourceWidth =
			static_cast<int32_t>(command.viewport->active.images[slot].width);
		command.texture->sourceHeight =
			static_cast<int32_t>(command.viewport->active.images[slot].height);
	}
}

void ViewPortManager::remapRenderCommandsForFrame(Clay_RenderCommandArray& commands,
												  uint32_t frameIndex) {
	if (!controller_)
		return;
	const uint32_t frameSlot = frameIndex % controller_->framesInFlight;
	for (int32_t i = 0; i < commands.length; ++i) {
		Clay_RenderCommand& command = commands.internalArray[i];
		if (command.commandType != CLAY_RENDER_COMMAND_TYPE_IMAGE)
			continue;
		auto* ref = reinterpret_cast<TextureRef*>(command.renderData.image.imageData);
		if (ref && ref->storageDomainIdentity != 0 &&
			ref->storageDomainIdentity != storage_->system().storageDomainIdentity())
			throw FlowUiException(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
		if (!ref || !ref->handle)
			continue;
		const auto owner = controller_->textureOwners.find(ref->handle.packed());
		if (owner == controller_->textureOwners.end())
			continue;
		const auto record = controller_->records.find(owner->second.key);
		if (record == controller_->records.end() || record->second.active.textures.empty())
			continue;
		const uint32_t slot = frameSlot % record->second.active.textures.size();
		ref->handle = record->second.active.textures[slot];
		ref->sourceWidth = static_cast<int32_t>(record->second.active.images[slot].width);
		ref->sourceHeight = static_cast<int32_t>(record->second.active.images[slot].height);
	}
}

bool ViewPortManager::resizeRequired() const {
	if (!controller_)
		return false;
	for (const auto& [_, record] : controller_->records) {
		if (!record.flags.has_flag(ViewportRecordFlag::referenced_this_frame))
			continue;
		if (record.active.images.empty() ||
			record.active.images.front().width != record.desiredWidth ||
			record.active.images.front().height != record.desiredHeight)
			return true;
	}
	return false;
}

static void ensureRenderTargetSize(detail::renderer::ActiveViewportController& controller,
								   storage::ActiveStorageSystem& storageSystem, WindowId window,
								   manager_storage::ViewportRecord& record) {
	const uint32_t width = std::max(1u, record.desiredWidth);
	const uint32_t height = std::max(1u, record.desiredHeight);
	const bool unchangedExtent = !record.active.images.empty() &&
								 record.active.images.front().width == width &&
								 record.active.images.front().height == height;
	const bool snapshotPinned =
		unchangedExtent &&
		storageSystem.imageSnapshotPinned(
			record.active.images[controller.currentFrameIndex % record.active.images.size()].image);
	if (unchangedExtent && !snapshotPinned)
		return;
	if (!record.previousTargets.images.empty())
		throw FlowUiException(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
	storageSystem.noteManagerMutation(window);
	manager_storage::ViewportTargetGeneration candidate =
		controller.buildTargets(width, height, record.state.colorFormat, record.state.extraUsage);
	try {
		std::unordered_map<uint64_t, manager_storage::ViewportTextureOwner> preparedOwners;
		preparedOwners.reserve(candidate.textures.size());
		for (uint32_t slot = 0; slot < candidate.textures.size(); ++slot) {
			preparedOwners.emplace(candidate.textures[slot].packed(),
								   manager_storage::ViewportTextureOwner{record.state.key, slot});
		}
		controller.textureOwners.reserve(controller.textureOwners.size() + preparedOwners.size());
		controller.textureOwners.merge(preparedOwners);
	} catch (...) {
		for (TextureHandle texture : candidate.textures)
			controller.textureOwners.erase(texture.packed());
		controller.discardUnpublished(std::move(candidate));
		throw;
	}
	record.previousTargets = std::move(record.active);
	record.active = std::move(candidate);
	record.preservePreviousTargets =
		snapshotPinned && record.state.native && !record.state.clearEveryFrame;
	synchronizeTargetFacade(controller, record);
}

void ViewPortManager::destroyDrained(detail::renderer::ActiveDeviceContext&) {
	if (storage_ && windowId_) {
		try {
			const storage::StringId name = storage_->system().intern("flowui.viewport.controller");
			(void)storage_->system().removeManagerRecord(
				storage::ResourceKey{storage::ResourceDomain::Viewport, name, windowId_},
				storage::ResourceKind::Viewport);
		} catch (...) {}
	}
	controller_ = nullptr;
	controllerHandle_ = 0;
	windowId_ = InvalidWindowId;
	storage_ = nullptr;
	missingPolicy_ = MissingVisualPolicy::UseFallbackTexture;
}

} // namespace FlowUi
