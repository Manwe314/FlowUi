#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererViewportSelection.hpp"
#include "FlowUi/Private/Core/Service/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ManagerStateAccess.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyNormalization.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyDiagnostics.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/StorageBinding.hpp"
#include "FlowUi/Private/Core/Service/managers/viewports/ViewportManagerAccess.hpp"
#include "FlowUi/Public/Core/Service/managers/IconManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ImageManager.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/errors/DevError.hpp"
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
#if FLOWUI_CONFIG_DEV_MODE
inline constexpr auto duplicateViewportPayload =
	devSystems::makeDevErrorBreadcrumb("flowui.viewport.payload.duplicate");
#endif
class ViewportUserCodeScope {
public:
	explicit ViewportUserCodeScope(bool& preparing) noexcept
		: preparing_(preparing), previous_(std::exchange(preparing, true)) {}
	~ViewportUserCodeScope() noexcept { preparing_ = previous_; }

private:
	bool& preparing_;
	bool previous_;
};

[[nodiscard]] std::unique_ptr<detail::renderer::ViewportPayloadOwner> ownViewportPayload(
	manager_storage::ViewportRegistry& registry, detail::renderer::ViewportPayloadSource source) {
	ViewportUserCodeScope guard{registry.preparing};
	return source.make(source.input);
}
template <typename Controller>
void commitViewportWork(Controller& controller, uint64_t epoch) noexcept {
	if constexpr (requires { controller.commitViewportWork(epoch); })
		controller.commitViewportWork(epoch);
}
template <typename Controller>
void cancelViewportWork(Controller& controller, uint64_t epoch) noexcept {
	if constexpr (requires { controller.cancelViewportWork(epoch); })
		controller.cancelViewportWork(epoch);
}
template <typename Controller>
void reserveNativeUses(Controller& controller, const storage::FrameToken& frame) {
	if constexpr (requires { controller.reserveNativeUses(frame); }) {
		const auto result = controller.reserveNativeUses(frame);
		if (!result)
			throw FlowUiException(result.error());
	}
}
template <typename Controller>
void prepareNativeInputs(Controller& controller, manager_storage::ViewportRecord& record,
		const storage::FrameToken& frame, const manager_storage::FontFrameView& fonts, ImageManager& images) {
	if constexpr (requires { controller.prepareNativeInputs(record, frame, fonts, images); })
		controller.prepareNativeInputs(record, frame, fonts, images);
}
template <typename Controller>
[[nodiscard]] bool nativeViewportsAvailable(const Controller& controller) noexcept {
	if constexpr (FLOWUI_CONFIG_VIEWPORT_INTEROP && requires { controller.nativeViewportsAvailable(); })
		return controller.nativeViewportsAvailable();
	return false;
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

void releaseProductionInputs(manager_storage::ViewportRegistry& registry,
							 manager_storage::ViewportProductionRecord& production) noexcept {
	ViewportUserCodeScope guard{registry.preparing};
	for (const auto& input : production.inputs) {
		if (input.producer.index >= registry.recordSlots.size())
			continue;
		auto* record = registry.recordSlots[input.producer.index];
		if (record && record->productionInput == &input)
			record->productionInput = nullptr;
	}
	production.inputs.clear();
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
		if (!reference.handle && static_cast<bool>(reference.sourceKey)) {
			if (reference.sourceDomain == ResourceDomain::Viewport)
				return resolveImage(
					reference.sourceKey.withDomain(ResourceDomain::Viewport),
					{}, false);
			if (reference.sourceDomain == ResourceDomain::Image)
				return resolveImage(
					reference.sourceKey.withDomain(ResourceDomain::Image), {},
					false);
		}
        const auto existing = registry.textureOwners.find(reference.handle.packed());
		if (existing != registry.textureOwners.end()) {
			const auto producerId = existing->second.producer;
			const auto* producer = producerId.index < registry.recordSlots.size()
									   ? registry.recordSlots[producerId.index]
									   : nullptr;
			if (!producer || producer->state.id != producerId)
				return unexpectedError(
					makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportConfigure));
			return resolveViewport({frame.window, producerId, frame.domainIdentity});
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
					key, ResourceDomain::Viewport,
					managerStorage::ResourceScope::WindowLocal, frame.window);
				if (!normalized)
					return unexpectedError(normalized.error());
				if (normalized->window != frame.window)
					return unexpectedError(
						makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportConfigure));
				const auto producer = registry.records.find(normalized->name);
				if (producer == registry.records.end()) {
					const auto error =
						makeError(ErrorCode::ViewportNotFound, ErrorSite::ViewportConfigure);
					managerStorage::captureResourceRequestFailure(
						error, key.withDomain(ResourceDomain::Viewport).inWindow(frame.window));
					return unexpectedError(error);
				}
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
#if FLOWUI_CONFIG_ICON_MANAGER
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
									ImageManager& images, IconManager* icons,
									detail::text::TextLayoutService* textLayout) {
	if (!controller_ || !storage_)
		throw FlowUiException(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare));
	if (controller_->preparing || !controller_->planningActive)
		throw FlowUiException(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
	struct PreparationGuard {
		bool& active;
		ViewPortManager& manager;
		PreparationGuard(bool& state, ViewPortManager& owner) noexcept : active(state), manager(owner) { active = true; }
		~PreparationGuard() noexcept {
			manager.clearFrameDeclarations();
			active = false;
		}
	} guard(controller_->preparing, *this);
	controller_->commonTextures.clear();
	controller_->currentFrameEpoch = frame.epoch;
	for (auto& production : controller_->productions)
		if (production.snapshot.state == ViewportProductionState::Pending &&
			production.plannedGeneration == controller_->planningGeneration)
			production.attemptEpoch = frame.epoch;
	controller_->commonTextures.reserve(controller_->records.size() * 2048);
	reserveNativeUses(*controller_, frame);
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
									 record.state.nativeBinding || !initialized;
		if (producesContent && record.state.acceptedRevision == UINT64_MAX)
			throw FlowUiException(
				makeError(ErrorCode::StorageGenerationExhausted, ErrorSite::ViewportPrepare));
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		if (producesContent && record.agentic_next_content_revision == UINT64_MAX)
			throw FlowUiException(
				makeError(ErrorCode::StorageGenerationExhausted, ErrorSite::ViewportPrepare));
#endif
		if (record.state.native) {
			prepareNativeInputs(*controller_, record, frame, fonts, images);
			continue;
		}
		detail::renderer::ViewportResourceResolver resolver{
			storage_->system(),	   frame,		 fonts, images, icons,
			record.commonCompiler, *controller_, record};
		auto metrics = record.facadeAddress->metrics();
		const auto* production = record.productionInput;
		if (production) {
			metrics.view = production->legacyView;
			metrics.logicalExtent = production->logicalExtent;
			metrics.revision = production->configurationRevision;
		}
		const auto prepared = [&]() -> Result<detail::render::FinalizedRenderPacket> {
			if (!record.state.typedCallback)
				return record.commonCompiler.prepare(record.state.prepareCallback, metrics,
					resolver.bindings(), frame.domainIdentity, frame.window, frame.epoch,
					fonts.publicationRevision);
			const auto camera = detail::renderer::resolveViewportCamera(
				production ? production->camera : record.state.camera,
				record.state.worldYAxis, metrics.pixelExtent, metrics.revision);
			if (!camera)
				return unexpectedError(camera.error());
			detail::renderer::ViewportContextInput input{};
			if (!record.occurrences.empty()) {
				const auto staged = controller_->viewportInput.stage(record.state.id, *camera,
					record.state.acceptedRevision + 1, record.occurrences);
				if (!staged)
					return unexpectedError(staged.error());
				input = *staged;
			}
			struct CallbackArguments {
				detail::renderer::TypedViewportCallbackOwner& callback;
				const void* payload;
			};
			const auto& payload = production ? production->payload : record.framePayload;
			CallbackArguments arguments{*record.state.typedCallback, payload ? payload->data() : nullptr};
			detail::renderer::CommonViewportInvocation invocation{
				&arguments, [](void* data, ViewportContext& context,
							   detail::renderer::ViewportPrimitiveSink sink) noexcept -> Status {
					auto& args = *static_cast<CallbackArguments*>(data);
					return args.callback.invoke(context, args.payload, sink);
				}};
			auto bindings = resolver.bindings();
			bindings.textLayout = record.state.enableTextLayout ? textLayout : nullptr;
			bindings.fontView = &fonts;
			return record.commonCompiler.prepare(invocation, metrics, bindings, *camera, input,
				frame.domainIdentity, frame.window, frame.epoch, fonts.publicationRevision);
		}();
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
	commitViewportWork(*controller_, frameEpoch);
	for (auto& [key, record] : controller_->records) {
		for (auto& image : record.active.images) {
			if (image.pendingFrameEpoch != frameEpoch)
				continue;
			const bool copiedOnly = image.pendingPreservedContentRevision &&
									&image != &record.active.images[controller_->currentFrameIndex %
																	record.active.images.size()];
			const bool produced =
				!copiedOnly && (!record.state.native || record.state.clearEveryFrame ||
								record.state.nativeBinding ||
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
#if FLOWUI_CONFIG_DEV_MODE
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
	cancelViewportWork(*controller_, frameEpoch);
	for (auto& production : controller_->productions)
		if (production.snapshot.state == ViewportProductionState::Pending &&
			production.attemptEpoch == frameEpoch)
			production.attemptEpoch = 0;
	for (auto& [key, record] : controller_->records) {
		for (auto& image : record.active.images) {
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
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
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
			image.agentic_pending_revision = 0;
			image.agentic_pending_app_tick = 0;
			image.agentic_pending_window_frame = 0;
#endif
		}
		record.commonPreparedValid = false;
		record.commonPacket.reset();
#if FLOWUI_CONFIG_DEV_MODE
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

bool ViewPortManager::selectOffscreenProduction() noexcept {
	if (!controller_ || controller_->selectedOffscreenProduction)
		return false;
	const manager_storage::ViewportProductionRecord* oldest = nullptr;
	const manager_storage::ViewportProductionRecord* next = nullptr;
	for (const auto& production : controller_->productions) {
		if (production.snapshot.state != ViewportProductionState::Pending)
			continue;
		if (!oldest || production.ticket.value < oldest->ticket.value)
			oldest = &production;
		if (production.ticket.value > controller_->offscreenProductionCursor &&
			(!next || production.ticket.value < next->ticket.value))
			next = &production;
	}
	const auto* selected = next ? next : oldest;
	if (!selected)
		return false;
	controller_->selectedOffscreenProduction = selected->ticket.value;
	controller_->offscreenProductionCursor = selected->ticket.value;
	controller_->selectedOffscreenIsolated = selected->isolated;
	return true;
}

void ViewPortManager::finishOffscreenProduction() noexcept {
	if (!controller_)
		return;
	const auto selected = controller_->selectedOffscreenProduction;
	for (auto& production : controller_->productions) {
		const bool included = controller_->selectedOffscreenIsolated ? production.ticket.value == selected
																	 : !production.isolated;
		if (!included || production.snapshot.state != ViewportProductionState::Pending)
			continue;
		production.attemptEpoch = 0;
		production.plannedGeneration = 0;
	}
	controller_->selectedOffscreenProduction = 0;
	controller_->selectedOffscreenIsolated = false;
}

struct ViewportProductionRequest::State {
	struct Binding {
		std::unique_ptr<detail::renderer::ViewportPayloadOwner> payload{};
		ViewportImageSource source{};
	};
	std::vector<Binding> bindings{};
	ViewPortManager* manager = nullptr;
	uint64_t identity = 0;
};

ViewportProductionRequest::ViewportProductionRequest(std::unique_ptr<State> state) noexcept
	: state_(std::move(state)) {}
ViewportProductionRequest::ViewportProductionRequest(ViewportProductionRequest&&) noexcept = default;
ViewportProductionRequest& ViewportProductionRequest::operator=(ViewportProductionRequest&&) noexcept = default;
ViewportProductionRequest::~ViewportProductionRequest() noexcept = default;

Result<ViewportProductionRequest> ViewPortManager::productionRequest() noexcept try {
	if (!controller_ || !storage_)
		return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare));
	if (controller_->preparing || controller_->planningActive)
		return unexpectedError(makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
	if (controller_->nextProductionRequestId == UINT64_MAX)
		return unexpectedError(makeError(ErrorCode::IdentitySpaceExhausted, ErrorSite::ViewportPrepare));
	auto state = std::make_unique<ViewportProductionRequest::State>();
	state->manager = this;
	state->identity = controller_->nextProductionRequestId++;
	return ViewportProductionRequest{std::move(state)};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
}

Result<ViewportProductionBinding> ViewportProductionRequest::bind(ViewportImageSource source) noexcept {
	return bindSource(source, nullptr, {});
}

Result<ViewportProductionBinding> ViewportProductionRequest::bindTyped(ViewportImageSource source,
	const std::type_info& payloadType, detail::renderer::ViewportPayloadSource payload) noexcept {
	return bindSource(source, &payloadType, payload);
}

Result<ViewportProductionBinding> ViewportProductionRequest::bindSource(ViewportImageSource source,
	const std::type_info* payloadType, detail::renderer::ViewportPayloadSource payload) noexcept try {
	if (!state_ || !state_->manager->controller_ || state_->manager->controller_->preparing ||
		state_->manager->controller_->planningActive)
		return unexpectedError(makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
	auto& registry = *state_->manager->controller_;
	if (source.window != registry.window || source.storageDomainIdentity != registry.storage->storageDomainIdentity() ||
		!source.producer || source.producer.index >= registry.recordSlots.size())
		return unexpectedError(makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
	const auto* record = registry.recordSlots[source.producer.index];
	if (!record || record->state.id != source.producer)
		return unexpectedError(makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
	const auto& typed = record->state.typedCallback;
	if (payloadType) {
		const auto checked = state_->manager->findTyped(source, *payloadType, ErrorSite::ViewportPrepare);
		if (!checked)
			return unexpectedError(checked.error());
	}
	if (std::ranges::any_of(state_->bindings, [&](const State::Binding& entry) {
		return entry.source.producer == source.producer;
	}))
		return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare,
			record->state.key.value, source.window));
	if (typed && typed->requiresPayload() && !payload.make)
		return unexpectedError(makeError(ErrorCode::ViewportPayloadMissing, ErrorSite::ViewportPrepare,
			record->state.key.value, source.window));
	if (state_->bindings.size() == state_->bindings.capacity())
		state_->bindings.reserve(std::max(size_t{8}, state_->bindings.size() * 2));
	auto owned = payload.make ? ownViewportPayload(registry, payload) : nullptr;
	state_->bindings.emplace_back(State::Binding{std::move(owned), source});
	ViewportProductionBinding token{};
	token.source_ = source;
	token.requestIdentity_ = state_->identity;
	return token;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
}

Result<ViewportProductionTicket> ViewportProductionRequest::submit(ViewportProductionBinding root,
																			PixelExtent extent) noexcept try {
	if (!state_ || !state_->manager->controller_ || state_->manager->controller_->preparing ||
		state_->manager->controller_->planningActive)
		return unexpectedError(makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
	auto& manager = *state_->manager;
	auto& registry = *manager.controller_;
	if (root.requestIdentity_ != state_->identity || root.source_.window != registry.window ||
		root.source_.storageDomainIdentity != registry.storage->storageDomainIdentity())
		return unexpectedError(makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
	std::vector<manager_storage::ViewportProductionInput> inputs;
	inputs.reserve(registry.records.size());
	std::vector<uint8_t> visited(registry.recordSlots.size());
	std::vector<State::Binding*> bindingBySlot(registry.recordSlots.size(), nullptr);
	for (auto& binding : state_->bindings) {
		const auto identity = binding.source.producer;
		if (identity.index >= registry.recordSlots.size() || !registry.recordSlots[identity.index] ||
			registry.recordSlots[identity.index]->state.id != identity)
			return unexpectedError(makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
		bindingBySlot[identity.index] = &binding;
	}
	const auto visit = [&](auto&& recurse, ViewportId id, uint32_t depth) -> Status {
		if (depth > 128)
			return unexpectedError(makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportPrepare));
		if (!id || id.index >= registry.recordSlots.size() || !registry.recordSlots[id.index] ||
			registry.recordSlots[id.index]->state.id != id)
			return unexpectedError(makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
		if (visited[id.index] == 1)
			return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
		if (visited[id.index] == 2)
			return {};
		visited[id.index] = 1;
		const auto& producer = registry.recordSlots[id.index]->state;
		const auto* binding = bindingBySlot[id.index];
		if (producer.typedCallback && producer.typedCallback->requiresPayload() && (!binding || !binding->payload))
			return unexpectedError(makeError(ErrorCode::ViewportPayloadMissing, ErrorSite::ViewportPrepare,
				producer.key.value, root.source_.window));
		for (const auto dependency : producer.inputs) {
			const auto result = recurse(recurse, dependency, depth + 1);
			if (!result)
				return result;
		}
		visited[id.index] = 2;
		inputs.emplace_back(manager_storage::ViewportProductionInput{
			.camera = producer.camera, .legacyView = producer.view, .logicalExtent = producer.logicalExtent,
			.clearColor = producer.clearColor, .configurationRevision = producer.configurationRevision,
			.producer = id});
		return {};
	};
	const auto closure = visit(visit, root.source_.producer, 0);
	if (!closure)
		return unexpectedError(closure.error());
	for (const auto& binding : state_->bindings)
		if (visited[binding.source.producer.index] != 2)
			return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
	for (auto& input : inputs)
		if (auto* binding = bindingBySlot[input.producer.index])
			input.payload = std::move(binding->payload);
	const auto result = manager.queueProduction(root.source_, extent, std::move(inputs), true);
	if (!result) {
		for (auto& input : inputs)
			if (auto* binding = bindingBySlot[input.producer.index])
				binding->payload = std::move(input.payload);
		return unexpectedError(result.error());
	}
	state_.reset();
	return *result;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
}

Result<ViewportProductionTicket> ViewPortManager::requestProduction(ViewportImageSource source,
																	PixelExtent extent) noexcept {
	if (controller_ && storage_ && source.window == windowId_ &&
		source.storageDomainIdentity == storage_->system().storageDomainIdentity() &&
		source.producer && source.producer.index < controller_->recordSlots.size()) {
		const auto* record = controller_->recordSlots[source.producer.index];
		if (record && record->state.id == source.producer && record->state.typedCallback) {
			if (record->state.typedCallback->requiresPayload())
				return unexpectedError(makeError(ErrorCode::ViewportPayloadMissing, ErrorSite::ViewportPrepare,
					record->state.key.value, windowId_));
			auto request = productionRequest();
			if (!request)
				return unexpectedError(request.error());
			const auto root = request->bindTyped(source, typeid(std::monostate), {});
			if (!root)
				return unexpectedError(root.error());
			return request->submit(*root, extent);
		}
	}
	return queueProduction(source, extent, {}, false);
}

Result<ViewportProductionTicket> ViewPortManager::queueProduction(ViewportImageSource source,
	PixelExtent extent, std::vector<manager_storage::ViewportProductionInput>&& inputs, bool isolated) noexcept try {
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
	if (!isolated && !producer->state.inputs.empty()) {
		std::vector<uint8_t> visited(controller_->recordSlots.size());
		std::vector<const manager_storage::ViewportRecord*> closure;
		closure.reserve(controller_->records.size());
		closure.emplace_back(producer);
		visited[source.producer.index] = true;
		for (size_t memberIndex = 0; memberIndex < closure.size(); ++memberIndex) {
			const auto& member = closure[memberIndex]->state;
			if (member.typedCallback && member.typedCallback->requiresPayload())
				return unexpectedError(makeError(ErrorCode::ViewportPayloadMissing,
					ErrorSite::ViewportPrepare, member.key.value, windowId_));
			for (const auto dependency : member.inputs) {
				if (dependency.index >= controller_->recordSlots.size())
					continue;
				const auto* child = controller_->recordSlots[dependency.index];
				if (child && child->state.id == dependency && !visited[dependency.index]) {
					visited[dependency.index] = true;
					closure.emplace_back(child);
				}
			}
		}
	}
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
	const auto limit = producer->state.maximumExtent;
	if (extent.width > limit.width || extent.height > limit.height) {
		if (producer->state.limitPolicy == ViewportLimitPolicy::Reject)
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
		extent.width = std::min(extent.width, limit.width);
		extent.height = std::min(extent.height, limit.height);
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
		.inputs = std::move(inputs), .ticket = ticket, .snapshot = {.source = source},
		.requestedExtent = extent, .isolated = isolated});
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
			releaseProductionInputs(*controller_, production);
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
	releaseProductionInputs(*controller_, *found);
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
		releaseProductionInputs(*controller_, production);
	}
}
void ViewPortManager::failProduction(uint64_t frameEpoch, FlowUiError error) noexcept {
	if (!controller_)
		return;
	for (auto& production : controller_->productions) {
		const bool admitted = controller_->selectedOffscreenIsolated
			? production.ticket.value == controller_->selectedOffscreenProduction
			: !production.isolated && (frameEpoch ? production.attemptEpoch == frameEpoch
													  : controller_->selectedOffscreenProduction != 0);
		if (!admitted || production.snapshot.state != ViewportProductionState::Pending)
			continue;
		production.snapshot.state = ViewportProductionState::Failed;
		production.snapshot.error = error;
		production.attemptEpoch = 0;
		releaseProductionInputs(*controller_, production);
	}
}

#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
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
		!record->state.prepareCallback && !record->state.nativeBinding)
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

#if FLOWUI_CONFIG_DEV_MODE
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
			.selector = record.state.key,
			.key = record.state.key.debugName,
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
							static_cast<bool>(record.state.typedCallback) ||
							static_cast<bool>(record.state.nativeBinding),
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

Status ViewPortManager::request_dev_capture(ResourceKey key) noexcept {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare));
	const auto normalized = key_storage::normalizeResourceKey(
		key, ResourceDomain::Viewport, key_storage::ResourceScope::WindowLocal, windowId_);
	if (!normalized)
		return unexpectedError(normalized.error());
	try {
		controller_->collect_dev_captures();
		const auto found = controller_->records.find(key.value);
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

void ViewPortManager::release_dev_capture(ResourceKey key) noexcept {
	if (!controller_)
		return;
	const auto normalized = key_storage::normalizeResourceKey(
		key, ResourceDomain::Viewport, key_storage::ResourceScope::WindowLocal, windowId_);
	if (!normalized)
		return;
	try {
		const auto found = controller_->records.find(key.value);
		if (found == controller_->records.end())
			return;
		found->second.flags.set_flag(ViewportRecordFlag::capture_requested, false);
		found->second.flags.set_flag(ViewportRecordFlag::capture_release_requested, true);
		controller_->collect_dev_captures();
	} catch (...) {}
}

Result<TextureHandle> ViewPortManager::retain_dev_capture(ResourceKey key,
														  TextureHandle expected_capture) noexcept {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPublish));
	const auto normalized = key_storage::normalizeResourceKey(
		key, ResourceDomain::Viewport, key_storage::ResourceScope::WindowLocal, windowId_);
	if (!normalized)
		return unexpectedError(normalized.error());
	try {
		const auto found = controller_->records.find(key.value);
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
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void ViewPortManager::appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept {
	if (!controller_)
		return;
	try {
		devSystems::DevContainerMemoryAccumulator memory{};
		const auto addOwnedObject = [&memory](std::size_t bytes) noexcept {
			if (bytes == 0u)
				return;
			memory.liveBytes += bytes;
			memory.capacityBytes += bytes;
			++memory.objectCount;
			++memory.capacityCount;
		};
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
		memory.add(controller_->declarations);
		memory.add(controller_->occurrenceDeclarations);
		memory.add(controller_->demandRoots);
		memory.add(controller_->occurrenceClipStack);
		memory.add(controller_->retired_dev_captures);
		controller_->viewportInput.accumulateDevMemory(memory);
		const auto observeProvider = [&memory](const auto& controller) noexcept {
			if constexpr (requires { controller.appendProviderMemory(memory); })
				controller.appendProviderMemory(memory);
		};
		observeProvider(*controller_);
		for (const auto& production : controller_->productions) {
			memory.add(production.inputs);
			for (const auto& input : production.inputs)
				if (input.payload)
					addOwnedObject(input.payload->devOwnedBytes());
		}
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
			memory.add(record.state.inputs);
			memory.add(record.occurrences);
			addOwnedObject(record.state.nativeBinding.devOwnedBytes());
			addOwnedObject(record.state.prepareCallback.devOwnedBytes());
			if (record.state.typedCallback)
				addOwnedObject(record.state.typedCallback->devOwnedBytes());
			if (record.framePayload)
				addOwnedObject(record.framePayload->devOwnedBytes());
			memory.add(record.active.images);
			memory.add(record.active.commands);
			memory.add(record.active.textures);
			memory.add(record.previousTargets.images);
			memory.add(record.previousTargets.commands);
			memory.add(record.previousTargets.textures);
			memory.liveBytes += record.commonCompiler.liveBytes();
			memory.capacityBytes += record.commonCompiler.capacityBytes();
			if (record.commonRenderer) {
				addOwnedObject(sizeof(*record.commonRenderer));
				record.commonRenderer->appendDevMemorySamples(sink, &record.commonPrepared);
			}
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

static Result<storage::ResourceKey> viewportKey(ResourceKey key, WindowId window) noexcept {
	return key_storage::normalizeResourceKey(key, ResourceDomain::Viewport,
											 key_storage::ResourceScope::WindowLocal, window);
}

ResourceKey ViewPort::getKey() const noexcept {
	return state_ ? state_->key : ResourceKey{};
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
    return state_ ? TextureRef{.sourceKey = state_->key,
							   .handle = state_->texture,
							   .storageDomainIdentity = state_->storage->storageDomainIdentity(),
							   .sourceDomain = ResourceDomain::Viewport,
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
		state_->registry->productionLocks(state_->id) ||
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
		(state_->registry && (state_->registry->planningActive || state_->registry->productionLocks(state_->id))))
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportConfigure));
	if (state_->configurationRevision == UINT64_MAX)
		return unexpectedError(
			makeError(ErrorCode::StorageGenerationExhausted, ErrorSite::ViewportConfigure));
	if (state_->typedCallback || state_->native ||
		state_->colorFormat != storage::PixelFormat::Rgba8Srgb)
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
	return state_ && (state_->prepareCallback || state_->typedCallback);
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
	if (state_->typedCallback)
		return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid,
										 ErrorSite::ViewportConfigure));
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
	if (state_->typedCallback)
		return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid,
										 ErrorSite::ViewportConfigure));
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
		(state_->registry && (state_->registry->planningActive || state_->registry->productionLocks(state_->id))))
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
	const storage::ResourceKey key{storage::ResourceDomain::Internal,
								   ResourceKey{"flowui.viewport.controller"}.value, window};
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


Result<bool> ViewPortManager::create(ResourceKey key, const ViewPortCreateInfo& createInfo) noexcept
	try {
	return createInternal(key, createInfo, nullptr);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportCreate));
}

