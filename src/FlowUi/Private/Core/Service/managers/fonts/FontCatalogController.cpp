#include "FlowUi/Private/Core/Service/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Contracts/resources/common/Rgba8Image.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>

#include "FlowUi/Public/Core/Service/managers/FontManager.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/memory/DevExternalMemoryScope.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#endif

namespace FlowUi::detail::manager_storage {

namespace storage = detail::storage;

namespace {

uint32_t nextLayerCapacity(uint32_t current, uint32_t required) {
	uint32_t capacity = std::max(current, FontManager::kInitialAtlasLayerCapacity);
	while (capacity < required) {
		if (capacity > std::numeric_limits<uint32_t>::max() - FontManager::kAtlasLayerGrowthStep) {
			throw FlowUiException(makeError(ErrorCode::FontAtlasCapacityExceeded, ErrorSite::FontPublishAtlas));
		}
		capacity += FontManager::kAtlasLayerGrowthStep;
	}
	return capacity;
}

#if FLOWUI_CONFIG_DEV_MODE
void release_dev_atlas_layers(storage::ActiveStorageSystem& storage_system,
							  std::span<const FontManager::DevAtlasLayerView> layers) noexcept {
	for (const auto& layer : layers) {
		try {
			if (layer.texture)
				storage_system.releaseAnonymousTexture(layer.texture);
		} catch (...) {}
		try {
			if (layer.image_view)
				storage_system.releaseImageView(layer.image_view);
		} catch (...) {}
	}
}

[[nodiscard]] Result<FontManager::DevAtlasLayerView>
create_dev_atlas_layer(storage::ActiveStorageSystem& storage_system, storage::ImageHandle image,
					   storage::SamplerHandle sampler, uint32_t layer_index,
					   uint32_t atlas_size) noexcept {
	storage::ImageViewHandle image_view{};
	try {
		image_view =
			storage_system.createImageView(image, storage::ImageViewDesc{
													  .type = storage::ImageType::Image2D,
													  .format = storage::PixelFormat::Rgba8Unorm,
													  .baseArrayLayer = layer_index,
													  .arrayLayerCount = 1,
													  .opaque_alpha = true,
												  });
		const auto texture = storage_system.createAnonymousTexture(storage::TextureViewDesc{
			.imageView = image_view,
			.sampler = sampler,
			.sourceWidth = static_cast<int32_t>(atlas_size),
			.sourceHeight = static_cast<int32_t>(atlas_size),
		});
		return FontManager::DevAtlasLayerView{
			.texture = texture, .image_view = image_view, .layer_index = layer_index};
	} catch (const FlowUiException& exception) {
		try {
			if (image_view)
				storage_system.releaseImageView(image_view);
		} catch (...) {}
		return unexpectedError(exception.error());
	} catch (...) {
		try {
			if (image_view)
				storage_system.releaseImageView(image_view);
		} catch (...) {}
		return unexpectedError(
			makeError(ErrorCode::ResourceCreationFailed, ErrorSite::FontPublishAtlas));
	}
}
#endif

} // namespace

FrameAtlasPublication::FrameAtlasPublication(storage::ActiveStorageSystem& storageSystem,
											 const storage::TextureViewDesc& description)
	: storage_(&storageSystem) {
	texture_ = storage_->createAnonymousTexture(description);
}

FrameAtlasPublication::~FrameAtlasPublication() noexcept {
	try {
		storage_->releaseAnonymousTexture(texture_);
	} catch (...) {
		detail::reportErrorEvent(
			{.error = detail::currentExceptionError(ErrorSite::FontPublishAtlas),
			 .kind = ErrorEventKind::Reported});
	}
}

FrameAtlasLease::~FrameAtlasLease() noexcept {
	release();
}

FrameAtlasLease::FrameAtlasLease(FrameAtlasLease&& other) noexcept
	: generation_(std::exchange(other.generation_, nullptr)) {}

FrameAtlasLease& FrameAtlasLease::operator=(FrameAtlasLease&& other) noexcept {
	if (this != &other) {
		release();
		generation_ = std::exchange(other.generation_, nullptr);
	}
	return *this;
}

Result<FrameAtlasLease> FrameAtlasLease::acquire(AtlasCaptureGeneration& generation) noexcept {
	if (generation.activeCaptures == std::numeric_limits<uint64_t>::max())
		return unexpectedError(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::FontPublishAtlas));
	FrameAtlasLease lease;
	lease.generation_ = &generation;
	++generation.activeCaptures;
	return lease;
}

