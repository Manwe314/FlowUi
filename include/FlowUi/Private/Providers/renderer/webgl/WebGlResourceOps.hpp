#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererResourceAllocationConcept.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ErrorReporting.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "FlowUi/Private/Core/Runtime/memory/StorageCalculations.hpp"
#include "FlowUi/Private/Providers/renderer/webgl/WebGlGraphicsTypes.hpp"
namespace FlowUi::detail::webgl {
/** Storage owns the shadows and views. WebGL lazily synchronizes a sampled texture by revision. */
class ResourceOps {
public:
	using GraphicsTypes = webgl::GraphicsTypes;
	static constexpr uint32_t contractRevision =
		renderer::rendererResourceAllocationContractRevision;
	ResourceOps() noexcept : domainIdentity_(acquireDomainIdentity()) {}
	ResourceOps(const ResourceOps&) = delete;
	ResourceOps& operator=(const ResourceOps&) = delete;
	[[nodiscard]] Result<GraphicsTypes::BufferPayload>
	createBuffer(const storage::BufferDesc& desc) noexcept {
		if (desc.size == 0 || desc.size > maximumResourceBytes ||
			desc.usage == storage::BufferUsage::None ||
			(desc.persistentlyMapped && desc.access != storage::AccessMode::CpuWrite &&
			 desc.access != storage::AccessMode::CpuAndGpuWrite))
			return unexpectedError(
				makeError(ErrorCode::ResourceCreationFailed, ErrorSite::ResourceCreateBuffer));
		auto candidate =
			allocateBacking(Family::Buffer, desc.size, ErrorSite::ResourceCreateBuffer);
		if (!candidate)
			return unexpectedError(candidate.error());
		(*candidate)->bufferDesc = desc;
		return GraphicsTypes::BufferPayload{std::move(*candidate)};
	}
	/** Allocate every layer/mip of a zero-initialized image without native handle integers. */
	[[nodiscard]] Result<GraphicsTypes::ImagePayload>
	createImage(const storage::ImageDesc& desc) noexcept {
		const auto byteCount = imageByteCount(desc);
		if (!byteCount)
			return unexpectedError(byteCount.error());
		auto candidate = allocateBacking(Family::Image, *byteCount, ErrorSite::ResourceCreateImage);
		if (!candidate)
			return unexpectedError(candidate.error());
		(*candidate)->imageDesc = desc;
		return GraphicsTypes::ImagePayload{std::move(*candidate)};
	}
	/** Create a native view candidate; storage remains responsible for its parent dependency. */
	[[nodiscard]] Result<GraphicsTypes::ImageViewPayload>
	createImageView(const GraphicsTypes::ImagePayload& image, const storage::ImageDesc& imageDesc,
					const storage::ImageViewDesc& desc) noexcept {
		if (!owns(image) || !sameImageDescription(image.backing->imageDesc, imageDesc) ||
			desc.mipLevelCount == 0 || desc.arrayLayerCount == 0 ||
			desc.baseMipLevel > imageDesc.mipLevels ||
			desc.mipLevelCount > imageDesc.mipLevels - desc.baseMipLevel ||
			desc.baseArrayLayer > imageDesc.layers ||
			desc.arrayLayerCount > imageDesc.layers - desc.baseArrayLayer)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceCreateImageView));
		auto candidate = allocateBacking(Family::ImageView, 0, ErrorSite::ResourceCreateImageView);
		if (!candidate)
			return unexpectedError(candidate.error());
		(*candidate)->imageViewDesc = desc;
		(*candidate)->parent = image.backing.get();
		return GraphicsTypes::ImageViewPayload{std::move(*candidate)};
	}
	/** Retain actual filter/address/LOD state in a separately owned sampler. */
	[[nodiscard]] Result<GraphicsTypes::SamplerPayload>
	createSampler(const storage::SamplerDesc& desc) noexcept {
		if (!std::isfinite(desc.minLod) || !std::isfinite(desc.maxLod) ||
			!std::isfinite(desc.maxAnisotropy) || desc.minLod > desc.maxLod)
			return unexpectedError(
				makeError(ErrorCode::ResourceCreationFailed, ErrorSite::ResourceAcquireSampler));
		auto candidate = allocateBacking(Family::Sampler, 0, ErrorSite::ResourceAcquireSampler);
		if (!candidate)
			return unexpectedError(candidate.error());
		(*candidate)->samplerDesc = desc;
		return GraphicsTypes::SamplerPayload{std::move(*candidate)};
	}
	/** Borrow mapped CPU bytes only for this device's explicitly mapped buffer. */
	[[nodiscard]] std::span<std::byte>
	mappedBytes(GraphicsTypes::BufferPayload& buffer) const noexcept {
		if (!GraphicsTypes::supportsDirectMappedWrites || !owns(buffer) ||
			!buffer.backing->bufferDesc.persistentlyMapped)
			return {};
		return buffer.backing->bytes;
	}
	/** Copy bounded bytes and report the actual write outcome. */
	[[nodiscard]] Status commitWrite(GraphicsTypes::BufferPayload& buffer, std::uint64_t offset,
									 std::span<const std::byte> bytes) const noexcept {
		const auto mapped = mappedBytes(buffer);
		if (mapped.empty() || offset > mapped.size() || bytes.size() > mapped.size() - offset)
			return unexpectedError(
				makeError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer));
		const auto status = flushWrite(buffer, offset, bytes.size());
		if (!status)
			return status;
		if (!bytes.empty())
			std::memmove(mapped.data() + offset, bytes.data(), bytes.size());
		return {};
	}
	/** Validate a mapped write range; coherent CPU memory needs no further native flush. */
	[[nodiscard]] Status flushWrite(GraphicsTypes::BufferPayload& buffer, std::uint64_t offset,
									std::uint64_t byteCount) const noexcept {
		const auto mapped = mappedBytes(buffer);
		if (mapped.empty() || offset > mapped.size() || byteCount > mapped.size() - offset)
			return unexpectedError(
				makeError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer));
		return {};
	}
	/** Borrow a typed native resource; foreign owners never produce a local view. */
	template <Family ResourceFamily>
	[[nodiscard]] NativeView<ResourceFamily>
	nativeView(const Payload<ResourceFamily>& payload) const noexcept {
		if (!owns(payload))
			return {};
		return {payload.backing->bytes, payload.backing.get()};
	}
	/** Observe exact owned backing cost; view/sampler native metadata is not charged as pixels. */
	[[nodiscard]] AllocationFacts
	allocationFacts(const GraphicsTypes::BufferPayload& buffer) const noexcept {
		return owns(buffer) ? AllocationFacts{buffer.backing->bytes.size(), 0, true}
							: AllocationFacts{};
	}
	[[nodiscard]] AllocationFacts
	allocationFacts(const GraphicsTypes::ImagePayload& image) const noexcept {
		return owns(image) ? AllocationFacts{image.backing->bytes.size(), 0, true}
						   : AllocationFacts{};
	}
	/** Destroy one eligible native owner; repeated empty-owner cleanup is harmless. */
	template <Family ResourceFamily>
	void destroy(Payload<ResourceFamily>& payload) const noexcept {
		payload.backing.reset();
	}
	/** CPU shadows live as long as their storage handles. */
	[[nodiscard]] bool ready() const noexcept { return domainIdentity_ != 0; }
	[[nodiscard]] uint64_t domainIdentity() const noexcept { return domainIdentity_; }
	[[nodiscard]] uint64_t deviceEpoch() const noexcept { return 1; }
	[[nodiscard]] GraphicsTypes::BufferHandle
	bufferHandle(const GraphicsTypes::BufferPayload& buffer) const noexcept {
		return nativeView(buffer);
	}
	[[nodiscard]] GraphicsTypes::ImageHandle
	imageHandle(const GraphicsTypes::ImagePayload& image) const noexcept {
		return nativeView(image);
	}
	/** Flush an independently pinned native view without depending on registry element addresses.
	 */
	[[nodiscard]] Status flushWrite(GraphicsTypes::BufferView buffer, std::uint64_t offset,
									std::uint64_t byteCount) const noexcept {
		if (!buffer || buffer.resource->domainIdentity != domainIdentity_ ||
			offset > buffer.bytes.size() || byteCount > buffer.bytes.size() - offset)
			return unexpectedError(
				makeError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer));
		return {};
	}
	/** Copy immutable source bytes into a prepared transfer owner; nothing executes yet. */
	[[nodiscard]] Result<TransferPayload>
	prepareTransfer(const storage::UploadRequest& request, std::span<const std::byte> bytes,
					GraphicsTypes::BufferPayload* buffer,
					GraphicsTypes::ImagePayload* image) noexcept {
		if (bytes.size() != request.byteCount || bytes.empty() ||
			(request.destination == storage::UploadDestination::Buffer &&
			 (!buffer || !owns(*buffer))) ||
			(request.destination == storage::UploadDestination::Image && (!image || !owns(*image))))
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceFlushUploads));
		try {
			auto prepared = std::make_unique<TransferBacking>();
			prepared->bytes.assign(bytes.begin(), bytes.end());
			prepared->request = request;
			prepared->destination = request.destination == storage::UploadDestination::Buffer
										? buffer->backing.get()
										: image->backing.get();
			return TransferPayload{std::move(prepared)};
		} catch (...) {
			return unexpectedError(
				makeError(ErrorCode::AllocationFailed, ErrorSite::ResourceFlushUploads));
		}
	}
	/** Execute admitted CPU-native transfer bytes. */
	[[nodiscard]] Status executeTransfer(TransferPayload& transfer) noexcept {
		if (!transfer.backing || !transfer.backing->destination ||
			transfer.backing->destination->domainIdentity != domainIdentity_)
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceFlushUploads));
		auto& prepared = *transfer.backing;
		auto& destination = *prepared.destination;
		const auto& request = prepared.request;
		if (request.destination == storage::UploadDestination::Buffer) {
			if (request.destinationBufferOffset > destination.bytes.size() ||
				prepared.bytes.size() > destination.bytes.size() - request.destinationBufferOffset)
				return unexpectedError(makeError(ErrorCode::StoragePublicationFailed,
												 ErrorSite::ResourceFlushUploads));
			std::copy(prepared.bytes.begin(), prepared.bytes.end(),
					  destination.bytes.begin() + request.destinationBufferOffset);
			return {};
		}
		const auto& desc = destination.imageDesc;
		const auto& region = request.imageRegion;
		const std::uint64_t pixelBytes = storage::bytesPerPixel(desc.format);
		std::uint64_t mipOffset = 0;
		std::uint64_t width = desc.width, height = desc.height, depth = desc.depth;
		for (std::uint32_t mipIndex = 0; mipIndex < region.mipLevel; ++mipIndex) {
			mipOffset += width * height * depth * desc.layers * pixelBytes;
			width = std::max<std::uint64_t>(1, width / 2);
			height = std::max<std::uint64_t>(1, height / 2);
			depth = std::max<std::uint64_t>(1, depth / 2);
		}
		std::size_t sourceOffset = 0;
		for (std::uint32_t layerIndex = 0; layerIndex < region.layerCount; ++layerIndex)
			for (std::uint32_t depthIndex = 0; depthIndex < region.depth; ++depthIndex)
				for (std::uint32_t rowIndex = 0; rowIndex < region.height; ++rowIndex) {
					const std::uint64_t targetOffset =
						mipOffset +
						(((region.baseArrayLayer + layerIndex) * depth + region.z + depthIndex) *
							 height * width +
						 (region.y + rowIndex) * width + region.x) *
							pixelBytes;
					const std::size_t rowBytes = region.width * pixelBytes;
					if (targetOffset > destination.bytes.size() ||
						rowBytes > destination.bytes.size() - targetOffset ||
						sourceOffset > prepared.bytes.size() ||
						rowBytes > prepared.bytes.size() - sourceOffset)
						return unexpectedError(makeError(ErrorCode::StoragePublicationFailed,
														 ErrorSite::ResourceFlushUploads));
					std::copy_n(prepared.bytes.begin() + sourceOffset, rowBytes,
								destination.bytes.begin() + targetOffset);
					sourceOffset += rowBytes;
				}
		return {};
	}
	[[nodiscard]] AllocationFacts allocationFacts(const TransferPayload& transfer) const noexcept {
		return transfer.backing ? AllocationFacts{transfer.backing->bytes.size(), 0, true}
								: AllocationFacts{};
	}
	/** Record accepted transfer access; storage publishes readiness only after separate proof. */
	void completeTransfer(GraphicsTypes::ImagePayload& image) const noexcept {
		if (owns(image)) {
			++image.backing->transferRevision;
			image.backing->imageAccess = ImageAccess::Sampled;
		}
	}
	void commitImageAccess(GraphicsTypes::ImagePayload& image, ImageAccess access) const noexcept {
		if (owns(image))
			image.backing->imageAccess = access;
	}

