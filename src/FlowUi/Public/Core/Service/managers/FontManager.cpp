#include "FlowUi/Public/Core/Service/managers/FontManager.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/StorageBinding.hpp"
#include "FlowUi/Private/Core/Runtime/memory/capacity/InitialMemoryCapacity.hpp"
#include "FlowUi/Public/Core/Service/resources/Resources.hpp"
#include <fstream>
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/errors/DevError.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevExternalMemoryScope.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "FlowUi/Private/Core/Service/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Private/Core/Service/resources/fonts/FontBakeProfiles.hpp"
#include "FlowUi/Private/Core/Service/resources/discovery/ResourceDiscovery.hpp"
#include "FlowUi/Private/Contracts/resources/fontMSDF/FontCpuAssetValidation.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ManagerStateAccess.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyNormalization.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyDiagnostics.hpp"

namespace Font = FlowUi::Font;

namespace FlowUi {
#if FLOWUI_CONFIG_DEV_MODE
std::uint64_t FontManager::devRevision() const noexcept {
	return controller_ ? controller_->catalogRevision : 0;
}

std::size_t FontManager::devFontCount() const noexcept {
	if (!controller_) return 0;
	std::size_t count = 0;
	for (const auto& family : controller_->families) count += family.faces.size();
	return count;
}

Result<bool> FontManager::visitDevFonts(void* userData, DevFontVisitor visitor) const noexcept try {
	if (!controller_ || !visitor) return false;
	for (FontFamilyId familyId = 0; familyId < controller_->families.size(); ++familyId) {
		const auto& family = controller_->families[familyId];
		for (const auto& familyFace : family.faces) {
			if (!visitor(userData, DevFontView{
				.fontId = familyFace.fontId,
				.familyId = familyId,
				.familyName = family.key.debugName,
				.weight = familyFace.weight,
				.style = familyFace.style,
				.face = getFontById(familyFace.fontId),
			})) return false;
		}
	}
	return true;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::FontLookupFamily));
}

FontManager::DevAtlasView FontManager::devAtlas() const noexcept {
	if (!controller_) return {};
	const auto layers = dev_atlas_layers();
	return DevAtlasView{
		.texture = layers.empty() ? TextureHandle{} : layers.front().texture,
		.imageView = layers.empty() ? detail::storage::ImageViewHandle{} : layers.front().image_view,
		.width = controller_->borrowedAtlas.width,
		.height = controller_->borrowedAtlas.height,
		.layersUsed = controller_->borrowedAtlas.layersUsed,
		.layersCapacity = controller_->borrowedAtlas.layersCapacity,
	};
}

std::span<const FontManager::DevAtlasLayerView> FontManager::dev_atlas_layers() const noexcept {
	return controller_ ? std::span<const DevAtlasLayerView>(controller_->dev_atlas_layers)
		: std::span<const DevAtlasLayerView>{};
}
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void FontManager::appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept {
	if (!controller_) return;
	try {
		devSystems::append_capacity_demand(
			sink, FlowUi::detail::InitialCapacityTarget::fonts_family_lookup,
			controller_->familyIdByName, controller_->capacity_demand);
		devSystems::append_capacity_demand(
			sink, FlowUi::detail::InitialCapacityTarget::fonts_id_lookup,
			controller_->fontIndexById, controller_->capacity_demand);
		devSystems::append_capacity_demand(sink,
										   FlowUi::detail::InitialCapacityTarget::fonts_name_lookup,
										   controller_->fontIdByName, controller_->capacity_demand);
		devSystems::append_capacity_demand(
			sink, FlowUi::detail::InitialCapacityTarget::fonts_atlas_layers,
			controller_->atlasLayerPixels, controller_->capacity_demand);
		devSystems::DevContainerMemoryAccumulator memory{};
		memory.liveBytes += controller_->families.size() * sizeof(detail::manager_storage::FontFamilyRecord);
		memory.capacityBytes += memory.liveBytes;
		memory.objectCount += controller_->families.size();
		memory.capacityCount += controller_->families.size();
		memory.addNodeContainer(controller_->familyIdByName);
		memory.liveBytes += controller_->fonts.size() * sizeof(Font::FontFaceData);
		memory.capacityBytes += controller_->fonts.size() * sizeof(Font::FontFaceData);
		memory.objectCount += controller_->fonts.size();
		memory.capacityCount += controller_->fonts.size();
		memory.addNodeContainer(controller_->fontIndexById);
		memory.addNodeContainer(controller_->fontIdByName);
		for (const auto& [name, id] : controller_->fontIdByName)
			memory.add(name);
		memory.add(controller_->dev_atlas_layers);
		memory.add(controller_->retiredCaptureGenerations);
		const uint64_t captureGenerations = controller_->retiredCaptureGenerations.size() +
											(controller_->currentCaptureGeneration ? 1u : 0u);
		memory.liveBytes += captureGenerations * sizeof(detail::manager_storage::AtlasCaptureGeneration);
		memory.capacityBytes +=
			captureGenerations * sizeof(detail::manager_storage::AtlasCaptureGeneration);
		memory.objectCount += captureGenerations;
		memory.capacityCount += captureGenerations;
		uint64_t face_maximum = 0;
		for (const auto& family : controller_->families)
			face_maximum = std::max<uint64_t>(face_maximum, family.faces.size());
		(void)sink.append(devSystems::MemoryValueSample{
			.source =
				FlowUi::detail::initial_capacity_definitions
					[static_cast<size_t>(FlowUi::detail::InitialCapacityTarget::fonts_family_faces)]
						.id(),
			.objectCount = face_maximum,
			.flags = devSystems::MemorySampleFlag::TuningAggregate,
			.value_fields = uint16_t(devSystems::MemoryValueField::Objects)});
		for (const auto& family : controller_->families) {
			memory.add(family.faces);
		}
		for (const auto& font : controller_->fonts) {
			memory.add(font.name);
			memory.add(font.metadata);
			memory.add(font.sourcePath.native());
			memory.add(font.variants);
			for (const auto& variant : font.variants) {
				memory.add(variant.name);
				memory.add(variant.metadata);
				memory.add(variant.glyphs);
				memory.addNodeContainer(variant.unicodeToGlyphIndex);
				memory.addNodeContainer(variant.kerningPairs);
			}
		}
		devSystems::appendManagerSample(sink, devSystems::memory_sources::kFonts.id, memory);
		devSystems::DevContainerMemoryAccumulator atlasPixels{};
		atlasPixels.add(controller_->atlasLayerPixels);
		for (const auto& layer : controller_->atlasLayerPixels) atlasPixels.add(layer);
		atlasPixels.flags = devSystems::MemorySampleFlag::None;
		devSystems::appendManagerSample(
			sink, devSystems::memory_sources::kFontAtlasCpuPixels.id, atlasPixels);
	} catch (...) {}
}

