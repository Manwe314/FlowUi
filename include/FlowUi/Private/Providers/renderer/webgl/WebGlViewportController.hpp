#pragma once

#include "FlowUi/Private/Core/Service/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Private/Core/Service/managers/viewports/ViewportRegistry.hpp"
#include "FlowUi/Private/Core/Runtime/memory/StorageCalculations.hpp"
#include "FlowUi/Private/Providers/renderer/webgl/WebGlViewportTypes.hpp"

namespace FlowUi::detail::webgl {

/** Actual storage-backed viewport targets and semantic encoding for WebGL. */
class WebGlViewportController final : public detail::manager_storage::ViewportRegistry {
public:
	WebGlViewportController(detail::storage::ActiveStorageSystem& storageSystem,
							WebGlDeviceContext& context, WindowId owningWindow, uint32_t frameCount)
		: ViewportRegistry(storageSystem, owningWindow, frameCount), context_(&context) {
		if (context.domainIdentity != storageSystem.graphicsDomainIdentity() ||
			context.deviceEpoch != storageSystem.graphicsDeviceEpoch())
			throw FlowUiException(makeError(ErrorCode::RendererGenerationStale,
											ErrorSite::ViewportManagerInitialize));
	}
	~WebGlViewportController() noexcept {
		for (auto& [key, record] : records) {
			destroyEncoder(record);
			discardUnpublished(std::move(record.active));
			discardUnpublished(std::move(record.previousTargets));
		}
		for (auto& generation : retired) {
			if (generation.referencesReleased)
				generation.targets.textures.clear();
			discardUnpublished(std::move(generation.targets));
		}
	}
	[[nodiscard]] detail::manager_storage::ViewportTargetGeneration
	buildTargets(uint32_t width, uint32_t height, detail::storage::PixelFormat format,
				 detail::storage::ImageUsage extraUsage = detail::storage::ImageUsage::None) {
		if (context_->domainIdentity != storage->graphicsDomainIdentity() ||
			context_->deviceEpoch != storage->graphicsDeviceEpoch() || width == 0 || height == 0 ||
			width > INT32_MAX || height > INT32_MAX ||
			format != detail::storage::PixelFormat::Rgba8Srgb)
			throw FlowUiException(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
		if (nextGeneration == UINT64_MAX)
			throw FlowUiException(
				makeError(ErrorCode::ViewportGenerationExhausted, ErrorSite::ViewportCreate));
		detail::manager_storage::ViewportTargetGeneration generation;
		generation.generation = nextGeneration++;
		generation.images.reserve(framesInFlight);
		generation.commands.reserve(framesInFlight);
		generation.textures.reserve(framesInFlight);
		try {
			for (uint32_t frameSlot = 0; frameSlot < framesInFlight; ++frameSlot) {
				generation.images.emplace_back(createImage(width, height, format, extraUsage));
				generation.commands.emplace_back(
					WebGlViewportFrameCommands{generation.generation, frameSlot});
				generation.textures.emplace_back(storage->createAnonymousTexture(
					{.imageView = generation.images.back().view,
					 .sampler = sampler,
					 .sourceWidth = static_cast<int32_t>(width),
					 .sourceHeight = static_cast<int32_t>(height)}));
			}
			return generation;
		} catch (...) {
			discardUnpublished(std::move(generation));
			throw;
		}
	}
	void
	discardUnpublished(detail::manager_storage::ViewportTargetGeneration&& generation) noexcept {
		for (const auto texture : generation.textures)
			try {
				if (texture)
					storage->releaseAnonymousTexture(texture);
			} catch (...) {
				::FlowUi::detail::terminateForFatalError(
					makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportDestroy));
			}
		generation.textures.clear();
		for (auto& image : generation.images)
			releaseImage(image);
		generation.images.clear();
		generation.commands.clear();
		generation.generation = 0;
	}
	void reserveRetirement() { retired.reserve(retired.size() + 1); }
	void retireTargets(detail::manager_storage::ViewportTargetGeneration&& generation) {
		if (retired.size() == retired.capacity())
			reserveRetirement();
		retired.emplace_back(
			detail::manager_storage::RetiredViewportGeneration{std::move(generation)});
		for (const auto texture : retired.back().targets.textures) {
			textureOwners.erase(texture.packed());
			storage->releaseAnonymousTexture(texture);
		}
		retired.back().referencesReleased = true;
	}
	void collectRetired() {
		for (auto retiredGeneration = retired.begin(); retiredGeneration != retired.end();) {
			if (!retiredGeneration->referencesReleased) {
				for (const auto texture : retiredGeneration->targets.textures)
					storage->releaseAnonymousTexture(texture);
				retiredGeneration->referencesReleased = true;
			}
			const bool complete = std::all_of(
				retiredGeneration->targets.textures.begin(),
				retiredGeneration->targets.textures.end(), [this](TextureHandle texture) {
					return storage->textureRetirementComplete(texture);
				});
			if (!complete) {
				++retiredGeneration;
				continue;
			}
			retiredGeneration->targets.textures.clear();
			discardUnpublished(std::move(retiredGeneration->targets));
			retiredGeneration = retired.erase(retiredGeneration);
		}
	}
	void destroyEncoder(detail::manager_storage::ViewportRecord& record) noexcept {
		record.commonPrepared = {};
		record.commonPreparedValid = false;
		record.commonRenderer.reset();
	}
	void prepareEncoder(detail::manager_storage::ViewportRecord& record, WebGlUiEncoder& source) {
		if (!record.commonRenderer)
			record.commonRenderer = std::make_unique<WebGlUiEncoder>();
		record.commonRenderer->windowId = source.windowId;
	}
	void prepareTargetCommands(detail::manager_storage::ViewportRecord& record,
							   const detail::storage::FrameToken& frame) {
		if (frame.domainIdentity != storage->storageDomainIdentity() || frame.window != window ||
			frame.frameSlot >= record.active.commands.size())
			throw FlowUiException(
				makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
		const auto& commands = record.active.commands[frame.frameSlot];
		if (commands.generation != record.active.generation ||
			commands.frameSlot != frame.frameSlot)
			throw FlowUiException(
				makeError(ErrorCode::ViewportGenerationIncomplete, ErrorSite::ViewportPrepare));
	}
	void encodeCommon(detail::manager_storage::ViewportRecord& record,
					  const detail::storage::FrameToken& frame) {
		if (context_->domainIdentity != storage->graphicsDomainIdentity() ||
			context_->deviceEpoch != storage->graphicsDeviceEpoch() || !record.commonRenderer ||
			record.commonRenderer->windowId != frame.window ||
			frame.domainIdentity != storage->storageDomainIdentity())
			throw FlowUiException(
				makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
		if (!record.commonPacket)
			throw FlowUiException(
				makeError(ErrorCode::PreparedFrameStale, ErrorSite::ViewportPrepare));
		const auto& packet = record.commonPacket->view();
		const auto valid = detail::render::validatePacketTarget(packet, record.commonTarget);
		if (!valid)
			throw FlowUiException(valid.error());
		for (const auto& resource : packet.resources) {
			if (!resource.texture)
				continue;
			if (resource.role == detail::render::PacketResourceRole::GlyphDistanceFieldAtlas) {
				const auto source = storage->nativeTextureSource(resource.texture);
				if (!source || source->state != detail::storage::ResourceState::Ready ||
					source->pendingTransfers != 0u ||
					source->viewDesc.type != detail::storage::ImageType::Image2DArray ||
					source->viewDesc.arrayLayerCount < resource.logicalLayerCount ||
					source->viewDesc.format != detail::storage::PixelFormat::Rgba8Unorm)
					throw FlowUiException(
						makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
			}
			const std::array uses{detail::storage::useOf(resource.texture)};
			storage->trackUses(frame, uses);
		}
		record.commonPrepared.packet = packet;
		record.commonPrepared.epoch = frame.epoch;
		record.commonPrepared.instanceCount = static_cast<uint32_t>(packet.primitives.size());
		record.commonPrepared.originatingFrameSlot = frame.frameSlot;
		record.commonPreparedValid = true;
	}

private:
	[[nodiscard]] WebGlViewportImageResource createImage(uint32_t width, uint32_t height,
														 detail::storage::PixelFormat format,
														 detail::storage::ImageUsage extraUsage) {
		WebGlViewportImageResource image;
		try {
			image.image = storage->createImage(
				{.width = width,
				 .height = height,
				 .format = format,
				 .usage = detail::storage::ImageUsage::Sampled |
						  detail::storage::ImageUsage::ColorAttachment |
						  detail::storage::ImageUsage::TransferSource |
						  detail::storage::ImageUsage::TransferDestination | extraUsage,
				 .memory = detail::storage::MemoryPreference::DeviceLocal,
				 .sharing = detail::storage::ResourceSharing::WindowLocal,
				 .access = detail::storage::AccessMode::GpuWrite,
				 .window = window});
			image.view = storage->createImageView(image.image, {.format = format});
			image.width = width;
			image.height = height;
			return image;
		} catch (...) {
			releaseImage(image);
			throw;
		}
	}
	void releaseImage(WebGlViewportImageResource& image, uint64_t serial = 0) noexcept {
		try {
			if (image.view)
				storage->releaseImageView(image.view, serial);
			if (image.image)
				storage->releaseImage(image.image, serial);
			image = {};
		} catch (...) {
			::FlowUi::detail::terminateForFatalError(
				makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportDestroy));
		}
	}
	WebGlDeviceContext* context_ = nullptr;
};
} // namespace FlowUi::detail::webgl