Result<bool> detail::renderer::ViewportManagerAccess::registerNative(ViewPortManager& viewports,
	ResourceKey key, const ViewPortCreateInfo& info, const ViewportOutputConfiguration& output,
	NativeViewportBinding binding) noexcept {
	if (!output.native || !binding)
		return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
	return viewports.createInternal(key, info, &output, {}, {}, nullptr, &binding);
}

ViewportCapabilities ViewPortManager::capabilities() const noexcept {
	if (!controller_)
		return {};
	return {.maximumExtent = controller_->maximumExtent,
			.nativeViewports = nativeViewportsAvailable(*controller_)};
}

Result<bool>
ViewPortManager::createInternal(ResourceKey key, const ViewPortCreateInfo& createInfo,
								const detail::renderer::ViewportOutputConfiguration* nativeOutput,
								detail::renderer::OwnedCommonViewportCallback callback,
								std::unique_ptr<detail::renderer::TypedViewportCallbackOwner> typedCallback,
								const CommonViewportSettings* typedSettings,
								detail::renderer::NativeViewportBinding* nativeBinding) noexcept
	try {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportCreate));
	if (controller_->preparing || controller_->planningActive)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportCreate));
	const auto normalized = viewportKey(key, windowId_);
	if (!normalized)
		return unexpectedError(normalized.error());
	const uint64_t keyValue = normalized->name;
	if (controller_->records.size() >= 4096 || createInfo.inputs.viewports.size() > 4096)
		return unexpectedError(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportCreate));
	if (controller_->records.contains(keyValue)) {
		return unexpectedError(
			makeError(ErrorCode::ViewportKeyCollision, ErrorSite::ViewportCreate));
	}
	const auto configuration = nativeOutput ? *nativeOutput : detail::renderer::ViewportOutputConfiguration{};
	const bool native = configuration.native;
	const auto format = configuration.format;
	const auto extraUsage = configuration.extraUsage;
	auto maximumExtent = controller_->maximumExtent;
	if (configuration.maximumExtent.drawable()) {
		maximumExtent.width = std::min(maximumExtent.width, configuration.maximumExtent.width);
		maximumExtent.height = std::min(maximumExtent.height, configuration.maximumExtent.height);
	}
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
	if (initialExtent.width > maximumExtent.width || initialExtent.height > maximumExtent.height) {
		if (createInfo.limitPolicy == ViewportLimitPolicy::Reject)
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
		initialExtent.width = std::min(initialExtent.width, maximumExtent.width);
		initialExtent.height = std::min(initialExtent.height, maximumExtent.height);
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
		auto [facadeIt, inserted] = controller_->facades.emplace(keyValue, ViewPort{});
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
			.key = key_storage::retainResourceKey(
				key.withDomain(ResourceDomain::Viewport).inWindow(windowId_)),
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
		record.state.maximumExtent = maximumExtent;
		record.state.prepareCallback = std::move(callback);
		if (typedSettings) {
			record.state.typedCallback = std::move(typedCallback);
			record.state.camera = typedSettings->camera;
			record.state.worldYAxis = typedSettings->worldYAxis;
			record.state.enableTextLayout = typedSettings->enableTextLayout;
		}
		record.state.sizingPolicy = createInfo.sizingPolicy;
		record.state.limitPolicy = createInfo.limitPolicy;
		record.resizeHysteresisPixels = createInfo.resizeHysteresisPixels;
		auto [recordIt, recordInserted] =
			controller_->records.emplace(keyValue, std::move(record));
		if (!recordInserted)
			throw FlowUiException(
				makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportCreate));
		for (uint32_t slot = 0; slot < targets.textures.size(); ++slot) {
			controller_->textureOwners.emplace(
				targets.textures[slot].packed(),
				manager_storage::ViewportTextureOwner{identity, slot});
		}
		storage_->system().clearDiagnosticMark(*normalized, 1u);
		if (nativeBinding)
			recordIt->second.state.nativeBinding = std::move(*nativeBinding);
		recordIt->second.active = std::move(targets);
		facadeIt->second.state_ = &recordIt->second.state;
		recordIt->second.facadeAddress = &facadeIt->second;
		synchronizeTargetFacade(*controller_, recordIt->second);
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
			controller_->facades.erase(keyValue);
		if (const auto it = controller_->records.find(keyValue);
			it != controller_->records.end()) {
			controller_->records.erase(it);
		}
		for (TextureHandle texture : targets.textures)
			controller_->textureOwners.erase(texture.packed());
		controller_->discardUnpublished(std::move(targets));
		throw;
	} catch (const FlowUiException& exception) {
		if (facadeInserted)
			controller_->facades.erase(keyValue);
		if (const auto it = controller_->records.find(keyValue);
			it != controller_->records.end()) {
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
			controller_->facades.erase(keyValue);
		if (const auto it = controller_->records.find(keyValue);
			it != controller_->records.end()) {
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

Result<ViewportImageSource> ViewPortManager::registerTyped(
	ResourceKey& key, const CommonViewportSettings& settings,
	std::unique_ptr<detail::renderer::TypedViewportCallbackOwner> callback) noexcept {
	const auto valid = detail::renderer::validateViewportCamera(settings.camera, settings.worldYAxis);
	if (!valid)
		return unexpectedError(valid.error());
	const auto normalized = viewportKey(key, windowId_);
	if (!normalized)
		return unexpectedError(normalized.error());
	const auto created = createInternal(key, ViewPortCreateInfo{
		.clearColor = settings.clearColor, .inputs = settings.inputs,
		.pixelExtent = settings.fixedPixelExtent, .preparationLimits = settings.preparationLimits,
		.sizingPolicy = settings.sizingPolicy, .limitPolicy = settings.limitPolicy,
		.resizeHysteresisPixels = settings.resizeHysteresisPixels}, nullptr, {},
		std::move(callback), &settings);
	if (!created)
		return unexpectedError(created.error());
	const auto& registered = controller_->records.find(normalized->name)->second;
	key = registered.state.key;
	return registered.facadeAddress->imageSource();
}

Result<manager_storage::ViewportRecord*> ViewPortManager::findTyped(
	ViewportImageSource source, const std::type_info& payloadType, ErrorSite site) const noexcept {
	if (!controller_ || !storage_)
		return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, site));
	if (source.window != windowId_ ||
		source.storageDomainIdentity != storage_->system().storageDomainIdentity() ||
		!source.producer || source.producer.index >= controller_->recordSlots.size())
		return unexpectedError(makeError(ErrorCode::ResourceHandleInvalid, site));
	auto* record = controller_->recordSlots[source.producer.index];
	if (!record || record->state.id != source.producer || !record->state.typedCallback ||
		record->state.typedCallback->payloadType() != payloadType)
		return unexpectedError(makeError(ErrorCode::ResourceHandleInvalid, site));
	return record;
}

Status ViewPortManager::setTypedCamera(ViewportImageSource source, const std::type_info& payloadType,
										ViewportCamera camera) noexcept try {
	const auto record = findTyped(source, payloadType, ErrorSite::ViewportConfigure);
	if (!record)
		return unexpectedError(record.error());
	auto& state = (*record)->state;
	if (controller_->preparing || controller_->planningActive)
		return unexpectedError(makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportConfigure));
	if (state.configurationRevision == UINT64_MAX)
		return unexpectedError(makeError(ErrorCode::StorageGenerationExhausted, ErrorSite::ViewportConfigure));
	const auto valid = detail::renderer::validateViewportCamera(camera, state.worldYAxis);
	if (!valid)
		return valid;
	state.storage->noteManagerMutation(state.window);
	state.camera = camera;
	++state.configurationRevision;
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportConfigure));
}

