#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanAgenticFrameCapture.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

#define VMA_VULKAN_VERSION 1003000
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/Vma.hpp"

namespace {

static void vkCheck(const VulkanContext& context, VkResult result, FlowUi::ErrorSite site) {
	context.observeNativeResult(result, site);
	if (result != VK_SUCCESS) {
		FlowUi::ErrorCode code = FlowUi::ErrorCode::VulkanNativeCallFailed;
		if (result == VK_ERROR_DEVICE_LOST)
			code = FlowUi::ErrorCode::VulkanDeviceLost;
		if (result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
			code = FlowUi::ErrorCode::AllocationFailed;
		}
		throw FlowUi::FlowUiException(
			FlowUi::makeError(code, site, 0u, 0u, static_cast<std::uint32_t>(result)));
	}
}

[[nodiscard]] bool supportsRequiredFeatures(const VkPhysicalDeviceFeatures& supported,
											const VkPhysicalDeviceFeatures& required) noexcept {
	static_assert(sizeof(VkPhysicalDeviceFeatures) % sizeof(VkBool32) == 0);
	std::array<VkBool32, sizeof(VkPhysicalDeviceFeatures) / sizeof(VkBool32)> supportedValues{},
		requiredValues{};
	std::memcpy(supportedValues.data(), &supported, sizeof(supported));
	std::memcpy(requiredValues.data(), &required, sizeof(required));
	for (size_t feature = 0; feature < requiredValues.size(); ++feature)
		if (requiredValues[feature] > VK_TRUE ||
			(requiredValues[feature] && !supportedValues[feature]))
			return false;
	return true;
}

static bool hasExtension(const char* name, const std::vector<VkExtensionProperties>& exts) {
	for (const auto& ext : exts) {
		if (std::strcmp(name, ext.extensionName) == 0) {
			return true;
		}
	}
	return false;
}

static bool hasLayer(const char* name, const std::vector<VkLayerProperties>& layers) {
	for (const auto& layer : layers) {
		if (std::strcmp(name, layer.layerName) == 0) {
			return true;
		}
	}
	return false;
}

VKAPI_ATTR VkBool32 VKAPI_CALL
debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT type,
			  const VkDebugUtilsMessengerCallbackDataEXT* callbackData, void* userData) {
	if (auto* context = static_cast<VulkanContext*>(userData)) {
		if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0u)
			context->validationErrorCount.fetch_add(1u, std::memory_order_relaxed);
		if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) != 0u)
			context->validationWarningCount.fetch_add(1u, std::memory_order_relaxed);
	}
	FlowUi::detail::reportErrorEvent(FlowUi::ErrorEventView{
		.error =
			FlowUi::makeError(FlowUi::ErrorCode::None, FlowUi::ErrorSite::VulkanDebugDiagnostic, 0u,
							  0u, static_cast<std::uint32_t>(severity)),
		.nativeMessage = callbackData && callbackData->pMessage
							 ? std::string_view{callbackData->pMessage}
							 : std::string_view{},
		.nativeCategory = static_cast<std::uint32_t>(type),
		.kind = FlowUi::ErrorEventKind::BackendDiagnostic,
	});
	return VK_FALSE;
}

static void populateDebugMessengerCreateInfo(VkDebugUtilsMessengerCreateInfoEXT& info) {
	info = {};
	info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
	info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT |
						   VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT |
						   VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
						   VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
	info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
					   VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
					   VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
	info.pfnUserCallback = debugCallback;
}

static VkResult CreateDebugUtilsMessengerEXT(VkInstance instance,
											 const VkDebugUtilsMessengerCreateInfoEXT* createInfo,
											 const VkAllocationCallbacks* allocator,
											 VkDebugUtilsMessengerEXT* messenger) {
	auto func = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
		vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
	if (func) {
		return func(instance, createInfo, allocator, messenger);
	}
	return VK_ERROR_EXTENSION_NOT_PRESENT;
}