TextureHandle FrameAtlasLease::texture() const noexcept {
	return generation_ ? generation_->publication.texture() : TextureHandle{};
}

void FrameAtlasLease::release() noexcept {
	if (auto* generation = std::exchange(generation_, nullptr))
		--generation->activeCaptures;
}

void FontCatalogController::collectCaptureGenerations() noexcept {
	std::erase_if(retiredCaptureGenerations,
				  [](const auto& generation) noexcept { return generation->activeCaptures == 0; });
}

Result<FrameAtlasLease> FontCatalogController::captureAtlas() noexcept {
	collectCaptureGenerations();
	if (!currentCaptureGeneration)
		return FrameAtlasLease{};
	if (captureCount == std::numeric_limits<uint64_t>::max())
		return unexpectedError(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::FontPublishAtlas));
	auto lease = FrameAtlasLease::acquire(*currentCaptureGeneration);
	if (lease)
		++captureCount;
	return lease;
}

FontCatalogController::FontCatalogController(storage::ActiveStorageSystem& storageSystem,
											 uint32_t atlasSize)
	: storage(&storageSystem), atlasSizeHint(atlasSize) {
	if (atlasSize == 0) throw FlowUiException(makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::FontManagerInitialize));
	retiredCaptureGenerations.reserve(maxCaptureGenerations);
	const storage::StringId name = storageSystem.intern("flowui.font.atlas.sampler");
	atlasSampler = storageSystem.acquireSampler(storage::SamplerDesc{
		.debugName = name,
		.minFilter = storage::FilterMode::Linear,
		.magFilter = storage::FilterMode::Linear,
		.addressU = storage::AddressMode::ClampToEdge,
		.addressV = storage::AddressMode::ClampToEdge,
		.addressW = storage::AddressMode::ClampToEdge,});
	refreshBorrowedAtlas();
}

FontCatalogController::~FontCatalogController() noexcept {
	if (!storage)
		return;
	if ((currentCaptureGeneration && currentCaptureGeneration->activeCaptures != 0) ||
		std::any_of(
			retiredCaptureGenerations.begin(), retiredCaptureGenerations.end(),
			[](const auto& generation) noexcept { return generation->activeCaptures != 0; }))
		detail::terminateForFatalError(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::FontPublishAtlas));
	retiredCaptureGenerations.clear();
	currentCaptureGeneration.reset();
#if FLOWUI_CONFIG_DEV_MODE
	release_dev_atlas_layers(*storage, dev_atlas_layers);
#endif
	try {
		if (atlasTexture)
			storage->releaseAnonymousTexture(atlasTexture);
	} catch (...) {}
	try {
		if (atlasView)
			storage->releaseImageView(atlasView);
	} catch (...) {}
	try {
		if (atlasImage)
			storage->releaseImage(atlasImage);
	} catch (...) {}
	try {
		if (atlasSampler)
			storage->releaseSampler(atlasSampler);
	} catch (...) {}
}

void FontCatalogController::refreshBorrowedAtlas() {
	borrowedAtlas = {};
	borrowedAtlas.width = atlasSizeHint;
	borrowedAtlas.height = atlasSizeHint;
	borrowedAtlas.layersUsed = static_cast<uint32_t>(atlasLayerPixels.size());
}

void FontCatalogController::discard_atlas_layers(size_t layer_count) noexcept {
	if (layer_count >= atlasLayerPixels.size())
		return;
#if FLOWUI_CONFIG_DEV_MODE
	if (layer_count < dev_atlas_layers.size()) {
		release_dev_atlas_layers(*storage, std::span(dev_atlas_layers).subspan(layer_count));
		dev_atlas_layers.resize(layer_count);
	}
#endif
	startupUploads_.truncate(layer_count);
	atlasLayerPixels.resize(layer_count);
	borrowedAtlas.layersUsed = static_cast<uint32_t>(layer_count);
	++catalogRevision;
}

