#pragma once

#include "../RecordingResourceOps.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererStorageBridgeConcept.hpp"

#include <array>
#include <cstdint>
#include <type_traits>

namespace FlowUi::test::h04_storage_bridge_contract {
namespace renderer = detail::renderer;
namespace storage = detail::storage;
namespace recording = recording_resources;

/** Resource interface independently models all allocation-leaf requirements for altered families.
 */
template <typename Types = recording::GraphicsTypes,
		  typename Properties = recording::MemoryProperties>
struct ResourceFixture {
	using GraphicsTypes = Types;
	static constexpr uint32_t contractRevision =
		renderer::rendererResourceAllocationContractRevision;
	using BufferPayload = typename Types::BufferPayload;
	using ImagePayload = typename Types::ImagePayload;
	using ImageViewPayload = typename Types::ImageViewPayload;
	using SamplerPayload = typename Types::SamplerPayload;
	[[nodiscard]] Result<BufferPayload> createBuffer(const storage::BufferDesc&) noexcept;
	[[nodiscard]] Result<ImagePayload> createImage(const storage::ImageDesc&) noexcept;
	[[nodiscard]] Result<ImageViewPayload> createImageView(const ImagePayload&,
														   const storage::ImageDesc&,
														   const storage::ImageViewDesc&) noexcept;
	[[nodiscard]] Result<SamplerPayload> createSampler(const storage::SamplerDesc&) noexcept;
	[[nodiscard]] std::span<std::byte> mappedBytes(BufferPayload&) const noexcept;
	[[nodiscard]] Status commitWrite(BufferPayload&, uint64_t,
									 std::span<const std::byte>) const noexcept;
	[[nodiscard]] Status flushWrite(BufferPayload&, uint64_t, uint64_t) const noexcept;
	[[nodiscard]] Status flushWrite(const typename Types::BufferView&, uint64_t,
									uint64_t) const noexcept;
	[[nodiscard]] typename Types::BufferView nativeView(const BufferPayload&) const noexcept;
	[[nodiscard]] typename Types::ImageView nativeView(const ImagePayload&) const noexcept;
	[[nodiscard]] typename Types::ImageViewView nativeView(const ImageViewPayload&) const noexcept;
	[[nodiscard]] typename Types::SamplerView nativeView(const SamplerPayload&) const noexcept;
	[[nodiscard]] typename Types::AllocationFacts
	allocationFacts(const BufferPayload&) const noexcept;
	[[nodiscard]] typename Types::AllocationFacts
	allocationFacts(const ImagePayload&) const noexcept;
	void destroy(BufferPayload&) const noexcept;
	void destroy(ImagePayload&) const noexcept;
	void destroy(ImageViewPayload&) const noexcept;
	void destroy(SamplerPayload&) const noexcept;
	[[nodiscard]] bool ready() const noexcept;
	[[nodiscard]] uint64_t domainIdentity() const noexcept;
	[[nodiscard]] uint64_t deviceEpoch() const noexcept;
	[[nodiscard]] Result<typename Types::TransferPayload>
	prepareTransfer(const storage::UploadRequest&, std::span<const std::byte>, BufferPayload*,
					ImagePayload*) noexcept;
	void completeTransfer(ImagePayload&) const noexcept;
	void commitImageAccess(ImagePayload&, typename Types::ImageAccessState) const noexcept;
	[[nodiscard]] typename Types::AllocationFacts
	allocationFacts(const typename Types::TransferPayload&) const noexcept;
	[[nodiscard]] typename Types::BufferHandle bufferHandle(const BufferPayload&) const noexcept;
	[[nodiscard]] typename Types::ImageHandle imageHandle(const ImagePayload&) const noexcept;
	[[nodiscard]] Properties memoryProperties() const noexcept;
};
template <typename Operations = ResourceFixture<>>
struct StorageRendererFixture {
	struct Manifest {
		static constexpr bool mayDeferSharedResources = false;
	};
	using ResourceOps = Operations;
	using GraphicsTypes = typename Operations::GraphicsTypes;
	[[nodiscard]] Status initializeSharedResources() noexcept;
	void releaseSharedResources() noexcept;
};
static_assert(renderer::RendererStorageBridgeConcept<ResourceFixture<>, recording::GraphicsTypes,
													 StorageRendererFixture<>>);
static_assert(
	renderer::RendererStorageBridgeConcept<recording::ResourceOps, recording::GraphicsTypes,
										   StorageRendererFixture<recording::ResourceOps>>);
#define FLOWUI_H04_LIFECYCLE_NEGATIVE(Name, ...)                                            \
	struct Name : StorageRendererFixture<> {                                                \
		__VA_ARGS__;                                                                        \
	};                                                                                      \
	static_assert(!renderer::RendererStorageBridgeConcept<ResourceFixture<>,                \
														  recording::GraphicsTypes, Name>); \
	static_assert(                                                                          \
		renderer::RendererResourceAllocationConcept<ResourceFixture<>, recording::GraphicsTypes>)
FLOWUI_H04_LIFECYCLE_NEGATIVE(MissingSharedInitialization,
							  void initializeSharedResources() = delete);
FLOWUI_H04_LIFECYCLE_NEGATIVE(WrongSharedInitialization, bool initializeSharedResources() noexcept);
FLOWUI_H04_LIFECYCLE_NEGATIVE(ThrowingSharedInitialization, Status initializeSharedResources());
FLOWUI_H04_LIFECYCLE_NEGATIVE(MissingSharedRelease, void releaseSharedResources() = delete);
FLOWUI_H04_LIFECYCLE_NEGATIVE(WrongSharedRelease, Status releaseSharedResources() noexcept);
FLOWUI_H04_LIFECYCLE_NEGATIVE(ThrowingSharedRelease, void releaseSharedResources());
struct ForeignGraphics : recording::GraphicsTypes {};
FLOWUI_H04_LIFECYCLE_NEGATIVE(ForeignServiceGraphics, using GraphicsTypes = ForeignGraphics);
FLOWUI_H04_LIFECYCLE_NEGATIVE(ForeignServiceOperations, using ResourceOps = recording::ResourceOps);
#undef FLOWUI_H04_LIFECYCLE_NEGATIVE

#define FLOWUI_H04_RESOURCE_NEGATIVE(Name, ...)                                                 \
	struct Name : ResourceFixture<> {                                                           \
		__VA_ARGS__;                                                                            \
	};                                                                                          \
	static_assert(renderer::RendererResourceAllocationConcept<Name, recording::GraphicsTypes>); \
	static_assert(!renderer::RendererStorageBridgeConcept<Name, recording::GraphicsTypes,       \
														  StorageRendererFixture<Name>>)
FLOWUI_H04_RESOURCE_NEGATIVE(MissingPinnedFlush, using ResourceFixture<>::flushWrite;
							 void flushWrite(const GraphicsTypes::BufferView&, uint64_t, uint64_t)
								 const = delete);
FLOWUI_H04_RESOURCE_NEGATIVE(WrongPinnedFlush, using ResourceFixture<>::flushWrite;
							 bool flushWrite(const GraphicsTypes::BufferView&, uint64_t, uint64_t)
								 const noexcept);
FLOWUI_H04_RESOURCE_NEGATIVE(ThrowingPinnedFlush, using ResourceFixture<>::flushWrite;
							 Status flushWrite(const GraphicsTypes::BufferView&, uint64_t, uint64_t)
								 const);
FLOWUI_H04_RESOURCE_NEGATIVE(MutablePinnedFlush,
							 Status flushWrite(BufferPayload&, uint64_t, uint64_t) const noexcept;
							 Status flushWrite(const GraphicsTypes::BufferView&, uint64_t,
											   uint64_t) noexcept);
FLOWUI_H04_RESOURCE_NEGATIVE(MissingBufferHandle,
							 void bufferHandle(const BufferPayload&) const = delete);
FLOWUI_H04_RESOURCE_NEGATIVE(WrongBufferHandle,
							 uint64_t bufferHandle(const BufferPayload&) const noexcept);
FLOWUI_H04_RESOURCE_NEGATIVE(ThrowingBufferHandle,
							 GraphicsTypes::BufferHandle bufferHandle(const BufferPayload&) const);
FLOWUI_H04_RESOURCE_NEGATIVE(
	MutableBufferHandle, GraphicsTypes::BufferHandle bufferHandle(const BufferPayload&) noexcept);
FLOWUI_H04_RESOURCE_NEGATIVE(MissingImageHandle,
							 void imageHandle(const ImagePayload&) const = delete);
FLOWUI_H04_RESOURCE_NEGATIVE(WrongImageHandle,
							 uint64_t imageHandle(const ImagePayload&) const noexcept);
FLOWUI_H04_RESOURCE_NEGATIVE(ThrowingImageHandle,
							 GraphicsTypes::ImageHandle imageHandle(const ImagePayload&) const);
FLOWUI_H04_RESOURCE_NEGATIVE(MutableImageHandle,
							 GraphicsTypes::ImageHandle imageHandle(const ImagePayload&) noexcept);
#if FLOW_UI_DEV_MODE
FLOWUI_H04_RESOURCE_NEGATIVE(MissingMemoryProperties, void memoryProperties() const = delete);
FLOWUI_H04_RESOURCE_NEGATIVE(WrongMemoryProperties, uint64_t memoryProperties() const noexcept);
FLOWUI_H04_RESOURCE_NEGATIVE(ThrowingMemoryProperties,
							 recording::MemoryProperties memoryProperties() const);
FLOWUI_H04_RESOURCE_NEGATIVE(MutableMemoryProperties,
							 recording::MemoryProperties memoryProperties() noexcept);
#endif
#undef FLOWUI_H04_RESOURCE_NEGATIVE

struct MappingDisabled : recording::GraphicsTypes {
	static constexpr bool supportsDirectMappedWrites = false;
};
struct MappingEnabled : recording::GraphicsTypes {
	static constexpr bool supportsDirectMappedWrites = true;
};
struct MutableMapping : recording::GraphicsTypes {
	static inline bool supportsDirectMappedWrites = true;
};
struct RuntimeMapping : recording::GraphicsTypes {
	static const bool supportsDirectMappedWrites;
};
struct WrongMappingType : recording::GraphicsTypes {
	static constexpr uint32_t supportsDirectMappedWrites = 1;
};
struct MissingMapping : recording::GraphicsTypes {
	void supportsDirectMappedWrites();
};
static_assert(renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MappingEnabled>, MappingEnabled,
			  StorageRendererFixture<ResourceFixture<MappingEnabled>>>);
static_assert(renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MappingDisabled>, MappingDisabled,
			  StorageRendererFixture<ResourceFixture<MappingDisabled>>>);
static_assert(
	renderer::RendererResourceAllocationConcept<ResourceFixture<MutableMapping>, MutableMapping>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MutableMapping>, MutableMapping,
			  StorageRendererFixture<ResourceFixture<MutableMapping>>>);
static_assert(
	renderer::RendererResourceAllocationConcept<ResourceFixture<RuntimeMapping>, RuntimeMapping>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<RuntimeMapping>, RuntimeMapping,
			  StorageRendererFixture<ResourceFixture<RuntimeMapping>>>);
static_assert(renderer::RendererResourceAllocationConcept<ResourceFixture<WrongMappingType>,
														  WrongMappingType>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<WrongMappingType>, WrongMappingType,
			  StorageRendererFixture<ResourceFixture<WrongMappingType>>>);
static_assert(
	renderer::RendererResourceAllocationConcept<ResourceFixture<MissingMapping>, MissingMapping>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MissingMapping>, MissingMapping,
			  StorageRendererFixture<ResourceFixture<MissingMapping>>>);

struct PointerNativeViews : recording::GraphicsTypes {
	using ImageViewView = const struct OpaqueImageView*;
	using SamplerView = const struct OpaqueSampler*;
};
static_assert(renderer::RendererStorageBridgeConcept<
			  ResourceFixture<PointerNativeViews>, PointerNativeViews,
			  StorageRendererFixture<ResourceFixture<PointerNativeViews>>>);
/** Test handle declarations allow independent removal of one actual null/copy operation. */
struct CompleteView {
	CompleteView() noexcept;
	CompleteView(std::nullptr_t) noexcept;
	CompleteView(const CompleteView&) noexcept;
	CompleteView& operator=(const CompleteView&) noexcept;
	[[nodiscard]] bool operator==(const CompleteView&) const noexcept;
	[[nodiscard]] bool operator!=(const CompleteView&) const noexcept;
	[[nodiscard]] bool operator==(std::nullptr_t) const noexcept;
	[[nodiscard]] bool operator!=(std::nullptr_t) const noexcept;
};
struct MissingViewDefault {
	MissingViewDefault() = delete;
	MissingViewDefault(std::nullptr_t) noexcept;
	MissingViewDefault(const MissingViewDefault&) noexcept;
	MissingViewDefault& operator=(const MissingViewDefault&) noexcept;
	bool operator==(const MissingViewDefault&) const noexcept;
	bool operator!=(const MissingViewDefault&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct MissingViewDefaultGraphics : recording::GraphicsTypes {
	using ImageViewView = MissingViewDefault;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<MissingViewDefaultGraphics>, MissingViewDefaultGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MissingViewDefaultGraphics>, MissingViewDefaultGraphics,
			  StorageRendererFixture<ResourceFixture<MissingViewDefaultGraphics>>>);
struct ThrowingViewDefault {
	ThrowingViewDefault() noexcept(false);
	ThrowingViewDefault(std::nullptr_t) noexcept;
	ThrowingViewDefault(const ThrowingViewDefault&) noexcept;
	ThrowingViewDefault& operator=(const ThrowingViewDefault&) noexcept;
	bool operator==(const ThrowingViewDefault&) const noexcept;
	bool operator!=(const ThrowingViewDefault&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct ThrowingViewDefaultGraphics : recording::GraphicsTypes {
	using ImageViewView = ThrowingViewDefault;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<ThrowingViewDefaultGraphics>, ThrowingViewDefaultGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<ThrowingViewDefaultGraphics>, ThrowingViewDefaultGraphics,
			  StorageRendererFixture<ResourceFixture<ThrowingViewDefaultGraphics>>>);
struct MissingViewCopy {
	MissingViewCopy() noexcept;
	MissingViewCopy(std::nullptr_t) noexcept;
	MissingViewCopy(const MissingViewCopy&) = delete;
	MissingViewCopy& operator=(const MissingViewCopy&) noexcept;
	bool operator==(const MissingViewCopy&) const noexcept;
	bool operator!=(const MissingViewCopy&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct MissingViewCopyGraphics : recording::GraphicsTypes {
	using ImageViewView = MissingViewCopy;
};
static_assert(renderer::RendererResourceAllocationConcept<ResourceFixture<MissingViewCopyGraphics>,
														  MissingViewCopyGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MissingViewCopyGraphics>, MissingViewCopyGraphics,
			  StorageRendererFixture<ResourceFixture<MissingViewCopyGraphics>>>);
struct ThrowingViewCopy {
	ThrowingViewCopy() noexcept;
	ThrowingViewCopy(std::nullptr_t) noexcept;
	ThrowingViewCopy(const ThrowingViewCopy&) noexcept(false);
	ThrowingViewCopy& operator=(const ThrowingViewCopy&) noexcept;
	bool operator==(const ThrowingViewCopy&) const noexcept;
	bool operator!=(const ThrowingViewCopy&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct ThrowingViewCopyGraphics : recording::GraphicsTypes {
	using ImageViewView = ThrowingViewCopy;
};
static_assert(renderer::RendererResourceAllocationConcept<ResourceFixture<ThrowingViewCopyGraphics>,
														  ThrowingViewCopyGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<ThrowingViewCopyGraphics>, ThrowingViewCopyGraphics,
			  StorageRendererFixture<ResourceFixture<ThrowingViewCopyGraphics>>>);
struct MissingViewAssignment {
	MissingViewAssignment() noexcept;
	MissingViewAssignment(std::nullptr_t) noexcept;
	MissingViewAssignment(const MissingViewAssignment&) noexcept;
	MissingViewAssignment& operator=(const MissingViewAssignment&) = delete;
	bool operator==(const MissingViewAssignment&) const noexcept;
	bool operator!=(const MissingViewAssignment&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct MissingViewAssignmentGraphics : recording::GraphicsTypes {
	using ImageViewView = MissingViewAssignment;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<MissingViewAssignmentGraphics>, MissingViewAssignmentGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MissingViewAssignmentGraphics>, MissingViewAssignmentGraphics,
			  StorageRendererFixture<ResourceFixture<MissingViewAssignmentGraphics>>>);
struct ThrowingViewAssignment {
	ThrowingViewAssignment() noexcept;
	ThrowingViewAssignment(std::nullptr_t) noexcept;
	ThrowingViewAssignment(const ThrowingViewAssignment&) noexcept;
	ThrowingViewAssignment& operator=(const ThrowingViewAssignment&) noexcept(false);
	bool operator==(const ThrowingViewAssignment&) const noexcept;
	bool operator!=(const ThrowingViewAssignment&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct ThrowingViewAssignmentGraphics : recording::GraphicsTypes {
	using ImageViewView = ThrowingViewAssignment;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<ThrowingViewAssignmentGraphics>, ThrowingViewAssignmentGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<ThrowingViewAssignmentGraphics>, ThrowingViewAssignmentGraphics,
			  StorageRendererFixture<ResourceFixture<ThrowingViewAssignmentGraphics>>>);
struct MissingViewNull {
	MissingViewNull() noexcept;
	MissingViewNull(std::nullptr_t) = delete;
	MissingViewNull(const MissingViewNull&) noexcept;
	MissingViewNull& operator=(const MissingViewNull&) noexcept;
	bool operator==(const MissingViewNull&) const noexcept;
	bool operator!=(const MissingViewNull&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct MissingViewNullGraphics : recording::GraphicsTypes {
	using ImageViewView = MissingViewNull;
};
static_assert(renderer::RendererResourceAllocationConcept<ResourceFixture<MissingViewNullGraphics>,
														  MissingViewNullGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MissingViewNullGraphics>, MissingViewNullGraphics,
			  StorageRendererFixture<ResourceFixture<MissingViewNullGraphics>>>);
struct ThrowingViewNull {
	ThrowingViewNull() noexcept;
	ThrowingViewNull(std::nullptr_t) noexcept(false);
	ThrowingViewNull(const ThrowingViewNull&) noexcept;
	ThrowingViewNull& operator=(const ThrowingViewNull&) noexcept;
	bool operator==(const ThrowingViewNull&) const noexcept;
	bool operator!=(const ThrowingViewNull&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct ThrowingViewNullGraphics : recording::GraphicsTypes {
	using ImageViewView = ThrowingViewNull;
};
static_assert(renderer::RendererResourceAllocationConcept<ResourceFixture<ThrowingViewNullGraphics>,
														  ThrowingViewNullGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<ThrowingViewNullGraphics>, ThrowingViewNullGraphics,
			  StorageRendererFixture<ResourceFixture<ThrowingViewNullGraphics>>>);
struct MissingViewEquality {
	MissingViewEquality() noexcept;
	MissingViewEquality(std::nullptr_t) noexcept;
	MissingViewEquality(const MissingViewEquality&) noexcept;
	MissingViewEquality& operator=(const MissingViewEquality&) noexcept;
	bool operator==(const MissingViewEquality&) const = delete;
	bool operator!=(const MissingViewEquality&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct MissingViewEqualityGraphics : recording::GraphicsTypes {
	using ImageViewView = MissingViewEquality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<MissingViewEqualityGraphics>, MissingViewEqualityGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MissingViewEqualityGraphics>, MissingViewEqualityGraphics,
			  StorageRendererFixture<ResourceFixture<MissingViewEqualityGraphics>>>);
struct ThrowingViewEquality {
	ThrowingViewEquality() noexcept;
	ThrowingViewEquality(std::nullptr_t) noexcept;
	ThrowingViewEquality(const ThrowingViewEquality&) noexcept;
	ThrowingViewEquality& operator=(const ThrowingViewEquality&) noexcept;
	bool operator==(const ThrowingViewEquality&) const;
	bool operator!=(const ThrowingViewEquality&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct ThrowingViewEqualityGraphics : recording::GraphicsTypes {
	using ImageViewView = ThrowingViewEquality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<ThrowingViewEqualityGraphics>, ThrowingViewEqualityGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<ThrowingViewEqualityGraphics>, ThrowingViewEqualityGraphics,
			  StorageRendererFixture<ResourceFixture<ThrowingViewEqualityGraphics>>>);
struct MissingViewInequality {
	MissingViewInequality() noexcept;
	MissingViewInequality(std::nullptr_t) noexcept;
	MissingViewInequality(const MissingViewInequality&) noexcept;
	MissingViewInequality& operator=(const MissingViewInequality&) noexcept;
	bool operator==(const MissingViewInequality&) const noexcept;
	bool operator!=(const MissingViewInequality&) const = delete;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct MissingViewInequalityGraphics : recording::GraphicsTypes {
	using ImageViewView = MissingViewInequality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<MissingViewInequalityGraphics>, MissingViewInequalityGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MissingViewInequalityGraphics>, MissingViewInequalityGraphics,
			  StorageRendererFixture<ResourceFixture<MissingViewInequalityGraphics>>>);
struct ThrowingViewInequality {
	ThrowingViewInequality() noexcept;
	ThrowingViewInequality(std::nullptr_t) noexcept;
	ThrowingViewInequality(const ThrowingViewInequality&) noexcept;
	ThrowingViewInequality& operator=(const ThrowingViewInequality&) noexcept;
	bool operator==(const ThrowingViewInequality&) const noexcept;
	bool operator!=(const ThrowingViewInequality&) const;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct ThrowingViewInequalityGraphics : recording::GraphicsTypes {
	using ImageViewView = ThrowingViewInequality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<ThrowingViewInequalityGraphics>, ThrowingViewInequalityGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<ThrowingViewInequalityGraphics>, ThrowingViewInequalityGraphics,
			  StorageRendererFixture<ResourceFixture<ThrowingViewInequalityGraphics>>>);
struct MissingViewNullEquality {
	MissingViewNullEquality() noexcept;
	MissingViewNullEquality(std::nullptr_t) noexcept;
	MissingViewNullEquality(const MissingViewNullEquality&) noexcept;
	MissingViewNullEquality& operator=(const MissingViewNullEquality&) noexcept;
	bool operator==(const MissingViewNullEquality&) const noexcept;
	bool operator!=(const MissingViewNullEquality&) const noexcept;
	bool operator==(std::nullptr_t) const = delete;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct MissingViewNullEqualityGraphics : recording::GraphicsTypes {
	using ImageViewView = MissingViewNullEquality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<MissingViewNullEqualityGraphics>, MissingViewNullEqualityGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MissingViewNullEqualityGraphics>, MissingViewNullEqualityGraphics,
			  StorageRendererFixture<ResourceFixture<MissingViewNullEqualityGraphics>>>);
struct ThrowingViewNullEquality {
	ThrowingViewNullEquality() noexcept;
	ThrowingViewNullEquality(std::nullptr_t) noexcept;
	ThrowingViewNullEquality(const ThrowingViewNullEquality&) noexcept;
	ThrowingViewNullEquality& operator=(const ThrowingViewNullEquality&) noexcept;
	bool operator==(const ThrowingViewNullEquality&) const noexcept;
	bool operator!=(const ThrowingViewNullEquality&) const noexcept;
	bool operator==(std::nullptr_t) const;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct ThrowingViewNullEqualityGraphics : recording::GraphicsTypes {
	using ImageViewView = ThrowingViewNullEquality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<ThrowingViewNullEqualityGraphics>, ThrowingViewNullEqualityGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<ThrowingViewNullEqualityGraphics>, ThrowingViewNullEqualityGraphics,
			  StorageRendererFixture<ResourceFixture<ThrowingViewNullEqualityGraphics>>>);
struct MissingViewNullInequality {
	MissingViewNullInequality() noexcept;
	MissingViewNullInequality(std::nullptr_t) noexcept;
	MissingViewNullInequality(const MissingViewNullInequality&) noexcept;
	MissingViewNullInequality& operator=(const MissingViewNullInequality&) noexcept;
	bool operator==(const MissingViewNullInequality&) const noexcept;
	bool operator!=(const MissingViewNullInequality&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const = delete;
};
struct MissingViewNullInequalityGraphics : recording::GraphicsTypes {
	using ImageViewView = MissingViewNullInequality;
};
static_assert(
	renderer::RendererResourceAllocationConcept<ResourceFixture<MissingViewNullInequalityGraphics>,
												MissingViewNullInequalityGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MissingViewNullInequalityGraphics>, MissingViewNullInequalityGraphics,
			  StorageRendererFixture<ResourceFixture<MissingViewNullInequalityGraphics>>>);
struct ThrowingViewNullInequality {
	ThrowingViewNullInequality() noexcept;
	ThrowingViewNullInequality(std::nullptr_t) noexcept;
	ThrowingViewNullInequality(const ThrowingViewNullInequality&) noexcept;
	ThrowingViewNullInequality& operator=(const ThrowingViewNullInequality&) noexcept;
	bool operator==(const ThrowingViewNullInequality&) const noexcept;
	bool operator!=(const ThrowingViewNullInequality&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const;
};
struct ThrowingViewNullInequalityGraphics : recording::GraphicsTypes {
	using ImageViewView = ThrowingViewNullInequality;
};
static_assert(
	renderer::RendererResourceAllocationConcept<ResourceFixture<ThrowingViewNullInequalityGraphics>,
												ThrowingViewNullInequalityGraphics>);
static_assert(
	!renderer::RendererStorageBridgeConcept<
		ResourceFixture<ThrowingViewNullInequalityGraphics>, ThrowingViewNullInequalityGraphics,
		StorageRendererFixture<ResourceFixture<ThrowingViewNullInequalityGraphics>>>);
struct SamplerMissingViewDefaultGraphics : recording::GraphicsTypes {
	using SamplerView = MissingViewDefault;
};
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<SamplerMissingViewDefaultGraphics>, SamplerMissingViewDefaultGraphics,
			  StorageRendererFixture<ResourceFixture<SamplerMissingViewDefaultGraphics>>>);
struct SamplerThrowingViewDefaultGraphics : recording::GraphicsTypes {
	using SamplerView = ThrowingViewDefault;
};
static_assert(
	!renderer::RendererStorageBridgeConcept<
		ResourceFixture<SamplerThrowingViewDefaultGraphics>, SamplerThrowingViewDefaultGraphics,
		StorageRendererFixture<ResourceFixture<SamplerThrowingViewDefaultGraphics>>>);
struct SamplerMissingViewCopyGraphics : recording::GraphicsTypes {
	using SamplerView = MissingViewCopy;
};
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<SamplerMissingViewCopyGraphics>, SamplerMissingViewCopyGraphics,
			  StorageRendererFixture<ResourceFixture<SamplerMissingViewCopyGraphics>>>);
struct SamplerThrowingViewCopyGraphics : recording::GraphicsTypes {
	using SamplerView = ThrowingViewCopy;
};
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<SamplerThrowingViewCopyGraphics>, SamplerThrowingViewCopyGraphics,
			  StorageRendererFixture<ResourceFixture<SamplerThrowingViewCopyGraphics>>>);
struct SamplerMissingViewAssignmentGraphics : recording::GraphicsTypes {
	using SamplerView = MissingViewAssignment;
};
static_assert(
	!renderer::RendererStorageBridgeConcept<
		ResourceFixture<SamplerMissingViewAssignmentGraphics>, SamplerMissingViewAssignmentGraphics,
		StorageRendererFixture<ResourceFixture<SamplerMissingViewAssignmentGraphics>>>);
struct SamplerThrowingViewAssignmentGraphics : recording::GraphicsTypes {
	using SamplerView = ThrowingViewAssignment;
};
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<SamplerThrowingViewAssignmentGraphics>,
			  SamplerThrowingViewAssignmentGraphics,
			  StorageRendererFixture<ResourceFixture<SamplerThrowingViewAssignmentGraphics>>>);
struct SamplerMissingViewEqualityGraphics : recording::GraphicsTypes {
	using SamplerView = MissingViewEquality;
};
static_assert(
	!renderer::RendererStorageBridgeConcept<
		ResourceFixture<SamplerMissingViewEqualityGraphics>, SamplerMissingViewEqualityGraphics,
		StorageRendererFixture<ResourceFixture<SamplerMissingViewEqualityGraphics>>>);
struct SamplerThrowingViewEqualityGraphics : recording::GraphicsTypes {
	using SamplerView = ThrowingViewEquality;
};
static_assert(
	!renderer::RendererStorageBridgeConcept<
		ResourceFixture<SamplerThrowingViewEqualityGraphics>, SamplerThrowingViewEqualityGraphics,
		StorageRendererFixture<ResourceFixture<SamplerThrowingViewEqualityGraphics>>>);
struct SamplerMissingViewInequalityGraphics : recording::GraphicsTypes {
	using SamplerView = MissingViewInequality;
};
static_assert(
	!renderer::RendererStorageBridgeConcept<
		ResourceFixture<SamplerMissingViewInequalityGraphics>, SamplerMissingViewInequalityGraphics,
		StorageRendererFixture<ResourceFixture<SamplerMissingViewInequalityGraphics>>>);
struct SamplerThrowingViewInequalityGraphics : recording::GraphicsTypes {
	using SamplerView = ThrowingViewInequality;
};
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<SamplerThrowingViewInequalityGraphics>,
			  SamplerThrowingViewInequalityGraphics,
			  StorageRendererFixture<ResourceFixture<SamplerThrowingViewInequalityGraphics>>>);
struct SamplerMissingViewNullEqualityGraphics : recording::GraphicsTypes {
	using SamplerView = MissingViewNullEquality;
};
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<SamplerMissingViewNullEqualityGraphics>,
			  SamplerMissingViewNullEqualityGraphics,
			  StorageRendererFixture<ResourceFixture<SamplerMissingViewNullEqualityGraphics>>>);
struct SamplerThrowingViewNullEqualityGraphics : recording::GraphicsTypes {
	using SamplerView = ThrowingViewNullEquality;
};
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<SamplerThrowingViewNullEqualityGraphics>,
			  SamplerThrowingViewNullEqualityGraphics,
			  StorageRendererFixture<ResourceFixture<SamplerThrowingViewNullEqualityGraphics>>>);
struct SamplerMissingViewNullInequalityGraphics : recording::GraphicsTypes {
	using SamplerView = MissingViewNullInequality;
};
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<SamplerMissingViewNullInequalityGraphics>,
			  SamplerMissingViewNullInequalityGraphics,
			  StorageRendererFixture<ResourceFixture<SamplerMissingViewNullInequalityGraphics>>>);
struct SamplerThrowingViewNullInequalityGraphics : recording::GraphicsTypes {
	using SamplerView = ThrowingViewNullInequality;
};
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<SamplerThrowingViewNullInequalityGraphics>,
			  SamplerThrowingViewNullInequalityGraphics,
			  StorageRendererFixture<ResourceFixture<SamplerThrowingViewNullInequalityGraphics>>>);

struct LargeMemoryFacts {
	std::array<uint32_t, 64> heapIndices{};
	uint32_t memoryTypeCount = 0;
};
struct WrongMemoryCount {
	std::array<uint32_t, 1> heapIndices{};
	uint64_t memoryTypeCount = 0;
};
struct WrongMemoryElement {
	std::array<uint64_t, 1> heapIndices{};
	uint32_t memoryTypeCount = 0;
};
struct MissingMemoryTable {
	uint32_t memoryTypeCount = 0;
};
struct MissingMemoryCount {
	std::array<uint32_t, 1> heapIndices{};
};
struct NonContiguousMemoryFacts {
	uint32_t memoryTypeCount = 0;
	uint32_t heapIndices = 0;
};
static_assert(renderer::RendererStorageBridgeConcept<
			  ResourceFixture<recording::GraphicsTypes, LargeMemoryFacts>, recording::GraphicsTypes,
			  StorageRendererFixture<ResourceFixture<recording::GraphicsTypes, LargeMemoryFacts>>>);
#if FLOW_UI_DEV_MODE
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<recording::GraphicsTypes, WrongMemoryCount>, recording::GraphicsTypes,
			  StorageRendererFixture<ResourceFixture<recording::GraphicsTypes, WrongMemoryCount>>>);
static_assert(
	!renderer::RendererStorageBridgeConcept<
		ResourceFixture<recording::GraphicsTypes, WrongMemoryElement>, recording::GraphicsTypes,
		StorageRendererFixture<ResourceFixture<recording::GraphicsTypes, WrongMemoryElement>>>);
static_assert(
	!renderer::RendererStorageBridgeConcept<
		ResourceFixture<recording::GraphicsTypes, MissingMemoryTable>, recording::GraphicsTypes,
		StorageRendererFixture<ResourceFixture<recording::GraphicsTypes, MissingMemoryTable>>>);
static_assert(
	!renderer::RendererStorageBridgeConcept<
		ResourceFixture<recording::GraphicsTypes, MissingMemoryCount>, recording::GraphicsTypes,
		StorageRendererFixture<ResourceFixture<recording::GraphicsTypes, MissingMemoryCount>>>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<recording::GraphicsTypes, NonContiguousMemoryFacts>,
			  recording::GraphicsTypes,
			  StorageRendererFixture<
				  ResourceFixture<recording::GraphicsTypes, NonContiguousMemoryFacts>>>);
#else
static_assert(
	renderer::RendererStorageBridgeConcept<
		ResourceFixture<recording::GraphicsTypes, MissingMemoryTable>, recording::GraphicsTypes,
		StorageRendererFixture<ResourceFixture<recording::GraphicsTypes, MissingMemoryTable>>>);
#endif

struct MutableViewEquality {
	MutableViewEquality() noexcept;
	MutableViewEquality(std::nullptr_t) noexcept;
	MutableViewEquality(const MutableViewEquality&) noexcept;
	MutableViewEquality& operator=(const MutableViewEquality&) noexcept;
	bool operator==(const MutableViewEquality&) noexcept;
	bool operator!=(const MutableViewEquality&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct MutableViewEqualityImageViewViewGraphics : recording::GraphicsTypes {
	using ImageViewView = MutableViewEquality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<MutableViewEqualityImageViewViewGraphics>,
			  MutableViewEqualityImageViewViewGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MutableViewEqualityImageViewViewGraphics>,
			  MutableViewEqualityImageViewViewGraphics,
			  StorageRendererFixture<ResourceFixture<MutableViewEqualityImageViewViewGraphics>>>);
struct MutableViewEqualitySamplerViewGraphics : recording::GraphicsTypes {
	using SamplerView = MutableViewEquality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<MutableViewEqualitySamplerViewGraphics>,
			  MutableViewEqualitySamplerViewGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MutableViewEqualitySamplerViewGraphics>,
			  MutableViewEqualitySamplerViewGraphics,
			  StorageRendererFixture<ResourceFixture<MutableViewEqualitySamplerViewGraphics>>>);
/** Rewritten equality and implicit null conversions remain valid supported expressions. */
struct MutableViewInequality {
	MutableViewInequality() noexcept;
	MutableViewInequality(std::nullptr_t) noexcept;
	MutableViewInequality(const MutableViewInequality&) noexcept;
	MutableViewInequality& operator=(const MutableViewInequality&) noexcept;
	bool operator==(const MutableViewInequality&) const noexcept;
	bool operator!=(const MutableViewInequality&) noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct MutableViewInequalityImageViewViewGraphics : recording::GraphicsTypes {
	using ImageViewView = MutableViewInequality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<MutableViewInequalityImageViewViewGraphics>,
			  MutableViewInequalityImageViewViewGraphics>);
static_assert(renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MutableViewInequalityImageViewViewGraphics>,
			  MutableViewInequalityImageViewViewGraphics,
			  StorageRendererFixture<ResourceFixture<MutableViewInequalityImageViewViewGraphics>>>);
struct MutableViewInequalitySamplerViewGraphics : recording::GraphicsTypes {
	using SamplerView = MutableViewInequality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<MutableViewInequalitySamplerViewGraphics>,
			  MutableViewInequalitySamplerViewGraphics>);
static_assert(renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MutableViewInequalitySamplerViewGraphics>,
			  MutableViewInequalitySamplerViewGraphics,
			  StorageRendererFixture<ResourceFixture<MutableViewInequalitySamplerViewGraphics>>>);
struct MutableViewNullEquality {
	MutableViewNullEquality() noexcept;
	MutableViewNullEquality(std::nullptr_t) noexcept;
	MutableViewNullEquality(const MutableViewNullEquality&) noexcept;
	MutableViewNullEquality& operator=(const MutableViewNullEquality&) noexcept;
	bool operator==(const MutableViewNullEquality&) const noexcept;
	bool operator!=(const MutableViewNullEquality&) const noexcept;
	bool operator==(std::nullptr_t) noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct MutableViewNullEqualityImageViewViewGraphics : recording::GraphicsTypes {
	using ImageViewView = MutableViewNullEquality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<MutableViewNullEqualityImageViewViewGraphics>,
			  MutableViewNullEqualityImageViewViewGraphics>);
static_assert(
	renderer::RendererStorageBridgeConcept<
		ResourceFixture<MutableViewNullEqualityImageViewViewGraphics>,
		MutableViewNullEqualityImageViewViewGraphics,
		StorageRendererFixture<ResourceFixture<MutableViewNullEqualityImageViewViewGraphics>>>);
struct MutableViewNullEqualitySamplerViewGraphics : recording::GraphicsTypes {
	using SamplerView = MutableViewNullEquality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<MutableViewNullEqualitySamplerViewGraphics>,
			  MutableViewNullEqualitySamplerViewGraphics>);
static_assert(renderer::RendererStorageBridgeConcept<
			  ResourceFixture<MutableViewNullEqualitySamplerViewGraphics>,
			  MutableViewNullEqualitySamplerViewGraphics,
			  StorageRendererFixture<ResourceFixture<MutableViewNullEqualitySamplerViewGraphics>>>);
struct MutableViewNullInequality {
	MutableViewNullInequality() noexcept;
	MutableViewNullInequality(std::nullptr_t) noexcept;
	MutableViewNullInequality(const MutableViewNullInequality&) noexcept;
	MutableViewNullInequality& operator=(const MutableViewNullInequality&) noexcept;
	bool operator==(const MutableViewNullInequality&) const noexcept;
	bool operator!=(const MutableViewNullInequality&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) noexcept;
};
struct MutableViewNullInequalityImageViewViewGraphics : recording::GraphicsTypes {
	using ImageViewView = MutableViewNullInequality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<MutableViewNullInequalityImageViewViewGraphics>,
			  MutableViewNullInequalityImageViewViewGraphics>);
static_assert(
	renderer::RendererStorageBridgeConcept<
		ResourceFixture<MutableViewNullInequalityImageViewViewGraphics>,
		MutableViewNullInequalityImageViewViewGraphics,
		StorageRendererFixture<ResourceFixture<MutableViewNullInequalityImageViewViewGraphics>>>);
struct MutableViewNullInequalitySamplerViewGraphics : recording::GraphicsTypes {
	using SamplerView = MutableViewNullInequality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<MutableViewNullInequalitySamplerViewGraphics>,
			  MutableViewNullInequalitySamplerViewGraphics>);
static_assert(
	renderer::RendererStorageBridgeConcept<
		ResourceFixture<MutableViewNullInequalitySamplerViewGraphics>,
		MutableViewNullInequalitySamplerViewGraphics,
		StorageRendererFixture<ResourceFixture<MutableViewNullInequalitySamplerViewGraphics>>>);
struct WrongViewEquality {
	WrongViewEquality() noexcept;
	WrongViewEquality(std::nullptr_t) noexcept;
	WrongViewEquality(const WrongViewEquality&) noexcept;
	WrongViewEquality& operator=(const WrongViewEquality&) noexcept;
	uint32_t operator==(const WrongViewEquality&) const noexcept;
	bool operator!=(const WrongViewEquality&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct WrongViewEqualityImageViewViewGraphics : recording::GraphicsTypes {
	using ImageViewView = WrongViewEquality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<WrongViewEqualityImageViewViewGraphics>,
			  WrongViewEqualityImageViewViewGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<WrongViewEqualityImageViewViewGraphics>,
			  WrongViewEqualityImageViewViewGraphics,
			  StorageRendererFixture<ResourceFixture<WrongViewEqualityImageViewViewGraphics>>>);
struct WrongViewEqualitySamplerViewGraphics : recording::GraphicsTypes {
	using SamplerView = WrongViewEquality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<WrongViewEqualitySamplerViewGraphics>,
			  WrongViewEqualitySamplerViewGraphics>);
static_assert(
	!renderer::RendererStorageBridgeConcept<
		ResourceFixture<WrongViewEqualitySamplerViewGraphics>, WrongViewEqualitySamplerViewGraphics,
		StorageRendererFixture<ResourceFixture<WrongViewEqualitySamplerViewGraphics>>>);
struct WrongViewInequality {
	WrongViewInequality() noexcept;
	WrongViewInequality(std::nullptr_t) noexcept;
	WrongViewInequality(const WrongViewInequality&) noexcept;
	WrongViewInequality& operator=(const WrongViewInequality&) noexcept;
	bool operator==(const WrongViewInequality&) const noexcept;
	uint32_t operator!=(const WrongViewInequality&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct WrongViewInequalityImageViewViewGraphics : recording::GraphicsTypes {
	using ImageViewView = WrongViewInequality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<WrongViewInequalityImageViewViewGraphics>,
			  WrongViewInequalityImageViewViewGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<WrongViewInequalityImageViewViewGraphics>,
			  WrongViewInequalityImageViewViewGraphics,
			  StorageRendererFixture<ResourceFixture<WrongViewInequalityImageViewViewGraphics>>>);
struct WrongViewInequalitySamplerViewGraphics : recording::GraphicsTypes {
	using SamplerView = WrongViewInequality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<WrongViewInequalitySamplerViewGraphics>,
			  WrongViewInequalitySamplerViewGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<WrongViewInequalitySamplerViewGraphics>,
			  WrongViewInequalitySamplerViewGraphics,
			  StorageRendererFixture<ResourceFixture<WrongViewInequalitySamplerViewGraphics>>>);
struct WrongViewNullEquality {
	WrongViewNullEquality() noexcept;
	WrongViewNullEquality(std::nullptr_t) noexcept;
	WrongViewNullEquality(const WrongViewNullEquality&) noexcept;
	WrongViewNullEquality& operator=(const WrongViewNullEquality&) noexcept;
	bool operator==(const WrongViewNullEquality&) const noexcept;
	bool operator!=(const WrongViewNullEquality&) const noexcept;
	uint32_t operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct WrongViewNullEqualityImageViewViewGraphics : recording::GraphicsTypes {
	using ImageViewView = WrongViewNullEquality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<WrongViewNullEqualityImageViewViewGraphics>,
			  WrongViewNullEqualityImageViewViewGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<WrongViewNullEqualityImageViewViewGraphics>,
			  WrongViewNullEqualityImageViewViewGraphics,
			  StorageRendererFixture<ResourceFixture<WrongViewNullEqualityImageViewViewGraphics>>>);
struct WrongViewNullEqualitySamplerViewGraphics : recording::GraphicsTypes {
	using SamplerView = WrongViewNullEquality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<WrongViewNullEqualitySamplerViewGraphics>,
			  WrongViewNullEqualitySamplerViewGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<WrongViewNullEqualitySamplerViewGraphics>,
			  WrongViewNullEqualitySamplerViewGraphics,
			  StorageRendererFixture<ResourceFixture<WrongViewNullEqualitySamplerViewGraphics>>>);
struct WrongViewNullInequality {
	WrongViewNullInequality() noexcept;
	WrongViewNullInequality(std::nullptr_t) noexcept;
	WrongViewNullInequality(const WrongViewNullInequality&) noexcept;
	WrongViewNullInequality& operator=(const WrongViewNullInequality&) noexcept;
	bool operator==(const WrongViewNullInequality&) const noexcept;
	bool operator!=(const WrongViewNullInequality&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	uint32_t operator!=(std::nullptr_t) const noexcept;
};
struct WrongViewNullInequalityImageViewViewGraphics : recording::GraphicsTypes {
	using ImageViewView = WrongViewNullInequality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<WrongViewNullInequalityImageViewViewGraphics>,
			  WrongViewNullInequalityImageViewViewGraphics>);
static_assert(
	!renderer::RendererStorageBridgeConcept<
		ResourceFixture<WrongViewNullInequalityImageViewViewGraphics>,
		WrongViewNullInequalityImageViewViewGraphics,
		StorageRendererFixture<ResourceFixture<WrongViewNullInequalityImageViewViewGraphics>>>);
struct WrongViewNullInequalitySamplerViewGraphics : recording::GraphicsTypes {
	using SamplerView = WrongViewNullInequality;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<WrongViewNullInequalitySamplerViewGraphics>,
			  WrongViewNullInequalitySamplerViewGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<WrongViewNullInequalitySamplerViewGraphics>,
			  WrongViewNullInequalitySamplerViewGraphics,
			  StorageRendererFixture<ResourceFixture<WrongViewNullInequalitySamplerViewGraphics>>>);
struct WrongViewAssignment {
	WrongViewAssignment() noexcept;
	WrongViewAssignment(std::nullptr_t) noexcept;
	WrongViewAssignment(const WrongViewAssignment&) noexcept;
	uint32_t operator=(const WrongViewAssignment&) noexcept;
	bool operator==(const WrongViewAssignment&) const noexcept;
	bool operator!=(const WrongViewAssignment&) const noexcept;
	bool operator==(std::nullptr_t) const noexcept;
	bool operator!=(std::nullptr_t) const noexcept;
};
struct WrongViewAssignmentImageViewViewGraphics : recording::GraphicsTypes {
	using ImageViewView = WrongViewAssignment;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<WrongViewAssignmentImageViewViewGraphics>,
			  WrongViewAssignmentImageViewViewGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<WrongViewAssignmentImageViewViewGraphics>,
			  WrongViewAssignmentImageViewViewGraphics,
			  StorageRendererFixture<ResourceFixture<WrongViewAssignmentImageViewViewGraphics>>>);
struct WrongViewAssignmentSamplerViewGraphics : recording::GraphicsTypes {
	using SamplerView = WrongViewAssignment;
};
static_assert(renderer::RendererResourceAllocationConcept<
			  ResourceFixture<WrongViewAssignmentSamplerViewGraphics>,
			  WrongViewAssignmentSamplerViewGraphics>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  ResourceFixture<WrongViewAssignmentSamplerViewGraphics>,
			  WrongViewAssignmentSamplerViewGraphics,
			  StorageRendererFixture<ResourceFixture<WrongViewAssignmentSamplerViewGraphics>>>);

/** Missing native identity aliases reject without disturbing allocation-leaf requirements. */
struct GraphicsWithoutNativeIdentity {
	static constexpr bool supportsDirectMappedWrites = true;
	using TransferPayload = recording::GraphicsTypes::TransferPayload;
	using BufferPayload = recording::GraphicsTypes::BufferPayload;
	using ImagePayload = recording::GraphicsTypes::ImagePayload;
	using ImageViewPayload = recording::GraphicsTypes::ImageViewPayload;
	using SamplerPayload = recording::GraphicsTypes::SamplerPayload;
	using BufferView = recording::GraphicsTypes::BufferView;
	using ImageView = recording::GraphicsTypes::ImageView;
	using ImageAccessState = recording::GraphicsTypes::ImageAccessState;
	using ImageViewView = recording::GraphicsTypes::ImageViewView;
	using SamplerView = recording::GraphicsTypes::SamplerView;
	using AllocationFacts = recording::GraphicsTypes::AllocationFacts;
};
struct MissingBufferIdentityType : GraphicsWithoutNativeIdentity {
	using ImageHandle = recording::GraphicsTypes::ImageHandle;
};
struct MissingImageIdentityType : GraphicsWithoutNativeIdentity {
	using BufferHandle = recording::GraphicsTypes::BufferHandle;
};
struct MissingBufferIdentityOperations : ResourceFixture<> {
	using GraphicsTypes = MissingBufferIdentityType;
};
struct MissingImageIdentityOperations : ResourceFixture<> {
	using GraphicsTypes = MissingImageIdentityType;
};
static_assert(renderer::RendererResourceAllocationConcept<MissingBufferIdentityOperations,
														  MissingBufferIdentityType>);
static_assert(renderer::RendererResourceAllocationConcept<MissingImageIdentityOperations,
														  MissingImageIdentityType>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  MissingBufferIdentityOperations, MissingBufferIdentityType,
			  StorageRendererFixture<MissingBufferIdentityOperations>>);
static_assert(!renderer::RendererStorageBridgeConcept<
			  MissingImageIdentityOperations, MissingImageIdentityType,
			  StorageRendererFixture<MissingImageIdentityOperations>>);

} // namespace FlowUi::test::h04_storage_bridge_contract
