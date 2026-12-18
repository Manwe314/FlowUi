#pragma once

#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

namespace FlowUi::detail::renderer {

/** Initial source-versioned contract for ordinary selected native resource mechanics. */
inline constexpr std::uint32_t rendererResourceAllocationContractRevision = 1u;

/** An inline native owner can transfer ownership without allocating or throwing. */
template <typename Payload>
concept RendererOwnedPayloadConcept =
	std::is_nothrow_default_constructible_v<Payload> &&
	std::is_nothrow_move_constructible_v<Payload> && std::is_nothrow_move_assignable_v<Payload> &&
	std::is_nothrow_destructible_v<Payload> && !std::is_copy_constructible_v<Payload> &&
	!std::is_copy_assignable_v<Payload>;

/** Ordinary resource allocation/write/view/teardown subset for an exact graphics family.
 * Submission, waiting, registry policy and retirement admission are deliberately absent.
 * Transfer preparation, group adoption and lost-domain cleanup belong to the full renderer
 * storage bridge, which must compose this leaf with its remaining contracts. Satisfying this
 * structural subset does not prove native behavior or storage integration.
 */
template <typename ResourceOps, typename GraphicsTypes>
concept RendererResourceAllocationConcept =
	requires {
		typename ResourceOps::GraphicsTypes;
		typename GraphicsTypes::BufferPayload;
		typename GraphicsTypes::ImagePayload;
		typename GraphicsTypes::ImageViewPayload;
		typename GraphicsTypes::SamplerPayload;
		typename GraphicsTypes::BufferView;
		typename GraphicsTypes::ImageView;
		typename GraphicsTypes::ImageViewView;
		typename GraphicsTypes::SamplerView;
		typename GraphicsTypes::AllocationFacts;
	} && std::same_as<typename ResourceOps::GraphicsTypes, GraphicsTypes> &&
	RendererOwnedPayloadConcept<typename GraphicsTypes::BufferPayload> &&
	RendererOwnedPayloadConcept<typename GraphicsTypes::ImagePayload> &&
	RendererOwnedPayloadConcept<typename GraphicsTypes::ImageViewPayload> &&
	RendererOwnedPayloadConcept<typename GraphicsTypes::SamplerPayload> &&
	std::is_nothrow_destructible_v<ResourceOps> &&
	requires(ResourceOps& operations, const ResourceOps& observed,
			 const storage::BufferDesc& bufferDesc, const storage::ImageDesc& imageDesc,
			 const storage::ImageViewDesc& imageViewDesc, const storage::SamplerDesc& samplerDesc,
			 typename GraphicsTypes::BufferPayload& buffer,
			 typename GraphicsTypes::ImagePayload& image,
			 typename GraphicsTypes::ImageViewPayload& imageView,
			 typename GraphicsTypes::SamplerPayload& sampler,
			 const typename GraphicsTypes::BufferPayload& observedBuffer,
			 const typename GraphicsTypes::ImagePayload& observedImage,
			 const typename GraphicsTypes::ImageViewPayload& observedImageView,
			 const typename GraphicsTypes::SamplerPayload& observedSampler,
			 const typename GraphicsTypes::AllocationFacts& facts, std::uint64_t offset,
			 std::uint64_t byteCount, std::span<const std::byte> bytes) {
		typename std::integral_constant<std::uint32_t, ResourceOps::contractRevision>;
		requires std::same_as<decltype(ResourceOps::contractRevision), const std::uint32_t>;
		requires ResourceOps::contractRevision == rendererResourceAllocationContractRevision;
		requires std::same_as<decltype(facts.allocatedBytes), std::uint64_t>;
		requires std::same_as<decltype(facts.memoryTypeIndex), std::uint32_t>;
		requires std::same_as<decltype(facts.hostCoherent), bool>;
		{
			operations.createBuffer(bufferDesc)
		} noexcept -> std::same_as<Result<typename GraphicsTypes::BufferPayload>>;
		{
			operations.createImage(imageDesc)
		} noexcept -> std::same_as<Result<typename GraphicsTypes::ImagePayload>>;
		{
			operations.createImageView(observedImage, imageDesc, imageViewDesc)
		} noexcept -> std::same_as<Result<typename GraphicsTypes::ImageViewPayload>>;
		{
			operations.createSampler(samplerDesc)
		} noexcept -> std::same_as<Result<typename GraphicsTypes::SamplerPayload>>;
		{ observed.mappedBytes(buffer) } noexcept -> std::same_as<std::span<std::byte>>;
		{ observed.commitWrite(buffer, offset, bytes) } noexcept -> std::same_as<Status>;
		{ observed.flushWrite(buffer, offset, byteCount) } noexcept -> std::same_as<Status>;
		{
			observed.nativeView(observedBuffer)
		} noexcept -> std::same_as<typename GraphicsTypes::BufferView>;
		{
			observed.nativeView(observedImage)
		} noexcept -> std::same_as<typename GraphicsTypes::ImageView>;
		{
			observed.nativeView(observedImageView)
		} noexcept -> std::same_as<typename GraphicsTypes::ImageViewView>;
		{
			observed.nativeView(observedSampler)
		} noexcept -> std::same_as<typename GraphicsTypes::SamplerView>;
		{
			observed.allocationFacts(observedBuffer)
		} noexcept -> std::same_as<typename GraphicsTypes::AllocationFacts>;
		{
			observed.allocationFacts(observedImage)
		} noexcept -> std::same_as<typename GraphicsTypes::AllocationFacts>;
		{ observed.destroy(buffer) } noexcept -> std::same_as<void>;
		{ observed.destroy(image) } noexcept -> std::same_as<void>;
		{ observed.destroy(imageView) } noexcept -> std::same_as<void>;
		{ observed.destroy(sampler) } noexcept -> std::same_as<void>;
	};

} // namespace FlowUi::detail::renderer
