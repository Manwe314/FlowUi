#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererResourceAllocationConcept.hpp"
#include "RecordingLifecycleTrace.hpp"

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

namespace FlowUi::test::recording_resources {

namespace storage = FlowUi::detail::storage;

/** Distinct test-native resource families; these are not neutral storage registry kinds. */
enum class Family : std::size_t { Buffer, Image, ImageView, Sampler, Count };

/** Observable native lifetime facts, owned by the operations fixture. */
struct Counters {
	std::array<std::uint64_t, static_cast<std::size_t>(Family::Count)> created{};
	std::array<std::uint64_t, static_cast<std::size_t>(Family::Count)> destroyed{};
	std::array<std::uint64_t, static_cast<std::size_t>(Family::Count)> live{};
	std::uint64_t operationAttempts = 0;
	std::uint64_t injectedFailures = 0;
	std::uint64_t allocationFailures = 0;
	void* destructionContext = nullptr;
	void (*onDestruction)(void*) noexcept = nullptr;
};

/** Accepted CPU recording access states; no graphics SDK synchronization constants. */
enum class RecordingImageAccess : uint8_t { Undefined, ColorAttachment, Sampled };

/** CPU test-native backing. Its destructor demonstrates one final native destruction. */
struct Backing final {
	storage::ImageDesc imageDesc{};
	storage::BufferDesc bufferDesc{};
	storage::ImageViewDesc imageViewDesc{};
	storage::SamplerDesc samplerDesc{};
	std::vector<std::byte> bytes;
	Counters& counters;
	std::uint64_t identity = 0;
	std::uint64_t parentIdentity = 0;
	std::uint64_t transferRevision = 0;
	RecordingImageAccess imageAccess = RecordingImageAccess::Undefined;
	Family family{};
	Backing(Counters& observedCounters, Family resourceFamily,
			std::uint64_t resourceIdentity) noexcept
		: counters(observedCounters), identity(resourceIdentity), family(resourceFamily) {
		++counters.created[static_cast<std::size_t>(family)];
		++counters.live[static_cast<std::size_t>(family)];
		recordLifecycleEvent(
			{.generation = identity, .kind = LifecycleEventKind::NativePayloadCreated});
	}
	~Backing() noexcept {
		recordLifecycleEvent({.generation = identity, .kind = LifecycleEventKind::NativePayloadDestroyed});
		if (counters.onDestruction)
			counters.onDestruction(counters.destructionContext);
		++counters.destroyed[static_cast<std::size_t>(family)];
		--counters.live[static_cast<std::size_t>(family)];
	}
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

/** Real recording-native private objects, owned by operations until registry reclamation. */
struct NativeObject {
	std::uint64_t identity = 0;
	const NativeObject* parent = nullptr;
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

struct MemoryProperties {
	std::array<std::uint32_t, 1> heapIndices{};
	std::uint32_t memoryTypeCount = 1;
};

/** The recording device knows its byte counts and has coherent host storage. */
struct AllocationFacts {
	std::uint64_t allocatedBytes = 0;
	std::uint32_t memoryTypeIndex = UINT32_MAX;
	bool hostCoherent = false;
};

/** SDK-free, distinct graphics family used by the early resource bridge conformance tests. */
struct GraphicsTypes {
#if defined(FLOWUI_RECORDING_DIRECT_MAPPING)
	static constexpr bool supportsDirectMappedWrites = FLOWUI_RECORDING_DIRECT_MAPPING != 0;
#else
	static constexpr bool supportsDirectMappedWrites = true;
#endif
	using TransferPayload = recording_resources::TransferPayload;
	using BufferHandle = NativeView<Family::Buffer>;
	using ImageHandle = NativeView<Family::Image>;
	using DescriptorSetLayout = const NativeObject*;
	using PipelineLayout = const NativeObject*;
	using Pipeline = const NativeObject*;
	using DescriptorPool = const NativeObject*;
	using DescriptorSet = const NativeObject*;
	using BufferPayload = Payload<Family::Buffer>;
	using ImagePayload = Payload<Family::Image>;
	using ImageViewPayload = Payload<Family::ImageView>;
	using SamplerPayload = Payload<Family::Sampler>;
	using BufferView = NativeView<Family::Buffer>;
	using ImageView = NativeView<Family::Image>;
	using ImageAccessState = RecordingImageAccess;
	using ImageViewView = NativeView<Family::ImageView>;
	using SamplerView = NativeView<Family::Sampler>;
	using AllocationFacts = recording_resources::AllocationFacts;
};

} // namespace FlowUi::test::recording_resources
