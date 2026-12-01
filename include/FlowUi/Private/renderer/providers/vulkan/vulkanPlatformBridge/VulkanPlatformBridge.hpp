#pragma once

#include "FlowUi/Private/platformProviderService/providers/glfw/GlfwPlatformProviderService.hpp"
#include "FlowUi/Private/renderer/RendererPlatformBridgeConcept.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/VulkanRendererTypes.hpp"
#include <thread>
#include <utility>
#include <vector>

namespace FlowUi::detail::renderer {
/** GLFW-required Vulkan instance extensions, borrowed from the initialized host runtime. */
struct VulkanBootstrapRequirements {
	std::vector<const char*> instanceExtensions;
};
/** Roots required for a native host attachment before selecting the graphics device. */
struct VulkanBootstrapContext {
	VkInstance instance = VK_NULL_HANDLE;
};
/** Borrowed attachment view; copying it does not extend surface or host lifetime. */
struct VulkanPlatformAttachmentView {
	platform::PresentationTargetIdentity identity{};
	VkInstance instance = VK_NULL_HANDLE;
	VkSurfaceKHR surface = VK_NULL_HANDLE;
};
/** Native release must execute after graphics and presentation retention have retired. */
struct VulkanAttachmentReleaseContext {
	VkInstance instance = VK_NULL_HANDLE;
};
/** A refresh observes host state and never replaces an in-use attachment. */
enum class PlatformAttachmentUpdate : std::uint8_t { Unchanged, Unavailable, ReattachmentRequired };

/** Move-only pre-storage attachment owner; graphics roots and the borrowed host enclose it. */
class VulkanPlatformAttachment final {
public:
	VulkanPlatformAttachment() noexcept = default;
	VulkanPlatformAttachment(VkInstance instance, VkSurfaceKHR surface,
							 platform::PresentationTargetIdentity identity) noexcept;
	~VulkanPlatformAttachment() noexcept;
	VulkanPlatformAttachment(VulkanPlatformAttachment&& other) noexcept;
	VulkanPlatformAttachment& operator=(VulkanPlatformAttachment&& other) noexcept;
	VulkanPlatformAttachment(const VulkanPlatformAttachment&) = delete;
	VulkanPlatformAttachment& operator=(const VulkanPlatformAttachment&) = delete;
	/** Observe the retained native connection. */
	[[nodiscard]] VulkanPlatformAttachmentView view() const noexcept;
	/** Destroy an eligible native surface in its original instance and host thread. */
	void release(const VulkanAttachmentReleaseContext& context) noexcept;
	/** Transfer native ownership to the renderer's registered target-generation owner. */
	[[nodiscard]] VkSurfaceKHR takeSurface() noexcept;

private:
	void reset() noexcept;
	platform::PresentationTargetIdentity identity_{};
	std::thread::id ownerThread_{};
	VkInstance instance_ = VK_NULL_HANDLE;
	VkSurfaceKHR surface_ = VK_NULL_HANDLE;
};

/** Query the real GLFW Vulkan host requirements; no platform contract names these extensions. */
[[nodiscard]] Result<VulkanBootstrapRequirements> queryGlfwVulkanRequirements() noexcept;
/** Create the real GLFW/Vulkan surface after typed host validation. */
[[nodiscard]] Result<VkSurfaceKHR> createGlfwVulkanSurface(GLFWwindow* window,
														   VkInstance instance) noexcept;

/** Complete maintained Vulkan/GLFW pair, including GLFW-based custom coordinators. */
template <class Manifest = VulkanRendererManifest,
		  class Platform = platform::GlfwPlatformProviderService>
	requires std::same_as<Manifest, VulkanRendererManifest> &&
			 std::same_as<typename Platform::PresentationTarget, platform::GlfwPresentationTarget>
class VulkanPlatformBridge {
public:
	using RendererManifest = Manifest;
	using PlatformService = Platform;
	using PresentationTarget = typename Platform::PresentationTarget;
	using BootstrapRequirements = VulkanBootstrapRequirements;
	using BootstrapContext = VulkanBootstrapContext;
	using Attachment = VulkanPlatformAttachment;
	using AttachmentView = VulkanPlatformAttachmentView;
	using AttachmentUpdate = PlatformAttachmentUpdate;
	using AttachmentReleaseContext = VulkanAttachmentReleaseContext;
	static constexpr std::uint32_t contractRevision = rendererPlatformBridgeRevision;