void FontCatalogController::uploadLayerTransactional(uint32_t layer,
													 const std::vector<uint8_t>& rgbaPixels) {
	const auto layerByteSize = detail::rgba8ByteSize(atlasSizeHint, atlasSizeHint);
	if (!layerByteSize.valid || rgbaPixels.size() != layerByteSize.value) {
		throw FlowUiException(
			makeError(ErrorCode::AssetPayloadInvalid, ErrorSite::FontPublishAtlas));
	}
	const uint64_t layerBytes64 = static_cast<uint64_t>(layerByteSize.value);
	if (layer != atlasLayerPixels.size()) {
		detail::terminateForFatalError(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::FontPublishAtlas));
	}
	const uint32_t requiredLayers = layer + 1u;
	const uint32_t currentCapacity = borrowedAtlas.layersCapacity;
	const uint32_t candidateCapacity = nextLayerCapacity(currentCapacity, requiredLayers);
	std::vector<uint8_t> pending_pixels(rgbaPixels);
	atlasLayerPixels.reserve(candidateCapacity);
	startupUploads_.reserve(candidateCapacity);
	storage::UploadTicket candidateTicket{};
	if (atlasImage && requiredLayers <= currentCapacity &&
		!storage->imageSnapshotPinned(atlasImage)) {
		const storage::StringId name = storage->intern("flowui.font.atlas.layer");
		storage::BlobHandle blob{};
#if FLOWUI_CONFIG_DEV_MODE
		dev_atlas_layers.reserve(candidateCapacity);
		FontManager::DevAtlasLayerView preview{};
#endif
		try {
#if FLOWUI_CONFIG_DEV_MODE
			auto created =
				create_dev_atlas_layer(*storage, atlasImage, atlasSampler, layer, atlasSizeHint);
			if (!created)
				throw FlowUiException(created.error());
			preview = *created;
#endif
			blob = storage->createBlob(std::as_bytes(std::span(rgbaPixels)), name);
			candidateTicket = storage->enqueueUpload(storage::UploadRequest{
				.byteCount = rgbaPixels.size(),
				.imageRegion =
					storage::ImageRegion{
						.width = atlasSizeHint,
						.height = atlasSizeHint,
						.depth = 1,
						.baseArrayLayer = layer,
						.layerCount = 1,
					},
				.source = blob,
				.destinationImage = atlasImage,
				.destination = storage::UploadDestination::Image,
				.releaseSourceWhenComplete = true,
			});
			blob = {};
		} catch (...) {
#if FLOWUI_CONFIG_DEV_MODE
			release_dev_atlas_layers(*storage, std::span(&preview, 1));
#endif
			if (blob)
				storage->releaseBlob(blob);
			throw;
		}
		atlasLayerPixels.emplace_back(std::move(pending_pixels));
#if FLOWUI_CONFIG_DEV_MODE
		dev_atlas_layers.emplace_back(preview);
#endif
		borrowedAtlas.layersUsed = requiredLayers;
		startupUploads_.publish(candidateTicket, atlasImage, layer);
		return;
	}

	if (layerBytes64 > std::numeric_limits<size_t>::max() / candidateCapacity) {
		throw FlowUiException(
			makeError(ErrorCode::ArithmeticOverflow, ErrorSite::FontPublishAtlas));
	}
	collectCaptureGenerations();
	const size_t existingCaptureGenerations =
		retiredCaptureGenerations.size() + (currentCaptureGeneration ? 1u : 0u);
	if (captureGenerationLimit > maxCaptureGenerations ||
		existingCaptureGenerations >= captureGenerationLimit ||
		captureGenerationCreations == std::numeric_limits<uint64_t>::max())
		throw FlowUiException(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::FontPublishAtlas));
	const size_t candidateBytes = static_cast<size_t>(layerBytes64 * candidateCapacity);
	std::vector<std::byte> combined(candidateBytes, std::byte{0});
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	devSystems::DevExternalMemoryScope combinedMemory(
		devMemoryRecorder, devSystems::memory_sources::kFontAtlasCombine.id, combined.size());
#endif
	for (size_t existing = 0; existing < atlasLayerPixels.size(); ++existing) {
		std::memcpy(combined.data() + existing * static_cast<size_t>(layerBytes64),
					atlasLayerPixels[existing].data(), static_cast<size_t>(layerBytes64));
	}
	std::memcpy(combined.data() + static_cast<size_t>(layer) * static_cast<size_t>(layerBytes64),
				rgbaPixels.data(), static_cast<size_t>(layerBytes64));

	storage::ImageHandle candidateImage{};
	storage::ImageViewHandle candidateView{};
	TextureHandle candidateTexture{};
	std::unique_ptr<AtlasCaptureGeneration> candidateCaptureGeneration;
	storage::BlobHandle candidateBlob{};
#if FLOWUI_CONFIG_DEV_MODE
	std::vector<FontManager::DevAtlasLayerView> candidate_preview_layers{};
	candidate_preview_layers.reserve(candidateCapacity);