void FontManager::setDevMemoryRecorder(devSystems::DevMemoryRecorder* recorder) noexcept {
	devMemoryRecorder_ = recorder;
	if (controller_) controller_->setDevMemoryRecorder(recorder);
}
#endif

namespace manager_storage = detail::manager_storage;
namespace key_storage = detail::managerStorage;
namespace storage = detail::storage;

namespace {
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
class FontOperationMemory final {
public:
	explicit FontOperationMemory(devSystems::DevMemoryRecorder* recorder) noexcept
		: recorder_(recorder) {}

	[[nodiscard]] detail::font::DevFontMemoryObserver observer() noexcept {
		if (!recorder_ || !recorder_->accepts(devSystems::MemoryMonitoringLevel::SubsystemCapacity))
			return {};
		return {this, [](void* state, detail::font::DevFontAllocation allocation,
		                 size_t bytes) noexcept {
			static_cast<FontOperationMemory*>(state)->set(allocation, bytes);
		}};
	}

	void retainAtlas(size_t bytes) noexcept {
		const auto atlas = static_cast<size_t>(detail::font::DevFontAllocation::Atlas);
		if (!scopes_[atlas])
			set(detail::font::DevFontAllocation::Atlas, bytes);
	}

private:
	void set(detail::font::DevFontAllocation allocation, size_t bytes) noexcept {
		if (!recorder_ || !recorder_->accepts(devSystems::MemoryMonitoringLevel::SubsystemCapacity))
			return;
		const auto index = static_cast<size_t>(allocation);
		if (bytes != 0u)
			scopes_[index].emplace(recorder_, sources_[index], bytes);
		else
			scopes_[index].reset();
	}

	static constexpr std::array sources_{
		devSystems::memory_sources::kFontDecode.id,
		devSystems::memory_sources::kFontDecodedAtlas.id,
		devSystems::memory_sources::kFontBakeGeometry.id,
		devSystems::memory_sources::kFontBakeBitmap.id,
	};
	static_assert(sources_.size() == static_cast<size_t>(detail::font::DevFontAllocation::Count));

