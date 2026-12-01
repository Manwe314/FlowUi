#pragma once

#include "FlowUi/Private/storageSystem/capacity/MemoryDemandPeaks.hpp"

#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "FlowUi/Private/resourceService/fontMSDFProvider/FontMSDFProviderSelection.hpp"
#include "FlowUi/Private/storageSystem/StorageSystemSelection.hpp"
#include "FlowUi/Public/managerStructs/FontTypes.hpp"
#include "FlowUi/Public/managers/FontManager.hpp"

namespace FlowUi::devSystems { class DevMemoryRecorder; }
namespace FlowUi::detail::manager_storage {

struct FontFamilyFaceRecord {
	FontId fontId = 0;
	uint32_t weight = 400;
	FontStyle style = FontStyle::Normal;
};

struct FontFamilyRecord {
	FontFamilyId id = 0;
	std::string name{};
	std::vector<FontFamilyFaceRecord> faces{};
};

/** Own one ordinary registered atlas alias through synchronous semantic/native preparation. */
class FrameAtlasPublication final {
public:
	/** Borrow storage that outlives the capture and create its independent ordinary alias. */
	FrameAtlasPublication(storage::ActiveStorageSystem& storageSystem,
						  const storage::TextureViewDesc& description);
	~FrameAtlasPublication() noexcept;
	/** Observe the alias whose creator reference remains owned by this capture. */
	[[nodiscard]] TextureHandle texture() const noexcept { return texture_; }
	FrameAtlasPublication(const FrameAtlasPublication&) = delete;
	FrameAtlasPublication& operator=(const FrameAtlasPublication&) = delete;

private:
	storage::ActiveStorageSystem* storage_ = nullptr;
	TextureHandle texture_{};
};

struct FontFrameView {
	std::unique_ptr<FrameAtlasPublication> atlasPublication{};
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
	[[nodiscard]] FontId resolve(std::string_view name, uint32_t weight, FontStyle style) const noexcept {
		if (!families) return 0;
		for (size_t index = 0; index < familyCount; ++index) {
			const FontFamilyRecord& family = (*families)[index];
			if (family.name == name) return resolve(family.id, weight, style);
		}
		return 0;
	}
};

class FontCatalogController {
public:
	FontCatalogController(storage::ActiveStorageSystem& storageSystem, uint32_t atlasSize);
	~FontCatalogController() noexcept;

	FontCatalogController(const FontCatalogController&) = delete;
	FontCatalogController& operator=(const FontCatalogController&) = delete;

	void uploadLayerTransactional(uint32_t layer, const std::vector<uint8_t>& rgbaPixels);
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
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
	std::unordered_map<std::string, FontFamilyId> familyIdByName{};
	std::deque<Font::FontFaceData> fonts{};
	std::unordered_map<FontId, size_t> fontIndexById{};
	std::unordered_map<std::string, FontId> fontIdByName{};
	std::vector<std::vector<uint8_t>> atlasLayerPixels{};
#if FLOW_UI_DEV_MODE
	std::vector<FontManager::DevAtlasLayerView> dev_atlas_layers{};
#endif
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
	::FlowUi::devSystems::DevMemoryRecorder* devMemoryRecorder = nullptr;
#endif
	storage::ImageHandle atlasImage{};
	storage::ImageViewHandle atlasView{};
	storage::SamplerHandle atlasSampler{};
	TextureHandle atlasTexture{};
	Font::AtlasPublication borrowedAtlas{};
};

} // namespace FlowUi::detail::manager_storage