Status ViewPortManager::setTypedClearColor(ViewportImageSource source, const std::type_info& payloadType,
											   const std::array<float, 4>& color) noexcept try {
	const auto record = findTyped(source, payloadType, ErrorSite::ViewportConfigure);
	if (!record)
		return unexpectedError(record.error());
	return (*record)->facadeAddress->setClearColor(color[0], color[1], color[2], color[3]);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportConfigure));
}

Status ViewPortManager::setTypedInputs(ViewportImageSource source, const std::type_info& payloadType,
										ViewportInputSet inputs) noexcept {
	const auto record = findTyped(source, payloadType, ErrorSite::ViewportConfigure);
	if (!record)
		return unexpectedError(record.error());
	return (*record)->facadeAddress->setInputs(inputs);
}

Status ViewPortManager::removeTyped(ViewportImageSource source, const std::type_info& payloadType) noexcept {
	const auto record = findTyped(source, payloadType, ErrorSite::ViewportDestroy);
	if (!record)
		return unexpectedError(record.error());
	const auto removed = remove((*record)->state.key);
	if (!removed)
		return unexpectedError(removed.error());
	if (!*removed)
		return unexpectedError(makeError(ErrorCode::ViewportNotFound, ErrorSite::ViewportDestroy));
	return {};
}