	devSystems::DevMemoryRecorder* recorder_;
	std::array<std::optional<devSystems::DevExternalMemoryScope>, sources_.size()> scopes_{};
};

template <typename Provider>
[[nodiscard]] Result<detail::font::FontCpuAsset> loadBakedFont(
	Provider& provider, std::span<const std::byte> bytes,
	detail::font::DevFontMemoryObserver observer) noexcept {
	if constexpr (requires { provider.loadBakedObserved(bytes, observer); })
		return provider.loadBakedObserved(bytes, observer);
	else
		return provider.loadBaked(bytes);
}
#endif

[[nodiscard]] uint32_t acquireFaceGeneration() {
	static std::atomic<uint32_t> nextGeneration{1};
	uint32_t candidate = nextGeneration.load(std::memory_order_relaxed);
	while (candidate != std::numeric_limits<uint32_t>::max()) {
		if (nextGeneration.compare_exchange_weak(candidate, candidate + 1u,
												 std::memory_order_relaxed))
			return candidate;
	}
	throw FlowUiException(
		makeError(ErrorCode::ResourceGenerationExhausted, ErrorSite::FontPublishAtlas));
}

std::string toLowerAscii(std::string text) {
	for (char& character : text)
		character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
	return text;
}
[[nodiscard]] bool isArfontPath(const std::filesystem::path& path) {
	return toLowerAscii(detail::requireApiValue(path_to_utf8(path.extension()))) == ".arfont";
}
[[nodiscard]] std::vector<unsigned char> readFontBytes(const std::filesystem::path& path) {
	std::error_code pathError;
	if (!std::filesystem::is_regular_file(path, pathError)) {
		throw FlowUiException(
			makeError(pathError ? ErrorCode::AssetOpenFailed : ErrorCode::AssetNotFound,
					  ErrorSite::FontLoad));
	}
	auto bytes = read_file_bytes(path);
	if (!bytes)
		throw FlowUiException(bytes.error());
	return std::move(*bytes);
}

std::string makeUniqueFontName(
	std::string baseName,
	const std::unordered_map<std::string, FontManager::FontId>& existingNames) {
	if (baseName.empty()) {
		baseName = "font";
	}

	if (existingNames.find(baseName) == existingNames.end()) {
		return baseName;
	}

	for (uint32_t suffix = 1; suffix < std::numeric_limits<uint32_t>::max(); ++suffix) {
		const std::string candidate = baseName + "_" + std::to_string(suffix);
		if (existingNames.find(candidate) == existingNames.end()) {
			return candidate;
		}
	}
	detail::terminateForFatalError(makeError(ErrorCode::IdentitySpaceExhausted, ErrorSite::FontRegisterFamily));
}

} // namespace

void FontManager::init(storage::StorageBinding& storageBinding, uint32_t atlasSize,
					   const ResourceRoot* applicationRoot) {
	auto& storageSystem = storageBinding.system();
	destroy();
	const storage::StringId name = storageSystem.intern("flowui.font.catalog");
	const storage::ResourceKey key{storage::ResourceDomain::Font,
								   ResourceKey{"flowui.font.catalog"}.value, InvalidWindowId};
	const storage::ManagerRecordHandle handle = manager_storage::createState<manager_storage::FontCatalogController>(
		storageSystem, key, storage::ResourceKind::FontFamily, name,
		std::ref(storageSystem), atlasSize);
	storage_ = &storageBinding;
	controllerHandle_ = handle.packed();
	controller_ = manager_storage::state<manager_storage::FontCatalogController>(
		storage_, handle, storage::ResourceKind::FontFamily);
	if (!controller_) {
		destroy();
		throw FlowUiException(makeError(ErrorCode::ResourcePublicationFailed, ErrorSite::FontManagerInitialize));
	}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	controller_->capacity_demand.bind(storageSystem.memory_demand_control());
#endif
	detail::reserve_initial_capacity(
		controller_->familyIdByName,
		storageSystem.initial_memory_capacity(
			FlowUi::detail::InitialCapacityTarget::fonts_family_lookup));
	detail::reserve_initial_capacity(controller_->fontIndexById,
									 storageSystem.initial_memory_capacity(
										 FlowUi::detail::InitialCapacityTarget::fonts_id_lookup));
	detail::reserve_initial_capacity(controller_->fontIdByName,
									 storageSystem.initial_memory_capacity(
										 FlowUi::detail::InitialCapacityTarget::fonts_name_lookup));
	detail::reserve_initial_capacity(
		controller_->atlasLayerPixels,
		storageSystem.initial_memory_capacity(
			FlowUi::detail::InitialCapacityTarget::fonts_atlas_layers));
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	controller_->setDevMemoryRecorder(devMemoryRecorder_);
#endif
	applicationRoot_ = applicationRoot;
}

