#pragma once

#include "FlowUi/Private/Core/Runtime/memory/capacity/MemoryDemandPeaks.hpp"

#include <cstdint>
#include <cstdio>
#include <deque>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "FlowUi/Private/Contracts/application/StepResult.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererTypesSelection.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/resources/fontMSDF/FontMSDFProviderSelection.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/storage/StorageSystemSelection.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyDiagnostics.hpp"
#include "FlowUi/Public/Core/Service/managers/types/FontTypes.hpp"
#include "FlowUi/Public/Core/Service/managers/FontManager.hpp"

namespace FlowUi::devSystems { class DevMemoryRecorder; }
namespace FlowUi::detail::manager_storage {

struct FontFamilyFaceRecord {
	FontId fontId = 0;
	uint32_t weight = 400;
	FontStyle style = FontStyle::Normal;
};

struct FontFamilyRecord {
	ResourceKey key{};
	std::vector<FontFamilyFaceRecord> faces{};
	FontFamilyId id = 0;
};

/** Own one ordinary registered alias for an exact atlas backing generation. */
class FrameAtlasPublication final {
public:
	/** Borrow storage that outlives the capture and create its independent ordinary alias. */
	FrameAtlasPublication(storage::ActiveStorageSystem& storageSystem,
						  const storage::TextureViewDesc& description);
	~FrameAtlasPublication() noexcept;
	/** Observe the alias whose creator reference remains owned by this generation. */
	[[nodiscard]] TextureHandle texture() const noexcept { return texture_; }
	FrameAtlasPublication(const FrameAtlasPublication&) = delete;
	FrameAtlasPublication& operator=(const FrameAtlasPublication&) = delete;

private:
	storage::ActiveStorageSystem* storage_ = nullptr;
	TextureHandle texture_{};
};

/** Stable controller-owned publication retained by allocation-free capture leases. */
struct AtlasCaptureGeneration final {
	FrameAtlasPublication publication;
	uint64_t activeCaptures = 0;

	AtlasCaptureGeneration(storage::ActiveStorageSystem& storageSystem,
						   const storage::TextureViewDesc& description)
		: publication(storageSystem, description) {}
};

/** Move-only capture interest; its controller-owned generation must outlive the lease. */
class FrameAtlasLease final {
public:
	FrameAtlasLease() noexcept = default;
	~FrameAtlasLease() noexcept;
	FrameAtlasLease(FrameAtlasLease&& other) noexcept;
	FrameAtlasLease& operator=(FrameAtlasLease&& other) noexcept;
	FrameAtlasLease(const FrameAtlasLease&) = delete;
	FrameAtlasLease& operator=(const FrameAtlasLease&) = delete;
	/** Acquire a checked capture interest without allocating or publishing an alias. */
	[[nodiscard]] static Result<FrameAtlasLease>
	acquire(AtlasCaptureGeneration& generation) noexcept;
	/** Observe the ordinary alias while this capture interest is held. */
	[[nodiscard]] TextureHandle texture() const noexcept;

private:
	void release() noexcept;
	AtlasCaptureGeneration* generation_ = nullptr;
};

struct FontFrameView {
	FrameAtlasLease atlasPublication{};
	const std::deque<FontFamilyRecord>* families = nullptr;
	const std::deque<Font::FontFaceData>* fonts = nullptr;
	size_t familyCount = 0;
	size_t fontCount = 0;
	Font::AtlasPublication atlas{};
	storage::ImageHandle atlasImage{};
	storage::ImageViewHandle atlasView{};
	storage::SamplerHandle atlasSampler{};
	TextureHandle atlasTexture{};
	uint64_t publicationRevision = 0;

	/** Borrow captured metadata while the original frame view retains the registered alias. */
	[[nodiscard]] FontFrameView borrowed() const noexcept {
		return {.families = families,
				.fonts = fonts,
				.familyCount = familyCount,
				.fontCount = fontCount,
				.atlas = atlas,
				.atlasImage = atlasImage,
				.atlasView = atlasView,
				.atlasSampler = atlasSampler,
				.atlasTexture = atlasTexture,
				.publicationRevision = publicationRevision};
	}

