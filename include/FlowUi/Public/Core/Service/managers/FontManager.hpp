#pragma once

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ResourceKey.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/TextureHandle.hpp"
#include "FlowUi/Public/Core/Service/managers/types/FontTypes.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#endif

namespace FlowUi {
class ResourceRoot;
namespace detail {
class AppRuntime;
}
namespace detail::font {
struct FontCpuAsset;
struct FontManagerAccess;
struct FontAtlasAccess;
} // namespace detail::font
namespace detail::storage {
class StorageBinding;
struct FrameToken;
} // namespace detail::storage
namespace devSystems {
class MemorySampleSink;
class DevMemoryRecorder;
} // namespace devSystems
namespace detail::manager_storage {
class FontCatalogController;
struct FontFrameView;
} // namespace detail::manager_storage

/** @addtogroup flowui_font_manager
 * @{
 */

/**
 * @brief App-shared font-family registration and face resolution.
 *
 * Check AppService::fonts() before borrowing its result with result->get().
 * The examples assume the application root contains the fonts directory.
 * Without a root, relative files use the working directory. Include an assets
 * prefix only when that directory lies below the chosen base.
 *
 * The UI captures a font view for each frame. Register faces in setup to use
 * them in the first build. A face added during a build can be absent from the
 * current view until a subsequent frame.
 */
struct FontManager {
	/** @brief Convenience alias for FlowUi::FontId. */
	using FontId = FlowUi::FontId;

	/** @brief Convenience alias for FlowUi::FontFamilyId. */
	using FontFamilyId = FlowUi::FontFamilyId;

	/** @brief Convenience alias for FlowUi::FontStyle. */
	using FontStyle = FlowUi::FontStyle;

	/** @brief Convenience alias for FlowUi::FontFaceCreateInfo. */
	using FontFaceCreateInfo = FlowUi::FontFaceCreateInfo;

	/** @brief Convenience alias for FlowUi::FontFamilyCreateInfo. */
	using FontFamilyCreateInfo = FlowUi::FontFamilyCreateInfo;

	/**
	 * @brief Number of font atlas array layers allocated for the first atlas image.
	 *
	 * A layer is one square atlas page of UiConfig::fontAtlasSize by
	 * UiConfig::fontAtlasSize pixels. Because each loaded face is uploaded into
	 * one layer, this value is the number of faces the initial atlas allocation
	 * can hold before storage has to grow.
	 */
	static constexpr uint32_t kInitialAtlasLayerCapacity = 4;

	/**
	 * @brief Number of atlas array layers added when the font atlas grows.
	 *
	 * When registered faces exceed the current capacity, FlowUi::FontManager creates a
	 * larger atlas image and copies the already-uploaded layers into it. Capacity
	 * grows in fixed steps of this many layers to avoid reallocating for every
	 * additional face.
	 */
	static constexpr uint32_t kAtlasLayerGrowthStep = 4;

