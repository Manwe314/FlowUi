#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Swapchain.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanAgenticFrameCapture.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"
#include "VulkanCpuTiming.hpp"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

static void vkCheck(const VulkanContext& context, VkResult result, FlowUi::ErrorSite site) {
	context.observeNativeResult(result, site);
	if (result != VK_SUCCESS) {
		FlowUi::ErrorCode code = result == VK_ERROR_DEVICE_LOST
									 ? FlowUi::ErrorCode::VulkanDeviceLost
									 : FlowUi::ErrorCode::VulkanNativeCallFailed;
		if (result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
			code = FlowUi::ErrorCode::AllocationFailed;
		}
		throw FlowUi::FlowUiException(
			FlowUi::makeError(code, site, 0u, 0u, static_cast<std::uint32_t>(result)));
	}
}

static VkSurfaceFormatKHR chooseSurfaceFormat(const std::vector<VkSurfaceFormatKHR>& formats) {
	const VkColorSpaceKHR desiredColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
	if (formats.size() == 1 && formats[0].format == VK_FORMAT_UNDEFINED &&
		formats[0].colorSpace == desiredColorSpace)
		return {VK_FORMAT_B8G8R8A8_SRGB, desiredColorSpace};
	for (const auto& format : formats) {
		if ((format.format == VK_FORMAT_B8G8R8A8_SRGB ||
			 format.format == VK_FORMAT_R8G8B8A8_SRGB) &&
			format.colorSpace == desiredColorSpace)
			return format;
	}
	throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::SwapchainUnavailable,
													FlowUi::ErrorSite::VulkanSwapchainCreate));
}

static VkPresentModeKHR choosePresentMode(const std::vector<VkPresentModeKHR>& modes,
										  FlowUi::PresentMode requested) {
	VkPresentModeKHR desired = VK_PRESENT_MODE_FIFO_KHR;

	switch (requested) {
	case FlowUi::PresentMode::Mailbox:
		desired = VK_PRESENT_MODE_MAILBOX_KHR;
		break;
	case FlowUi::PresentMode::Immediate:
		desired = VK_PRESENT_MODE_IMMEDIATE_KHR;
		break;
	case FlowUi::PresentMode::Fifo:
	default:
		desired = VK_PRESENT_MODE_FIFO_KHR;
		break;
	}

	for (auto mode : modes) {
		if (mode == desired) {
			return desired;
		}
	}

	return VK_PRESENT_MODE_FIFO_KHR;
}

static VkExtent2D chooseExtent(const VkSurfaceCapabilitiesKHR& caps,
							   const FlowUi::WindowConfig& config, VkExtent2D preferredExtent) {
	if (caps.currentExtent.width != UINT32_MAX) {
		return caps.currentExtent;
	}

	const uint32_t fallbackWidth = static_cast<uint32_t>(std::max(1, config.width));
	const uint32_t fallbackHeight = static_cast<uint32_t>(std::max(1, config.height));
	uint32_t width = preferredExtent.width > 0 ? preferredExtent.width : fallbackWidth;
	uint32_t height = preferredExtent.height > 0 ? preferredExtent.height : fallbackHeight;

	VkExtent2D extent{};
	extent.width = std::clamp(width, caps.minImageExtent.width, caps.maxImageExtent.width);
	extent.height = std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height);
	return extent;
}

static VkCompositeAlphaFlagBitsKHR chooseCompositeAlpha(VkCompositeAlphaFlagsKHR supported) {
	const VkCompositeAlphaFlagBitsKHR options[] = {
		VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
		VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR};

	for (auto option : options) {
		if (supported & option) {
			return option;
		}
	}

	return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
}

} // namespace

Swapchain::Swapchain(Swapchain&& other) noexcept {
	*this = std::move(other);
}

Swapchain& Swapchain::operator=(Swapchain&& other) noexcept {
	if (this == &other)
		return *this;
	std::swap(swapchain, other.swapchain);
	std::swap(format, other.format);
	std::swap(present_mode, other.present_mode);
	std::swap(colorSpace, other.colorSpace);
	std::swap(extent, other.extent);
	images.swap(other.images);
	views.swap(other.views);
	return *this;
}