Result<FontManager::FontFamilyId>
FontManager::createFamily(ResourceKey key, const FontFamilyCreateInfo& createInfo) noexcept try {
	if (!controller_ || !storage_) return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::FontRegisterFamily));
	const auto normalized = key_storage::normalizeResourceKey(
		key, ResourceDomain::Font, key_storage::ResourceScope::AppShared);
	if (!normalized)
		return unexpectedError(normalized.error());
	if (controller_->familyIdByName.find(normalized->name) != controller_->familyIdByName.end()) {
		return unexpectedError(makeError(ErrorCode::FontFamilyAlreadyExists, ErrorSite::FontRegisterFamily));
	}

	const size_t oldFontCount = controller_->fonts.size();
	const size_t oldLayerCount = controller_->atlasLayerPixels.size();
	const FontId oldNextFontId = controller_->nextFontId;
	const uint64_t oldCatalogRevision = controller_->catalogRevision;
	const auto oldAtlasImage = controller_->atlasImage;
	const auto oldAtlasView = controller_->atlasView;
	const FontFamilyId familyId = static_cast<FontFamilyId>(controller_->families.size());
	controller_->familyIdByName.reserve(controller_->familyIdByName.size() + 1u);
	manager_storage::FontFamilyRecord family{};
	family.id = familyId;
	family.key = key_storage::retainResourceKey(key.withDomain(ResourceDomain::Font));
	family.faces.reserve(std::max<uint64_t>(
		createInfo.faces.size(), storage_->system().initial_memory_capacity(
									 FlowUi::detail::InitialCapacityTarget::fonts_family_faces)));
	storage_->system().noteManagerMutation(InvalidWindowId);
	controller_->families.push_back(std::move(family));
	try {
		controller_->familyIdByName.emplace(controller_->families.back().key.value, familyId);
		controller_->familyTransaction = true;
		for (const FontFaceCreateInfo& faceInfo : createInfo.faces) {
			auto added = addFamilyFace(familyId, faceInfo);
			if (!added) throw FlowUiException(added.error());
		}
		controller_->familyTransaction = false;
	} catch (const FlowUiException& exception) {
		controller_->familyTransaction = false;
		for (size_t index = oldFontCount; index < controller_->fonts.size(); ++index) {
			FLOWUI_MEMORY_DEMAND_RECORD(controller_->capacity_demand,
										FlowUi::detail::InitialCapacityTarget::fonts_id_lookup,
										controller_->fontIndexById.size());
			controller_->fontIndexById.erase(controller_->fonts[index].id);
			FLOWUI_MEMORY_DEMAND_RECORD(controller_->capacity_demand,
										FlowUi::detail::InitialCapacityTarget::fonts_name_lookup,
										controller_->fontIdByName.size());
			controller_->fontIdByName.erase(controller_->fonts[index].name);
		}
		controller_->fonts.resize(oldFontCount);
		controller_->nextFontId = oldNextFontId;
		FLOWUI_MEMORY_DEMAND_RECORD(controller_->capacity_demand,
									FlowUi::detail::InitialCapacityTarget::fonts_atlas_layers,
									controller_->atlasLayerPixels.size());
		controller_->discard_atlas_layers(oldLayerCount);
		if (controller_->atlasImage == oldAtlasImage && controller_->atlasView == oldAtlasView)
			controller_->catalogRevision = oldCatalogRevision;
		FLOWUI_MEMORY_DEMAND_RECORD(controller_->capacity_demand,
									FlowUi::detail::InitialCapacityTarget::fonts_family_lookup,
									controller_->familyIdByName.size());
		controller_->familyIdByName.erase(controller_->families.back().key.value);
		controller_->families.pop_back();
		return unexpectedError(exception.error());
	} catch (...) {
		controller_->familyTransaction = false;
		for (size_t index = oldFontCount; index < controller_->fonts.size(); ++index) {
			FLOWUI_MEMORY_DEMAND_RECORD(controller_->capacity_demand,
										FlowUi::detail::InitialCapacityTarget::fonts_id_lookup,
										controller_->fontIndexById.size());
			controller_->fontIndexById.erase(controller_->fonts[index].id);
			FLOWUI_MEMORY_DEMAND_RECORD(controller_->capacity_demand,
										FlowUi::detail::InitialCapacityTarget::fonts_name_lookup,
										controller_->fontIdByName.size());
			controller_->fontIdByName.erase(controller_->fonts[index].name);
		}
		controller_->fonts.resize(oldFontCount);
		controller_->nextFontId = oldNextFontId;
		FLOWUI_MEMORY_DEMAND_RECORD(controller_->capacity_demand,
									FlowUi::detail::InitialCapacityTarget::fonts_atlas_layers,
									controller_->atlasLayerPixels.size());
		controller_->discard_atlas_layers(oldLayerCount);
		if (controller_->atlasImage == oldAtlasImage && controller_->atlasView == oldAtlasView)
			controller_->catalogRevision = oldCatalogRevision;
		FLOWUI_MEMORY_DEMAND_RECORD(controller_->capacity_demand,
									FlowUi::detail::InitialCapacityTarget::fonts_family_lookup,
									controller_->familyIdByName.size());
		controller_->familyIdByName.erase(controller_->families.back().key.value);
		controller_->families.pop_back();
		throw;
	}
	++controller_->catalogRevision;
	return familyId;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::FontRegisterFamily));
}

Result<FontManager::FontFamilyId> FontManager::getFamilyId(ResourceKey key) const noexcept try {
	if (!controller_ || !storage_) return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::FontLookupFamily));
	const auto normalized = key_storage::normalizeResourceKey(
		key, ResourceDomain::Font, key_storage::ResourceScope::AppShared);
	if (!normalized)
		return unexpectedError(normalized.error());
	const auto family = controller_->familyIdByName.find(normalized->name);
	return family != controller_->familyIdByName.end() ? family->second
													   : std::numeric_limits<FontFamilyId>::max();
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::FontLookupFamily));
}

