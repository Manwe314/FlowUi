#pragma once
#include <string>
#include <vector>
#include <vulkan/vulkan.h>
namespace FlowUi::vulkan {
/** @brief Vulkan device requirements copied by vulkan::run() before it returns.
 * A device must support every required feature and extension to qualify. If no
 * device qualifies, startup fails. Validation and debug utilities are optional. */
struct Options {
	/** Core features to enable. Use VK_TRUE to require a bit and VK_FALSE otherwise. */
	VkPhysicalDeviceFeatures requiredFeatures{};
	/** Exact Vulkan device extension names. Empty names and embedded NULs are rejected. */
	std::vector<std::string> requiredDeviceExtensions{};
	/** Request validation only when RendererConfig::enableValidation also permits it. */
	bool enableValidation = true;
	/** Request debug utilities only when RendererConfig::enableDebugUtils also permits it. */
	bool enableDebugUtils = true;
};
} // namespace FlowUi::vulkan