static void DestroyDebugUtilsMessengerEXT(VkInstance instance, VkDebugUtilsMessengerEXT messenger,
										  const VkAllocationCallbacks* allocator) {
	auto func = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
		vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
	if (func) {
		func(instance, messenger, allocator);
	}
}

struct QueueFamilyIndices {
	uint32_t graphics = UINT32_MAX;
	uint32_t present = UINT32_MAX;

	bool complete() const { return graphics != UINT32_MAX && present != UINT32_MAX; }
};

static QueueFamilyIndices findQueueFamilies(VkPhysicalDevice device, VkSurfaceKHR surface) {
	QueueFamilyIndices indices{};

	uint32_t count = 0;
	vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
	std::vector<VkQueueFamilyProperties> families(count);
	vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());

	for (uint32_t i = 0; i < count; ++i) {
		if (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
			indices.graphics = i;
		}

		VkBool32 presentSupport =
			surface == VK_NULL_HANDLE && (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)
				? VK_TRUE
				: VK_FALSE;
		if (surface != VK_NULL_HANDLE)
			vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &presentSupport);
		if (presentSupport == VK_TRUE) {
			indices.present = i;
		}

		if (indices.complete()) {
			break;
		}
	}

	return indices;
}

static bool deviceHasExtension(VkPhysicalDevice device, const char* name) {
	uint32_t count = 0;
	vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
	std::vector<VkExtensionProperties> exts(count);
	vkEnumerateDeviceExtensionProperties(device, nullptr, &count, exts.data());
	return hasExtension(name, exts);
}

struct SwapchainSupport {
	VkSurfaceCapabilitiesKHR capabilities{};
	std::vector<VkSurfaceFormatKHR> formats;
	std::vector<VkPresentModeKHR> presentModes;
};

static SwapchainSupport querySwapchainSupport(VkPhysicalDevice device, VkSurfaceKHR surface) {
	SwapchainSupport support{};
	vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device, surface, &support.capabilities);

	uint32_t formatCount = 0;
	vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &formatCount, nullptr);
	if (formatCount > 0) {
		support.formats.resize(formatCount);
		vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &formatCount, support.formats.data());
	}

	uint32_t presentCount = 0;
	vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &presentCount, nullptr);
	if (presentCount > 0) {
		support.presentModes.resize(presentCount);
		vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &presentCount,
												  support.presentModes.data());
	}

	return support;
}

} // namespace