Result<FontManager::FontId> FontManager::addFamilyFace(FontFamilyId familyId, const FontFaceCreateInfo& createInfo) noexcept try {
	if (!controller_ || !storage_) return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::FontRegisterFamily));
	if (familyId >= controller_->families.size()) {
		return unexpectedError(makeError(ErrorCode::FontFamilyNotFound, ErrorSite::FontRegisterFamily, familyId));
	}

	controller_->families[familyId].faces.reserve(controller_->families[familyId].faces.size() + 1u);
	if (!controller_->familyTransaction)
		storage_->system().noteManagerMutation(InvalidWindowId);
	FontId fontId = 0;
	try {
		fontId = loadFontFace(createInfo);
	} catch (const FlowUiException& exception) {
		return unexpectedError(exception.error());
	} catch (const std::bad_alloc&) {
		throw;
	} catch (...) {
		return unexpectedError(makeError(ErrorCode::FontBakeFailed, ErrorSite::FontRegisterFamily));
	}
	controller_->families[familyId].faces.push_back(manager_storage::FontFamilyFaceRecord{
		.fontId = fontId,
		.weight = createInfo.weight,
		.style = createInfo.style,
	});
	if (!controller_->familyTransaction) {
		++controller_->catalogRevision;
	}
	return fontId;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::FontRegisterFamily));
}

Result<FontManager::FontId> FontManager::addFamilyFace(ResourceKey key, const FontFaceCreateInfo& createInfo) noexcept try {
	const auto family = getFamilyId(key);
	if (!family)
		return unexpectedError(family.error());
	if (*family == std::numeric_limits<FontFamilyId>::max()) {
		const auto error =
			makeError(ErrorCode::FontFamilyNotFound, ErrorSite::FontRegisterFamily, key.value);
		key_storage::captureResourceRequestFailure(error, key.withDomain(ResourceDomain::Font));
		return unexpectedError(error);
	}
	return addFamilyFace(*family, createInfo);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::FontRegisterFamily));
}

Result<FontManager::FontId> FontManager::resolveFont(FontFamilyId familyId, uint32_t weight, FontStyle style) const noexcept try {
	if (!controller_ || !storage_) return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::FontLookupFamily));
	if (familyId >= controller_->families.size()) {
		return 0;
	}

	const manager_storage::FontFamilyRecord& family = controller_->families[familyId];
	const manager_storage::FontFamilyFaceRecord* bestFace = nullptr;
	uint32_t bestDistance = std::numeric_limits<uint32_t>::max();

	for (const manager_storage::FontFamilyFaceRecord& face : family.faces) {
		if (face.style != style) {
			continue;
		}
		const uint32_t distance = (face.weight > weight) ? (face.weight - weight) : (weight - face.weight);
		if (!bestFace || distance < bestDistance) {
			bestFace = &face;
			bestDistance = distance;
		}
	}

	if (bestFace) {
		return bestFace->fontId;
	}
	if (!family.faces.empty()) {
		return family.faces.front().fontId;
	}
	return 0;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::FontLookupFamily));
}

Result<FontManager::FontId> FontManager::resolveFont(ResourceKey key, uint32_t weight, FontStyle style) const noexcept try {
	const auto family = getFamilyId(key);
	if (!family)
		return unexpectedError(family.error());
	if (*family == std::numeric_limits<FontFamilyId>::max() ||
		controller_->families[*family].faces.empty()) {
#if FLOWUI_CONFIG_DEV_MODE
		char qualifiers[64]{};
		std::snprintf(qualifiers, sizeof(qualifiers), "weight=%u;style=%u", weight,
					  static_cast<unsigned>(style));
		key_storage::captureResourceRequestFailure(
			makeError(ErrorCode::FontFamilyNotFound, ErrorSite::FontLookupFamily, key.value),
			key.withDomain(ResourceDomain::Font), qualifiers);
#endif
		return FontId{0};
	}
	return resolveFont(*family, weight, style);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::FontLookupFamily));
}

FontManager::FontId FontManager::loadFontFace(const FontFaceCreateInfo& createInfo) {
	if (!createInfo.baked_data.empty()) {
		return registerBakedFont({}, createInfo.name, createInfo.baked_data);
	}
	if (createInfo.path.empty()) {
		throw FlowUiException(makeError(ErrorCode::AssetPathEmpty, ErrorSite::FontLoad));
	}
	auto path = detail::requireApiValue(detail::resolveApplicationFile(applicationRoot_, createInfo.path));
	if (isArfontPath(path)) {
		return registerBakedFont(path, createInfo.name);
	}
#if FLOWUI_CONFIG_RUNTIME_FONT_BAKING
	auto source = createInfo;
	source.path = std::move(path);
	return registerRuntimeFont(source);
#else
	return loadFont(path, createInfo.pixelSize);
#endif
}

FontManager::FontId FontManager::loadFont(const std::filesystem::path& path, float px) {
	if (!controller_) {
		throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::FontLoad));
	}
	const std::filesystem::path fontPath(path);
	if (fontPath.empty()) {
		throw FlowUiException(makeError(ErrorCode::AssetPathEmpty, ErrorSite::FontLoad));
	}

	if (isArfontPath(fontPath)) {
		return registerBakedFont(path);
	}

#if FLOWUI_CONFIG_RUNTIME_FONT_BAKING
	FontFaceCreateInfo createInfo{};
	createInfo.path = fontPath;
	createInfo.pixelSize = px;
	return registerRuntimeFont(createInfo);
#else
	throw FlowUiException(makeError(ErrorCode::AssetFormatUnsupported, ErrorSite::FontLoad));
#endif
}