	/** Negotiate requirements only for a live target belonging to this exact host. */
	[[nodiscard]] Result<BootstrapRequirements>
	queryRequirements(Platform& service, const PresentationTarget& target) noexcept {
		if (const auto status = service.validatePresentationTarget(target); !status)
			return unexpectedError(status.error());
		return queryGlfwVulkanRequirements();
	}
	/** Acquire a rollback owner; failed creation publishes no native attachment. */
	[[nodiscard]] Result<Attachment> attach(Platform& service, const PresentationTarget& target,
											BootstrapContext& bootstrap) noexcept {
		auto nativeWindow = service.nativePresentationWindow(target);
		if (!nativeWindow)
			return unexpectedError(nativeWindow.error());
		auto surface = createGlfwVulkanSurface(*nativeWindow, bootstrap.instance);
		if (!surface)
			return unexpectedError(surface.error());
		return Attachment{bootstrap.instance, *surface, target.identity()};
	}
	/** Borrow the connection while its attachment owner remains retained. */
	[[nodiscard]] AttachmentView nativeView(const Attachment& attachment) const noexcept {
		return attachment.view();
	}
	/** Observe host changes without prematurely retiring an old native generation. */
	[[nodiscard]] Result<AttachmentUpdate>
	refresh(Platform& service, const PresentationTarget& target, Attachment& attachment,
			const platform::HostTargetSnapshot& snapshot) noexcept {
		if (const auto status = service.validatePresentationTarget(target); !status)
			return unexpectedError(status.error());
		if (snapshot.identity != target.identity())
			return unexpectedError(
				makeError(ErrorCode::RendererGenerationStale, ErrorSite::WindowSurfaceCreate));
		const auto native = attachment.view();
		if (native.identity != snapshot.identity || native.surface == VK_NULL_HANDLE)
			return AttachmentUpdate::ReattachmentRequired;
		return snapshot.available && snapshot.drawableExtent.drawable()
				   ? AttachmentUpdate::Unchanged
				   : AttachmentUpdate::Unavailable;
	}
	/** Release only after the runtime establishes graphics and presentation eligibility. */
	void release(Attachment& attachment, const AttachmentReleaseContext& context) noexcept {
		attachment.release(context);
	}

	/** Borrow requirements during staged renderer bootstrap. */
	[[nodiscard]] Result<std::vector<const char*>>
	requiredInstanceExtensions(Platform& service) noexcept {
		if (const auto status = service.validatePresentationRuntime(); !status)
			return unexpectedError(status.error());
		auto requirements = queryGlfwVulkanRequirements();
		if (!requirements)
			return unexpectedError(requirements.error());
		return std::move(requirements->instanceExtensions);
	}
	/** Transfer a validated surface to the runtime's registered generation owner. */
	[[nodiscard]] Result<VkSurfaceKHR> createSurface(Platform& service,
													 const PresentationTarget& target,
													 VkInstance instance) noexcept {
		BootstrapContext bootstrap{instance};
		auto attachment = attach(service, target, bootstrap);
		if (!attachment)
			return unexpectedError(attachment.error());
		return attachment->takeSurface();
	}
};

template <>
struct PresentationBridgeFor<VulkanRendererManifest, platform::GlfwPlatformProviderService> {
	using Type = VulkanPlatformBridge<>;
};

static_assert(RendererPlatformBridgeConcept<VulkanPlatformBridge<>, VulkanRendererManifest,
											platform::GlfwPlatformProviderService>);
} // namespace FlowUi::detail::renderer