void VulkanContext::createInstance(const FlowUi::AppConfig& config,
								   const std::vector<const char*>& requiredExts) {
	if (instance != VK_NULL_HANDLE) {
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::ObjectAlreadyInitialized,
														FlowUi::ErrorSite::VulkanInstanceCreate));
	}

	uint32_t instanceVersion = VK_API_VERSION_1_0;
	auto enumerateInstanceVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
		vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion"));
	if (enumerateInstanceVersion) {
		vkCheck(*this, enumerateInstanceVersion(&instanceVersion),
				FlowUi::ErrorSite::VulkanInstanceCreate);
	}
	if (instanceVersion < VK_API_VERSION_1_3) {
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::VulkanVersionUnsupported,
														FlowUi::ErrorSite::VulkanInstanceCreate));
	}

	uint32_t extCount = 0;
	vkCheck(*this, vkEnumerateInstanceExtensionProperties(nullptr, &extCount, nullptr),
			FlowUi::ErrorSite::VulkanInstanceCreate);
	std::vector<VkExtensionProperties> availableExts(extCount);
	vkCheck(*this, vkEnumerateInstanceExtensionProperties(nullptr, &extCount, availableExts.data()),
			FlowUi::ErrorSite::VulkanInstanceCreate);

	std::vector<const char*> extensions = requiredExts;
	bool enableDebugUtils = config.renderer.enableDebugUtils;
	bool enableValidation = config.renderer.enableValidation;
	auto appendUnique = [&](const char* ext) {
		if (std::find(extensions.begin(), extensions.end(), ext) == extensions.end()) {
			extensions.push_back(ext);
		}
	};

	VkInstanceCreateFlags createFlags = 0;
	flags.set_flag(
		VulkanContext::Flag::surface_maintenance_enabled,
		std::any_of(requiredExts.begin(), requiredExts.end(),
					[](const char* extension) {
						return std::string_view(extension) == VK_KHR_SURFACE_EXTENSION_NAME;
					}) &&
			hasExtension("VK_EXT_surface_maintenance1", availableExts) &&
			hasExtension(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME, availableExts));
	if (flags.has_flag(VulkanContext::Flag::surface_maintenance_enabled)) {
		appendUnique(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
		appendUnique("VK_EXT_surface_maintenance1");
	}

	if (enableDebugUtils) {
		if (hasExtension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME, availableExts)) {
			appendUnique(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
		} else {
			enableDebugUtils = false;
			FlowUi::detail::reportErrorEvent(FlowUi::ErrorEventView{
				.error = FlowUi::makeError(FlowUi::ErrorCode::VulkanExtensionMissing,
										   FlowUi::ErrorSite::VulkanInstanceCreate),
				.nativeMessage =
					"VK_EXT_debug_utils is unavailable; continuing without the debug messenger.",
				.kind = FlowUi::ErrorEventKind::Resolved,
				.resolution = FlowUi::ErrorResolution::Skipped,
			});
		}
	}

#ifdef VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME
	if (hasExtension(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME, availableExts)) {
		appendUnique(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
		createFlags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
	}
#endif

	for (const char* ext : extensions) {
		if (!hasExtension(ext, availableExts)) {
			throw FlowUi::FlowUiException(
				FlowUi::makeError(FlowUi::ErrorCode::VulkanExtensionMissing,
								  FlowUi::ErrorSite::VulkanInstanceCreate));
		}
	}

	std::vector<const char*> layers;
	bool enableSynchronizationValidation = false;
	if (enableValidation) {
		uint32_t layerCount = 0;
		vkCheck(*this, vkEnumerateInstanceLayerProperties(&layerCount, nullptr),
				FlowUi::ErrorSite::VulkanInstanceCreate);
		std::vector<VkLayerProperties> availableLayers(layerCount);
		vkCheck(*this, vkEnumerateInstanceLayerProperties(&layerCount, availableLayers.data()),
				FlowUi::ErrorSite::VulkanInstanceCreate);
		if (hasLayer("VK_LAYER_KHRONOS_validation", availableLayers)) {
			layers.push_back("VK_LAYER_KHRONOS_validation");
			uint32_t layerExtensionCount = 0;
			vkCheck(*this,
					vkEnumerateInstanceExtensionProperties("VK_LAYER_KHRONOS_validation",
														   &layerExtensionCount, nullptr),
					FlowUi::ErrorSite::VulkanInstanceCreate);
			std::vector<VkExtensionProperties> layerExtensions(layerExtensionCount);
			vkCheck(*this,
					vkEnumerateInstanceExtensionProperties("VK_LAYER_KHRONOS_validation",
														   &layerExtensionCount,
														   layerExtensions.data()),
					FlowUi::ErrorSite::VulkanInstanceCreate);
			enableSynchronizationValidation =
				hasExtension(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME, availableExts) ||
				hasExtension(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME, layerExtensions);
			if (enableSynchronizationValidation)
				appendUnique(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
		} else {
			FlowUi::detail::reportErrorEvent(FlowUi::ErrorEventView{
				.error = FlowUi::makeError(FlowUi::ErrorCode::VulkanFeatureMissing,
										   FlowUi::ErrorSite::VulkanInstanceCreate),
				.nativeMessage = "VK_LAYER_KHRONOS_validation is unavailable; continuing without "
								 "validation layers.",
				.kind = FlowUi::ErrorEventKind::Resolved,
				.resolution = FlowUi::ErrorResolution::Skipped,
			});
		}
	}

	VkApplicationInfo appInfo{};
	appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
	appInfo.pApplicationName = config.window.title.c_str();
	appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
	appInfo.pEngineName = "FlowUi";
	appInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
	appInfo.apiVersion = VK_API_VERSION_1_3;

	VkInstanceCreateInfo createInfo{};
	createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
	createInfo.flags = createFlags;
	createInfo.pApplicationInfo = &appInfo;
	createInfo.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
	createInfo.ppEnabledExtensionNames = extensions.empty() ? nullptr : extensions.data();
	createInfo.enabledLayerCount = static_cast<uint32_t>(layers.size());
	createInfo.ppEnabledLayerNames = layers.empty() ? nullptr : layers.data();

	VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo{};
	if (enableDebugUtils) {
		populateDebugMessengerCreateInfo(debugCreateInfo);
		debugCreateInfo.pUserData = this;
		createInfo.pNext = &debugCreateInfo;
	}
	const VkValidationFeatureEnableEXT synchronizationFeature =
		VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
	VkValidationFeaturesEXT validationFeatures{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
	if (enableSynchronizationValidation) {
		validationFeatures.enabledValidationFeatureCount = 1u;
		validationFeatures.pEnabledValidationFeatures = &synchronizationFeature;
		validationFeatures.pNext = createInfo.pNext;
		createInfo.pNext = &validationFeatures;
	}

	vkCheck(*this, vkCreateInstance(&createInfo, nullptr, &instance),
			FlowUi::ErrorSite::VulkanInstanceCreate);
	validationEnabled = !layers.empty();
	synchronizationValidationEnabled = enableSynchronizationValidation;

	if (enableDebugUtils) {
		vkCheck(*this,
				CreateDebugUtilsMessengerEXT(instance, &debugCreateInfo, nullptr, &debugMessenger),
				FlowUi::ErrorSite::VulkanInstanceCreate);
	}
}

void VulkanContext::pickPhysicalDevice(const FlowUi::AppConfig& config, VkSurfaceKHR mainSurface) {
	if (instance == VK_NULL_HANDLE) {
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::ObjectNotInitialized,
							  FlowUi::ErrorSite::VulkanPhysicalDeviceSelect));
	}
	presentationEnabled = mainSurface != VK_NULL_HANDLE;

	uint32_t deviceCount = 0;
	vkCheck(*this, vkEnumeratePhysicalDevices(instance, &deviceCount, nullptr),
			FlowUi::ErrorSite::VulkanPhysicalDeviceSelect);
	if (deviceCount == 0) {
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::VulkanDeviceUnavailable,
							  FlowUi::ErrorSite::VulkanPhysicalDeviceSelect));
	}

	std::vector<VkPhysicalDevice> devices(deviceCount);
	vkCheck(*this, vkEnumeratePhysicalDevices(instance, &deviceCount, devices.data()),
			FlowUi::ErrorSite::VulkanPhysicalDeviceSelect);

	VkPhysicalDevice selected = VK_NULL_HANDLE;
	QueueFamilyIndices selectedQueues{};
	bool selectedDiscrete = false;

	for (VkPhysicalDevice device : devices) {
		VkPhysicalDeviceProperties props{};
		vkGetPhysicalDeviceProperties(device, &props);
		if (props.apiVersion < VK_API_VERSION_1_3) {
			continue;
		}

		if (presentationEnabled && !deviceHasExtension(device, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
			continue;
		}

		QueueFamilyIndices indices = findQueueFamilies(device, mainSurface);
		if (!indices.complete()) {
			continue;
		}

		if (presentationEnabled) {
			const auto support = querySwapchainSupport(device, mainSurface);
			if (support.formats.empty() || support.presentModes.empty())
				continue;
		}

		VkPhysicalDeviceVulkan12Features features12{
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
		VkPhysicalDeviceVulkan13Features features13{};
		features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
		features13.pNext = &features12;
		VkPhysicalDeviceFeatures2 features2{};
		features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
		features2.pNext = &features13;
		vkGetPhysicalDeviceFeatures2(device, &features2);

		if (!supportsRequiredFeatures(features2.features, options.requiredFeatures) ||
			std::any_of(options.requiredDeviceExtensions.begin(),
						options.requiredDeviceExtensions.end(),
						[device](const auto& extension) {
							return !deviceHasExtension(device, extension.c_str());
						}) ||
			!features13.dynamicRendering || !features12.descriptorIndexing ||
			!features12.runtimeDescriptorArray ||
			!features12.shaderSampledImageArrayNonUniformIndexing ||
			!features12.descriptorBindingPartiallyBound ||
			!features12.descriptorBindingSampledImageUpdateAfterBind) {
			continue;
		}

		const bool isDiscrete = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;

		if (config.renderer.preferDiscreteGPU) {
			if (isDiscrete && !selectedDiscrete) {
				selected = device;
				selectedQueues = indices;
				selectedDiscrete = true;
			} else if (selected == VK_NULL_HANDLE) {
				selected = device;
				selectedQueues = indices;
			}
		} else if (selected == VK_NULL_HANDLE) {
			selected = device;
			selectedQueues = indices;
			selectedDiscrete = isDiscrete;
		}
	}

	if (selected == VK_NULL_HANDLE) {
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::VulkanDeviceUnavailable,
							  FlowUi::ErrorSite::VulkanPhysicalDeviceSelect));
	}

	phys = selected;
	graphicsQFamily = selectedQueues.graphics;
	presentQFamily = selectedQueues.present;
}