	/**
	 * @brief Create a font family and synchronously load its initial faces.
	 *
	 * Family and face registration read relative files from the configured application
	 * asset directory or, if absent, the working directory. Absolute files are read
	 * directly. Nonempty baked_data bypasses path resolution.
	 *
	 * Faces accept baked .arfont assets or borrowed baked_data; source-font baking depends on
	 * FLOWUI_CONFIG_RUNTIME_FONT_BAKING. Borrowed bytes are consumed during this call. Family and face IDs
	 * remain valid for this manager's lifetime. ResourceKey overloads infer the manager's resource
	 * domain when unspecified and require app-shared scope; incompatible explicit domains/scopes
	 * are errors.
	 *
	 * @return The value is the stable family ID. Duplicate names are FontFamilyAlreadyExists
	 * errors. A failed family registration rolls back the candidate family and faces.
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey key{"Body"};
	 * FlowUi::FontFamilyCreateInfo createInfo{
	 *     .faces = {FlowUi::FontFaceCreateInfo{.path = "fonts/Inter.arfont"}}
	 * };
	 * auto result = manager.createFamily(key, createInfo);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto familyId = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<FontFamilyId> createFamily(ResourceKey key,
													const FontFamilyCreateInfo& createInfo) noexcept;

	/**
	 * @brief Look up a family ID without loading a font.
	 *
	 * Numeric family lookup validates the resource domain and app scope. ResourceKey overloads
	 * infer the manager's resource domain when unspecified and require app-shared scope;
	 * incompatible explicit domains/scopes are errors.
	 *
	 * @return A missing family is a successful std::numeric_limits<FontFamilyId>::max() value, not an error.
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey key{"Body"};
	 * auto result = manager.getFamilyId(key);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto familyId = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<FontFamilyId> getFamilyId(ResourceKey key) const noexcept;

	/**
	 * @brief Synchronously load and append a face to an existing family.
	 *
	 * The manager owns the loaded bytes. It borrows baked_data only for the call.
	 * Adding a face can invalidate previously borrowed FontFaceData pointers.
	 *
	 * @return The value is a concrete FontId; a missing family is FontFamilyNotFound.
	 *
	 * @code{.cpp}
	 * FlowUi::FontFaceCreateInfo face{};
	 * face.path = "fonts/Inter.arfont";
	 * auto result = manager.addFamilyFace(familyId, face);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto fontId = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<FontId> addFamilyFace(FontFamilyId familyId,
											   const FontFaceCreateInfo& createInfo) noexcept;

	/**
	 * @brief Synchronously load and append a face to an existing family.
	 *
	 * The manager owns loaded bytes. FontFaceCreateInfo::baked_data is borrowed only for this call;
	 * adding faces can invalidate previously borrowed FontFaceData pointers. ResourceKey overloads
	 * infer the manager's resource domain when unspecified and require app-shared scope;
	 * incompatible explicit domains/scopes are errors.
	 *
	 * @return The value is a concrete FontId; a missing family is FontFamilyNotFound.
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey key{"Body"};
	 * FlowUi::FontFaceCreateInfo face{};
	 * face.path = "fonts/Inter.arfont";
	 * auto result = manager.addFamilyFace(key, face);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto fontId = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<FontId> addFamilyFace(ResourceKey key,
											   const FontFaceCreateInfo& createInfo) noexcept;

	/**
	 * @brief Select a registered face for a family, weight, and style.
	 *
	 * Defaults are weight 400 and FontStyle::Normal. This query does not load or bake fonts.
	 *
	 * @return The nearest weight in the requested style, using registration order
	 * to break ties. If the style is absent, use the first family face. A missing or
	 * empty family resolves successfully to FontId 0, which can also be a real match.
	 *
	 * @code{.cpp}
	 * auto result = manager.resolveFont(familyId, 400, FlowUi::FontStyle::Normal);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto fontId = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<FontId> resolveFont(FontFamilyId familyId, uint32_t weight = 400,
									 FontStyle style = FontStyle::Normal) const noexcept;

	/**
	 * @brief Select a registered face for a family, weight, and style.
	 *
	 * Defaults are weight 400 and FontStyle::Normal. This query does not load or bake fonts.
	 * ResourceKey overloads infer the manager's resource domain when unspecified and require
	 * app-shared scope; incompatible explicit domains/scopes are errors.
	 *
	 * @return The nearest weight in the requested style, using registration order
	 * to break ties. If the style is absent, use the first family face. A missing or
	 * empty family resolves successfully to FontId 0, which can also be a real match.
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey key{"Body"};
	 * auto result = manager.resolveFont(key, 400, FlowUi::FontStyle::Normal);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto fontId = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<FontId> resolveFont(ResourceKey key, uint32_t weight = 400,
									 FontStyle style = FontStyle::Normal) const noexcept;

	/**
	 * @brief Borrow a loaded face and its metrics.
	 *
	 * Reacquire after adding fonts because face storage can move. The pointer
	 * expires when the manager is destroyed.
	 *
	 * @return A borrowed pointer, or nullptr for an unknown ID or detached manager.
	 */
	[[nodiscard]] const FlowUi::Font::FontFaceData* getFontById(FontId fontId) const noexcept;