	[[nodiscard]] const Font::FontFaceData* font(FontId id) const noexcept {
		if (!fonts) return nullptr;
		if (id < fontCount && (*fonts)[id].id == id) return &(*fonts)[id];
		for (size_t index = 0; index < fontCount; ++index) {
			if ((*fonts)[index].id == id) return &(*fonts)[index];
		}
		return nullptr;
	}
	/** Validate a managed glyph against the exact immutable face captured by this frame. */
	[[nodiscard]] const Font::GlyphData*
	managedGlyph(const ManagedGlyphReference& reference) const noexcept {
		const auto* face = font(reference.face);
		if (!face || reference.faceGeneration == 0 ||
			reference.faceGeneration != face->faceGeneration ||
			reference.metricsRevision != face->metricsRevision)
			return nullptr;
		const auto* variant = face->defaultVariant();
		return variant && reference.catalogueIndex < variant->glyphs.size()
				   ? &variant->glyphs[reference.catalogueIndex]
				   : nullptr;
	}
	[[nodiscard]] FontId resolve(FontFamilyId familyId, uint32_t weight, FontStyle style) const noexcept {
		if (!families || familyId >= familyCount) return 0;
		const FontFamilyRecord& family = (*families)[familyId];
		const FontFamilyFaceRecord* best = nullptr;
		uint32_t distance = std::numeric_limits<uint32_t>::max();
		for (const FontFamilyFaceRecord& face : family.faces) {
			if (face.style != style) continue;
			const uint32_t candidate = face.weight > weight ? face.weight - weight : weight - face.weight;
			if (!best || candidate < distance) { best = &face; distance = candidate; }
		}
		if (best) return best->fontId;
		return family.faces.empty() ? 0 : family.faces.front().fontId;
	}
	[[nodiscard]] FontId resolve(ResourceKey key, uint32_t weight, FontStyle style) const noexcept {
		if (!families) return 0;
		for (size_t index = 0; index < familyCount; ++index) {
			const FontFamilyRecord& family = (*families)[index];
			if (family.key.value != key.value)
				continue;
			if (!family.faces.empty())
				return resolve(family.id, weight, style);
			break;
		}
#if FLOWUI_CONFIG_DEV_MODE
		char qualifiers[64]{};
		std::snprintf(qualifiers, sizeof(qualifiers), "weight=%u;style=%u", weight,
					  static_cast<unsigned>(style));
		managerStorage::captureResourceRequestFailure(
			makeError(ErrorCode::FontFamilyNotFound, ErrorSite::FontLookupFamily, key.value),
			key.withDomain(ResourceDomain::Font), qualifiers);
#endif
		return 0;
	}
};

/** Tracks only published default-font atlas uploads. Storage independently retains submitted
 * sources, destination images and ticket evidence through completion or terminal disposal.
 */
template <bool enabled>
class StartupAtlasUploads final {
	struct Entry {
		storage::UploadTicket ticket;
		// Coverage ends at the next entry or the current CPU layer count.
		uint32_t firstLayer;
	};
	struct Ledger {
		std::vector<Entry> entries;
		storage::ImageHandle image{};
		bool capturing = false;
	};
	struct Disabled {};
	[[no_unique_address]] std::conditional_t<enabled, Ledger, Disabled> ledger_{};

public:
	/** Scope collection to default font registration, including the fallback attempt. */
	template <class Build>
	void capture(Build&& build) {
		if constexpr (enabled) {
			struct CaptureGuard {
				bool& capturing;
				~CaptureGuard() noexcept { capturing = false; }
			};
			ledger_.capturing = true;
			const CaptureGuard guard{ledger_.capturing};
			std::forward<Build>(build)();
		} else {
			std::forward<Build>(build)();
		}
	}

	/** Secure all entry storage before transferring an upload to its provider. */
	void reserve(uint32_t capacity) {
		if constexpr (enabled) {
			if (ledger_.capturing)
				ledger_.entries.reserve(capacity);
		}
	}

	/** Replace prior coverage only when the combined image is published successfully. */
	void publish(storage::UploadTicket ticket, storage::ImageHandle image,
				 uint32_t firstLayer) noexcept {
		if constexpr (enabled) {
			if (!ledger_.capturing)
				return;
			if (image != ledger_.image) {
				ledger_.entries.clear();
				ledger_.image = image;
			}
			ledger_.entries.emplace_back(Entry{ticket, firstLayer});
		}
	}

	/** A family rollback can leave a newly combined image covering earlier faces. */
	void truncate(size_t layerCount) noexcept {
		if constexpr (enabled) {
			while (!ledger_.entries.empty() && ledger_.entries.back().firstLayer >= layerCount)
				ledger_.entries.pop_back();
		}
	}