void Swapchain::create(const FlowUi::WindowConfig& windowConfig,
					   const FlowUi::VulkanConfig& vulkanConfig, VulkanContext& vk,
					   VkSurfaceKHR surface, VkExtent2D preferredExtent,
					   VkSwapchainKHR oldSwapchain) {
	if (vk.device == VK_NULL_HANDLE || vk.phys == VK_NULL_HANDLE || surface == VK_NULL_HANDLE) {
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::ObjectNotInitialized,
														FlowUi::ErrorSite::VulkanSwapchainCreate));
	}

	VkSurfaceCapabilitiesKHR caps{};
	vkCheck(vk, vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.phys, surface, &caps),
			FlowUi::ErrorSite::VulkanSwapchainCreate);

	uint32_t formatCount = 0;
	vkCheck(vk, vkGetPhysicalDeviceSurfaceFormatsKHR(vk.phys, surface, &formatCount, nullptr),
			FlowUi::ErrorSite::VulkanSwapchainCreate);
	std::vector<VkSurfaceFormatKHR> formats(formatCount);
	if (formatCount > 0) {
		vkCheck(
			vk,
			vkGetPhysicalDeviceSurfaceFormatsKHR(vk.phys, surface, &formatCount, formats.data()),
			FlowUi::ErrorSite::VulkanSwapchainCreate);
	}

	uint32_t presentCount = 0;
	vkCheck(vk, vkGetPhysicalDeviceSurfacePresentModesKHR(vk.phys, surface, &presentCount, nullptr),
			FlowUi::ErrorSite::VulkanSwapchainCreate);
	std::vector<VkPresentModeKHR> presentModes(presentCount);
	if (presentCount > 0) {
		vkCheck(vk,
				vkGetPhysicalDeviceSurfacePresentModesKHR(vk.phys, surface, &presentCount,
														  presentModes.data()),
				FlowUi::ErrorSite::VulkanSwapchainCreate);
	}

	if (formats.empty() || presentModes.empty()) {
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::SwapchainUnavailable,
														FlowUi::ErrorSite::VulkanSwapchainCreate));
	}

	VkSurfaceFormatKHR chosenFormat = chooseSurfaceFormat(formats);
	VkPresentModeKHR presentMode = choosePresentMode(presentModes, vulkanConfig.presentMode);
	VkExtent2D chosenExtent = chooseExtent(caps, windowConfig, preferredExtent);

	uint32_t imageCount = caps.minImageCount + 1;
	uint32_t minDesired = std::max<uint32_t>(1u, vulkanConfig.framesInFlight);
	if (imageCount < minDesired) {
		imageCount = minDesired;
	}
	if (caps.maxImageCount > 0 && imageCount > caps.maxImageCount) {
		imageCount = caps.maxImageCount;
	}

	uint32_t queueFamilyIndices[] = {vk.graphicsQFamily, vk.presentQFamily};
	const bool useConcurrent = vk.graphicsQFamily != vk.presentQFamily;

	VkSwapchainCreateInfoKHR createInfo{};
	createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
	createInfo.surface = surface;
	createInfo.minImageCount = imageCount;
	createInfo.imageFormat = chosenFormat.format;
	createInfo.imageColorSpace = chosenFormat.colorSpace;
	createInfo.imageExtent = chosenExtent;
	createInfo.imageArrayLayers = 1;
	createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	if (FlowUi::devSystems::agentic::frame_capture::requested(vk) &&
		(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0u) {
		createInfo.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
	}
#endif
	createInfo.imageSharingMode =
		useConcurrent ? VK_SHARING_MODE_CONCURRENT : VK_SHARING_MODE_EXCLUSIVE;
	createInfo.queueFamilyIndexCount = useConcurrent ? 2u : 0u;
	createInfo.pQueueFamilyIndices = useConcurrent ? queueFamilyIndices : nullptr;
	createInfo.preTransform = caps.currentTransform;
	createInfo.compositeAlpha = chooseCompositeAlpha(caps.supportedCompositeAlpha);
	createInfo.presentMode = presentMode;
	createInfo.clipped = VK_TRUE;
	createInfo.oldSwapchain = oldSwapchain;

	vkCheck(vk, vkCreateSwapchainKHR(vk.device, &createInfo, nullptr, &swapchain),
			FlowUi::ErrorSite::VulkanSwapchainCreate);

	uint32_t swapImageCount = 0;
	vkCheck(vk, vkGetSwapchainImagesKHR(vk.device, swapchain, &swapImageCount, nullptr),
			FlowUi::ErrorSite::VulkanSwapchainCreate);
	images.resize(swapImageCount);
	vkCheck(vk, vkGetSwapchainImagesKHR(vk.device, swapchain, &swapImageCount, images.data()),
			FlowUi::ErrorSite::VulkanSwapchainCreate);

	views.resize(images.size(), VK_NULL_HANDLE);
	for (size_t i = 0; i < images.size(); ++i) {
		VkImageViewCreateInfo viewInfo{};
		viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
		viewInfo.image = images[i];
		viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
		viewInfo.format = chosenFormat.format;
		viewInfo.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
							   VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
		viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		viewInfo.subresourceRange.baseMipLevel = 0;
		viewInfo.subresourceRange.levelCount = 1;
		viewInfo.subresourceRange.baseArrayLayer = 0;
		viewInfo.subresourceRange.layerCount = 1;

		vkCheck(vk, vkCreateImageView(vk.device, &viewInfo, nullptr, &views[i]),
				FlowUi::ErrorSite::VulkanSwapchainCreate);
	}

	format = chosenFormat.format;
	present_mode = presentMode;
	colorSpace = chosenFormat.colorSpace;
	extent = chosenExtent;
}

