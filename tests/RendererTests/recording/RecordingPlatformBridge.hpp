#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererPlatformBridgeConcept.hpp"
#include "RecordingLifecycleTrace.hpp"
#include "RecordingPlatformProvider.hpp"
#include "RecordingRendererTypes.hpp"

#include <memory>

namespace FlowUi::test::recording_resources {

/** A real retained CPU attachment to one exact host/runtime/window generation. */
struct RecordingAttachmentState {
	platform::PresentationTargetIdentity identity{};
	uint64_t domainIdentity = 0;
	uint64_t deviceEpoch = 0;
	PixelExtent extent{};
};

class RecordingAttachment final {
public:
	RecordingAttachment() noexcept = default;
	RecordingAttachment(RecordingAttachment&&) noexcept = default;
	RecordingAttachment& operator=(RecordingAttachment&&) noexcept = default;
	RecordingAttachment(const RecordingAttachment&) = delete;
	RecordingAttachment& operator=(const RecordingAttachment&) = delete;
	[[nodiscard]] explicit operator bool() const noexcept { return bool(state_); }

private:
	friend class RecordingPlatformBridge;
	std::unique_ptr<RecordingAttachmentState> state_;
};

/** Maintained CPU-host/recording-renderer pair; every result names a real retained state. */
class RecordingPlatformBridge final {
public:
	/** Fail one actual attachment factory before native ownership is acquired. */
	static void failNextAttachmentForTesting() noexcept { attachmentFailurePending_ = true; }
	using RendererManifest = SelectedRecordingRendererManifest;
	using PlatformService = RecordingPlatformProviderService;
	using PresentationTarget = PlatformService::PresentationTarget;
	using Attachment = RecordingAttachment;
	struct BootstrapRequirements {
		platform::PresentationTargetIdentity identity{};
	};
	struct BootstrapContext {
		uint64_t graphicsDomainIdentity = 0;
		uint64_t deviceEpoch = 0;
	};
	struct AttachmentView {
		platform::PresentationTargetIdentity identity{};
		uint64_t domainIdentity = 0;
		uint64_t deviceEpoch = 0;
		PixelExtent extent{};
	};
	struct AttachmentReleaseContext {
		uint64_t graphicsDomainIdentity = 0;
		uint64_t deviceEpoch = 0;
		bool lost = false;
	};
	enum class AttachmentUpdate : uint8_t { Unchanged, Unavailable, ReattachmentRequired };
	static constexpr uint32_t contractRevision =
		::FlowUi::detail::renderer::rendererPlatformBridgeRevision;
	[[nodiscard]] Result<BootstrapRequirements>
	queryRequirements(PlatformService& platformService, const PresentationTarget& target) noexcept {
		if (const auto status = platformService.validatePresentationTarget(target); !status)
			return unexpectedError(status.error());
		return BootstrapRequirements{target.identity()};
	}
	[[nodiscard]] Result<Attachment> attach(PlatformService& platformService,
											const PresentationTarget& target,
											BootstrapContext& bootstrap) noexcept {
		if (const auto status = platformService.validatePresentationTarget(target); !status)
			return unexpectedError(status.error());
		if (bootstrap.graphicsDomainIdentity == 0 || bootstrap.deviceEpoch == 0)
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::WindowSurfaceCreate));
		if (std::exchange(attachmentFailurePending_, false))
			return unexpectedError(
				makeError(ErrorCode::AllocationFailed, ErrorSite::WindowSurfaceCreate));
		try {
			Attachment attachment;
			attachment.state_ = std::make_unique<RecordingAttachmentState>(RecordingAttachmentState{
				target.identity(), bootstrap.graphicsDomainIdentity, bootstrap.deviceEpoch,
				platformService.targetSnapshot(target).drawableExtent});
			return attachment;
		} catch (...) {
			return unexpectedError(
				::FlowUi::detail::currentExceptionError(ErrorSite::WindowSurfaceCreate));
		}
	}
	[[nodiscard]] AttachmentView nativeView(const Attachment& attachment) const noexcept {
		if (!attachment.state_)
			return {};
		const auto& state = *attachment.state_;
		return {state.identity, state.domainIdentity, state.deviceEpoch, state.extent};
	}
	[[nodiscard]] Result<AttachmentUpdate>
	refresh(PlatformService& platformService, const PresentationTarget& target,
			Attachment& attachment, const platform::HostTargetSnapshot& snapshot) noexcept {
		if (const auto status = platformService.validatePresentationTarget(target); !status)
			return unexpectedError(status.error());
		if (snapshot.identity != target.identity())
			return unexpectedError(
				makeError(ErrorCode::RendererGenerationStale, ErrorSite::WindowSurfaceCreate));
		if (!attachment.state_ || attachment.state_->identity != snapshot.identity)
			return AttachmentUpdate::ReattachmentRequired;
		attachment.state_->extent = snapshot.drawableExtent;
		return snapshot.available && snapshot.drawableExtent.drawable()
				   ? AttachmentUpdate::Unchanged
				   : AttachmentUpdate::Unavailable;
	}
	void release(Attachment& attachment, const AttachmentReleaseContext& context) noexcept {
		if (!attachment.state_)
			return;
		if (attachment.state_->domainIdentity != context.graphicsDomainIdentity ||
			attachment.state_->deviceEpoch != context.deviceEpoch)
			return;
		// Lost-domain cleanup still consumes the real attachment owner; no GPU API is involved.
		if (context.lost)
			attachment.state_->extent = {};
		recordLifecycleEvent({.domainIdentity = context.graphicsDomainIdentity,
							  .deviceEpoch = context.deviceEpoch,
							  .window = attachment.state_->identity.window,
							  .kind = LifecycleEventKind::AttachmentReleased});
		attachment.state_.reset();
	}

private:
	inline static bool attachmentFailurePending_ = false;
};

static_assert(
	::FlowUi::detail::renderer::RendererPlatformBridgeConcept<
		RecordingPlatformBridge, SelectedRecordingRendererManifest, RecordingPlatformProviderService>);

} // namespace FlowUi::test::recording_resources

namespace FlowUi::detail::renderer {
template <>
struct PresentationBridgeFor<
	::FlowUi::test::recording_resources::SelectedRecordingRendererManifest,
	::FlowUi::test::recording_resources::RecordingPlatformProviderService> {
	using Type = ::FlowUi::test::recording_resources::RecordingPlatformBridge;
};
} // namespace FlowUi::detail::renderer