Result<ViewportInputSnapshot> ViewPortManager::typedInput(ViewportImageSource source,
	const std::type_info& payloadType, uint32_t occurrence) const noexcept {
	const auto record = findTyped(source, payloadType, ErrorSite::ViewportLookup);
	if (!record)
		return unexpectedError(record.error());
	if (!controller_->declarationsOpen || occurrence == 0)
		return unexpectedError(makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportLookup));
	return controller_->viewportInput.input(source.producer, occurrence);
}

Result<TextureRef> ViewPortManager::typedTexture(ViewportImageSource source,
												   const std::type_info& payloadType) const noexcept {
	if (!controller_ || !controller_->declarationsOpen)
		return unexpectedError(makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
	const auto record = findTyped(source, payloadType, ErrorSite::ViewportLookup);
	if (!record)
		return unexpectedError(record.error());
	return (*record)->facadeAddress->textureRef();
}

Status ViewPortManager::declareTyped(ViewportImageSource source, const std::type_info& payloadType,
									   detail::renderer::ViewportPayloadSource payload, TextureRef* texture,
									   uint32_t occurrence, ViewportPresentation presentation) noexcept try {
	if (!controller_ || !controller_->declarationsOpen || controller_->preparing || controller_->planningActive)
		return unexpectedError(makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
	const auto found = findTyped(source, payloadType, ErrorSite::ViewportPrepare);
	if (!found)
		return unexpectedError(found.error());
	auto& record = **found;
	if ((texture && !occurrence) || (!texture && !payload.make) ||
		static_cast<uint8_t>(presentation.fit) > static_cast<uint8_t>(TextureFitMode::None))
		return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid,
			ErrorSite::ViewportPrepare, record.state.key.value, windowId_));
	auto& registry = *controller_;
	const bool newRecord = record.declarationEpoch == 0;
	if (texture && registry.occurrenceDeclarations.size() == registry.occurrenceDeclarations.capacity()) {
		if (registry.occurrenceDeclarations.size() >= 65536)
			return unexpectedError(makeError(ErrorCode::FrameCapacityExceeded, ErrorSite::ViewportPrepare));
		registry.occurrenceDeclarations.reserve(std::max(size_t{8}, registry.occurrenceDeclarations.size() * 2));
	}
	if (newRecord && registry.declarations.size() == registry.declarations.capacity())
		registry.declarations.reserve(std::max(size_t{8}, registry.declarations.size() * 2));
	std::unique_ptr<detail::renderer::ViewportPayloadOwner> staged{};
	if (payload.make && !record.framePayload)
		staged = ownViewportPayload(registry, payload);
#if FLOWUI_CONFIG_DEV_MODE
	else if (payload.make && !record.reportedDuplicatePayload) {
		devSystems::recordGlobalDevBreadcrumb(duplicateViewportPayload, record.payloadSupplier, occurrence);
		record.reportedDuplicatePayload = true;
	}
#endif
	if (newRecord) {
		registry.declarations.emplace_back(&record);
		record.declarationEpoch = registry.declarationEpoch;
	}
	if (texture)
		registry.occurrenceDeclarations.emplace_back(
			manager_storage::ViewportOccurrenceDeclaration{&record, texture, presentation, occurrence});
	if (staged) {
		record.framePayload = std::move(staged);
#if FLOWUI_CONFIG_DEV_MODE
		record.payloadSupplier = occurrence;
#endif
	}
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
}