void Swapchain::destroy(VulkanContext& vk) {
	if (vk.device == VK_NULL_HANDLE) {
		views.clear();
		images.clear();
		swapchain = VK_NULL_HANDLE;
		format = VK_FORMAT_UNDEFINED;
		colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
		extent = {};
		return;
	}

	for (auto& view : views) {
		if (view != VK_NULL_HANDLE) {
			vkDestroyImageView(vk.device, view, nullptr);
			view = VK_NULL_HANDLE;
		}
	}
	views.clear();
	images.clear();

	if (swapchain != VK_NULL_HANDLE) {
		vkDestroySwapchainKHR(vk.device, swapchain, nullptr);
		swapchain = VK_NULL_HANDLE;
	}

	format = VK_FORMAT_UNDEFINED;
	colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
	extent = {};
}

SwapchainGeneration::SwapchainGeneration(SwapchainGeneration&& other) noexcept {
	*this = std::move(other);
}

SwapchainGeneration& SwapchainGeneration::operator=(SwapchainGeneration&& other) noexcept {
	if (this == &other)
		return *this;
	swapchain = std::move(other.swapchain);
	layouts.swap(other.layouts);
	imageInFlight.swap(other.imageInFlight);
	renderFinished.swap(other.renderFinished);
	presentComplete.swap(other.presentComplete);
	presentPending.swap(other.presentPending);
	std::swap(lastPresentId, other.lastPresentId);
	std::swap(lastCompletedPresentId, other.lastCompletedPresentId);
	std::swap(lastGraphicsUse, other.lastGraphicsUse);
	std::swap(targetGeneration, other.targetGeneration);
	std::swap(presentIdleRequired, other.presentIdleRequired);
	std::swap(compatibilityRetirementUsed, other.compatibilityRetirementUsed);
	std::swap(presentationRetired, other.presentationRetired);
	return *this;
}

void SwapchainGeneration::create(const FlowUi::WindowConfig& windowConfig,
								 const FlowUi::VulkanConfig& vulkanConfig, VulkanContext& vk,
								 VkSurfaceKHR surface, VkExtent2D preferredExtent,
								 VkSwapchainKHR oldSwapchain) {
	SwapchainGeneration candidate{};
	try {
		candidate.swapchain.create(windowConfig, vulkanConfig, vk, surface, preferredExtent,
								   oldSwapchain);
		const size_t imageCount = candidate.swapchain.images.size();
		candidate.layouts.assign(imageCount, VK_IMAGE_LAYOUT_UNDEFINED);
		candidate.imageInFlight.assign(imageCount, VK_NULL_HANDLE);
		candidate.renderFinished.assign(imageCount, VK_NULL_HANDLE);
		candidate.presentComplete.assign(imageCount, VK_NULL_HANDLE);
		candidate.presentPending.assign(imageCount, 0u);
		VkSemaphoreCreateInfo semaphoreInfo{};
		semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
		for (VkSemaphore& semaphore : candidate.renderFinished) {
			vkCheck(vk, vkCreateSemaphore(vk.device, &semaphoreInfo, nullptr, &semaphore),
					FlowUi::ErrorSite::VulkanSwapchainCreate);
		}
		if (vk.wsiRetirementMode == WsiRetirementMode::PresentFence) {
			VkFenceCreateInfo fenceInfo{};
			fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
			fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
			for (VkFence& fence : candidate.presentComplete) {
				vkCheck(vk, vkCreateFence(vk.device, &fenceInfo, nullptr, &fence),
						FlowUi::ErrorSite::VulkanSwapchainCreate);
			}
		}
	} catch (...) {
		candidate.destroy(vk);
		throw;
	}
	*this = std::move(candidate);
}

