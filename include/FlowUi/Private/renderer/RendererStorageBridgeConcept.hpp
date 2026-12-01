#pragma once

#include "FlowUi/Private/renderer/RendererResourceAllocationConcept.hpp"
#include "FlowUi/Private/renderer/RendererTransferTypes.hpp"

namespace FlowUi::detail::renderer {

/** Complete selected ordinary-resource mechanics, including accounted transfer preparation. */
template <typename ResourceOps, typename GraphicsTypes>
concept RendererStorageBridgeConcept =
	RendererResourceAllocationConcept<ResourceOps, GraphicsTypes> &&
	RendererOwnedPayloadConcept<typename GraphicsTypes::TransferPayload> &&
	requires(ResourceOps& operations, const ResourceOps& observed,
			 const storage::UploadRequest& request, std::span<const std::byte> bytes,
			 typename GraphicsTypes::BufferPayload* buffer,
			 typename GraphicsTypes::ImagePayload* image,
			 typename GraphicsTypes::ImagePayload& completedImage,
			 const typename GraphicsTypes::TransferPayload& transfer) {
		{ observed.ready() } noexcept -> std::same_as<bool>;
		{ observed.domainIdentity() } noexcept -> std::same_as<uint64_t>;
		{ observed.deviceEpoch() } noexcept -> std::same_as<uint64_t>;
		{
			operations.prepareTransfer(request, bytes, buffer, image)
		} noexcept -> std::same_as<Result<typename GraphicsTypes::TransferPayload>>;
		{ observed.completeTransfer(completedImage) } noexcept -> std::same_as<void>;
		{
			observed.commitImageAccess(completedImage,
									   std::declval<typename GraphicsTypes::ImageAccessState>())
		} noexcept -> std::same_as<void>;
		{
			observed.allocationFacts(transfer)
		} noexcept -> std::same_as<typename GraphicsTypes::AllocationFacts>;
	};

} // namespace FlowUi::detail::renderer