FontManager::FontId FontManager::registerRuntimeFont(const FontFaceCreateInfo& createInfo) {
#if FLOWUI_CONFIG_RUNTIME_FONT_BAKING
	if (!controller_)
		throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::FontBake));
	if (createInfo.path.empty())
		throw FlowUiException(makeError(ErrorCode::AssetPathEmpty, ErrorSite::FontBake));
	if (controller_->atlasSizeHint == 0u ||
		controller_->atlasSizeHint > static_cast<uint32_t>(std::numeric_limits<int>::max()))
		throw FlowUiException(
			makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::FontBake));
	const auto bytes = readFontBytes(createInfo.path);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	devSystems::DevExternalMemoryScope encodedMemory(
		devMemoryRecorder_, devSystems::memory_sources::kFontEncoded.id, bytes.capacity());
	FontOperationMemory operationMemory(devMemoryRecorder_);
#endif
	const std::string faceName = createInfo.name.empty()
									 ? detail::requireApiValue(path_to_utf8(createInfo.path.stem()))
									 : createInfo.name;
	const auto profile = detail::font::runtimeFontBakeProfile;
	auto output = controller_->provider.bake(detail::font::FontBakeRequest{
		.sourceBytes = std::as_bytes(std::span(bytes)),
		.faceName = faceName,
		.pixelSize = createInfo.pixelSize,
		.pixelRange = profile.pixelRange,
		.angleThreshold = profile.angleThreshold,
		.miterLimit = profile.miterLimit,
		.pageWidth = controller_->atlasSizeHint,
		.pageHeight = controller_->atlasSizeHint,
		.workerThreadCount = std::max(1u, std::thread::hardware_concurrency()),
		.weight = createInfo.weight,
		.charsetMode = detail::font::FontCharsetMode::RuntimeAscii
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
		, .devMemory = operationMemory.observer()
#endif
	});
	if (!output)
		throw FlowUiException(output.error());
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	operationMemory.retainAtlas(output->asset.atlas.pixels.capacity());
#endif
	return registerCpuFont(std::move(output->asset), createInfo.path, faceName,
						   ErrorSite::FontBake);
#else
	throw FlowUiException(makeError(ErrorCode::FontBakeUnavailable, ErrorSite::FontBake, 0u,
									createInfo.baked_data.size()));
#endif
}

FontManager::FontId FontManager::registerBakedFont(const std::filesystem::path& path,
												   std::string_view requestedName,
												   std::span<const std::byte> bakedData) {
	if (!controller_)
		throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::FontParse));
	std::vector<unsigned char> ownedBytes;
	if (bakedData.empty()) {
		if (!isArfontPath(path))
			throw FlowUiException(
				makeError(ErrorCode::AssetFormatUnsupported, ErrorSite::FontParse));
		ownedBytes = readFontBytes(path);
		bakedData = std::as_bytes(std::span(ownedBytes));
	}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	devSystems::DevExternalMemoryScope encodedMemory(
		devMemoryRecorder_, devSystems::memory_sources::kFontEncoded.id, ownedBytes.capacity());
	FontOperationMemory operationMemory(devMemoryRecorder_);
	auto decoded = loadBakedFont(controller_->provider, bakedData, operationMemory.observer());
#else
	auto decoded = controller_->provider.loadBaked(bakedData);
#endif
	if (!decoded)
		throw FlowUiException(decoded.error());
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	operationMemory.retainAtlas(decoded->atlas.pixels.capacity());
#endif
	return registerCpuFont(std::move(*decoded), path, requestedName, ErrorSite::FontParse);
}

FontManager::FontId FontManager::registerCpuFont(detail::font::FontCpuAsset asset,
												 const std::filesystem::path& sourcePath,
												 std::string_view requestedName,
												 ErrorSite operationSite) {
	const auto valid = detail::font::validateFontCpuAsset(asset);
	if (!valid)
		throw FlowUiException(valid.error());
	const auto pageSize =
		detail::rgba8ByteSize(controller_->atlasSizeHint, controller_->atlasSizeHint);
	if (!pageSize.valid)
		throw FlowUiException(
			makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::FontPublishAtlas));
	if (asset.atlas.width > controller_->atlasSizeHint ||
		asset.atlas.height > controller_->atlasSizeHint)
		throw FlowUiException(
			makeError(ErrorCode::FontAtlasCapacityExceeded, ErrorSite::FontPublishAtlas));
	if (controller_->nextFontId == std::numeric_limits<FontId>::max())
		throw FlowUiException(makeError(ErrorCode::FontIdSpaceExhausted, operationSite));
	std::vector<uint8_t> pagePixels(pageSize.value, 0u);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	devSystems::DevExternalMemoryScope paddingMemory(
		devMemoryRecorder_, devSystems::memory_sources::kFontAtlasPadding.id, pagePixels.capacity());
