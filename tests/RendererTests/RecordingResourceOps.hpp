#pragma once

#include "FlowUi/Private/Core/Service/errorManagement/ErrorReporting.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererResourceAllocationConcept.hpp"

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

#include "FlowUi/Private/Contracts/renderer/RendererTeardownAuthority.hpp"
#include "FlowUi/Private/Core/Runtime/memory/StorageCalculations.hpp"
#include "recording/RecordingGraphicsTypes.hpp"

namespace FlowUi::test::recording_resources {

/** Real CPU resource mechanics, independent of Vulkan, GLFW, and the FlowUi library.
 * The fixture outlives its payloads. It does not implement the storage registry or submission.
 */
class ResourceOps {
public:
	using GraphicsTypes = recording_resources::GraphicsTypes;
	static constexpr std::uint32_t contractRevision =
		detail::renderer::rendererResourceAllocationContractRevision;
	/** Preserve the address used as this test-native device's identity. */
	ResourceOps() noexcept : domainIdentity_(acquireDomainIdentity()) {}
	ResourceOps(const ResourceOps&) = delete;
	ResourceOps& operator=(const ResourceOps&) = delete;
	ResourceOps(ResourceOps&&) = delete;
	ResourceOps& operator=(ResourceOps&&) = delete;
	/** Observe exactly-once native lifetime and deterministic failure counters. */
	[[nodiscard]] const Counters& counters() const noexcept { return counters_; }
	/** This fixture executes CPU-native work synchronously; no asynchronous native users remain. */
	template <typename Storage>
	[[nodiscard]] Status shutdownStorage(Storage& storage) noexcept {
		if (const auto quiesced = storage.quiesceForTerminalRelease(); !quiesced)
			return quiesced;
		detail::renderer::TerminalReleaseState state;
		const detail::renderer::TerminalReleaseBinding binding{
			.provider = this,
			.graphicsDomainIdentity = storage.graphicsDomainIdentity(),
			.deviceEpoch = storage.graphicsDeviceEpoch(),
			.storageIdentity = storage.storageDomainIdentity(),
			.storageAttachmentGeneration = 1,
			.attemptIdentity = 1,
		};
		auto permit = detail::renderer::TerminalReleaseAuthority::prepare(
			state, binding, detail::renderer::TerminalDisposition::Drained,
			detail::renderer::RetirementAssurance::NotApplicable);
		if (!permit)
			return unexpectedError(permit.error());
		if (const auto begun = detail::renderer::TerminalReleaseAuthority::beginDisposal(
				state, std::move(*permit), binding);
			!begun)
			return begun;
		auto access = detail::renderer::TerminalReleaseAuthority::access(state);
		if (!access)
			return unexpectedError(access.error());
		const auto disposed = storage.shutdown(*access);
		if (!disposed)
			detail::terminateForFatalError(disposed.error());
		detail::renderer::TerminalReleaseAuthority::finish(state);
		return disposed;
	}
	/** Observe eligible teardown from an independent worker to check metadata lock boundaries. */
	void setDestructionObserver(void* context, void (*observer)(void*) noexcept) noexcept {
		counters_.destructionContext = context;
		counters_.onDestruction = observer;
	}
	/** Block a controlled fixture allocation to verify post-acceptance registry contention. */
	void setBufferCreationObserver(void* context, void (*observer)(void*) noexcept) noexcept {
		bufferCreationContext_ = context;
		onBufferCreation_ = observer;
	}
	/** Pause a native write after storage releases its metadata lock, for CPU-barrier tests. */
	void setBufferFlushObserver(void* context, void (*observer)(void*) noexcept) noexcept {
		bufferFlushContext_ = context;
		onBufferFlush_ = observer;
	}
	/** Fail one native-operation checkpoint; factories check before and after allocation. */
	void setFailureCountdown(std::uint64_t checkpoints) noexcept {
		failureCountdown_ = checkpoints;
	}
	/** Allocate and initialize actual CPU buffer bytes. */
	[[nodiscard]] Result<GraphicsTypes::BufferPayload>
	createBuffer(const storage::BufferDesc& desc) noexcept {
		if (desc.size == 0 || desc.size > maximumResourceBytes ||
			desc.usage == storage::BufferUsage::None ||
			(desc.persistentlyMapped && desc.access != storage::AccessMode::CpuWrite &&
			 desc.access != storage::AccessMode::CpuAndGpuWrite))
			return unexpectedError(
				makeError(ErrorCode::ResourceCreationFailed, ErrorSite::ResourceCreateBuffer));
		if (onBufferCreation_)
			onBufferCreation_(bufferCreationContext_);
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
		(*candidate)->parentIdentity = image.backing->identity;
		return GraphicsTypes::ImageViewPayload{std::move(*candidate)};
	}
	/** Retain actual filter/address/LOD state in a separately owned test-native sampler. */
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
		if (!checkpoint())
			return unexpectedError(
				makeError(ErrorCode::AllocationFailed, ErrorSite::ResourceWriteBuffer));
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
	/** The recording device owns coherent CPU resource backing immediately. */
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
		if (!buffer || &buffer.resource->counters != &counters_ || offset > buffer.bytes.size() ||
			byteCount > buffer.bytes.size() - offset)
			return unexpectedError(
				makeError(ErrorCode::StoragePublicationFailed, ErrorSite::ResourceWriteBuffer));
		if (onBufferFlush_)
			onBufferFlush_(bufferFlushContext_);
		if (!checkpoint())
			return unexpectedError(
				makeError(ErrorCode::AllocationFailed, ErrorSite::ResourceWriteBuffer));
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
		if (!checkpoint())
			return unexpectedError(
				makeError(ErrorCode::AllocationFailed, ErrorSite::ResourceFlushUploads));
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
	/** Execute admitted CPU-native transfer bytes; used by the recording renderer authority. */
	[[nodiscard]] Status executeTransfer(TransferPayload& transfer) noexcept {
		if (!transfer.backing || !transfer.backing->destination ||
			&transfer.backing->destination->counters != &counters_)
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
			image.backing->imageAccess = RecordingImageAccess::Sampled;
		}
	}
	void commitImageAccess(GraphicsTypes::ImagePayload& image,
						   RecordingImageAccess access) const noexcept {
		if (owns(image))
			image.backing->imageAccess = access;
	}
#if defined(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
	/** Publish accepted CPU pixels into a retained, tightly packed recording image. */
	[[nodiscard]] bool publishViewportPixels(GraphicsTypes::ImageHandle image,
		std::span<const std::byte> source, size_t rowStride, PixelExtent extent) const noexcept {
		if (!image || &image.resource->counters != &counters_ || !extent.drawable() ||
			image.resource->imageDesc.format != storage::PixelFormat::Rgba8Unorm ||
			image.resource->imageDesc.width != extent.width ||
			image.resource->imageDesc.height != extent.height)
			return false;
		const auto rowBytes = static_cast<size_t>(extent.width) * 4;
		if (rowStride < rowBytes || source.size() / rowStride != extent.height ||
			image.bytes.size() / rowBytes != extent.height)
			return false;
		// The recording provider owns the mutable Backing. Its public native observer is read-only.
		auto& target = const_cast<Backing&>(*image.resource).bytes;
		for (uint32_t row = 0; row < extent.height; ++row)
			std::copy_n(source.data() + row * rowStride, rowBytes, target.data() + row * rowBytes);
		return true;
	}
#endif
	/** Observe the recording device's single coherent CPU heap. */
	[[nodiscard]] MemoryProperties memoryProperties() const noexcept { return {}; }
	[[nodiscard]] size_t privateObjectCount() const noexcept { return privateObjects_.size(); }
	/** Create actual provider-private metadata, optionally owned by another native group. */
	[[nodiscard]] Result<const NativeObject*>
	createNativeObject(const NativeObject* parent = nullptr) noexcept {
		if (!ready() || nextIdentity_ == UINT64_MAX)
			return unexpectedError(
				makeError(ErrorCode::ResourceGenerationExhausted, ErrorSite::ResourceCreateBuffer));
		try {
			auto object = std::make_unique<NativeObject>();
			object->identity = nextIdentity_++;
			object->parent = parent;
			const auto* handle = object.get();
			privateObjects_.emplace_back(std::move(object));
			return handle;
		} catch (...) {
			return unexpectedError(
				makeError(ErrorCode::AllocationFailed, ErrorSite::ResourceCreateBuffer));
		}
	}
	template <typename Layout>
	void destroyRendererLayout(Layout& layout) noexcept {
		destroyNativeObject(layout.pipelineLayout);
		destroyNativeObject(layout.globalsSetLayout);
		destroyNativeObject(layout.texturesSetLayout);
		layout = {};
	}
	template <typename Pipelines>
	void destroyRendererPipelines(Pipelines& pipelines) noexcept {
		for (const auto pipeline : pipelines.pipelines)
			destroyNativeObject(pipeline);
		pipelines = {};
	}
	void destroyDescriptorPool(const NativeObject*& pool) noexcept {
		destroyNativeObject(pool);
		pool = nullptr;
	}

private:
	static constexpr std::uint64_t maximumResourceBytes = 256u * 1024u * 1024u;
	inline static std::atomic<uint64_t> nextDomainIdentity_{1};
	[[nodiscard]] static uint64_t acquireDomainIdentity() noexcept {
		auto candidate = nextDomainIdentity_.load(std::memory_order_relaxed);
		while (candidate != UINT64_MAX) {
			if (nextDomainIdentity_.compare_exchange_weak(candidate, candidate + 1,
														  std::memory_order_relaxed))
				return candidate;
		}
		return 0;
	}
	const uint64_t domainIdentity_;
	mutable Counters counters_{};
	mutable std::uint64_t failureCountdown_ = 0;
	void* bufferFlushContext_ = nullptr;
	void (*onBufferFlush_)(void*) noexcept = nullptr;
	void* bufferCreationContext_ = nullptr;
	void (*onBufferCreation_)(void*) noexcept = nullptr;
	std::uint64_t nextIdentity_ = 1;
	std::vector<std::unique_ptr<NativeObject>> privateObjects_;
	void destroyNativeObject(const NativeObject* object) noexcept {
		if (!object)
			return;
		for (std::size_t objectIndex = 0; objectIndex < privateObjects_.size();) {
			if (privateObjects_[objectIndex]->parent == object) {
				const auto* child = privateObjects_[objectIndex].get();
				destroyNativeObject(child);
				objectIndex = 0;
			} else
				++objectIndex;
		}
		std::erase_if(privateObjects_,
					  [object](const auto& owned) noexcept { return owned.get() == object; });
	}

