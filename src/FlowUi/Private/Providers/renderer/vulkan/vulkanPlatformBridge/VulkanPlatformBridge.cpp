#include <vulkan/vulkan.h>

#include "FlowUi/Private/Core/Service/errorManagement/ErrorReporting.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanPlatformBridge/VulkanPlatformBridge.hpp"
#include <new>
#include <utility>

namespace FlowUi::detail::renderer {
VulkanPlatformAttachment::VulkanPlatformAttachment(
	VkInstance instance, VkSurfaceKHR surface,
	platform::PresentationTargetIdentity identity) noexcept
	: identity_(identity), ownerThread_(std::this_thread::get_id()), instance_(instance),
	  surface_(surface) {}
VulkanPlatformAttachment::~VulkanPlatformAttachment() noexcept {
	reset();
}
VulkanPlatformAttachment::VulkanPlatformAttachment(VulkanPlatformAttachment&& other) noexcept
	: identity_(other.identity_), ownerThread_(other.ownerThread_),
	  instance_(std::exchange(other.instance_, VK_NULL_HANDLE)),
	  surface_(std::exchange(other.surface_, VK_NULL_HANDLE)) {}
VulkanPlatformAttachment&
VulkanPlatformAttachment::operator=(VulkanPlatformAttachment&& other) noexcept {
	if (this != &other) {
		reset();
		if (surface_ != VK_NULL_HANDLE)
			return *this;
		identity_ = other.identity_;
		ownerThread_ = other.ownerThread_;
		instance_ = std::exchange(other.instance_, VK_NULL_HANDLE);
		surface_ = std::exchange(other.surface_, VK_NULL_HANDLE);
	}
	return *this;
}
VulkanPlatformAttachmentView VulkanPlatformAttachment::view() const noexcept {
	return {identity_, instance_, surface_};
}
void VulkanPlatformAttachment::reset() noexcept {
	if (surface_ == VK_NULL_HANDLE)
		return;
	if (ownerThread_ != std::this_thread::get_id()) {
		reportErrorEvent(ErrorEventView{
			.error = makeError(ErrorCode::WrongThread, ErrorSite::WindowSurfaceCreate),
			.kind = ErrorEventKind::Reported});
		return;
	}
	vkDestroySurfaceKHR(instance_, std::exchange(surface_, VK_NULL_HANDLE), nullptr);
	instance_ = VK_NULL_HANDLE;
	identity_ = {};
}
void VulkanPlatformAttachment::release(const VulkanAttachmentReleaseContext& context) noexcept {
	if (surface_ != VK_NULL_HANDLE && context.instance != instance_) {
		reportErrorEvent(ErrorEventView{
			.error = makeError(ErrorCode::RendererGenerationStale, ErrorSite::WindowSurfaceCreate),
			.kind = ErrorEventKind::Reported});
		return;
	}
	reset();
}
VkSurfaceKHR VulkanPlatformAttachment::takeSurface() noexcept {
	instance_ = VK_NULL_HANDLE;
	identity_ = {};
	return std::exchange(surface_, VK_NULL_HANDLE);
}
Result<VulkanBootstrapRequirements> queryGlfwVulkanRequirements() noexcept {
	std::uint32_t count = 0;
	const char** extensions = glfwGetRequiredInstanceExtensions(&count);
	if (!extensions || count == 0)
		return unexpectedError(makeError(ErrorCode::PlatformRequiredExtensionMissing,
										 ErrorSite::WindowRequiredExtensions));
	try {
		return VulkanBootstrapRequirements{
			std::vector<const char*>(extensions, extensions + count)};
	} catch (const std::bad_alloc&) {
		return unexpectedError(
			makeError(ErrorCode::AllocationFailed, ErrorSite::WindowRequiredExtensions));
	}
}
Result<VkSurfaceKHR> createGlfwVulkanSurface(GLFWwindow* window, VkInstance instance) noexcept {
	if (!window || instance == VK_NULL_HANDLE)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::WindowSurfaceCreate));
	VkSurfaceKHR surface = VK_NULL_HANDLE;
	const auto nativeResult = glfwCreateWindowSurface(instance, window, nullptr, &surface);
	if (nativeResult != VK_SUCCESS || surface == VK_NULL_HANDLE) {
		if (surface != VK_NULL_HANDLE)
			vkDestroySurfaceKHR(instance, surface, nullptr);
		return unexpectedError(makeError(ErrorCode::PlatformSurfaceCreationFailed,
										 ErrorSite::WindowSurfaceCreate, 0u, 0u,
										 static_cast<std::uint32_t>(nativeResult)));
	}
	return surface;
}
} // namespace FlowUi::detail::renderer
