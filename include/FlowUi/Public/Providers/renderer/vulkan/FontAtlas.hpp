#pragma once

#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#if !FLOWUI_RENDERER_VULKAN
#error "FlowUi Vulkan font atlas access requires the selected Vulkan renderer"
#else
#include "FlowUi/Public/Core/errorManagement/Result.hpp"
#include <cstdint>
#include <vulkan/vulkan.h>

struct VmaAllocation_T;

namespace FlowUi::Font {

/**
 * @brief Vulkan resources for the font atlas array.
 *
 * Use FlowUi::vulkan::fontAtlasResource(manager) to observe the native bundle.
 * The common FontManager::getAtlasResource() returns neutral publication facts.
 * All handles are borrowed from the font manager; do not destroy them. Atlas
 * growth may replace binding resources, so re-read them when bindingRevision
 * changes and do not retain handles beyond the owning App lifetime.
 */
struct AtlasArrayResource {
	/** @brief Vulkan image handle. */
	VkImage image = VK_NULL_HANDLE;
	/** @brief VMA allocation handle. */
	VmaAllocation_T* allocation = nullptr;
	/** @brief Vulkan image view handle. */
	VkImageView view = VK_NULL_HANDLE;
	/** @brief Vulkan sampler handle. */
	VkSampler sampler = VK_NULL_HANDLE;
	/** @brief Atlas width in pixels. */
	uint32_t width = 0;
	/** @brief Atlas height in pixels. */
	uint32_t height = 0;
	/** @brief Number of atlas layers currently used. */
	uint32_t layersUsed = 0;
	/** @brief Number of atlas layers currently allocated. */
	uint32_t layersCapacity = 0;
	/** @brief Revision incremented when atlas binding data changes. */
	uint32_t bindingRevision = 0;
};

} // namespace FlowUi::Font

namespace FlowUi {
struct FontManager;
}
namespace FlowUi::vulkan {
/** Observe borrowed native atlas handles by value; reacquire after binding publication changes. */
[[nodiscard]] Result<Font::AtlasArrayResource>
fontAtlasResource(const FontManager& manager) noexcept;
} // namespace FlowUi::vulkan

#endif // FLOWUI_RENDERER_VULKAN
