#pragma once
#include "FlowUi/Private/Contracts/renderer/RendererPlatformBridgeConcept.hpp"
#include "FlowUi/Private/Providers/platform/browser/BrowserPlatformProviderService.hpp"
#include "FlowUi/Private/Providers/renderer/webgl/WebGlRendererTypes.hpp"
#include <memory>

namespace FlowUi::detail::webgl {
/** Tie the canvas to one platform generation and one WebGL context. */
class WebGlPlatformBridge final {
public:
	using RendererManifest = WebGlRendererManifest;
	using PlatformService = platform::BrowserPlatformProviderService;
	using PresentationTarget = PlatformService::PresentationTarget;
	using BootstrapRequirements = platform::PresentationTargetIdentity;
	struct BootstrapContext {
		uint64_t graphicsDomainIdentity;
		uint64_t deviceEpoch;
	};
	struct AttachmentView {
		platform::PresentationTargetIdentity identity{};
		uint64_t domainIdentity = 0;
		uint64_t deviceEpoch = 0;
		PixelExtent extent{};
	};
	using Attachment = std::unique_ptr<AttachmentView>;
	struct AttachmentReleaseContext {
		uint64_t graphicsDomainIdentity;
		uint64_t deviceEpoch;
		bool lost;
	};
	enum class AttachmentUpdate : uint8_t { Unchanged, Unavailable, ReattachmentRequired };
	static constexpr uint32_t contractRevision = renderer::rendererPlatformBridgeRevision;

	[[nodiscard]] Result<BootstrapRequirements>
	queryRequirements(PlatformService& service, const PresentationTarget& target) noexcept {
		if (auto status = service.validatePresentationTarget(target); !status)
			return unexpectedError(status.error());
		return target.identity();
	}
	[[nodiscard]] Result<Attachment> attach(PlatformService& service,
											const PresentationTarget& target,
											BootstrapContext& context) noexcept try {
		auto identity = queryRequirements(service, target);
		if (!identity)
			return unexpectedError(identity.error());
		if (!context.graphicsDomainIdentity || !context.deviceEpoch)
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::WindowSurfaceCreate));
		return std::make_unique<AttachmentView>(
			AttachmentView{*identity, context.graphicsDomainIdentity, context.deviceEpoch});
	} catch (...) {
		return unexpectedError(
			makeError(ErrorCode::AllocationFailed, ErrorSite::WindowSurfaceCreate));
	}
	[[nodiscard]] AttachmentView nativeView(const Attachment& attachment) const noexcept {
		return attachment ? *attachment : AttachmentView{};
	}
	[[nodiscard]] Result<AttachmentUpdate>
	refresh(PlatformService& service, const PresentationTarget& target, Attachment& attachment,
			const platform::HostTargetSnapshot& snapshot) noexcept {
		if (auto status = service.validatePresentationTarget(target); !status)
			return unexpectedError(status.error());
		if (!attachment || attachment->identity != snapshot.identity ||
			snapshot.identity != target.identity())
			return AttachmentUpdate::ReattachmentRequired;
		attachment->extent = snapshot.drawableExtent;
		return snapshot.available && snapshot.drawableExtent.drawable()
				   ? AttachmentUpdate::Unchanged
				   : AttachmentUpdate::Unavailable;
	}
	void release(Attachment& attachment, const AttachmentReleaseContext& context) noexcept {
		if (attachment && attachment->domainIdentity == context.graphicsDomainIdentity &&
			attachment->deviceEpoch == context.deviceEpoch)
			attachment.reset();
	}
};
} // namespace FlowUi::detail::webgl
namespace FlowUi::detail::renderer {
template <>
struct PresentationBridgeFor<webgl::WebGlRendererManifest,
							 platform::BrowserPlatformProviderService> {
	using Type = webgl::WebGlPlatformBridge;
};
} // namespace FlowUi::detail::renderer