private:
	static constexpr uint64_t maximumResourceBytes = 256u * 1024u * 1024u;
	inline static uint64_t nextDomainIdentity_ = 1;
	[[nodiscard]] static uint64_t acquireDomainIdentity() noexcept {
		return nextDomainIdentity_ == UINT64_MAX ? 0 : nextDomainIdentity_++;
	}
	const uint64_t domainIdentity_;
	uint64_t nextIdentity_ = 1;
	template <Family resourceFamily>
	[[nodiscard]] bool owns(const Payload<resourceFamily>& payload) const noexcept {
		return payload.backing && payload.backing->domainIdentity == domainIdentity_ &&
			   payload.backing->family == resourceFamily;
	}
	[[nodiscard]] Result<std::unique_ptr<Backing>>
	allocateBacking(Family family, uint64_t byteCount, ErrorSite site) noexcept try {
		if (!ready() || nextIdentity_ == UINT64_MAX || byteCount > maximumResourceBytes)
			return unexpectedError(makeError(ErrorCode::ResourceCreationFailed, site));
		auto resource = std::make_unique<Backing>();
		resource->domainIdentity = domainIdentity_;
		resource->identity = nextIdentity_++;
		resource->family = family;
		resource->bytes.resize(static_cast<size_t>(byteCount));
		return resource;
	} catch (...) {
		return unexpectedError(makeError(ErrorCode::AllocationFailed, site));
	}
	[[nodiscard]] static bool sameImageDescription(const storage::ImageDesc& left,
												   const storage::ImageDesc& right) noexcept {
		return left.width == right.width && left.height == right.height &&
			   left.depth == right.depth && left.layers == right.layers &&
			   left.mipLevels == right.mipLevels && left.format == right.format;
	}
	[[nodiscard]] static Result<std::uint64_t>
	imageByteCount(const storage::ImageDesc& desc) noexcept {
		std::uint64_t pixelBytes = 0;
		switch (desc.format) {
		case storage::PixelFormat::R8Unorm:
			pixelBytes = 1;
			break;
		case storage::PixelFormat::Rgba16Float:
			pixelBytes = 8;
			break;
		case storage::PixelFormat::Rgba8Unorm:
		case storage::PixelFormat::Rgba8Srgb:
		case storage::PixelFormat::Bgra8Unorm:
		case storage::PixelFormat::Bgra8Srgb:
		case storage::PixelFormat::D32Float:
			pixelBytes = 4;
			break;
		default:
			break;
		}
		if (desc.width == 0 || desc.height == 0 || desc.depth == 0 || desc.layers == 0 ||
			desc.mipLevels == 0 || pixelBytes == 0 || desc.usage == storage::ImageUsage::None ||
			(desc.depth > 1 && desc.layers != 1) ||
			desc.mipLevels > std::bit_width(std::max({desc.width, desc.height, desc.depth})))
			return unexpectedError(
				makeError(ErrorCode::ResourceCreationFailed, ErrorSite::ResourceCreateImage));
		std::uint64_t totalBytes = 0;
		std::uint64_t width = desc.width;
		std::uint64_t height = desc.height;
		std::uint64_t depth = desc.depth;
		for (std::uint32_t mipIndex = 0; mipIndex < desc.mipLevels; ++mipIndex) {
			std::uint64_t mipBytes = pixelBytes;
			for (const std::uint64_t factor : {width, height, depth, std::uint64_t{desc.layers}}) {
				if (mipBytes > maximumResourceBytes / factor)
					return unexpectedError(makeError(ErrorCode::ResourceCreationFailed,
													 ErrorSite::ResourceCreateImage));
				mipBytes *= factor;
			}
			if (mipBytes > maximumResourceBytes - totalBytes)
				return unexpectedError(
					makeError(ErrorCode::ResourceCreationFailed, ErrorSite::ResourceCreateImage));
			totalBytes += mipBytes;
			width = std::max<std::uint64_t>(1, width / 2);
			height = std::max<std::uint64_t>(1, height / 2);
			depth = std::max<std::uint64_t>(1, depth / 2);
		}
		return totalBytes;
	}
};

static_assert(detail::renderer::RendererResourceAllocationConcept<ResourceOps, GraphicsTypes>);
static_assert(!std::is_integral_v<GraphicsTypes::BufferView>);
static_assert(!std::is_integral_v<GraphicsTypes::ImageViewView>);

} // namespace FlowUi::detail::webgl
