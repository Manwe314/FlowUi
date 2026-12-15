#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererResourceAllocationConcept.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace FlowUi::detail::webgl {

namespace storage = FlowUi::detail::storage;

/** CPU shadows remain stable while FlowStorage holds the publication lease. */
enum class Family : uint8_t { Buffer, Image, ImageView, Sampler };
enum class ImageAccess : uint8_t { Undefined, ColorAttachment, Sampled };

struct Backing final {
	storage::ImageDesc imageDesc{};
	storage::BufferDesc bufferDesc{};
	storage::ImageViewDesc imageViewDesc{};
	storage::SamplerDesc samplerDesc{};
	mutable std::vector<std::byte> bytes;
	const Backing* parent = nullptr;
	uint64_t domainIdentity = 0;
	uint64_t identity = 0;
	mutable uint64_t transferRevision = 0;
	mutable uint64_t uploadedRevision = 0;
	mutable unsigned texture = 0;
	ImageAccess imageAccess = ImageAccess::Undefined;
	Family family{};
	Backing() noexcept = default;
	~Backing() noexcept;
	Backing(const Backing&) = delete;
	Backing& operator=(const Backing&) = delete;
};
/** Each associated owner is distinct and moves its sole native backing without copying. */
template <Family ResourceFamily>
struct Payload {
	std::unique_ptr<Backing> backing;
};

/** A noninteger native view; storage callers retain its owning payload/read lease. */
template <Family ResourceFamily>
struct NativeView {
	std::span<const std::byte> bytes;
	const Backing* resource = nullptr;
	NativeView() noexcept = default;
	NativeView(std::nullptr_t) noexcept {}
	NativeView(std::span<const std::byte> viewedBytes, const Backing* viewedResource) noexcept
		: bytes(viewedBytes), resource(viewedResource) {}
	[[nodiscard]] explicit operator bool() const noexcept { return resource != nullptr; }
	[[nodiscard]] bool operator==(const NativeView& other) const noexcept {
		return resource == other.resource;
	}
	[[nodiscard]] bool operator==(std::nullptr_t) const noexcept { return resource == nullptr; }
};

/** Prepared owned CPU transfer; destination is retained by storage's admitted upload. */
struct TransferBacking {
	std::vector<std::byte> bytes;
	storage::UploadRequest request{};
	Backing* destination = nullptr;
};

struct TransferPayload {
	std::unique_ptr<TransferBacking> backing;
};

/** Storage accounting covers the CPU backing. */
struct AllocationFacts {
	std::uint64_t allocatedBytes = 0;
	std::uint32_t memoryTypeIndex = UINT32_MAX;
	bool hostCoherent = false;
};

struct GraphicsTypes {
	static constexpr bool supportsDirectMappedWrites = false;
	using TransferPayload = webgl::TransferPayload;
	using BufferHandle = NativeView<Family::Buffer>;
	using ImageHandle = NativeView<Family::Image>;
	using BufferPayload = Payload<Family::Buffer>;
	using ImagePayload = Payload<Family::Image>;
	using ImageViewPayload = Payload<Family::ImageView>;
	using SamplerPayload = Payload<Family::Sampler>;
	using BufferView = NativeView<Family::Buffer>;
	using ImageView = NativeView<Family::Image>;
	using ImageAccessState = ImageAccess;
	using ImageViewView = NativeView<Family::ImageView>;
	using SamplerView = NativeView<Family::Sampler>;
	using AllocationFacts = webgl::AllocationFacts;
};

} // namespace FlowUi::detail::webgl
