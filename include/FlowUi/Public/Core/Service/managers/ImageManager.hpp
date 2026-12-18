#pragma once

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#include <filesystem>
#include <string_view>
#if FLOWUI_CONFIG_DEV_MODE
#include <cstdint>
#include <string>
#include <vector>
#include "FlowUi/Public/Core/Service/identificationTypes/TextureHandle.hpp"
#endif

#include "FlowUi/Public/Core/Service/graphics/TextureRef.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorPolicy.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ResourceKey.hpp"

namespace FlowUi {

class ResourceRoot;

namespace detail {
namespace image {
struct ImageManagerAccess;
}
namespace storage {
class StorageBinding;
}
} // namespace detail
namespace devSystems {
class DevMemoryRecorder;
class MemorySampleSink;
}

namespace detail {
class AppRuntime;
}

/** @addtogroup flowui_image_manager
 * @{
 */

/**
 * @brief App-shared image loading and generation-checked texture lookup.
 *
 * Relative files use the application asset directory when configured and the working
 * directory otherwise. Absolute paths are always read directly.
 *
 * Check AppService::images() before borrowing the manager with result->get().
 * Both file examples assume logo.png is directly inside the application root.
 * If the root already ends in assets, adding assets/ again would search a subdirectory.
 * Keys must be app-wide and use ResourceDomain::Image or ResourceDomain::Auto.
 */
class ImageManager {
public:
	/**
	 * @brief Load an encoded image and publish its sampled texture.
	 *
	 * The UTF-8 file path is consumed synchronously. Supported stb_image formats are decoded as
	 * RGBA8 sRGB, then normalized before upload so texture samples are linear-premultiplied.
	 * Opaque source bytes are preserved. The manager prepares a replacement before
	 * publishing it. Replaced generations retire after their recorded GPU uses.
	 * Registration queues an upload. Neither registration nor a subsequent lookup
	 * waits for GPU completion.
	 * The built-in storage can bind the fallback texture while a generation is unavailable.
	 * ErrorPolicy::missingImage determines how a lookup miss is displayed.
	 *
	 * @return True for insertion or false for a completed replacement. Check the
	 * result for initialization, path, decoding, allocation or storage failures first.
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey key{"brand/logo"};
	 * auto result = manager.registerImage(key, "logo.png");
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto inserted = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<bool> registerImage(ResourceKey key, std::string_view filePath) noexcept;
	/**
	 * @brief Load an encoded image from a native filesystem path.
	 *
	 * The file path uses the same base as registerImage(). Both overloads decode
	 * synchronously and queue an upload. Check the result before reading the insertion flag.
	 *
	 * @return Success contains true for insertion or false for a completed replacement; inspect the Result separately from that bool.
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey key{"brand/logo"};
	 * const std::filesystem::path assetPath{"logo.png"};
	 * auto result = manager.register_image_file(key, assetPath);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto inserted = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<bool> register_image_file(ResourceKey key, const std::filesystem::path& file_path) noexcept;

	/**
	 * @brief Unregister an image and retire its texture generation.
	 *
	 * Discard references to this generation. If the key is registered again, look
	 * up the replacement. GPU backing retires after all recorded uses finish.
	 *
	 * @return Success contains true if removed and false if no image was registered.
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey key{"brand/logo"};
	 * auto result = manager.removeImage(key);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto removed = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<bool> removeImage(ResourceKey key) noexcept;

	/**
	 * @brief Test whether an image key is registered.
	 *
	 * This checks the published registration without loading a file, interning
	 * a name or waiting for the renderer to finish the upload.
	 *
	 * @return Success contains true when registered or false when absent; an invalid key or detached manager is an error.
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey key{"brand/logo"};
	 * auto result = manager.contains(key);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto registered = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<bool> contains(ResourceKey key) const noexcept;

	/**
	 * @brief Resolve an image key to a TextureRef value.
	 *
	 * The returned value holds a numeric sourceKey and a generation-checked handle.
	 * Development builds borrow the input spelling during lookup and retain a stable
	 * copy when available. The caller can release the original bytes after the call.
	 * The handle owns no GPU resources. Reacquire it after replacement or removal.
	 * Adjust fitMode and tintEnabled for presentation and leave the handle and UVs intact.
	 *
	 * @return A missing key succeeds with an invalid handle and a once-per-key
	 * diagnostic. ErrorPolicy::missingImage selects omission (SkipVisual) or
	 * the renderer's fallback texture. A hit does not imply upload completion.
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey key{"brand/logo"};
	 * auto result = manager.getTexture(key);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto texture = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<TextureRef> getTexture(ResourceKey key) const noexcept;

#if FLOWUI_CONFIG_DEV_MODE
	/** @brief Borrowed image registration metadata valid during visitation. */
	struct DevImageView {
		/** @brief Borrowed application-defined image registration key. */
		ResourceKey key{};
		/** @brief Borrowed UTF-8 source path retained for development inspection. */
		std::string_view sourcePath{};
		/** @brief Borrowed image texture generation; removal/replacement invalidates it. */
		TextureHandle texture{};
	};
	/** @brief Synchronous observation callback; return false to stop visitation. Arguments are borrowed for the call. */
	using DevImageVisitor = bool (*)(void*, const DevImageView&);
	/** @brief Read the image catalogue revision. Available only with FLOWUI_CONFIG_DEV_MODE. */
	[[nodiscard]] std::uint64_t devRevision() const noexcept { return devRevision_; }
	/** @brief Return the number of currently published entries in this development catalogue. */
	[[nodiscard]] std::size_t devImageCount() const noexcept { return devImages_.size(); }
	/**
	 * @brief Observe development catalogue entries without invoking application operations.
	 *
	 * Available with FLOWUI_CONFIG_DEV_MODE. The example counts image registrations with a retained spelling.
	 * Copy any needed values during the callback. Keep the catalogue unchanged
	 * throughout the visit. Visitor exceptions become errors and earlier callback
	 * effects remain visible.
	 *
	 * @return True after a complete visit, including an empty catalogue. False
	 * indicates early stop or a null visitor. Check for failure
	 * before reading this flag.
	 *
	 * @code{.cpp}
	 * #if FLOWUI_CONFIG_DEV_MODE
	 * std::size_t count = 0;
	 * auto result = manager.visitDevImages(&count,
	 *     [](void* target, const FlowUi::ImageManager::DevImageView& image) {
	 *         auto& observedCount = *static_cast<std::size_t*>(target);
	 *         if (!image.key.debugName.empty()) {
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
	Result<bool> visitDevImages(void* userData, DevImageVisitor visitor) const noexcept;
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** @brief Report owned image catalogue metadata independently of registered texture backing. */
	void appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept;
	/** @brief Attach a borrowed development memory recorder; null disables recording. */
	void setDevMemoryRecorder(devSystems::DevMemoryRecorder* recorder) noexcept { devMemoryRecorder_ = recorder; }
#endif
private:
	friend class detail::AppRuntime;
	friend struct detail::image::ImageManagerAccess;

	void init(detail::storage::StorageBinding& storageSystem, MissingVisualPolicy missingPolicy,
			  const ResourceRoot* applicationRoot = nullptr);
	void destroy() noexcept;

	detail::storage::StorageBinding* storage_ = nullptr;
	const ResourceRoot* applicationRoot_ = nullptr;
	MissingVisualPolicy missingPolicy_ = MissingVisualPolicy::UseFallbackTexture;
#if FLOWUI_CONFIG_DEV_MODE
	struct DevImageRecord {
		ResourceKey key{};
		std::string sourcePath{};
		TextureHandle texture{};
	};
	std::vector<DevImageRecord> devImages_{};
	std::uint64_t devRevision_ = 1;
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	devSystems::DevMemoryRecorder* devMemoryRecorder_ = nullptr;
#endif
};

/** @} */

} // namespace FlowUi
