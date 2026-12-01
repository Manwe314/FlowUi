#pragma once

#include "FlowUi/Private/platformProviderService/PlatformProviderServiceConcept.hpp"
#include <concepts>
#include <cstdint>
#include <type_traits>

namespace FlowUi::detail::renderer {
/** Source revision of the typed host/renderer pairing contract. */
inline constexpr std::uint32_t rendererPlatformBridgeRevision = 1;

/** Exact selected pairing with nonthrowing attachment lifecycle boundaries. */
template <class Bridge, class Manifest, class Platform>
concept RendererPlatformBridgeConcept =
	platform::PlatformProviderServiceConcept<Platform> &&
	std::same_as<typename Bridge::RendererManifest, Manifest> &&
	std::same_as<typename Bridge::PlatformService, Platform> &&
	std::same_as<typename Bridge::PresentationTarget, typename Platform::PresentationTarget> &&
	std::is_nothrow_move_constructible_v<typename Bridge::Attachment> &&
	!std::is_copy_constructible_v<typename Bridge::Attachment> &&
	requires(Bridge& bridge, const Bridge& observed, Platform& service,
			 const typename Bridge::PresentationTarget& target,
			 typename Bridge::BootstrapContext& bootstrap, typename Bridge::Attachment& attachment,
			 const typename Bridge::Attachment& observedAttachment,
			 const platform::HostTargetSnapshot& snapshot,
			 const typename Bridge::AttachmentReleaseContext& releaseContext) {
		requires std::same_as<decltype(Bridge::contractRevision), const std::uint32_t>;
		requires Bridge::contractRevision == rendererPlatformBridgeRevision;
		requires Manifest::platformBridgeRevision == rendererPlatformBridgeRevision;
		{
			bridge.queryRequirements(service, target)
		} noexcept -> std::same_as<Result<typename Bridge::BootstrapRequirements>>;
		{
			bridge.attach(service, target, bootstrap)
		} noexcept -> std::same_as<Result<typename Bridge::Attachment>>;
		{
			observed.nativeView(observedAttachment)
		} noexcept -> std::same_as<typename Bridge::AttachmentView>;
		{
			bridge.refresh(service, target, attachment, snapshot)
		} noexcept -> std::same_as<Result<typename Bridge::AttachmentUpdate>>;
		{ bridge.release(attachment, releaseContext) } noexcept -> std::same_as<void>;
	};

/** Only maintained renderer/platform pairs provide a specialization. */
template <class Manifest, class Platform>
struct PresentationBridgeFor;
} // namespace FlowUi::detail::renderer