#endif
	const size_t pageRowBytes = static_cast<size_t>(controller_->atlasSizeHint) * 4u;
	const size_t sourceRowBytes = static_cast<size_t>(asset.atlas.width) * 4u;
	for (uint32_t rowIndex = 0; rowIndex < asset.atlas.height; ++rowIndex)
		std::memcpy(pagePixels.data() + static_cast<size_t>(rowIndex) * pageRowBytes,
					asset.atlas.pixels.data() + static_cast<size_t>(rowIndex) * sourceRowBytes,
					sourceRowBytes);
#if FLOWUI_CONFIG_DEV_MODE
	if (asset.atlas.width != controller_->atlasSizeHint ||
		asset.atlas.height != controller_->atlasSizeHint) {
		static constexpr auto source =
			devSystems::makeDevErrorSource("flowui.font.atlas_size_adjusted");
		const uint64_t decodedSize =
			(static_cast<uint64_t>(asset.atlas.width) << 32u) | asset.atlas.height;
		const uint64_t configuredSize =
			(static_cast<uint64_t>(controller_->atlasSizeHint) << 32u) | controller_->atlasSizeHint;
		devSystems::recordGlobalDevDiagnostic(makeError(ErrorCode::AssetPayloadInvalid,
														ErrorSite::FontParse, decodedSize,
														configuredSize),
											  source);
	}
#endif
	Font::FontFaceData fontFace{};
	fontFace.id = controller_->nextFontId;
	fontFace.faceGeneration = acquireFaceGeneration();
	fontFace.sourcePath = sourcePath;
	fontFace.metadata = std::move(asset.metadata);
	fontFace.atlasLayer = static_cast<uint32_t>(controller_->atlasLayerPixels.size());
	fontFace.atlasWidth = controller_->atlasSizeHint;
	fontFace.atlasHeight = controller_->atlasSizeHint;
	fontFace.sourceAtlasWidth = asset.atlas.width;
	fontFace.sourceAtlasHeight = asset.atlas.height;
	fontFace.imageType = detail::font::legacyImageType(asset.fieldKind);
	fontFace.variants.reserve(asset.variants.size());
	for (auto& source : asset.variants) {
		Font::FontVariantData variant;
		variant.flags = source.flags;
		variant.weight = source.weight;
		variant.fallbackGlyphIndex =
			source.fallbackGlyphIndex < source.glyphs.size() ? source.fallbackGlyphIndex : 0u;
		variant.fontSizePx = source.fontSizePx;
		variant.distanceRange = source.distanceRange;
		variant.distanceRangeMiddle = source.distanceRangeMiddle;
		variant.emSize = source.emSize;
		variant.ascender = source.ascender;
		variant.descender = source.descender;
		variant.lineHeight = source.lineHeight;
		variant.underlineY = source.underlineY;
		variant.underlineThickness = source.underlineThickness;
		variant.name = std::move(source.name);
		variant.metadata = std::move(source.metadata);
		variant.glyphs = std::move(source.glyphs);
		variant.unicodeToGlyphIndex.reserve(variant.glyphs.size());
		for (size_t glyphIndex = 0; glyphIndex < variant.glyphs.size(); ++glyphIndex) {
			const auto codepoint = variant.glyphs[glyphIndex].codepoint;
			if (codepoint != 0u)
				variant.unicodeToGlyphIndex.emplace(codepoint, static_cast<uint32_t>(glyphIndex));
		}
		variant.kerningPairs.reserve(source.kerningPairs.size());
		for (const auto& pair : source.kerningPairs)
			variant.kerningPairs[Font::FontVariantData::kerningKey(
				pair.leftCodepoint, pair.rightCodepoint)] = pair.advance;
		fontFace.variants.emplace_back(std::move(variant));
	}
	std::string preferredName(requestedName);
	if (preferredName.empty())
		preferredName = !fontFace.variants.front().name.empty()
							? fontFace.variants.front().name
							: detail::requireApiValue(path_to_utf8(sourcePath.stem()));
	fontFace.name = makeUniqueFontName(std::move(preferredName), controller_->fontIdByName);
	const size_t newIndex = controller_->fonts.size();
	const FontId committedId = fontFace.id;
	const uint32_t assignedLayer = fontFace.atlasLayer;
	const std::string committedName = fontFace.name;
	controller_->fontIndexById.reserve(controller_->fontIndexById.size() + 1u);
	controller_->fontIdByName.reserve(controller_->fontIdByName.size() + 1u);
	// Allocate the stable deque node before GPU upload. Publication afterwards only moves
	// nonthrowing owned records and increments the committed ID.
	static_assert(std::is_nothrow_move_assignable_v<Font::FontFaceData>);
	controller_->fonts.emplace_back();
	try {
		controller_->fontIndexById.emplace(committedId, newIndex);
		controller_->fontIdByName.emplace(committedName, committedId);
		controller_->uploadLayerTransactional(assignedLayer, pagePixels);
		controller_->fonts.back() = std::move(fontFace);
		++controller_->nextFontId;
	} catch (...) {
		FLOWUI_MEMORY_DEMAND_RECORD(controller_->capacity_demand,
									FlowUi::detail::InitialCapacityTarget::fonts_name_lookup,
									controller_->fontIdByName.size());
		controller_->fontIdByName.erase(committedName);
		FLOWUI_MEMORY_DEMAND_RECORD(controller_->capacity_demand,
									FlowUi::detail::InitialCapacityTarget::fonts_id_lookup,
									controller_->fontIndexById.size());
		controller_->fontIndexById.erase(committedId);
		controller_->fonts.pop_back();
		if (controller_->atlasLayerPixels.size() > assignedLayer) {
			FLOWUI_MEMORY_DEMAND_RECORD(controller_->capacity_demand,
										FlowUi::detail::InitialCapacityTarget::fonts_atlas_layers,
										controller_->atlasLayerPixels.size());
			controller_->discard_atlas_layers(assignedLayer);
		}
		throw;
	}
	return committedId;
}