	/** Inspect every required ticket so a wait cannot mask a later failure. */
	template <class Storage>
	[[nodiscard]] Result<RuntimeStep> check(const Storage& storageSystem,
											storage::ImageHandle image) noexcept {
		if constexpr (enabled) {
			if (!ledger_.entries.empty() && image != ledger_.image)
				return unexpectedError(makeError(ErrorCode::InternalInvariantBroken,
												 ErrorSite::FontPublishAtlas, image.packed()));
			bool pending = false;
			for (const auto& entry : ledger_.entries) {
				const auto state = storageSystem.uploadState(entry.ticket);
				switch (state) {
				case storage::ResourceState::Queued:
				case storage::ResourceState::Decoding:
				case storage::ResourceState::Uploading:
					pending = true;
					break;
				case storage::ResourceState::Ready:
					break;
				default:
					return unexpectedError(
						makeError(ErrorCode::ResourcePublicationFailed, ErrorSite::FontPublishAtlas,
								  entry.ticket.value, static_cast<uint64_t>(state)));
				}
			}
			if (pending)
				return RuntimeStep::Pending;
			ledger_ = {};
		}
		return RuntimeStep::Ready;
	}
};

class FontCatalogController {
	[[no_unique_address]] StartupAtlasUploads<
		renderer::ActiveRendererManifest::usesStartupUploadTickets> startupUploads_{};

public:
	FontCatalogController(storage::ActiveStorageSystem& storageSystem, uint32_t atlasSize);
	~FontCatalogController() noexcept;

	FontCatalogController(const FontCatalogController&) = delete;
	FontCatalogController& operator=(const FontCatalogController&) = delete;

	/** Capture startup prerequisites only while the default font is being built. */
	template <class Build>
	void captureStartupUploads(Build&& build) {
		startupUploads_.capture(std::forward<Build>(build));
	}
	/** Observe required uploads after the selected renderer pumps bounded transfer work. */
	[[nodiscard]] Result<RuntimeStep> checkStartupUploads() noexcept {
		return startupUploads_.check(*storage, atlasImage);
	}

	void uploadLayerTransactional(uint32_t layer, const std::vector<uint8_t>& rgbaPixels);
	/** Acquire the current ordinary publication without per-capture heap work. */
	[[nodiscard]] Result<FrameAtlasLease> captureAtlas() noexcept;
	/** Release obsolete alias creators only after their synchronous captures finish. */
	void collectCaptureGenerations() noexcept;
	static constexpr uint32_t maxCaptureGenerations = 64;
	std::vector<std::unique_ptr<AtlasCaptureGeneration>> retiredCaptureGenerations{};
	std::unique_ptr<AtlasCaptureGeneration> currentCaptureGeneration{};
	uint64_t captureCount = 0;
	uint64_t captureGenerationCreations = 0;
	/** Private admission limit, bounded by the reserved implementation maximum. */
	uint32_t captureGenerationLimit = maxCaptureGenerations;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	void setDevMemoryRecorder(::FlowUi::devSystems::DevMemoryRecorder* recorder) noexcept {
		devMemoryRecorder = recorder;
	}
#endif
	void refreshBorrowedAtlas();
	/* Roll back unpublished font layers and their diagnostic bindings together. */
	void discard_atlas_layers(size_t layer_count) noexcept;

	[[no_unique_address]] font::ActiveFontMSDFProvider provider{};
	::FlowUi::detail::MemoryDemandPeaks capacity_demand{};
	storage::ActiveStorageSystem* storage = nullptr;
	uint64_t catalogRevision = 1;
	uint32_t atlasSizeHint = 0;
	FontId nextFontId = 0;
	bool familyTransaction = false;
	std::deque<FontFamilyRecord> families{};
	std::unordered_map<uint64_t, FontFamilyId> familyIdByName{};
	std::deque<Font::FontFaceData> fonts{};
	std::unordered_map<FontId, size_t> fontIndexById{};
	std::unordered_map<std::string, FontId> fontIdByName{};
	std::vector<std::vector<uint8_t>> atlasLayerPixels{};
#if FLOWUI_CONFIG_DEV_MODE
	std::vector<FontManager::DevAtlasLayerView> dev_atlas_layers{};
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	::FlowUi::devSystems::DevMemoryRecorder* devMemoryRecorder = nullptr;
#endif
	storage::ImageHandle atlasImage{};
	storage::ImageViewHandle atlasView{};
	storage::SamplerHandle atlasSampler{};
	TextureHandle atlasTexture{};
	Font::AtlasPublication borrowedAtlas{};
};

} // namespace FlowUi::detail::manager_storage