	template <Family ResourceFamily>
	[[nodiscard]] bool owns(const Payload<ResourceFamily>& payload) const noexcept {
		return payload.backing && &payload.backing->counters == &counters_ &&
			   payload.backing->family == ResourceFamily;
	}
	[[nodiscard]] bool checkpoint() const noexcept {
		if (failureCountdown_ != 0 && --failureCountdown_ == 0) {
			++counters_.injectedFailures;
			return false;
		}
		return true;
	}
	[[nodiscard]] Result<std::unique_ptr<Backing>>
	allocateBacking(Family family, std::uint64_t byteCount, ErrorSite site) noexcept {
		++counters_.operationAttempts;
		if (!ready())
			return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, site));
		if (!checkpoint())
			return unexpectedError(makeError(ErrorCode::AllocationFailed, site));
		if (nextIdentity_ == UINT64_MAX || byteCount > maximumResourceBytes ||
			byteCount > std::numeric_limits<std::size_t>::max())
			return unexpectedError(makeError(ErrorCode::ResourceCreationFailed, site));
		try {
			auto candidate = std::make_unique<Backing>(counters_, family, nextIdentity_++);
			candidate->bytes.resize(static_cast<std::size_t>(byteCount));
			if (!checkpoint())
				return unexpectedError(makeError(ErrorCode::AllocationFailed, site));
			return candidate;
		} catch (...) {
			++counters_.allocationFailures;
			return unexpectedError(makeError(ErrorCode::AllocationFailed, site));
		}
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

} // namespace FlowUi::test::recording_resources