#endif
	Font::AtlasPublication candidate_atlas{};
	const storage::StringId name = storage->intern("flowui.font.atlas");
	try {
		candidateImage = storage->createImage(storage::ImageDesc{
			.width = atlasSizeHint,
			.height = atlasSizeHint,
			.layers = candidateCapacity,
			.format = storage::PixelFormat::Rgba8Unorm,
			.type = storage::ImageType::Image2DArray,
			.usage = storage::ImageUsage::Sampled | storage::ImageUsage::TransferDestination |
					 storage::ImageUsage::TransferSource,
			.sharing = storage::ResourceSharing::AppShared,
			.debugName = name,
		});
		candidateView =
			storage->createImageView(candidateImage, storage::ImageViewDesc{
														 .type = storage::ImageType::Image2DArray,
														 .format = storage::PixelFormat::Rgba8Unorm,
														 .arrayLayerCount = candidateCapacity,
														 .debugName = name,
													 });
		candidateBlob = storage->createBlob(combined, name);
		candidateTicket = storage->enqueueUpload(storage::UploadRequest{
			.byteCount = combined.size(),
			.imageRegion =
				storage::ImageRegion{
					.width = atlasSizeHint,
					.height = atlasSizeHint,
					.depth = 1,
					.layerCount = candidateCapacity,
				},
			.source = candidateBlob,
			.destinationImage = candidateImage,
			.destination = storage::UploadDestination::Image,
			.releaseSourceWhenComplete = true,
		});
		candidateBlob = {};
		candidateTexture = storage->createAnonymousTexture(storage::TextureViewDesc{
			.imageView = candidateView,
			.sampler = atlasSampler,
			.sourceWidth = static_cast<int32_t>(atlasSizeHint),
			.sourceHeight = static_cast<int32_t>(atlasSizeHint),
		});
		candidateCaptureGeneration = std::make_unique<AtlasCaptureGeneration>(
			*storage,
			storage::TextureViewDesc{.imageView = candidateView,
									 .sampler = atlasSampler,
									 .sourceWidth = static_cast<int32_t>(atlasSizeHint),
									 .sourceHeight = static_cast<int32_t>(atlasSizeHint)});
#if FLOWUI_CONFIG_DEV_MODE
		for (uint32_t layer_index = 0; layer_index < requiredLayers; ++layer_index) {
			auto created = create_dev_atlas_layer(*storage, candidateImage, atlasSampler,
												  layer_index, atlasSizeHint);
			if (!created)
				throw FlowUiException(created.error());
			candidate_preview_layers.emplace_back(*created);
		}
#endif
		candidate_atlas = Font::AtlasPublication{
			.width = atlasSizeHint,
			.height = atlasSizeHint,
			.layersUsed = requiredLayers,
			.layersCapacity = candidateCapacity,
			.bindingRevision = borrowedAtlas.bindingRevision + 1u,
		};
	} catch (...) {
#if FLOWUI_CONFIG_DEV_MODE
		release_dev_atlas_layers(*storage, candidate_preview_layers);
#endif
		if (candidateBlob)
			storage->releaseBlob(candidateBlob);
		if (candidateTexture)
			storage->releaseAnonymousTexture(candidateTexture);
		if (candidateView)
			storage->releaseImageView(candidateView);
		if (candidateImage)
			storage->releaseImage(candidateImage);
		throw;
	}

	const storage::ImageViewHandle oldView = atlasView;
	const storage::ImageHandle oldImage = atlasImage;
	const TextureHandle oldTexture = atlasTexture;
	if (currentCaptureGeneration)
		retiredCaptureGenerations.emplace_back(std::move(currentCaptureGeneration));
	currentCaptureGeneration = std::move(candidateCaptureGeneration);
	++captureGenerationCreations;
#if FLOWUI_CONFIG_DEV_MODE
	const auto old_preview_layers = std::move(dev_atlas_layers);
	dev_atlas_layers = std::move(candidate_preview_layers);
#endif
	atlasView = candidateView;
	atlasImage = candidateImage;
	atlasTexture = candidateTexture;
	atlasLayerPixels.emplace_back(std::move(pending_pixels));
	borrowedAtlas = candidate_atlas;
	startupUploads_.publish(candidateTicket, atlasImage, 0);
#if FLOWUI_CONFIG_DEV_MODE
	release_dev_atlas_layers(*storage, old_preview_layers);
#endif
	if (oldTexture)
		storage->releaseAnonymousTexture(oldTexture);
	if (oldView)
		storage->releaseImageView(oldView);
	if (oldImage)
		storage->releaseImage(oldImage);
	collectCaptureGenerations();
}

} // namespace FlowUi::detail::manager_storage