bool VulkanContext::supportsPresentation(VkSurfaceKHR surface) const noexcept {
	if (!presentationEnabled || phys == VK_NULL_HANDLE || surface == VK_NULL_HANDLE ||
		presentQFamily == UINT32_MAX)
		return false;
	VkBool32 supported = VK_FALSE;
	const VkResult result =
		vkGetPhysicalDeviceSurfaceSupportKHR(phys, presentQFamily, surface, &supported);
	observeNativeResult(result, FlowUi::ErrorSite::AppCreateWindow);
	return result == VK_SUCCESS && supported == VK_TRUE;
}

void VulkanContext::createDevice(const FlowUi::AppConfig& config) {
	if (config.renderer.framesInFlight == 0)
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererConfigurationInvalid,
							  FlowUi::ErrorSite::VulkanLogicalDeviceCreate));
	if (phys == VK_NULL_HANDLE) {
		throw FlowUi::FlowUiException(FlowUi::makeError(
			FlowUi::ErrorCode::ObjectNotInitialized, FlowUi::ErrorSite::VulkanLogicalDeviceCreate));
	}
	if (graphicsQFamily == UINT32_MAX || presentQFamily == UINT32_MAX) {
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::VulkanDeviceUnavailable,
							  FlowUi::ErrorSite::VulkanLogicalDeviceCreate));
	}

	std::vector<uint32_t> uniqueFamilies;
	uniqueFamilies.push_back(graphicsQFamily);
	if (presentQFamily != graphicsQFamily) {
		uniqueFamilies.push_back(presentQFamily);
	}

	float priority = 1.0f;
	std::vector<VkDeviceQueueCreateInfo> queueInfos;
	queueInfos.reserve(uniqueFamilies.size());
	for (uint32_t family : uniqueFamilies) {
		VkDeviceQueueCreateInfo queueInfo{};
		queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
		queueInfo.queueFamilyIndex = family;
		queueInfo.queueCount = 1;
		queueInfo.pQueuePriorities = &priority;
		queueInfos.push_back(queueInfo);
	}

	std::vector<const char*> deviceExtensions;
	if (presentationEnabled)
		deviceExtensions.emplace_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
	deviceExtensions.reserve(options.requiredDeviceExtensions.size() + 8u);
	for (const auto& extension : options.requiredDeviceExtensions) {
		if (!deviceHasExtension(phys, extension.c_str()))
			throw FlowUi::FlowUiException(
				FlowUi::makeError(FlowUi::ErrorCode::VulkanFeatureMissing,
								  FlowUi::ErrorSite::VulkanLogicalDeviceCreate));
		if (std::none_of(deviceExtensions.begin(), deviceExtensions.end(),
						 [&extension](const char* existing) { return extension == existing; }))
			deviceExtensions.emplace_back(extension.c_str());
	}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	const bool enableCalibratedTimestamps =
		flags.has_flag(VulkanContext::Flag::dev_gpu_timing_requested) &&
		deviceHasExtension(phys, VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME);
	if (enableCalibratedTimestamps) {
		deviceExtensions.push_back(VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME);
	}
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
	const bool enableMemoryBudget = flags.has_flag(VulkanContext::Flag::dev_gpu_memory_requested) &&
									deviceHasExtension(phys, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
	if (enableMemoryBudget)
		deviceExtensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
#endif
	const bool hasSwapchainMaintenance1 =
		flags.has_flag(VulkanContext::Flag::surface_maintenance_enabled) &&
		deviceHasExtension(phys, VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
	const bool hasPresentId =
		presentationEnabled && deviceHasExtension(phys, VK_KHR_PRESENT_ID_EXTENSION_NAME);
	const bool hasPresentWait =
		presentationEnabled && deviceHasExtension(phys, VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
#ifdef VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME
	if (deviceHasExtension(phys, VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME)) {
		deviceExtensions.push_back(VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME);
	}
#endif

	VkPhysicalDeviceVulkan12Features supported12{};
	supported12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
	VkPhysicalDeviceVulkan13Features supported13{};
	supported13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
	supported13.pNext = &supported12;

	VkPhysicalDevicePresentIdFeaturesKHR supportedPresentId{};
	supportedPresentId.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR;
	VkPhysicalDevicePresentWaitFeaturesKHR supportedPresentWait{};
	supportedPresentWait.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR;
	VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT supportedMaintenance1{};
	supportedMaintenance1.sType =
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT;
	if (hasSwapchainMaintenance1) {
		supported12.pNext = &supportedMaintenance1;
	}
	if (hasPresentId && hasPresentWait) {
		if (hasSwapchainMaintenance1) {
			supportedMaintenance1.pNext = &supportedPresentId;
		} else {
			supported12.pNext = &supportedPresentId;
		}
		supportedPresentId.pNext = &supportedPresentWait;
	}

	VkPhysicalDeviceFeatures2 features2{};
	features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
	features2.pNext = &supported13;
	vkGetPhysicalDeviceFeatures2(phys, &features2);
	const bool enableMaintenance1 =
		hasSwapchainMaintenance1 && supportedMaintenance1.swapchainMaintenance1 == VK_TRUE;
	const bool enablePresentWait = !enableMaintenance1 && hasPresentId && hasPresentWait &&
								   supportedPresentId.presentId == VK_TRUE &&
								   supportedPresentWait.presentWait == VK_TRUE;
	if (enableMaintenance1) {
		deviceExtensions.push_back(VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME);
	} else if (enablePresentWait) {
		deviceExtensions.push_back(VK_KHR_PRESENT_ID_EXTENSION_NAME);
		deviceExtensions.push_back(VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
	}

	VkPhysicalDeviceVulkan12Features enabled12{};
	enabled12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
	enabled12.descriptorIndexing = supported12.descriptorIndexing ? VK_TRUE : VK_FALSE;
	enabled12.runtimeDescriptorArray = supported12.runtimeDescriptorArray ? VK_TRUE : VK_FALSE;
	enabled12.shaderSampledImageArrayNonUniformIndexing =
		supported12.shaderSampledImageArrayNonUniformIndexing ? VK_TRUE : VK_FALSE;
	enabled12.descriptorBindingPartiallyBound =
		supported12.descriptorBindingPartiallyBound ? VK_TRUE : VK_FALSE;
	enabled12.descriptorBindingSampledImageUpdateAfterBind =
		supported12.descriptorBindingSampledImageUpdateAfterBind ? VK_TRUE : VK_FALSE;

	if (!enabled12.descriptorIndexing || !enabled12.runtimeDescriptorArray ||
		!enabled12.shaderSampledImageArrayNonUniformIndexing ||
		!enabled12.descriptorBindingPartiallyBound ||
		!enabled12.descriptorBindingSampledImageUpdateAfterBind) {
		throw FlowUi::FlowUiException(FlowUi::makeError(
			FlowUi::ErrorCode::VulkanFeatureMissing, FlowUi::ErrorSite::VulkanLogicalDeviceCreate));
	}

	VkPhysicalDeviceVulkan13Features enabled13{};
	enabled13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
	enabled13.pNext = &enabled12;
	enabled13.dynamicRendering = supported13.dynamicRendering ? VK_TRUE : VK_FALSE;
	enabled13.synchronization2 = supported13.synchronization2 ? VK_TRUE : VK_FALSE;
	VkPhysicalDevicePresentIdFeaturesKHR enabledPresentId{};
	enabledPresentId.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR;
	enabledPresentId.presentId = enablePresentWait ? VK_TRUE : VK_FALSE;
	VkPhysicalDevicePresentWaitFeaturesKHR enabledPresentWait{};
	enabledPresentWait.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR;
	enabledPresentWait.presentWait = enablePresentWait ? VK_TRUE : VK_FALSE;
	VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT enabledMaintenance1{};
	enabledMaintenance1.sType =
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT;
	enabledMaintenance1.swapchainMaintenance1 = enableMaintenance1 ? VK_TRUE : VK_FALSE;
	if (enableMaintenance1) {
		enabled12.pNext = &enabledMaintenance1;
	} else if (enablePresentWait) {
		enabled12.pNext = &enabledPresentId;
		enabledPresentId.pNext = &enabledPresentWait;
	}

	if (!enabled13.dynamicRendering) {
		throw FlowUi::FlowUiException(FlowUi::makeError(
			FlowUi::ErrorCode::VulkanFeatureMissing, FlowUi::ErrorSite::VulkanLogicalDeviceCreate));
	}

	VkDeviceCreateInfo createInfo{};
	createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
	createInfo.queueCreateInfoCount = static_cast<uint32_t>(queueInfos.size());
	createInfo.pQueueCreateInfos = queueInfos.data();
	createInfo.enabledExtensionCount = static_cast<uint32_t>(deviceExtensions.size());
	createInfo.ppEnabledExtensionNames = deviceExtensions.data();
	createInfo.pNext = &enabled13;
	if (!supportsRequiredFeatures(features2.features, options.requiredFeatures))
		throw FlowUi::FlowUiException(FlowUi::makeError(
			FlowUi::ErrorCode::VulkanFeatureMissing, FlowUi::ErrorSite::VulkanLogicalDeviceCreate));
	createInfo.pEnabledFeatures = &options.requiredFeatures;

	vkCheck(*this, vkCreateDevice(phys, &createInfo, nullptr, &device),
			FlowUi::ErrorSite::VulkanLogicalDeviceCreate);
	enabledCoreFeatures = options.requiredFeatures;
	dynamicRenderingEnabled = enabled13.dynamicRendering == VK_TRUE;
	sampledImageArrayNonUniformIndexingEnabled =
		enabled12.shaderSampledImageArrayNonUniformIndexing == VK_TRUE;
	uint32_t queueFamilyCount = 0;
	vkGetPhysicalDeviceQueueFamilyProperties(phys, &queueFamilyCount, nullptr);
	std::vector<VkQueueFamilyProperties> negotiatedQueueFamilies(queueFamilyCount);
	vkGetPhysicalDeviceQueueFamilyProperties(phys, &queueFamilyCount,
											 negotiatedQueueFamilies.data());
	graphicsQueueFlags = graphicsQFamily < negotiatedQueueFamilies.size()
							 ? negotiatedQueueFamilies[graphicsQFamily].queueFlags
							 : 0;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	flags.set_flag(VulkanContext::Flag::synchronization2_enabled,
				   enabled13.synchronization2 == VK_TRUE);
	if (enableCalibratedTimestamps) {
		getCalibratedTimestampsEXT = reinterpret_cast<PFN_vkGetCalibratedTimestampsEXT>(
			vkGetDeviceProcAddr(device, "vkGetCalibratedTimestampsEXT"));
	}
	flags.set_flag(VulkanContext::Flag::calibrated_timestamps_enabled,
				   getCalibratedTimestampsEXT != nullptr);
#endif

	vkGetDeviceQueue(device, graphicsQFamily, 0, &graphicsQ);
	vkGetDeviceQueue(device, presentQFamily, 0, &presentQ);
	if (enableMaintenance1) {
		wsiRetirementMode = WsiRetirementMode::PresentFence;
	} else if (enablePresentWait) {
		waitForPresentKHR = reinterpret_cast<PFN_vkWaitForPresentKHR>(
			vkGetDeviceProcAddr(device, "vkWaitForPresentKHR"));
		if (waitForPresentKHR)
			wsiRetirementMode = WsiRetirementMode::PresentWait;
	}

	VmaAllocatorCreateInfo allocatorInfo{};
	allocatorInfo.instance = instance;
	allocatorInfo.physicalDevice = phys;
	allocatorInfo.device = device;
	allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
	if (enableMemoryBudget)
		allocatorInfo.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;
	flags.set_flag(VulkanContext::Flag::memory_budget_enabled, enableMemoryBudget);
#endif
	vkCheck(*this, vmaCreateAllocator(&allocatorInfo, &allocator),
			FlowUi::ErrorSite::VulkanAllocatorCreate);
}

VkResult VulkanContext::waitForPresent(VkSwapchainKHR swapchain, uint64_t presentId,
									   uint64_t timeout) const noexcept {
	if (wsiRetirementMode != WsiRetirementMode::PresentWait || !waitForPresentKHR ||
		swapchain == VK_NULL_HANDLE || presentId == 0) {
		return VK_ERROR_FEATURE_NOT_PRESENT;
	}
	const VkResult result = waitForPresentKHR(device, swapchain, presentId, timeout);
	observeNativeResult(result, FlowUi::ErrorSite::VulkanSwapchainPresent);
	return result;
}

void VulkanContext::destroy() {
	if (device != VK_NULL_HANDLE) {
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		// The enclosing owner must establish retirement and release captures before roots.
		if (FlowUi::devSystems::agentic::frame_capture::pending_bytes(*this) != 0u)
			FlowUi::detail::terminateForFatalError(FlowUi::makeError(
				FlowUi::ErrorCode::InternalInvariantBroken, FlowUi::ErrorSite::AppDestroyWindow));
		FlowUi::devSystems::agentic::frame_capture::discard_device(*this);
#endif
		if (allocator) {
			vmaDestroyAllocator(allocator);
			allocator = nullptr;
		}
#if FLOWUI_CONFIG_DEV_MODE
		flags.set_flag(VulkanContext::Flag::memory_budget_enabled, false);
#endif
		vkDestroyDevice(device, nullptr);
		device = VK_NULL_HANDLE;
	}

	if (debugMessenger != VK_NULL_HANDLE && instance != VK_NULL_HANDLE) {
		DestroyDebugUtilsMessengerEXT(instance, debugMessenger, nullptr);
		debugMessenger = VK_NULL_HANDLE;
	}

	if (instance != VK_NULL_HANDLE) {
		vkDestroyInstance(instance, nullptr);
		instance = VK_NULL_HANDLE;
	}

	phys = VK_NULL_HANDLE;
	flags.set_flag(VulkanContext::Flag::surface_maintenance_enabled, false);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	flags.set_flag(VulkanContext::Flag::dev_gpu_timing_requested, true);
	flags.set_flag(VulkanContext::Flag::synchronization2_enabled, false);
	flags.set_flag(VulkanContext::Flag::calibrated_timestamps_enabled, false);
	getCalibratedTimestampsEXT = nullptr;
#endif
	graphicsQFamily = UINT32_MAX;
	enabledCoreFeatures = {};
	graphicsQueueFlags = 0;
	dynamicRenderingEnabled = false;
	presentationEnabled = false;
	sampledImageArrayNonUniformIndexingEnabled = false;
	presentQFamily = UINT32_MAX;
	graphicsQ = VK_NULL_HANDLE;
	presentQ = VK_NULL_HANDLE;
	wsiRetirementMode = WsiRetirementMode::LegacyDeviceIdle;
	waitForPresentKHR = nullptr;
}