VkResult SwapchainGeneration::waitForPresentCompletion(VulkanContext& vk
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	, FlowUi::devSystems::DevTimingRecorder* recorder, FlowUi::WindowId window
#endif
) noexcept {
	if (swapchain.swapchain == VK_NULL_HANDLE)
		return VK_SUCCESS;
	if (presentationRetired)
		return VK_SUCCESS;
	if (vk.wsiRetirementMode == WsiRetirementMode::PresentFence && !presentIdleRequired) {
		for (size_t index = 0; index < presentComplete.size(); ++index) {
			if (index >= presentPending.size() || presentPending[index] == 0u)
				continue;
			const VkResult result = FLOWUI_VULKAN_WAIT(recorder, window, "flowui.wait.retire_present_fence",
				vkWaitForFences(vk.device, 1, &presentComplete[index], VK_TRUE, UINT64_MAX));
			vk.observeNativeResult(result, FlowUi::ErrorSite::VulkanSwapchainPresent);
			if (result != VK_SUCCESS)
				return result;
			presentPending[index] = 0u;
		}
		return VK_SUCCESS;
	}
	if (vk.wsiRetirementMode == WsiRetirementMode::PresentWait && !presentIdleRequired) {
		if (lastCompletedPresentId >= lastPresentId)
			return VK_SUCCESS;
		const uint64_t requestedPresentId = lastPresentId;
		const VkResult result = FLOWUI_VULKAN_WAIT(recorder, window, "flowui.wait.retire_present_id",
			vk.waitForPresent(swapchain.swapchain, requestedPresentId, UINT64_MAX));
		if (result == VK_SUCCESS) {
			lastCompletedPresentId = std::max(lastCompletedPresentId, requestedPresentId);
			std::fill(presentPending.begin(), presentPending.end(), 0u);
		}
		if (result != VK_ERROR_OUT_OF_DATE_KHR && result != VK_ERROR_SURFACE_LOST_KHR)
			return result;
		presentIdleRequired = true;
	}
	if (!presentIdleRequired && std::none_of(presentPending.begin(), presentPending.end(),
											 [](uint8_t pending) { return pending != 0u; }))
		return VK_SUCCESS;
	// Unextended WSI has no exact host completion signal at shutdown. Use its
	// conventional compatibility fallback, separately from graphics/storage proofs.
	const VkResult result = FLOWUI_VULKAN_WAIT(recorder, window, "flowui.wait.retire_present_device_idle",
		vkDeviceWaitIdle(vk.device));
	vk.observeNativeResult(result, FlowUi::ErrorSite::VulkanSwapchainPresent);
	if (result == VK_SUCCESS) {
		std::fill(presentPending.begin(), presentPending.end(), 0u);
		presentIdleRequired = false;
		compatibilityRetirementUsed = true;
		presentationRetired = true;
	}
	if (result == VK_ERROR_DEVICE_LOST)
		compatibilityRetirementUsed = true;
	return result;
}

void SwapchainGeneration::destroy(VulkanContext& vk) {
	if (vk.device != VK_NULL_HANDLE) {
		for (VkFence& fence : presentComplete) {
			if (fence != VK_NULL_HANDLE)
				vkDestroyFence(vk.device, fence, nullptr);
			fence = VK_NULL_HANDLE;
		}
		for (VkSemaphore& semaphore : renderFinished) {
			if (semaphore != VK_NULL_HANDLE)
				vkDestroySemaphore(vk.device, semaphore, nullptr);
			semaphore = VK_NULL_HANDLE;
		}
	}
	presentComplete.clear();
	presentPending.clear();
	renderFinished.clear();
	imageInFlight.clear();
	layouts.clear();
	lastPresentId = 0;
	lastCompletedPresentId = 0;
	presentIdleRequired = false;
	compatibilityRetirementUsed = false;
	presentationRetired = false;
	targetGeneration = 0;
	lastGraphicsUse = 0;
	swapchain.destroy(vk);
}
