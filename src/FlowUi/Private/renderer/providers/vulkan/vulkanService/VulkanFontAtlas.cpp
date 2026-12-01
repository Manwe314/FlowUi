#include "FlowUi/Private/ApiBoundary.hpp"
#include "FlowUi/Private/resourceService/FontCatalogController.hpp"
#include "FlowUi/Private/storageSystem/StorageBinding.hpp"
#include "FlowUi/Public/interop/vulkan/FontAtlas.hpp"
#include "FlowUi/Public/managers/FontManager.hpp"

namespace FlowUi::detail::font {
/** Selected native extension access; the common catalogue owns semantic publications only. */
struct FontAtlasAccess {
	[[nodiscard]] static Result<Font::AtlasArrayResource>
	observe(const FontManager& manager) noexcept try {
		if (!manager.controller_ || !manager.storage_)
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::FontLookupFamily));
		const auto& controller = *manager.controller_;
		auto& storage = manager.storage_->system();
		const auto publication = controller.borrowedAtlas;
		return Font::AtlasArrayResource{
			.image = controller.atlasImage ? storage.nativeImage(controller.atlasImage).nativeImage
										   : VK_NULL_HANDLE,
			.view = controller.atlasView
						? storage.nativeImageView(controller.atlasView).nativeImageView
						: VK_NULL_HANDLE,
			.sampler = controller.atlasSampler
						   ? storage.nativeSampler(controller.atlasSampler).nativeSampler
						   : VK_NULL_HANDLE,
			.width = publication.width,
			.height = publication.height,
			.layersUsed = publication.layersUsed,
			.layersCapacity = publication.layersCapacity,
			.bindingRevision = publication.bindingRevision,
		};
	} catch (...) {
		return unexpectedError(currentExceptionError(ErrorSite::FontLookupFamily));
	}
};
} // namespace FlowUi::detail::font

namespace FlowUi::vulkan {
Result<Font::AtlasArrayResource> fontAtlasResource(const FontManager& manager) noexcept {
	return detail::font::FontAtlasAccess::observe(manager);
}
} // namespace FlowUi::vulkan