	/** @brief Copy the atlas publication without acquiring GPU resources.
	 * Reacquire provider-specific handles after a binding revision change.
	 * @return Atlas dimensions, layer counts and binding revision, or ObjectNotInitialized
	 * for a detached manager.
	 * @code{.cpp}
	 * auto result = manager.getAtlasResource();
	 * if (!result)
	 *     throw FlowUi::FlowUiException(result.error());
	 * const FlowUi::Font::AtlasPublication snapshot = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<Font::AtlasPublication> getAtlasResource() const noexcept;
	/** @brief Copy one glyph's metrics and reference without shaping text.
	 * @param fontId Concrete registered face, including zero for the fallback.
	 * @param catalogueIndex Zero-based position in glyphCatalogue(), independent of
	 * the Unicode codepoint and the original font's glyph number.
	 * @return ObjectNotInitialized for a detached manager, ResourceNotFound for an
	 * absent face, or ResourceHandleInvalid for a missing default variant or bad index.
	 */
	[[nodiscard]] Result<ManagedGlyphMetrics> managedGlyph(FontId fontId,
														   uint32_t catalogueIndex) const noexcept;
	/** @brief Copy the default variant's glyphs in catalogue order.
	 * The vector owns its measurements independently of the borrowed pointer
	 * returned by getFontById(). Drawing still requires valid face references.
	 * @return A possibly empty vector, or ObjectNotInitialized, ResourceNotFound,
	 * ResourceHandleInvalid or an allocation failure.
	 * @code{.cpp}
	 * auto glyphs = manager.glyphCatalogue(FlowUi::FontId{0});
	 * if (!glyphs)
	 *     throw FlowUi::FlowUiException(glyphs.error());
	 * if (!glyphs->empty()) {
	 *     const auto first = glyphs->front().reference;
	 *     auto current = manager.managedGlyph(first.face, first.catalogueIndex);
	 *     if (!current)
	 *         throw FlowUi::FlowUiException(current.error());
	 * }
	 * @endcode
	 */
	[[nodiscard]] Result<std::vector<ManagedGlyphMetrics>>
	glyphCatalogue(FontId fontId) const noexcept;

#if FLOWUI_CONFIG_DEV_MODE
	/** @brief Borrowed registered-face metadata; reacquire after font catalog mutation. */
	struct DevFontView {
		/** @brief Concrete face identity used by Clay text. */
		FontId fontId = 0;
		/** @brief Owning logical family identity. */
		FontFamilyId familyId = 0;
		/** @brief Borrowed registered family name. */
		std::string_view familyName{};
		/** @brief Registered CSS-style weight. */
		std::uint32_t weight = 400;
		/** @brief Registered normal or italic style. */
		FontStyle style = FontStyle::Normal;
		/** @brief Borrowed loaded-face payload; never destroy or retain across catalog mutation. */
		const Font::FontFaceData* face = nullptr;
	};
	/** @brief Borrowed raw RGB preview of one font atlas layer, valid until atlas publication changes. */
	struct DevAtlasLayerView {
		/** @brief Borrowed preview binding for this atlas layer. */
		TextureHandle texture{};
		/** @brief Opaque image view owned by storage; observation only. */
		detail::storage::ImageViewHandle image_view{};
		/** @brief Zero-based atlas array layer index. */
		std::uint32_t layer_index = 0;
	};
	/** @brief Atlas allocation metrics and the first layer's opaque RGB preview. */
	struct DevAtlasView {
		/** @brief Borrowed preview binding for the first atlas layer. */
		TextureHandle texture{};
		/** @brief Opaque atlas image view owned by storage. */
		detail::storage::ImageViewHandle imageView{};
		/** @brief Atlas page width in pixels. */
		std::uint32_t width = 0;
		/** @brief Atlas page height in pixels. */
		std::uint32_t height = 0;
		/** @brief Number of populated face layers. */
		std::uint32_t layersUsed = 0;
		/** @brief Number of allocated atlas array layers. */
		std::uint32_t layersCapacity = 0;
	};
	/** @brief Synchronous observation callback; return false to stop visitation. Arguments are borrowed for the call. */
	using DevFontVisitor = bool (*)(void*, const DevFontView&);
	/** @brief Read the font catalogue revision. Available only with FLOWUI_CONFIG_DEV_MODE. */
	[[nodiscard]] std::uint64_t devRevision() const noexcept;
	/** @brief Return the number of currently published entries in this development catalogue. */
	[[nodiscard]] std::size_t devFontCount() const noexcept;
	/**
	 * @brief Observe development catalogue entries without invoking application operations.
	 *
	 * Available with FLOWUI_CONFIG_DEV_MODE. The example counts loaded face rows.
	 * Copy any needed values during the callback. Keep the catalogue unchanged
	 * throughout the visit. Visitor exceptions become errors and earlier callback
	 * effects remain visible.
	 *
	 * @return True after a complete visit, including an empty catalogue. False
	 * indicates early stop, a null visitor or a detached manager. Check for failure
	 * before reading this flag.
	 *
	 * @code{.cpp}
	 * #if FLOWUI_CONFIG_DEV_MODE
	 * std::size_t count = 0;
	 * auto result = manager.visitDevFonts(&count,
	 *     [](void* target, const FlowUi::FontManager::DevFontView& face) {
	 *         auto& observedCount = *static_cast<std::size_t*>(target);
	 *         if (face.face != nullptr) {
	 *             ++observedCount;
	 *         }
	 *         return true;
	 *     });
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const bool completed = *result;
	 * #endif
	 * @endcode
	 */
	Result<bool> visitDevFonts(void* userData, DevFontVisitor visitor) const noexcept;
	/** @brief Return current atlas metrics and borrowed first-layer preview; does not transfer ownership. */
	[[nodiscard]] DevAtlasView devAtlas() const noexcept;
	/** @brief Borrow contiguous per-layer previews without copying pixels or modifying text rendering. */
	[[nodiscard]] std::span<const DevAtlasLayerView> dev_atlas_layers() const noexcept;
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** @brief Append observation-only memory accounting to sink without transferring storage ownership. */
	void appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept;
	/** @brief Attach a borrowed development memory recorder; null disables recording. */
	void setDevMemoryRecorder(devSystems::DevMemoryRecorder* recorder) noexcept;
#endif
private:
	friend class detail::AppRuntime;
	friend struct detail::font::FontManagerAccess;
	friend struct detail::font::FontAtlasAccess;

	void init(detail::storage::StorageBinding& storage, uint32_t atlasSize,
			  const ResourceRoot* applicationRoot = nullptr);
	void destroy() noexcept;
	[[nodiscard]] detail::manager_storage::FontFrameView frameView(
		const detail::storage::FrameToken& frame) const;

	FontId loadFontFace(const FontFaceCreateInfo& createInfo);
	FontId loadFont(const std::filesystem::path& path, float px);
	FontId registerBakedFont(const std::filesystem::path& arfontPath,
							std::string_view requestedName = {},
							std::span<const std::byte> baked_data = {});
	FontId registerRuntimeFont(const FontFaceCreateInfo& createInfo);
	FontId registerCpuFont(detail::font::FontCpuAsset asset,
						   const std::filesystem::path& sourcePath, std::string_view requestedName,
						   ErrorSite operationSite);

	detail::storage::StorageBinding* storage_ = nullptr;
	const ResourceRoot* applicationRoot_ = nullptr;
	uint64_t controllerHandle_ = 0;
	detail::manager_storage::FontCatalogController* controller_ = nullptr;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	devSystems::DevMemoryRecorder* devMemoryRecorder_ = nullptr;
#endif
};

/** @} */

} // namespace FlowUi