const Font::FontFaceData* FontManager::getFontById(FontId fontId) const noexcept {
	if (!controller_) return nullptr;
	const auto it = controller_->fontIndexById.find(fontId);
	if (it == controller_->fontIndexById.end()) {
		return nullptr;
	}
	const size_t index = it->second;
	return (index < controller_->fonts.size()) ? &controller_->fonts[index] : nullptr;
}

Result<Font::AtlasPublication> FontManager::getAtlasResource() const noexcept {
	if (!controller_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::FontLookupFamily));
	return controller_->borrowedAtlas;
}

Result<ManagedGlyphMetrics> FontManager::managedGlyph(FontId fontId,
													  uint32_t catalogueIndex) const noexcept {
	if (!controller_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::FontLookupFamily));
	const auto* face = getFontById(fontId);
	if (!face)
		return unexpectedError(makeError(ErrorCode::ResourceNotFound, ErrorSite::FontLookupFamily));
	const auto* variant = face->defaultVariant();
	if (!variant || catalogueIndex >= variant->glyphs.size())
		return unexpectedError(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::FontLookupFamily));
	return ManagedGlyphMetrics{
		.metrics = variant->glyphs[catalogueIndex],
		.reference = {face->metricsRevision, face->faceGeneration, catalogueIndex, face->id},
		.fontSizePx = variant->fontSizePx,
		.emSize = variant->emSize,
	};
}

Result<std::vector<ManagedGlyphMetrics>> FontManager::glyphCatalogue(FontId fontId) const noexcept
	try {
	if (!controller_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::FontLookupFamily));
	const auto* face = getFontById(fontId);
	if (!face)
		return unexpectedError(makeError(ErrorCode::ResourceNotFound, ErrorSite::FontLookupFamily));
	const auto* variant = face->defaultVariant();
	if (!variant)
		return unexpectedError(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::FontLookupFamily));
	std::vector<ManagedGlyphMetrics> metrics;
	metrics.reserve(variant->glyphs.size());
	for (size_t catalogueIndex = 0; catalogueIndex < variant->glyphs.size(); ++catalogueIndex) {
		auto glyph = managedGlyph(fontId, static_cast<uint32_t>(catalogueIndex));
		if (!glyph)
			return unexpectedError(glyph.error());
		metrics.emplace_back(*glyph);
	}
	return metrics;
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::FontLookupFamily));
}

manager_storage::FontFrameView FontManager::frameView(const storage::FrameToken& frame) const {
	if (!controller_ || !storage_)
		throw FlowUiException(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::FontLookupFamily));
	auto& storageSystem = storage_->system();
	TextureHandle capturedAtlas{};
	auto atlasPublication = detail::requireApiValue(controller_->captureAtlas());
	capturedAtlas = atlasPublication.texture();

	std::array<storage::ResourceUse, 4> uses{};
	size_t count = 0;
	if (controller_->atlasImage) uses[count++] = storage::useOf(controller_->atlasImage);
	if (controller_->atlasView) uses[count++] = storage::useOf(controller_->atlasView);
	if (controller_->atlasSampler) uses[count++] = storage::useOf(controller_->atlasSampler);
	if (capturedAtlas)
		uses[count++] = storage::useOf(capturedAtlas);
	if (count > 0)
		storageSystem.trackUses(frame, std::span(uses).first(count));
	return manager_storage::FontFrameView{
		.atlasPublication = std::move(atlasPublication),
		.families = &controller_->families,
		.fonts = &controller_->fonts,
		.familyCount = controller_->families.size(),
		.fontCount = controller_->fonts.size(),
		.atlas = controller_->borrowedAtlas,
		.atlasImage = controller_->atlasImage,
		.atlasView = controller_->atlasView,
		.atlasSampler = controller_->atlasSampler,
		.atlasTexture = capturedAtlas,
		.publicationRevision = controller_->catalogRevision,
	};
}

void FontManager::destroy() noexcept {
	if (storage_) {
		try {
			(void)storage_->system().removeManagerRecord(
				storage::ResourceKey{storage::ResourceDomain::Font,
									 ResourceKey{"flowui.font.catalog"}.value, InvalidWindowId},
				storage::ResourceKind::FontFamily);
		} catch (...) {
		}
	}
	controller_ = nullptr;
	controllerHandle_ = 0;
	storage_ = nullptr;
	applicationRoot_ = nullptr;
}

} // namespace FlowUi
