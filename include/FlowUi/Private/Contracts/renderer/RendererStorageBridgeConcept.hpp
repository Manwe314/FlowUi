#pragma once

#include "FlowUi/Private/Contracts/application/StepResult.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererResourceAllocationConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTransferTypes.hpp"

namespace FlowUi::detail::renderer {

/** Complete selected resource mechanics and their owning service's storage lifecycle. */
template <typename ResourceOps, typename GraphicsTypes, typename Renderer>
concept RendererStorageBridgeConcept =
	RendererResourceAllocationConcept<ResourceOps, GraphicsTypes> &&
	RendererOwnedPayloadConcept<typename GraphicsTypes::TransferPayload> &&
	std::same_as<typename Renderer::ResourceOps, ResourceOps> &&
	std::same_as<typename Renderer::GraphicsTypes, GraphicsTypes> &&
	std::is_nothrow_default_constructible_v<typename GraphicsTypes::ImageViewView> &&
	std::is_nothrow_copy_constructible_v<typename GraphicsTypes::ImageViewView> &&
	std::is_nothrow_copy_assignable_v<typename GraphicsTypes::ImageViewView> &&
	std::is_nothrow_default_constructible_v<typename GraphicsTypes::SamplerView> &&
	std::is_nothrow_copy_constructible_v<typename GraphicsTypes::SamplerView> &&
	std::is_nothrow_copy_assignable_v<typename GraphicsTypes::SamplerView> &&
	requires(ResourceOps& operations, const ResourceOps& observed, Renderer& renderer,
			 const storage::UploadRequest& request, std::span<const std::byte> bytes,
			 typename GraphicsTypes::BufferPayload* buffer,
			 typename GraphicsTypes::ImagePayload* image,
			 const typename GraphicsTypes::BufferPayload& observedBuffer,
			 const typename GraphicsTypes::ImagePayload& observedImage,
			 const typename GraphicsTypes::BufferView& pinnedBuffer,
			 typename GraphicsTypes::ImageViewView imageView,
			 const typename GraphicsTypes::ImageViewView& observedImageView,
			 typename GraphicsTypes::SamplerView sampler,
			 const typename GraphicsTypes::SamplerView& observedSampler, uint64_t offset,
			 uint64_t byteCount, typename GraphicsTypes::ImagePayload& completedImage,
			 const typename GraphicsTypes::TransferPayload& transfer) {
		typename GraphicsTypes::BufferHandle;
		typename GraphicsTypes::ImageHandle;
		requires std::same_as<decltype(GraphicsTypes::supportsDirectMappedWrites), const bool>;
		typename std::bool_constant<GraphicsTypes::supportsDirectMappedWrites>;
		{
			renderer.initializeSharedResources()
		} noexcept -> std::same_as<StepResult<Renderer::Manifest::mayDeferSharedResources>>;
		{ renderer.releaseSharedResources() } noexcept -> std::same_as<void>;
		{ observed.flushWrite(pinnedBuffer, offset, byteCount) } noexcept -> std::same_as<Status>;
		{
			observed.bufferHandle(observedBuffer)
		} noexcept -> std::same_as<typename GraphicsTypes::BufferHandle>;
		{
			observed.imageHandle(observedImage)
		} noexcept -> std::same_as<typename GraphicsTypes::ImageHandle>;
		{
			typename GraphicsTypes::ImageViewView{0}
		} noexcept -> std::same_as<typename GraphicsTypes::ImageViewView>;
		{ observedImageView == observedImageView } noexcept -> std::same_as<bool>;
		{ observedImageView != observedImageView } noexcept -> std::same_as<bool>;
		{ observedImageView == 0 } noexcept -> std::same_as<bool>;
		{ observedImageView != 0 } noexcept -> std::same_as<bool>;
		{ observedSampler == observedSampler } noexcept -> std::same_as<bool>;
		{ observedSampler != observedSampler } noexcept -> std::same_as<bool>;
		{ observedSampler == 0 } noexcept -> std::same_as<bool>;
		{ observedSampler != 0 } noexcept -> std::same_as<bool>;
		{
			imageView = observedImageView
		} noexcept -> std::same_as<typename GraphicsTypes::ImageViewView&>;
		{
			sampler = observedSampler
		} noexcept -> std::same_as<typename GraphicsTypes::SamplerView&>;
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
#if FLOWUI_CONFIG_DEV_MODE
		{ observed.memoryProperties() } noexcept;
		requires requires(const decltype(observed.memoryProperties())& properties, size_t index) {
			requires std::same_as<decltype(properties.memoryTypeCount), uint32_t>;
			{ properties.heapIndices[index] } noexcept -> std::same_as<const uint32_t&>;
			{ properties.heapIndices.size() } noexcept -> std::same_as<size_t>;
			{ properties.heapIndices.data() } noexcept -> std::same_as<const uint32_t*>;
		};
#endif
	};

} // namespace FlowUi::detail::renderer
