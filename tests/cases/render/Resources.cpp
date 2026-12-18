#include "../../RendererTests/RecordingResourceOps.hpp"
#include "../../support/Results.hpp"

#include <array>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>

#if defined(VK_VERSION_1_0) || defined(GLFW_VERSION_MAJOR)
#error "Recording resource conformance must compile without native SDK headers."
#endif

namespace {

namespace recording = FlowUi::test::recording_resources;
namespace storage = FlowUi::detail::storage;
using FlowUi::detail::renderer::RendererResourceAllocationConcept;
using Ops = recording::ResourceOps;
using Graphics = recording::GraphicsTypes;

struct MissingWrite : Ops {
	FlowUi::Status commitWrite(Graphics::BufferPayload&, std::uint64_t,
							   std::span<const std::byte>) const noexcept = delete;
};
struct ThrowingWrite : Ops {
	[[nodiscard]] FlowUi::Status flushWrite(Graphics::BufferPayload& buffer, std::uint64_t offset,
											std::uint64_t byteCount) const {
		return Ops::flushWrite(buffer, offset, byteCount);
	}
};
struct WrongResult : Ops {
	[[nodiscard]] std::optional<Graphics::BufferPayload>
	createBuffer(const storage::BufferDesc& desc) noexcept {
		auto result = Ops::createBuffer(desc);
		if (!result)
			return std::nullopt;
		return std::move(*result);
	}
};
struct ThrowingFactory : Ops {
	[[nodiscard]] FlowUi::Result<Graphics::BufferPayload>
	createBuffer(const storage::BufferDesc& desc) {
		return Ops::createBuffer(desc);
	}
};
struct MissingSamplerView : Ops {
	using Ops::nativeView;
	Graphics::SamplerView nativeView(const Graphics::SamplerPayload&) const noexcept = delete;
};
struct MutableRevision : Ops {
	inline static std::uint32_t contractRevision = 1;
};
struct WrongRevision : Ops {
	static constexpr std::uint32_t contractRevision = 2;
};
struct WrongRevisionType : Ops {
	static constexpr std::uint64_t contractRevision = 1;
};
struct ForeignGraphics : Graphics {};

static_assert(RendererResourceAllocationConcept<Ops, Graphics>);
static_assert(!RendererResourceAllocationConcept<MissingWrite, Graphics>);
static_assert(!RendererResourceAllocationConcept<ThrowingWrite, Graphics>);
static_assert(!RendererResourceAllocationConcept<WrongResult, Graphics>);
static_assert(!RendererResourceAllocationConcept<ThrowingFactory, Graphics>);
static_assert(!RendererResourceAllocationConcept<MissingSamplerView, Graphics>);
static_assert(!RendererResourceAllocationConcept<MutableRevision, Graphics>);
static_assert(!RendererResourceAllocationConcept<WrongRevision, Graphics>);
static_assert(!RendererResourceAllocationConcept<WrongRevisionType, Graphics>);
static_assert(!RendererResourceAllocationConcept<Ops, ForeignGraphics>);
static_assert(!FlowUi::detail::renderer::RendererOwnedPayloadConcept<std::uint64_t>);
static_assert(!std::is_copy_constructible_v<Graphics::BufferPayload>);
static_assert(!std::is_copy_constructible_v<Graphics::ImagePayload>);
static_assert(!std::is_copy_constructible_v<Graphics::ImageViewPayload>);
static_assert(!std::is_copy_constructible_v<Graphics::SamplerPayload>);
static_assert(!std::is_integral_v<Graphics::BufferView>);
static_assert(!std::is_convertible_v<Graphics::BufferView, std::uintptr_t>);
static_assert(!std::is_convertible_v<Graphics::ImageViewView, std::uintptr_t>);

[[nodiscard]] constexpr std::size_t familyIndex(recording::Family family) noexcept {
	return static_cast<std::size_t>(family);
}

[[nodiscard]] storage::BufferDesc bufferDesc() noexcept {
	return {.size = 64,
			.usage = storage::BufferUsage::Vertex,
			.memory = storage::MemoryPreference::HostVisible,
			.access = storage::AccessMode::CpuWrite,
			.persistentlyMapped = true};
}

void testBufferBytesAndMoves() {
	Ops operations;
	Ops foreignOperations;
	const auto description = bufferDesc();
	auto first = FlowUi::test::requireValue(operations.createBuffer(description));
	const auto firstView = operations.nativeView(first);
	FLOWUI_CHECK(firstView && firstView.bytes.size() == description.size);
	FLOWUI_CHECK(std::all_of(firstView.bytes.begin(), firstView.bytes.end(),
							 [](std::byte value) { return value == std::byte{}; }));
	const std::array<std::byte, 4> source{std::byte{9}, std::byte{8}, std::byte{7}, std::byte{6}};
	FLOWUI_CHECK(operations.commitWrite(first, 11, source));
	FLOWUI_CHECK(std::equal(source.begin(), source.end(), firstView.bytes.begin() + 11));
	operations.mappedBytes(first)[2] = std::byte{55};
	FLOWUI_CHECK(operations.flushWrite(first, 2, 1));
	FLOWUI_CHECK(firstView.bytes[2] == std::byte{55});
	FLOWUI_CHECK(!operations.commitWrite(first, 63, source));
	FLOWUI_CHECK(!operations.flushWrite(first, UINT64_MAX, 1));
	FLOWUI_CHECK(operations.commitWrite(first, description.size, {}));
	FLOWUI_CHECK(!foreignOperations.nativeView(first));
	FLOWUI_CHECK(foreignOperations.mappedBytes(first).empty());
	FLOWUI_CHECK(!foreignOperations.commitWrite(first, 0, source));
	const auto facts = operations.allocationFacts(first);
	FLOWUI_CHECK(facts.allocatedBytes == description.size && facts.hostCoherent &&
				 facts.memoryTypeIndex == 0);
	FLOWUI_CHECK(foreignOperations.allocationFacts(first).allocatedBytes == 0);
	auto replacement = FlowUi::test::requireValue(operations.createBuffer(description));
	const auto family = familyIndex(recording::Family::Buffer);
	FLOWUI_CHECK(operations.counters().live[family] == 2);
	replacement = std::move(first);
	FLOWUI_CHECK(!operations.nativeView(first));
	FLOWUI_CHECK(operations.nativeView(replacement).resource == firstView.resource);
	FLOWUI_CHECK(operations.counters().live[family] == 1 &&
				 operations.counters().destroyed[family] == 1);
	operations.destroy(replacement);
	operations.destroy(replacement);
	FLOWUI_CHECK(operations.counters().live[family] == 0);
	FLOWUI_CHECK(operations.counters().created[family] == operations.counters().destroyed[family]);
	{
		std::vector<Graphics::BufferPayload> owners;
		owners.reserve(2);
		for (std::uint32_t resourceIndex = 0; resourceIndex < 24; ++resourceIndex)
			owners.emplace_back(FlowUi::test::requireValue(operations.createBuffer(description)));
		for (auto& owner : owners)
			FLOWUI_CHECK(operations.mappedBytes(owner).size() == description.size);
		FLOWUI_CHECK(operations.counters().live[family] == owners.size());
	}
	FLOWUI_CHECK(operations.counters().created[family] == operations.counters().destroyed[family]);
}

void testImagesViewsAndSampling() {
	Ops operations;
	Ops foreignOperations;
	const storage::ImageDesc imageDesc{.width = 8,
									   .height = 4,
									   .layers = 2,
									   .mipLevels = 2,
									   .type = storage::ImageType::Image2DArray};
	auto image = FlowUi::test::requireValue(operations.createImage(imageDesc));
	const auto imageView = operations.nativeView(image);
	FLOWUI_CHECK(imageView && imageView.bytes.size() == 320);
	FLOWUI_CHECK(operations.allocationFacts(image).allocatedBytes == 320);
	const storage::ImageViewDesc viewDesc{.type = storage::ImageType::Image2DArray,
										  .mipLevelCount = 2,
										  .baseArrayLayer = 1,
										  .arrayLayerCount = 1};
	auto view = FlowUi::test::requireValue(operations.createImageView(image, imageDesc, viewDesc));
	const auto nativeView = operations.nativeView(view);
	FLOWUI_CHECK(nativeView && nativeView.resource->parentIdentity == imageView.resource->identity);
	FLOWUI_CHECK(nativeView.resource->imageViewDesc.baseArrayLayer == 1);
	FLOWUI_CHECK(!foreignOperations.createImageView(image, imageDesc, viewDesc));
	FLOWUI_CHECK(
		!operations.createImageView(image, imageDesc, storage::ImageViewDesc{.baseMipLevel = 2}));
	auto wrongImageDesc = imageDesc;
	wrongImageDesc.layers = 3;
	FLOWUI_CHECK(!operations.createImageView(image, wrongImageDesc, viewDesc));
	const storage::SamplerDesc samplerDesc{.minFilter = storage::FilterMode::Nearest,
										   .addressU = storage::AddressMode::Repeat,
										   .maxLod = 2};
	auto sampler = FlowUi::test::requireValue(operations.createSampler(samplerDesc));
	FLOWUI_CHECK(operations.nativeView(sampler).resource->samplerDesc.minFilter ==
				 storage::FilterMode::Nearest);
	FLOWUI_CHECK(operations.nativeView(sampler).resource->samplerDesc.addressU ==
				 storage::AddressMode::Repeat);
	FLOWUI_CHECK(operations.counters().created[familyIndex(recording::Family::Image)] == 1);
	operations.destroy(sampler);
	operations.destroy(view);
	operations.destroy(image);
	for (std::size_t resourceKind = 0; resourceKind < familyIndex(recording::Family::Count);
		 ++resourceKind)
		FLOWUI_CHECK(operations.counters().created[resourceKind] ==
					 operations.counters().destroyed[resourceKind]);
}

template <typename Factory>
void checkFactoryRollback(recording::Family family, FlowUi::ErrorSite site, Factory&& factory) {
	const auto resourceKind = familyIndex(family);
	constexpr std::uint64_t explorationLimit = 32;
	const storage::ImageDesc imageDesc{.width = 4, .height = 4};
	for (std::uint64_t ordinal = 1; ordinal <= explorationLimit; ++ordinal) {
		Ops operations;
		auto parent = FlowUi::test::requireValue(operations.createImage(imageDesc));
		const auto initial = operations.counters();
		bool reachedEnd = false;
		for (unsigned attempt = 0; attempt < 3; ++attempt) {
			const auto before = operations.counters();
			operations.setFailureCountdown(ordinal);
			auto result = factory(operations, parent, imageDesc);
			operations.setFailureCountdown(0);
			const auto& after = operations.counters();
			if (result) {
				FLOWUI_CHECK(attempt == 0 && ordinal > 2);
				FLOWUI_CHECK(after.injectedFailures == before.injectedFailures);
				operations.destroy(*result);
				reachedEnd = true;
				break;
			}
			FLOWUI_CHECK(result.error().code == FlowUi::ErrorCode::AllocationFailed);
			FLOWUI_CHECK(result.error().site == site);
			FLOWUI_CHECK(after.injectedFailures == before.injectedFailures + 1);
			FLOWUI_CHECK(after.live == initial.live);
			const auto created = after.created[resourceKind] - before.created[resourceKind];
			FLOWUI_CHECK(created == (ordinal == 1 ? 0u : 1u));
			FLOWUI_CHECK(after.destroyed[resourceKind] - before.destroyed[resourceKind] == created);
		}
		auto retry = FlowUi::test::requireValue(factory(operations, parent, imageDesc));
		FLOWUI_CHECK(operations.nativeView(retry));
		operations.destroy(retry);
		operations.destroy(parent);
		FLOWUI_CHECK(operations.counters().created == operations.counters().destroyed);
		if (reachedEnd)
			return;
	}
	FlowUi::test::requireCheck(false, "resource factory exploration exhausted");
}

void testDeterministicFailures() {
	using FlowUi::ErrorSite;
	checkFactoryRollback(recording::Family::Buffer, ErrorSite::ResourceCreateBuffer,
						 [](Ops& operations, const auto&, const auto&) {
							 return operations.createBuffer(bufferDesc());
						 });
	checkFactoryRollback(recording::Family::Image, ErrorSite::ResourceCreateImage,
						 [](Ops& operations, const auto&, const auto& description) {
							 return operations.createImage(description);
						 });
	checkFactoryRollback(recording::Family::ImageView, ErrorSite::ResourceCreateImageView,
						 [](Ops& operations, const auto& parent, const auto& description) {
							 return operations.createImageView(parent, description, {});
						 });
	checkFactoryRollback(
		recording::Family::Sampler, ErrorSite::ResourceAcquireSampler,
		[](Ops& operations, const auto&, const auto&) { return operations.createSampler({}); });
	Ops operations;
	const auto description = bufferDesc();
	auto buffer = FlowUi::test::requireValue(operations.createBuffer(description));
	const std::array<std::byte, 2> source{std::byte{5}, std::byte{4}};
	operations.setFailureCountdown(1);
	FLOWUI_CHECK(!operations.commitWrite(buffer, 0, source));
	FLOWUI_CHECK(operations.nativeView(buffer).bytes[0] == std::byte{});
	FLOWUI_CHECK(operations.commitWrite(buffer, 0, source));
	FLOWUI_CHECK(operations.nativeView(buffer).bytes[0] == source[0]);
	operations.destroy(buffer);

	for (const auto liveCount : operations.counters().live)
		FLOWUI_CHECK(liveCount == 0);
}

void testInvalidDescriptionsAndUnmappedBuffers() {
	Ops operations;
	FLOWUI_CHECK(!operations.createBuffer({}));
	FLOWUI_CHECK(!operations.createImage(
		storage::ImageDesc{.width = UINT32_MAX, .height = UINT32_MAX, .layers = UINT32_MAX}));
	FLOWUI_CHECK(!operations.createImage(storage::ImageDesc{.mipLevels = UINT32_MAX}));
	FLOWUI_CHECK(!operations.createSampler(
		storage::SamplerDesc{.maxLod = std::numeric_limits<float>::infinity()}));
	auto description = bufferDesc();
	description.persistentlyMapped = false;
	auto buffer = FlowUi::test::requireValue(operations.createBuffer(description));
	FLOWUI_CHECK(operations.nativeView(buffer));
	FLOWUI_CHECK(operations.mappedBytes(buffer).empty());
	FLOWUI_CHECK(!operations.flushWrite(buffer, 0, 1));
	operations.destroy(buffer);
	for (const auto liveCount : operations.counters().live)
		FLOWUI_CHECK(liveCount == 0);
}

} // namespace

int main() {
	FlowUi::test::event("resource factories");
	testBufferBytesAndMoves();
	FlowUi::test::checkpoint("testBufferBytesAndMoves");
	testImagesViewsAndSampling();
	FlowUi::test::checkpoint("testImagesViewsAndSampling");
	testDeterministicFailures();
	FlowUi::test::checkpoint("testDeterministicFailures");
	testInvalidDescriptionsAndUnmappedBuffers();
	FlowUi::test::checkpoint("testInvalidDescriptionsAndUnmappedBuffers");
	return FlowUi::test::finish();
}
