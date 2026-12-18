#include "FlowUi/Private/Providers/renderer/webgl/WebGlRendererService.hpp"

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/Runtime/memory/StorageCalculations.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace FlowUi::detail::webgl {
namespace {

[[nodiscard]] auto readbackError(ErrorCode code) noexcept {
	return unexpectedError(makeError(code, ErrorSite::ResourceResolveTexture));
}

/** Snapshot pins protect the CPU pixels only until the synchronous copy finishes. */
struct ReadbackPin {
	storage::ActiveStorageSystem& owner;
	TextureHandle texture;
	~ReadbackPin() noexcept { owner.releaseReadbackPin(texture); }
};

} // namespace

Result<renderer::ReadbackTicket>
RendererService::requestReadback(const renderer::ReadbackRequest& request) noexcept try {
	if (!storage_ || snapshot_.state != renderer::RendererDomainState::Ready)
		return readbackError(ErrorCode::ObjectNotInitialized);
	if (!request.source.handle ||
		request.source.storageDomainIdentity != storage_->storageDomainIdentity() ||
		!request.maximumBytes || ((request.extent.width == 0) != (request.extent.height == 0)))
		return readbackError(ErrorCode::ResourceHandleInvalid);
	if (readbackTicket_ || nextReadback_ == UINT64_MAX)
		return readbackError(ErrorCode::StorageCapacityExceeded);

	uint32_t revision = 0;
	auto snapshot = storage_->pinTextureForReadback(request.source.handle, &revision);
	if (!snapshot)
		return unexpectedError(snapshot.error());
	const ReadbackPin pin{*storage_, *snapshot};
	const auto source = storage_->nativeTextureSource(pin.texture);
	if (!source)
		return unexpectedError(source.error());
	if (source->state != storage::ResourceState::Ready || source->pendingTransfers ||
		source->unacceptedTransfers || !source->nativeAccess ||
		source->nativeAccess.resource->imageAccess == ImageAccess::Undefined)
		return readbackError(ErrorCode::FrameNotReady);

	const auto& image = source->imageDesc;
	const auto& view = source->viewDesc;
	const auto format = view.format == PixelFormat::Undefined ? image.format : view.format;
	const uint64_t pixelBytes = storage::bytesPerPixel(format);
	if (!image.width || !image.height || image.depth != 1 || view.depthAspect ||
		image.format == PixelFormat::D32Float || format == PixelFormat::D32Float || !pixelBytes ||
		pixelBytes != storage::bytesPerPixel(image.format) ||
		!storage::hasFlag(image.usage, storage::ImageUsage::TransferSource) ||
		request.mipLevel >= view.mipLevelCount || view.baseMipLevel >= image.mipLevels ||
		request.mipLevel >= image.mipLevels - view.baseMipLevel ||
		request.arrayLayer >= view.arrayLayerCount || view.baseArrayLayer >= image.layers ||
		request.arrayLayer >= image.layers - view.baseArrayLayer)
		return readbackError(ErrorCode::UnsupportedBuildFeature);

	// Uploads pack all array layers of each mip contiguously, in top-down row order.
	auto pixels = source->nativeAccess.bytes;
	uint32_t width = image.width;
	uint32_t height = image.height;
	const auto mipLevel = view.baseMipLevel + request.mipLevel;
	for (uint32_t level = 0;; ++level) {
		const uint64_t stride = width * pixelBytes;
		if (stride > pixels.size() / height / image.layers)
			return readbackError(ErrorCode::StoragePublicationFailed);
		if (level == mipLevel)
			break;
		pixels = pixels.subspan(static_cast<size_t>(stride * height * image.layers));
		width = std::max(1u, width / 2);
		height = std::max(1u, height / 2);
	}
	if (request.x >= width || request.y >= height)
		return readbackError(ErrorCode::AssetPayloadInvalid);
	const PixelExtent remaining{width - request.x, height - request.y};
	const auto extent = request.extent.drawable() ? request.extent : remaining;
	if (extent.width > remaining.width || extent.height > remaining.height)
		return readbackError(ErrorCode::AssetPayloadInvalid);
	const auto rowBytes = static_cast<size_t>(extent.width * pixelBytes);
	if (rowBytes > request.maximumBytes / extent.height)
		return readbackError(ErrorCode::StorageBudgetExceeded);

	renderer::OwnedCpuImage copy{.extent = extent,
								 .rowStrideBytes = rowBytes,
								 .sourceTexture = request.source.handle,
								 .sourceStorageDomainIdentity =
									 request.source.storageDomainIdentity,
								 .sourcePublicationRevision = revision,
								 .format = format};
	copy.bytes.resize(rowBytes * extent.height);
	const auto sourceStride = static_cast<size_t>(width * pixelBytes);
	const size_t layer = view.baseArrayLayer + request.arrayLayer;
	const auto offset = (layer * height + request.y) * sourceStride + request.x * pixelBytes;
	for (uint32_t row = 0; row < extent.height; ++row)
		std::memcpy(copy.bytes.data() + row * rowBytes, pixels.data() + offset + row * sourceStride,
					rowBytes);

	readback_ = {.image = std::move(copy), .state = renderer::ReadbackState::Ready};
	readbackTicket_ = {nextReadback_++, context_.domainIdentity, context_.deviceEpoch};
	return readbackTicket_;
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ResourceResolveTexture));
}

Result<renderer::ReadbackPoll>
RendererService::pollReadback(renderer::ReadbackTicket ticket) noexcept {
	if (!ticket || ticket != readbackTicket_)
		return readbackError(ErrorCode::ResourceHandleInvalid);
	if (readback_.state == renderer::ReadbackState::Ready)
		return std::exchange(readback_, {.state = renderer::ReadbackState::Consumed});
	return renderer::ReadbackPoll{.state = readback_.state};
}

Status RendererService::cancelReadback(renderer::ReadbackTicket ticket) noexcept {
	if (!ticket || ticket != readbackTicket_)
		return readbackError(ErrorCode::ResourceHandleInvalid);
	if (readback_.state == renderer::ReadbackState::Ready)
		readback_ = {.state = renderer::ReadbackState::Cancelled};
	return {};
}

Status RendererService::releaseReadback(renderer::ReadbackTicket ticket) noexcept {
	if (!ticket || ticket != readbackTicket_)
		return readbackError(ErrorCode::ResourceHandleInvalid);
	readback_ = {};
	readbackTicket_ = {};
	return {};
}

} // namespace FlowUi::detail::webgl