void ViewPortManager::beginFrameDeclarations(uint64_t epoch) noexcept {
	if (!controller_)
		return;
	clearFrameDeclarations();
	controller_->declarationEpoch = epoch;
	controller_->declarationsOpen = epoch != 0;
}

void ViewPortManager::sealFrameDeclarations() noexcept {
	if (controller_)
		controller_->declarationsOpen = false;
}

void ViewPortManager::clearFrameDeclarations() noexcept {
	if (!controller_)
		return;
	controller_->declarationsOpen = false;
	ViewportUserCodeScope guard{controller_->preparing};
	for (auto* record : controller_->declarations) {
		record->framePayload.reset();
		record->declarationEpoch = 0;
#if FLOWUI_CONFIG_DEV_MODE
		record->payloadSupplier = 0;
		record->reportedDuplicatePayload = false;
#endif
	}
	controller_->declarations.clear();
	controller_->occurrenceDeclarations.clear();
	controller_->declarationEpoch = 0;
}

Result<bool> ViewPortManager::remove(ResourceKey key) noexcept try {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportDestroy));
	if (controller_->preparing || controller_->planningActive)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportDestroy));
	const auto normalized = viewportKey(key, windowId_);
	if (!normalized)
		return unexpectedError(normalized.error());
	const uint64_t keyValue = normalized->name;
	const auto it = controller_->records.find(keyValue);
	if (it == controller_->records.end())
		return false;
	if (it->second.declarationEpoch != 0)
		return unexpectedError(makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportDestroy));
	if (it->second.state.id.generation != UINT32_MAX)
		controller_->freeRecordSlots.reserve(controller_->freeRecordSlots.size() + 1);
	storage_->system().noteManagerMutation(windowId_);
