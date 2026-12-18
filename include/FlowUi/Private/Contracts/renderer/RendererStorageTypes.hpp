#pragma once

#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererTypesSelection.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"

namespace FlowUi::detail::storage {

struct ResolvedTextureBinding {
	uint32_t descriptorIndex = 0;
	uint32_t bindingRevision = 0;
	ResourceState state = ResourceState::Invalid;
	PixelFormat format = PixelFormat::Undefined;
	renderer::ActiveGraphicsTypes::ImageViewView nativeImageView{};
	renderer::ActiveGraphicsTypes::SamplerView nativeSampler{};
};

struct DescriptorWriteRecord {
	uint64_t planId = 0;
	uint64_t domainIdentity = 0;
	TextureHandle texture{};
	uint32_t descriptorIndex = 0;
	uint32_t bindingRevision = 0;
	ResourceState state = ResourceState::Invalid;
	PixelFormat format = PixelFormat::Undefined;
	uint8_t reserved[2]{};
	renderer::ActiveGraphicsTypes::ImageViewView nativeImageView{};
	renderer::ActiveGraphicsTypes::SamplerView nativeSampler{};
};

struct TextureHotRecord {
	uint32_t generation = 0;
	uint32_t revision = 0;
	uint32_t imageViewIndex = 0;
	uint32_t imageViewGeneration = 0;
	uint32_t samplerIndex = 0;
	uint32_t samplerGeneration = 0;
	ResourceState state = ResourceState::Invalid;
	uint8_t reserved[3]{};
	int32_t sourceWidth = 0;
	int32_t sourceHeight = 0;
};

struct ImageViewHotRecord {
	uint32_t generation = 0;
	uint32_t imageIndex = 0;
	uint32_t imageGeneration = 0;
	PixelFormat format = PixelFormat::Undefined;
	uint8_t reserved[3]{};
	renderer::ActiveGraphicsTypes::ImageViewView nativeImageView{};
};

struct SamplerHotRecord {
	uint32_t generation = 0;
	uint32_t reserved = 0;
	renderer::ActiveGraphicsTypes::SamplerView nativeSampler{};
};

struct BindingHotRecord {
	uint32_t textureGeneration = 0;
	uint32_t textureRevision = 0;
	uint32_t descriptorIndex = 0;
	uint32_t bindingRevision = 0;
	ResourceState state = ResourceState::Invalid;
	PixelFormat format = PixelFormat::Undefined;
	uint8_t reserved[2]{};
	renderer::ActiveGraphicsTypes::ImageViewView nativeImageView{};
	renderer::ActiveGraphicsTypes::SamplerView nativeSampler{};
};

struct PreparedTextureBindings {
	std::span<const DescriptorWriteRecord> dirtyBindings{};
	std::span<const BindingHotRecord> bindingsByTextureIndex{};
	/** Distinct unassigned color requests using slot zero for this frame epoch only. */
	std::span<const TextureHandle> capacityFallbacks{};
	uint64_t planId = 0;
	uint64_t domainIdentity = 0;
	RendererBindingHandle targetBundle{};
	uint32_t requiredDescriptorCapacity = 1;
	FrameEpoch epoch = 0;

	[[nodiscard]] const BindingHotRecord* binding(TextureHandle handle) const noexcept {
		if (!handle || handle.index >= bindingsByTextureIndex.size())
			return nullptr;
		const BindingHotRecord& record = bindingsByTextureIndex[handle.index];
		return record.textureGeneration == handle.generation ? &record : nullptr;
	}
};

struct StorageReadView {
	std::span<const TextureHotRecord> textures{};
	std::span<const ImageViewHotRecord> imageViews{};
	std::span<const SamplerHotRecord> samplers{};
	FrameEpoch epoch = 0;
#if FLOWUI_CONFIG_DEV_MODE
	std::shared_ptr<const ReadLeaseState> validation{};
#endif

	[[nodiscard]] bool valid() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return validation && validation->valid.load(std::memory_order_acquire);
#else
		return epoch != 0;
#endif
	}

	[[nodiscard]] const TextureHotRecord* texture(TextureHandle handle) const noexcept {
		if (!valid())
			return nullptr;
		if (!handle || handle.index >= textures.size()) {
			return nullptr;
		}
		const TextureHotRecord& record = textures[handle.index];
		return record.generation == handle.generation ? &record : nullptr;
	}

	[[nodiscard]] const ImageViewHotRecord* imageView(ImageViewHandle handle) const noexcept {
		if (!valid())
			return nullptr;
		if (!handle || handle.index >= imageViews.size())
			return nullptr;
		const ImageViewHotRecord& record = imageViews[handle.index];
		return record.generation == handle.generation ? &record : nullptr;
	}

	[[nodiscard]] const SamplerHotRecord* sampler(SamplerHandle handle) const noexcept {
		if (!valid())
			return nullptr;
		if (!handle || handle.index >= samplers.size())
			return nullptr;
		const SamplerHotRecord& record = samplers[handle.index];
		return record.generation == handle.generation ? &record : nullptr;
	}
};

struct WindowBindingView {
	std::span<const BindingHotRecord> bindingsByTextureIndex{};
	FrameEpoch epoch = 0;
#if FLOWUI_CONFIG_DEV_MODE
	std::shared_ptr<const ReadLeaseState> validation{};
#endif

	[[nodiscard]] bool valid() const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		return validation && validation->valid.load(std::memory_order_acquire);
#else
		return epoch != 0;
#endif
	}

	[[nodiscard]] const BindingHotRecord* binding(TextureHandle handle) const noexcept {
		if (!valid())
			return nullptr;
		if (!handle || handle.index >= bindingsByTextureIndex.size()) {
			return nullptr;
		}
		const BindingHotRecord& record = bindingsByTextureIndex[handle.index];
		return record.textureGeneration == handle.generation ? &record : nullptr;
	}
};

struct NativeBufferView {
	renderer::ActiveGraphicsTypes::BufferHandle nativeBuffer{};
	uint64_t size = 0;
	bool hostCoherent = false;
};

struct NativeImageView {
	renderer::ActiveGraphicsTypes::ImageHandle nativeImage{};
	renderer::ActiveGraphicsTypes::ImageViewView nativeImageView{};
	PixelFormat format = PixelFormat::Undefined;
	uint32_t width = 0;
	uint32_t height = 0;
	uint32_t layers = 0;
};

struct NativeImageViewInfo {
	renderer::ActiveGraphicsTypes::ImageViewView nativeImageView{};
	ImageHandle image{};
};

struct NativeSamplerInfo {
	renderer::ActiveGraphicsTypes::SamplerView nativeSampler{};
};

/** Frozen selected access and exact registered subresource description for a logical publication.
 */
struct NativeTextureSource {
	renderer::ActiveGraphicsTypes::ImageView nativeAccess{};
	ImageDesc imageDesc{};
	ImageViewDesc viewDesc{};
	ImageHandle image{};
	ImageViewHandle imageView{};
	SamplerHandle sampler{};
	uint32_t publicationRevision = 0;
	uint32_t pendingTransfers = 0;
	uint32_t unacceptedTransfers = 0;
	ResourceState state = ResourceState::Invalid;
};

/** One binding generation's semantic storage integration; native contents live in its group. */
struct RendererBindingDesc {
	WindowId window = InvalidWindowId;
	ResourceUse owner{};
	uint32_t framesInFlight = 0;
	uint32_t bindingCapacity = 0;
	StringId debugName = 0;
	bool activateForWindow = true;
};

} // namespace FlowUi::detail::storage
