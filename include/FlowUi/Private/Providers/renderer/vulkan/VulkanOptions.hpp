#pragma once
#include <string>
#include <vector>
#include <vulkan/vulkan.h>
namespace FlowUi::vulkan {
/** Owned native startup requirements; no caller feature chain or string views are borrowed. */
struct Options {
	VkPhysicalDeviceFeatures requiredFeatures{};
	std::vector<std::string> requiredDeviceExtensions{};
	bool enableValidation = true;
	bool enableDebugUtils = true;
};
} // namespace FlowUi::vulkan