#if FLOWUI_CONFIG_DEV_MODE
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
		if (production.snapshot.state == ViewportProductionState::Pending &&
			(production.snapshot.source.producer == it->second.state.id ||
			 std::ranges::find(production.inputs, it->second.state.id,
				 &manager_storage::ViewportProductionInput::producer) != production.inputs.end())) {
			production.snapshot.state = production.isolated ? ViewportProductionState::Canceled
																 : ViewportProductionState::Failed;
			production.snapshot.error =
				makeError(ErrorCode::ViewportNotFound, ErrorSite::ViewportDestroy);
			production.attemptEpoch = 0;
			releaseProductionInputs(*controller_, production);
		}
	if (it->second.facadeAddress)
		it->second.facadeAddress->state_ = nullptr;
	controller_->retireTargets(std::move(it->second.active));
	controller_->recordSlots[it->second.state.id.index] = nullptr;
	if (it->second.state.id.generation != UINT32_MAX)
		controller_->freeRecordSlots.emplace_back(it->second.state.id.index);
	controller_->records.erase(it);
	controller_->facades.erase(keyValue);
	return true;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportDestroy));
}

Result<bool> ViewPortManager::contains(ResourceKey key) const noexcept try {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportLookup));
	const auto normalized = viewportKey(key, windowId_);
	if (!normalized)
		return unexpectedError(normalized.error());
	return controller_->records.contains(normalized->name);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportLookup));
}
Result<ViewPort*> ViewPortManager::getViewPort(ResourceKey key) noexcept try {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportLookup));
	const auto normalized = viewportKey(key, windowId_);
	if (!normalized)
		return unexpectedError(normalized.error());
	const auto it = controller_->facades.find(normalized->name);
	return it == controller_->facades.end() ? nullptr : &it->second;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportLookup));
}
Result<const ViewPort*> ViewPortManager::getViewPort(ResourceKey key) const noexcept try {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportLookup));
	const auto normalized = viewportKey(key, windowId_);
	if (!normalized)
		return unexpectedError(normalized.error());
	const auto it = controller_->facades.find(normalized->name);
	return it == controller_->facades.end() ? nullptr : &it->second;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportLookup));
}
Result<TextureRef> ViewPortManager::getTexture(ResourceKey key) const noexcept try {
	if (!controller_ || !storage_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportLookup));
	const auto normalized = viewportKey(key, windowId_);
	if (!normalized)
		return unexpectedError(normalized.error());
	const auto it = controller_->records.find(normalized->name);
	if (it == controller_->records.end()) {
		if (storage_->system().markDiagnosticOnce(*normalized, 1u)) {
			key_storage::reportResourceRequestFailure(
				ErrorEventView{
				.error = makeError(ErrorCode::ViewportNotFound, ErrorSite::ViewportLookup,
								   normalized->name),
				.kind = ErrorEventKind::Resolved,
				.resolution = missingPolicy_ == MissingVisualPolicy::SkipVisual
								  ? ErrorResolution::Skipped
								  : ErrorResolution::UsedFallback,
			},
				key.withDomain(ResourceDomain::Viewport).inWindow(windowId_));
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
#if FLOWUI_CONFIG_DEV_MODE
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
		record.occurrences.clear();
		record.productionInput = nullptr;
	}
	controller_->recordOrder.clear();
	controller_->demandRoots.clear();
}

