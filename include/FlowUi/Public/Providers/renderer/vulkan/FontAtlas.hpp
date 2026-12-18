#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if !FLOWUI_CONFIG_RENDERER_VULKAN
#error "FlowUi Vulkan font atlas access requires the selected Vulkan renderer"
#else
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include <cstdint>
#include <vulkan/vulkan.h>

struct VmaAllocation_T;

namespace FlowUi::Font {

/**
 * @brief Borrowed Vulkan resources for the font atlas array.
 *
 * Use FlowUi::vulkan::fontAtlasResource() for the native bundle and
 * FontManager::getAtlasResource() for provider-independent publication facts.
 * FlowUi owns the resources. Reacquire the bundle whenever bindingRevision
 * changes and discard handles before the owning service retires.
 */
struct AtlasArrayResource {
	/** @brief Atlas array image, null before publication. */
	VkImage image = VK_NULL_HANDLE;
	/** @brief Reserved allocation slot. The Vulkan observer currently leaves it null. */
	VmaAllocation_T* allocation = nullptr;
	/** @brief Array image view, null if unavailable. */
	VkImageView view = VK_NULL_HANDLE;
	/** @brief Atlas sampler, null if unavailable. */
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
/**
 * @brief Observe the native atlas by value without acquiring ownership.
 *
 * An uninitialized manager fails. A successful snapshot can contain null handles
 * before publication. Check the handles required for sampling and reacquire on
 * binding revision changes.
 */
[[nodiscard]] Result<Font::AtlasArrayResource>
fontAtlasResource(const FontManager& manager) noexcept;
} // namespace FlowUi::vulkan

#endif // FLOWUI_CONFIG_RENDERER_VULKAN