void ViewPortManager::prepareFrameTargets(Clay_RenderCommandArray& commands, float scaleX,
										  float scaleY, LogicalExtent2D hostExtent, uint64_t offscreenEpoch) {
	if (!controller_)
		throw FlowUiException(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare));
	resetFrameTracking();
	if (!std::isfinite(scaleX) || !std::isfinite(scaleY) || scaleX <= 0 || scaleY <= 0)
		throw FlowUiException(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
	const float sx = scaleX;
	const float sy = scaleY;
	const auto eligibleProduction = [&](const manager_storage::ViewportProductionRecord& production) {
		return production.snapshot.state == ViewportProductionState::Pending &&
			((offscreenEpoch && controller_->selectedOffscreenIsolated)
				? production.ticket.value == controller_->selectedOffscreenProduction : !production.isolated);
	};
	if (offscreenEpoch)
		for (auto& pending : controller_->productions)
			if (eligibleProduction(pending))
				pending.attemptEpoch = offscreenEpoch;
	auto& declarations = controller_->occurrenceDeclarations;
	std::ranges::sort(declarations, std::ranges::less{},
		&manager_storage::ViewportOccurrenceDeclaration::occurrence);
	if (const auto duplicate = std::ranges::adjacent_find(declarations, std::ranges::equal_to{},
			&manager_storage::ViewportOccurrenceDeclaration::occurrence); duplicate != declarations.end())
		throw FlowUiException(makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare,
			duplicate->producer->state.key.value, windowId_));
	std::ranges::sort(declarations, std::ranges::less{}, &manager_storage::ViewportOccurrenceDeclaration::texture);
	auto& clips = controller_->occurrenceClipStack;
	clips.clear();
	constexpr float clipGuard = 1.0e30f;
	clips.emplace_back(hostExtent.width > 0 && hostExtent.height > 0
		? ViewportRect{0, 0, hostExtent.width, hostExtent.height}
		: ViewportRect{-clipGuard, -clipGuard, 2 * clipGuard, 2 * clipGuard});
	controller_->demandRoots.reserve(controller_->records.size());
	const auto demand = [this](manager_storage::ViewportRecord& record) {
		if (record.flags.has_flag(ViewportRecordFlag::referenced_this_frame))
			return;
		controller_->demandRoots.emplace_back(&record);
		record.flags.set_flag(ViewportRecordFlag::referenced_this_frame, true);
	};

	struct ReferencedCommand {
		TextureRef* texture = nullptr;
		manager_storage::ViewportRecord* viewport = nullptr;
	};
	std::vector<ReferencedCommand> referencedCommands{};
	referencedCommands.reserve(static_cast<size_t>(std::max(0, commands.length)));

	for (int32_t commandIndex = 0; commandIndex < commands.length; ++commandIndex) {
		Clay_RenderCommand& command = commands.internalArray[commandIndex];
		const auto& bounds = command.boundingBox;
		if (command.commandType == CLAY_RENDER_COMMAND_TYPE_SCISSOR_START) {
			const auto clipped = intersection(clips.back(), {bounds.x, bounds.y, bounds.width, bounds.height});
			clips.emplace_back(clipped);
			continue;
		}
		if (command.commandType == CLAY_RENDER_COMMAND_TYPE_SCISSOR_END) {
			if (clips.size() > 1)
				clips.pop_back();
			continue;
		}
		if (command.commandType != CLAY_RENDER_COMMAND_TYPE_IMAGE)
			continue;
		auto* ref = reinterpret_cast<TextureRef*>(command.renderData.image.imageData);
		const auto declaration = std::ranges::lower_bound(declarations, ref,
			std::ranges::less{}, &manager_storage::ViewportOccurrenceDeclaration::texture);
		const auto found = declaration != declarations.end() && declaration->texture == ref;
		if (found && (declaration->occurrence != command.id || declaration->emitted ||
			!ref->handle || ref->handle != declaration->producer->state.texture))
			throw FlowUiException(makeError(ErrorCode::ViewportConfigurationInvalid,
				ErrorSite::ViewportPrepare, declaration->producer->state.key.value, windowId_));
		if (ref && ref->storageDomainIdentity != 0 &&
			ref->storageDomainIdentity != storage_->system().storageDomainIdentity())
			throw FlowUiException(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
		if (!ref || !ref->handle)
			continue;
		const auto owner = controller_->textureOwners.find(ref->handle.packed());
		if (owner == controller_->textureOwners.end())
			continue;
		auto* record = owner->second.producer.index < controller_->recordSlots.size()
						   ? controller_->recordSlots[owner->second.producer.index]
						   : nullptr;
		if (!record || record->state.id != owner->second.producer)
			continue;
		if (found) {
			if (declaration->producer != record)
				throw FlowUiException(makeError(ErrorCode::ViewportConfigurationInvalid,
					ErrorSite::ViewportPrepare, record->state.key.value, windowId_));
			declaration->emitted = true;
		}
		if (record->state.typedCallback) {
			const ViewportRect uiBounds{bounds.x, bounds.y, bounds.width, bounds.height};
			if (!std::isfinite(bounds.x) || !std::isfinite(bounds.y) || !std::isfinite(bounds.width) ||
				!std::isfinite(bounds.height) || bounds.width < 0 || bounds.height < 0)
				throw FlowUiException(makeError(ErrorCode::ViewportConfigurationInvalid,
					ErrorSite::ViewportPrepare, record->state.key.value, windowId_));
			const auto clip = intersection(uiBounds, clips.back());
			if (clip.width <= 0 || clip.height <= 0)
				continue;
			if (found) {
				if (ref->fitMode != declaration->presentation.fit)
					throw FlowUiException(makeError(ErrorCode::ViewportConfigurationInvalid,
						ErrorSite::ViewportPrepare, record->state.key.value, windowId_));
				record->occurrences.emplace_back(ViewportImageOccurrence{
					.bounds = uiBounds, .clip = clip, .uiToPixelScale = {sx, sy},
					.occurrence = command.id, .fit = ref->fitMode,
					.captureOnPress = declaration->presentation.capturePointerOnPress});
			}
		}

		if (!record->flags.has_flag(ViewportRecordFlag::referenced_this_frame)) {
			demand(*record);
			if (record->state.sizingPolicy == ViewportSizingPolicy::FollowLargestUiUse) {
				record->desiredWidth = 0;
				record->desiredHeight = 0;
			}
		}

		if (record->state.sizingPolicy == ViewportSizingPolicy::FollowLargestUiUse) {
			const auto dimension = [&record](float logical, float scale,
											 uint32_t maximum) -> uint32_t {
				const double demand = std::ceil(static_cast<double>(logical) * scale);
				if (!std::isfinite(demand) || demand < 0)
					throw FlowUiException(makeError(ErrorCode::ViewportConfigurationInvalid,
													ErrorSite::ViewportPrepare));
				const double quantized = std::max(8.0, std::ceil(demand / 8) * 8);
				if (quantized > maximum) {
					if (record->state.limitPolicy ==
						ViewportLimitPolicy::ClampToCapabilities)
						return maximum;
					throw FlowUiException(makeError(ErrorCode::ViewportConfigurationInvalid,
													ErrorSite::ViewportPrepare));
				}
				return static_cast<uint32_t>(quantized);
			};
			record->desiredWidth =
				std::max(record->desiredWidth, dimension(command.boundingBox.width, sx,
																record->state.maximumExtent.width));
			record->desiredHeight =
				std::max(record->desiredHeight,
				dimension(command.boundingBox.height, sy, record->state.maximumExtent.height));
		}

		referencedCommands.emplace_back(ReferencedCommand{ref, record});
	}

	controller_->recordOrder.reserve(controller_->records.size());
	for (auto& production : controller_->productions) {
		if (!eligibleProduction(production))
			continue;
		production.plannedGeneration = controller_->planningGeneration;
		auto* producer = controller_->recordSlots[production.snapshot.source.producer.index];
		if (!producer || producer->state.id != production.snapshot.source.producer)
			throw FlowUiException(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
		demand(*producer);
		producer->desiredWidth = std::max(producer->desiredWidth, production.requestedExtent.width);
		producer->desiredHeight =
			std::max(producer->desiredHeight, production.requestedExtent.height);
		for (const auto& input : production.inputs) {
			if (input.producer.index >= controller_->recordSlots.size())
				throw FlowUiException(makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
			auto* dependency = controller_->recordSlots[input.producer.index];
			if (!dependency || dependency->state.id != input.producer)
				throw FlowUiException(makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
			dependency->productionInput = &input;
		}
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
				const bool exceeds = record.desiredWidth > producer->state.maximumExtent.width ||
									 record.desiredHeight > producer->state.maximumExtent.height;
				if (exceeds && producer->state.limitPolicy == ViewportLimitPolicy::Reject)
					throw FlowUiException(makeError(ErrorCode::ViewportConfigurationInvalid,
													ErrorSite::ViewportPrepare));
				producer->desiredWidth =
					std::max(producer->desiredWidth,
							 std::min(record.desiredWidth, producer->state.maximumExtent.width));
				producer->desiredHeight =
					std::max(producer->desiredHeight,
							 std::min(record.desiredHeight, producer->state.maximumExtent.height));
			}
			producer->flags.set_flag(ViewportRecordFlag::referenced_this_frame, true);
			if (producer->planningVisit != 2 || grew)
				self(self, *producer, depth + 1);
		}
		record.planningVisit = 2;
		if (!alreadyOrdered)
			controller_->recordOrder.emplace_back(&record);
	};
	for (auto* record : controller_->demandRoots)
		visit(visit, *record, 0);
	for (auto* record : controller_->recordOrder) {
		const bool hasPayload = record->productionInput ? bool(record->productionInput->payload) : bool(record->framePayload);
		if (record->state.typedCallback && record->state.typedCallback->requiresPayload() && !hasPayload)
			throw FlowUiException(makeError(ErrorCode::ViewportPayloadMissing, ErrorSite::ViewportPrepare,
				record->state.key.value, windowId_));
	}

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
		auto* record = owner->second.producer.index < controller_->recordSlots.size()
						   ? controller_->recordSlots[owner->second.producer.index]
						   : nullptr;
		if (!record || record->state.id != owner->second.producer ||
			record->active.textures.empty())
			continue;
		const uint32_t slot = frameSlot % record->active.textures.size();
		ref->handle = record->active.textures[slot];
		ref->sourceWidth = static_cast<int32_t>(record->active.images[slot].width);
		ref->sourceHeight = static_cast<int32_t>(record->active.images[slot].height);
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
								   manager_storage::ViewportTextureOwner{record.state.id, slot});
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
		(void)storage_->system().removeManagerRecord(
			storage::ResourceKey{storage::ResourceDomain::Internal,
								 ResourceKey{"flowui.viewport.controller"}.value, windowId_},
			storage::ResourceKind::Viewport);
	}
	controller_ = nullptr;
	controllerHandle_ = 0;
	windowId_ = InvalidWindowId;
	storage_ = nullptr;
	missingPolicy_ = MissingVisualPolicy::UseFallbackTexture;
}

} // namespace FlowUi
