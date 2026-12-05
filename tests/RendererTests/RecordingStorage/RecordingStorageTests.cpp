#include "../Teardown/H04StorageBridgeContractTests.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererCompletionProof.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererStorageBridgeConcept.hpp"
#include "FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.hpp"
#include "FlowUi/Private/Contracts/storage/StorageSystemValidation.hpp"
#include "RecordingResourceOps.hpp"
#include "StorageTerminalCleanup.hpp"
#include "TestHarness.hpp"

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <new>
#include <semaphore>
#include <string_view>
#include <thread>

namespace admissionAllocationProbe {
thread_local bool enabled = false;
thread_local size_t allocations = 0;
void observe() noexcept {
	if (enabled)
		++allocations;
}
} // namespace admissionAllocationProbe
void* operator new(size_t bytes) {
	admissionAllocationProbe::observe();
	if (void* memory = std::malloc(bytes ? bytes : 1))
		return memory;
	throw std::bad_alloc{};
}
void* operator new[](size_t bytes) {
	return ::operator new(bytes);
}
void operator delete(void* memory) noexcept {
	std::free(memory);
}
void operator delete[](void* memory) noexcept {
	std::free(memory);
}
void operator delete(void* memory, size_t) noexcept {
	std::free(memory);
}
void operator delete[](void* memory, size_t) noexcept {
	std::free(memory);
}
void* operator new(size_t bytes, std::align_val_t requestedAlignment) {
	admissionAllocationProbe::observe();
	const size_t alignment = static_cast<size_t>(requestedAlignment);
	if (bytes > SIZE_MAX - alignment)
		throw std::bad_alloc{};
	const size_t rounded = ((std::max<size_t>(bytes, 1) + alignment - 1) / alignment) * alignment;
	if (void* memory = std::aligned_alloc(alignment, rounded))
		return memory;
	throw std::bad_alloc{};
}
void* operator new[](size_t bytes, std::align_val_t alignment) {
	return ::operator new(bytes, alignment);
}
void operator delete(void* memory, std::align_val_t) noexcept {
	std::free(memory);
}
void operator delete[](void* memory, std::align_val_t) noexcept {
	std::free(memory);
}
void operator delete(void* memory, size_t, std::align_val_t) noexcept {
	std::free(memory);
}
void operator delete[](void* memory, size_t, std::align_val_t) noexcept {
	std::free(memory);
}

namespace storageFatalHarness {
const char* requestedCase = nullptr;
std::atomic_bool observedFatal{false};
void observe(const FlowUi::ErrorEventView& event) noexcept {
	if (requestedCase && event.kind == FlowUi::ErrorEventKind::Fatal) {
		observedFatal.store(true, std::memory_order_release);
		std::fprintf(stderr, "H03_STORAGE_FATAL:%s\n", requestedCase);
		std::fflush(stderr);
	}
}
} // namespace storageFatalHarness

namespace FlowUi::detail {
#if FLOW_UI_DEV_MODE
void reportErrorEvent(const ErrorEventView& event, const char*, const char*, std::uint32_t,
					  std::uint32_t, std::uint64_t) noexcept {
	storageFatalHarness::observe(event);
}
#else
void reportErrorEvent(const ErrorEventView& event) noexcept {
	storageFatalHarness::observe(event);
}
#endif
} // namespace FlowUi::detail

namespace {
using namespace FlowUi;
using namespace FlowUi::detail::storage;
namespace recording = FlowUi::test::recording_resources;
namespace renderer = FlowUi::detail::renderer;

/** Explicit storage-only test interface; application selection checks its actual service. */
struct RecordingStorageRendererFixture {
	using ResourceOps = recording::ResourceOps;
	using GraphicsTypes = recording::GraphicsTypes;
	[[nodiscard]] Status initializeSharedResources() noexcept;
	void releaseSharedResources() noexcept;
};
static_assert(renderer::RendererStorageBridgeConcept<
			  recording::ResourceOps, recording::GraphicsTypes, RecordingStorageRendererFixture>);
static_assert(validateStorageSystem<FlowStorageSystem>());
static_assert(!std::is_integral_v<renderer::ActiveGraphicsTypes::BufferHandle>);
static_assert((requiredStorageCapabilities &
			   storageCapabilityMask(StorageCapability::SynchronousUploads)) == 0);
static_assert((requiredStorageCapabilities &
			   storageCapabilityMask(StorageCapability::DirectMappedWrites)) == 0);
static_assert((requiredStorageCapabilities &
			   storageCapabilityMask(StorageCapability::NativeGraphicsInterop)) == 0);
static_assert(!std::is_convertible_v<SubmissionToken, CompletionProof>);
static_assert(supportsStorageCapabilities(flowStorageSupportedCapabilities,
										  StorageCapability::DirectMappedWrites) ==
			  renderer::ActiveGraphicsTypes::supportsDirectMappedWrites);
static_assert(!supportsStorageCapabilities(flowStorageSupportedCapabilities,
										   StorageCapability::NativeGraphicsInterop));
static_assert(!std::is_convertible_v<renderer::ActiveGraphicsTypes::ImageViewView, uintptr_t>);

[[nodiscard]] StorageConfig configuration() noexcept {
	StorageConfig config{};
	config.initialPersistentCpuBytes = 2048;
	config.initialStringBytes = 256;
	config.initialDecodeScratchBytes = 128;
	config.initialUploadStagingBytes = 256;
	config.transientBytesPerFramePerWindow = 256;
	config.transientBytesPerWorker = 128;
	config.initialInstanceBytesPerFrame = 256;
	config.cpuSoftBudgetBytes = 1024 * 1024;
	config.gpuSoftBudgetBytes = 1024 * 1024;
	return config;
}

[[nodiscard]] renderer::TransferExecutionResult
executeTransfer(void* context, recording::TransferPayload& transfer,
				SubmissionToken token) noexcept {
	if (!token || token.domainEpoch != 1 || token.completionLane != 0)
		return {
			makeError(ErrorCode::StorageFrameProtocolViolation, ErrorSite::ResourceFlushUploads),
			renderer::TransferExecutionState::RejectedNoWork};
	const auto status = static_cast<recording::ResourceOps*>(context)->executeTransfer(transfer);
	return status
			   ? renderer::TransferExecutionResult{{}, renderer::TransferExecutionState::Completed}
			   : renderer::TransferExecutionResult{
					 status.error(), renderer::TransferExecutionState::RejectedNoWork};
}

/** Explicit selected-authority pump used only by fixture callers requiring completed upload bytes.
 */
void completeQueuedUploads(FlowStorageSystem& storage, recording::ResourceOps& operations) {
	while (storage.queuedUploadCount() != 0) {
		auto prepared = FlowUi::test::requireValue(storage.prepareUpload());
		FLOWUI_CHECK(prepared.has_value());
		const auto receipt = prepared->submission();
		FLOWUI_CHECK(operations.executeTransfer(*prepared->payload()));
		FLOWUI_CHECK(storage.commitUpload(std::move(*prepared), receipt));
		storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
	}
}

void testRealStorageOnNonintegerNativeFamily() {
	recording::ResourceOps operations;
	recording::ResourceOps foreignOperations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	FLOWUI_CHECK(storage.usesResourceOps(operations));
	FLOWUI_CHECK(!storage.usesResourceOps(foreignOperations));
	storage.setTransferExecutor({&operations, executeTransfer});
	storage.initialize(configuration());
	storage.registerWindow(1, {.framesInFlight = 2,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 256,
							   .transientBytesPerWorker = 128});
	const auto buffer =
		storage.createBuffer({.size = 64,
							  .usage = BufferUsage::Storage | BufferUsage::TransferDestination,
							  .memory = MemoryPreference::HostVisible,
							  .access = AccessMode::CpuWrite,
							  .persistentlyMapped = true});
	const std::array bytes{std::byte{10}, std::byte{20}, std::byte{30}, std::byte{40}};
	const auto source = storage.createBlob(bytes, 0);
	const auto upload = storage.enqueueUpload({.byteCount = bytes.size(),
											   .destinationBufferOffset = 5,
											   .source = source,
											   .destinationBuffer = buffer,
											   .destination = UploadDestination::Buffer,
											   .releaseSourceWhenComplete = true});
	storage.flushUploads();
	FLOWUI_CHECK(storage.uploadState(upload) == ResourceState::Ready);
	FLOWUI_CHECK(storage.completedSerial() == 1);
	storage.collect();
	FLOWUI_CHECK(storage.readBlob(source).empty());
	const auto native = storage.nativeBuffer(buffer).nativeBuffer;
	FLOWUI_CHECK(native && native.bytes[5] == bytes[0] && native.bytes[8] == bytes[3]);
	const auto frame = storage.beginFrame(1, {.frameNumber = 1});
	const auto write = storage.beginBufferWrite(frame, buffer, 12, bytes.size(),
												BufferWriteMode::HostScratchThenCopy);
	std::copy(bytes.begin(), bytes.end(), write.data);
	storage.commitBufferWrite(frame, write, bytes.size());
	completeQueuedUploads(storage, operations);
	FLOWUI_CHECK(native.bytes[12] == bytes[0] && native.bytes[15] == bytes[3]);
	storage.trackUse(frame, buffer);
	const auto lease = storage.sealFrame(frame);
	auto reservation = FlowUi::test::requireValue(storage.reserveSubmission(lease));
	const auto receipt = reservation.submission();
	FLOWUI_CHECK(receipt.serial == storage.completedSerial() + 1);
	FLOWUI_CHECK(storage.commitSubmission(std::move(reservation), receipt));
	storage.releaseBuffer(buffer);
	storage.collect();
	FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Buffer)] == 1);
	storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(receipt));
	storage.collect();
	FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Buffer)] == 0);
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
}

void testUnmappedCpuWriteUsesAccountedTransfer() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.setTransferExecutor({&operations, executeTransfer});
	storage.initialize(configuration());
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 256,
							   .transientBytesPerWorker = 128});
	const auto buffer = storage.createBuffer({.size = 32,
											  .usage = BufferUsage::Storage,
											  .memory = MemoryPreference::DeviceLocal,
											  .access = AccessMode::CpuWrite});
	const auto frame = storage.beginFrame(1, {.frameNumber = 1});
	FLOWUI_CHECK_THROWS(
		storage.beginBufferWrite(frame, buffer, 0, 4, BufferWriteMode::DirectMapped));
	const std::array bytes{std::byte{11}, std::byte{22}, std::byte{33}, std::byte{44}};
	storage.writeBuffer(frame, buffer, 3, bytes);
	FLOWUI_CHECK(storage.completedSerial() == 0 && storage.queuedUploadCount() == 1);
	completeQueuedUploads(storage, operations);
	FLOWUI_CHECK(storage.completedSerial() == 1);
	const auto native = storage.nativeBuffer(buffer).nativeBuffer;
	FLOWUI_CHECK(native.bytes[3] == bytes[0] && native.bytes[6] == bytes[3]);
	const auto lease = storage.sealFrame(frame);
	auto reservation = FlowUi::test::requireValue(storage.reserveSubmission(lease));
	const auto receipt = reservation.submission();
	FLOWUI_CHECK(receipt.serial == storage.completedSerial() + 1);
	FLOWUI_CHECK(storage.commitSubmission(std::move(reservation), receipt));
	storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(receipt));
	storage.releaseBuffer(buffer);
	storage.collect();
}

void testAsynchronousUploadAuthorityAndRetention() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	const auto destination =
		storage.createBuffer({.size = 32, .usage = BufferUsage::TransferDestination});
	const auto native = storage.nativeBuffer(destination).nativeBuffer;
	const std::array bytes{std::byte{14}, std::byte{28}, std::byte{42}};
	const auto source = storage.createBlob(bytes, 0);
	const auto ticket = storage.enqueueUpload({.byteCount = bytes.size(),
											   .destinationBufferOffset = 2,
											   .source = source,
											   .destinationBuffer = destination,
											   .destination = UploadDestination::Buffer,
											   .releaseSourceWhenComplete = true});
	storage.releaseBuffer(destination);
	auto preparation = FlowUi::test::requireValue(storage.prepareUpload());
	FLOWUI_CHECK(preparation && preparation->payload() && native.bytes[2] == std::byte{});
	const auto receipt = preparation->submission();
	FLOWUI_CHECK(receipt.window == InvalidWindowId && receipt.frameSlot == InvalidFrameSlot &&
				 receipt.scope == FrameScope::TransferJob);
	FLOWUI_CHECK_THROWS(
		storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt)));
	FLOWUI_CHECK(operations.executeTransfer(*preparation->payload()));
	FLOWUI_CHECK(storage.commitUpload(std::move(*preparation), receipt));
	FLOWUI_CHECK(storage.uploadState(ticket) == ResourceState::Uploading &&
				 storage.completedSerial() == 0);
	storage.collect();
	FLOWUI_CHECK(storage.readBlob(source).size() == bytes.size());
	FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Buffer)] >= 1);
	auto wrongEpoch = receipt;
	++wrongEpoch.domainEpoch;
	FLOWUI_CHECK_THROWS(
		storage.noteCompleted(renderer::CompletionProofAuthority::observe(wrongEpoch)));
	storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
	FLOWUI_CHECK(storage.uploadState(ticket) == ResourceState::Ready &&
				 !storage.hasPendingUploads());
	FLOWUI_CHECK_THROWS(
		storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt)));
	storage.collect();
	FLOWUI_CHECK(storage.readBlob(source).empty());
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, destination.index,
										 destination.generation));
	const auto anotherDestination =
		storage.createBuffer({.size = 32, .usage = BufferUsage::TransferDestination});
	const auto abortSource = storage.createBlob(bytes, 0);
	const auto abortedTicket = storage.enqueueUpload({.byteCount = bytes.size(),
													  .source = abortSource,
													  .destinationBuffer = anotherDestination,
													  .destination = UploadDestination::Buffer,
													  .releaseSourceWhenComplete = true});
	SubmissionToken noWork{};
	{
		auto abandoned = FlowUi::test::requireValue(storage.prepareUpload());
		noWork = abandoned->submission();
		// Dropping the affine preparation proves no native acceptance and resolves the admission
		// hole.
	}
	FLOWUI_CHECK(storage.uploadState(abortedTicket) == ResourceState::Failed &&
				 !storage.hasPendingUploads());
	FLOWUI_CHECK(storage.completedSerial() == noWork.serial);
	FLOWUI_CHECK_THROWS(storage.noteCompleted(renderer::CompletionProofAuthority::observe(noWork)));
	storage.collect();
	FLOWUI_CHECK(storage.readBlob(abortSource).empty());
	storage.releaseBuffer(anotherDestination);
	FLOWUI_CHECK(operations.shutdownStorage(storage));
	for (const auto live : operations.counters().live)
		FLOWUI_CHECK(live == 0);
}

void testUploadPreparationOrderingAndProofs() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 8192,
							   .transientBytesPerWorker = 128});
	const auto image =
		storage.createImage({.width = 1,
							 .height = 1,
							 .format = PixelFormat::R8Unorm,
							 .usage = ImageUsage::Sampled | ImageUsage::TransferDestination});
	const auto view = storage.createImageView(image, {});
	const auto sampler = storage.acquireSampler({});
	const auto texture = storage.createAnonymousTexture({.imageView = view, .sampler = sampler});
	const std::array bytes{std::byte{17}};
	const auto enqueue = [&] {
		const auto source = storage.createBlob(bytes, 0);
		return storage.enqueueUpload({.byteCount = bytes.size(),
									  .imageRegion = {.width = 1, .height = 1},
									  .source = source,
									  .destinationImage = image,
									  .releaseSourceWhenComplete = true});
	};
	const auto firstTicket = enqueue();
	const auto secondTicket = enqueue();
	const auto frame = storage.beginJob(1, {.frameNumber = 1});
	storage.trackUse(frame, image);
	FLOWUI_CHECK_THROWS(storage.sealJob(frame));
	auto first = FlowUi::test::requireValue(storage.prepareUpload());
	FLOWUI_CHECK(!storage.prepareUpload());
	FLOWUI_CHECK(storage.queuedUploadCount() == 1 &&
				 storage.uploadState(secondTicket) == ResourceState::Queued);
	const auto firstReceipt = first->submission();
	FLOWUI_CHECK(operations.executeTransfer(*first->payload()));
	FLOWUI_CHECK(storage.commitUpload(std::move(*first), firstReceipt));
	FLOWUI_CHECK_THROWS(storage.sealJob(frame));
	auto second = FlowUi::test::requireValue(storage.prepareUpload());
	const auto secondReceipt = second->submission();
	FLOWUI_CHECK(operations.executeTransfer(*second->payload()));
	FLOWUI_CHECK(storage.commitUpload(std::move(*second), secondReceipt));
	const auto lease = storage.sealJob(frame);
	FLOWUI_CHECK(lease.valid());
	storage.noteCompleted(renderer::CompletionProofAuthority::observe(secondReceipt));
	FLOWUI_CHECK(storage.textureMetadata(texture).state != ResourceState::Ready);
	FLOWUI_CHECK(storage.uploadState(firstTicket) == ResourceState::Uploading &&
				 storage.completedSerial() == 0);
	storage.noteCompleted(renderer::CompletionProofAuthority::observe(firstReceipt));
	FLOWUI_CHECK(storage.textureMetadata(texture).state == ResourceState::Ready);
	FLOWUI_CHECK(storage.completedSerial() == secondReceipt.serial);
	storage.cancelFrame(frame);
	storage.releaseAnonymousTexture(texture);
	storage.releaseImageView(view);
	storage.releaseImage(image);
	storage.releaseSampler(sampler);
}

void testUploadFailureAndUncertainReceipt() {
	for (const bool corruptReceipt : {false, true}) {
		recording::ResourceOps operations;
		FlowStorageSystem storage(operations);
		FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
		storage.initialize(configuration());
		const auto buffer =
			storage.createBuffer({.size = 32, .usage = BufferUsage::TransferDestination});
		const std::array bytes{std::byte{5}, std::byte{6}};
		const auto source = storage.createBlob(bytes, 0);
		const auto ticket = storage.enqueueUpload({.byteCount = bytes.size(),
												   .source = source,
												   .destinationBuffer = buffer,
												   .destination = UploadDestination::Buffer,
												   .releaseSourceWhenComplete = true});
		auto prepared = FlowUi::test::requireValue(storage.prepareUpload());
		const auto receipt = prepared->submission();
		FLOWUI_CHECK(operations.executeTransfer(*prepared->payload()));
		if (corruptReceipt) {
			auto malformed = receipt;
			++malformed.completionLane;
			FLOWUI_CHECK(!storage.commitUpload(std::move(*prepared), malformed));
		} else
			storage.quarantineUpload(std::move(*prepared));
		storage.releaseBuffer(buffer);
		storage.collect();
		FLOWUI_CHECK(storage.hasPendingUploads() && storage.completedSerial() == 0);
		FLOWUI_CHECK(storage.uploadState(ticket) == ResourceState::Uploading);
		FLOWUI_CHECK(storage.readBlob(source).size() == bytes.size());
		FLOWUI_CHECK_THROWS(
			storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt)));
		FLOWUI_CHECK(operations.shutdownStorage(storage));
		for (const auto live : operations.counters().live)
			FLOWUI_CHECK(live == 0);
	}
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	const auto buffer =
		storage.createBuffer({.size = 32, .usage = BufferUsage::TransferDestination});
	const std::array bytes{std::byte{1}};
	const auto source = storage.createBlob(bytes, 0);
	const auto ticket = storage.enqueueUpload({.byteCount = bytes.size(),
											   .source = source,
											   .destinationBuffer = buffer,
											   .destination = UploadDestination::Buffer,
											   .releaseSourceWhenComplete = true});
	operations.setFailureCountdown(1);
	FLOWUI_CHECK(!storage.prepareUpload());
	FLOWUI_CHECK(storage.uploadState(ticket) == ResourceState::Failed &&
				 !storage.hasPendingUploads());
	storage.collect();
	FLOWUI_CHECK(storage.readBlob(source).empty());
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 8192,
							   .transientBytesPerWorker = 128});
	const auto frame = storage.beginJob(1, {.frameNumber = 1});
	storage.trackUse(frame, buffer);
	FLOWUI_CHECK_THROWS(storage.sealJob(frame));
	storage.cancelFrame(frame);
	storage.releaseBuffer(buffer);
}

void testTextureBindingsAndImageRegionTransfer() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.setTransferExecutor({&operations, executeTransfer});
	storage.initialize(configuration());
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 2048,
							   .transientBytesPerWorker = 128});
	const auto image = storage.createImage({.width = 4,
											.height = 4,
											.layers = 2,
											.format = PixelFormat::R8Unorm,
											.type = ImageType::Image2DArray});
	const std::array bytes{std::byte{7}, std::byte{8}, std::byte{9}, std::byte{10}};
	const auto blob = storage.createBlob(bytes, 0);
	const auto upload = storage.enqueueUpload(
		{.byteCount = bytes.size(),
		 .imageRegion = {.x = 1, .y = 1, .width = 2, .height = 2, .baseArrayLayer = 1},
		 .source = blob,
		 .destinationImage = image,
		 .releaseSourceWhenComplete = true});
	storage.flushUploads();
	FLOWUI_CHECK(storage.uploadState(upload) == ResourceState::Ready);
	const auto native = storage.nativeImage(image).nativeImage;
	FLOWUI_CHECK(native.bytes[21] == bytes[0] && native.bytes[22] == bytes[1]);
	FLOWUI_CHECK(native.bytes[25] == bytes[2] && native.bytes[26] == bytes[3]);
	const auto imageView =
		storage.createImageView(image, {.type = ImageType::Image2DArray, .baseArrayLayer = 1});
	const auto sampler = storage.acquireSampler({});
	const auto texture =
		storage.createAnonymousTexture({.imageView = imageView, .sampler = sampler});
	storage.setFallbackTexture(texture);
	const auto frame = storage.beginFrame(1, {.frameNumber = 1});
	const std::array textures{texture};
	const auto bindings = storage.prepareTextureBindings(frame, textures);
	FLOWUI_CHECK(!bindings.dirtyBindings.empty());
	FLOWUI_CHECK(bindings.dirtyBindings.back().nativeImageView.resource != nullptr);
	const std::vector<DescriptorWriteRecord> previousPlan(bindings.dirtyBindings.begin(),
														  bindings.dirtyBindings.end());
	const auto nextPlan = storage.prepareTextureBindings(frame, textures);
	FLOWUI_CHECK(nextPlan.planId != bindings.planId);
	FLOWUI_CHECK_THROWS(storage.acknowledgeTextureBindings(frame, previousPlan));
	auto foreignDomain = std::vector<DescriptorWriteRecord>(nextPlan.dirtyBindings.begin(),
															nextPlan.dirtyBindings.end());
	++foreignDomain.front().domainIdentity;
	FLOWUI_CHECK_THROWS(storage.acknowledgeTextureBindings(frame, foreignDomain));
	auto wrongState = std::vector<DescriptorWriteRecord>(nextPlan.dirtyBindings.begin(),
														 nextPlan.dirtyBindings.end());
	wrongState.front().state = ResourceState::Failed;
	FLOWUI_CHECK_THROWS(storage.acknowledgeTextureBindings(frame, wrongState));
	storage.acknowledgeTextureBindings(frame, nextPlan.dirtyBindings);
	FLOWUI_CHECK(storage.prepareTextureBindings(frame, textures).dirtyBindings.empty());
	storage.cancelFrame(frame);
	storage.releaseAnonymousTexture(texture);
	storage.releaseImageView(imageView);
	storage.releaseSampler(sampler);
	storage.releaseImage(image);
	FLOWUI_CHECK(operations.shutdownStorage(storage));
	for (const auto live : operations.counters().live)
		FLOWUI_CHECK(live == 0);
}

void testTransferStagingBudgetAndObservation() {
	recording::ResourceOps operations;
	const std::array<std::byte, 32> bytes{};
	{
		FlowStorageSystem storage(operations);
		FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
		auto config = configuration();
		config.gpuSoftBudgetBytes = 80;
		storage.initialize(config);
		uint32_t executionCalls = 0;
		storage.setTransferExecutor(
			{&executionCalls,
			 +[](void* context, recording::TransferPayload&, SubmissionToken) noexcept {
				 ++*static_cast<uint32_t*>(context);
				 return renderer::TransferExecutionResult{
					 {}, renderer::TransferExecutionState::Completed};
			 }});
		const auto destination =
			storage.createBuffer({.size = 64, .usage = BufferUsage::TransferDestination});
		const auto source = storage.createBlob(bytes, 0);
		const auto ticket = storage.enqueueUpload({.byteCount = bytes.size(),
												   .source = source,
												   .destinationBuffer = destination,
												   .destination = UploadDestination::Buffer});
		FLOWUI_CHECK_THROWS(storage.flushUploads());
		FLOWUI_CHECK(executionCalls == 0 && storage.completedSerial() == 0);
		FLOWUI_CHECK(storage.uploadState(ticket) == ResourceState::Failed);
	}
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	auto config = configuration();
	config.gpuSoftBudgetBytes = 128;
	storage.initialize(config);
	struct Observation {
		FlowStorageSystem* storage;
		recording::ResourceOps* operations;
		uint64_t liveBytes = 0;
	};
	Observation observation{&storage, &operations};
	storage.setTransferExecutor(
		{&observation,
		 +[](void* context, recording::TransferPayload& transfer, SubmissionToken) noexcept {
			 auto& observed = *static_cast<Observation*>(context);
			 observed.liveBytes = observed.storage->stats().gpuLiveBytes;
			 const auto status = observed.operations->executeTransfer(transfer);
			 return status ? renderer::TransferExecutionResult{{},
															   renderer::TransferExecutionState::
																   Completed}
						   : renderer::TransferExecutionResult{
								 status.error(), renderer::TransferExecutionState::RejectedNoWork};
		 }});
	const auto destination =
		storage.createBuffer({.size = 64, .usage = BufferUsage::TransferDestination});
	const auto source = storage.createBlob(bytes, 0);
	const auto ticket = storage.enqueueUpload({.byteCount = bytes.size(),
											   .source = source,
											   .destinationBuffer = destination,
											   .destination = UploadDestination::Buffer,
											   .releaseSourceWhenComplete = true});
	storage.flushUploads();
	FLOWUI_CHECK(storage.uploadState(ticket) == ResourceState::Ready);
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(observation.liveBytes == 96 && storage.stats().gpuLiveBytes == 64);
	FLOWUI_CHECK(storage.stats().gpuPeakBytes >= 96);
#endif
	FLOWUI_CHECK(storage.resourceStats(ResourceKind::RendererTransfer).live == 0);
}

void testIndependentEncoderBindingSinks() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 8192,
							   .transientBytesPerWorker = 128});
	struct BindingOwner {
		std::unique_ptr<int> identity;
	};
	const auto makeBundle = [&](bool primary) {
		BindingOwner candidate{std::make_unique<int>(primary ? 1 : 2)};
		const auto group =
			FlowUi::test::requireValue(storage.adoptNativeGroup(std::move(candidate), {}, 1));
		const auto endpoint = storage.createRendererBinding({.window = 1,
															 .owner = useOf(group),
															 .framesInFlight = 1,
															 .bindingCapacity = 8,
															 .activateForWindow = primary});
		storage.releaseNativeGroup(group);
		return std::pair{endpoint, group};
	};
	const auto [primary, primaryGroup] = makeBundle(true);
	const auto* primaryIdentity = storage.nativeGroup(primaryGroup)->identity.get();
	const auto [secondary, secondaryGroup] = makeBundle(false);
	FLOWUI_CHECK(storage.nativeGroup(primaryGroup)->identity.get() == primaryIdentity);
	const auto image = storage.createImage({.width = 2, .height = 2, .usage = ImageUsage::Sampled});
	const auto view = storage.createImageView(image, {});
	const auto sampler = storage.acquireSampler({});
	const auto texture = storage.createAnonymousTexture({.imageView = view, .sampler = sampler});
	storage.setFallbackTexture(texture);
	const auto frame = storage.beginFrame(1, {.frameNumber = 1});
	const std::array requested{texture};
	const auto mainPlan = storage.prepareTextureBindings(frame, requested);
	const auto alternatePlan = storage.prepareTextureBindings(frame, requested, secondary);
	FLOWUI_CHECK(mainPlan.targetBundle == primary && alternatePlan.targetBundle == secondary);
	FLOWUI_CHECK(mainPlan.planId != alternatePlan.planId);
	FLOWUI_CHECK(!mainPlan.dirtyBindings.empty() && !alternatePlan.dirtyBindings.empty());
	FLOWUI_CHECK_THROWS(
		storage.acknowledgeTextureBindings(frame, mainPlan.dirtyBindings, secondary));
	storage.acknowledgeTextureBindings(frame, alternatePlan.dirtyBindings, secondary);
	storage.acknowledgeTextureBindings(frame, mainPlan.dirtyBindings);
	FLOWUI_CHECK(storage.prepareTextureBindings(frame, requested).dirtyBindings.empty());
	FLOWUI_CHECK(storage.prepareTextureBindings(frame, requested, secondary).dirtyBindings.empty());
	storage.cancelFrame(frame);
	storage.releaseRendererBinding(secondary);
	storage.collect();
	FLOWUI_CHECK(storage.nativeGroup(primaryGroup)->identity.get() == primaryIdentity);
	storage.releaseRendererBinding(primary);
	FLOWUI_CHECK(operations.shutdownStorage(storage));
	for (const auto live : operations.counters().live)
		FLOWUI_CHECK(live == 0);
}

struct CustomNativeGroup {
	std::unique_ptr<int> privateNativeValue;
};

struct DomainOwnedNativeGroup {
	std::unique_ptr<int> privateNativeValue;
	uint64_t ownerDomain = 0;
	uint64_t ownerEpoch = 0;
	[[nodiscard]] uint64_t graphicsDomainIdentity() const noexcept { return ownerDomain; }
	[[nodiscard]] uint64_t graphicsDeviceEpoch() const noexcept { return ownerEpoch; }
};

void testNativeGroupHandleProvenance() {
	recording::ResourceOps operations;
	recording::ResourceOps foreignOperations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	FlowStorageSystem sameDeviceStorage(operations);
	FlowUi::test::ScopedStorageCleanup sameDeviceStorageCleanup(sameDeviceStorage, operations);
	FlowStorageSystem foreignStorage(foreignOperations);
	FlowUi::test::ScopedStorageCleanup foreignStorageCleanup(foreignStorage, foreignOperations);
	storage.initialize(configuration());
	sameDeviceStorage.initialize(configuration());
	foreignStorage.initialize(configuration());
	const auto first = FlowUi::test::requireValue(
		storage.adoptNativeGroup(CustomNativeGroup{std::make_unique<int>(1)}));
	const auto second = FlowUi::test::requireValue(
		sameDeviceStorage.adoptNativeGroup(CustomNativeGroup{std::make_unique<int>(2)}));
	const auto third = FlowUi::test::requireValue(
		foreignStorage.adoptNativeGroup(CustomNativeGroup{std::make_unique<int>(3)}));
	FLOWUI_CHECK(first.registration == second.registration &&
				 second.registration == third.registration);
	FLOWUI_CHECK(!storage.nativeGroup(second) && !storage.nativeGroup(third));
	FLOWUI_CHECK(!storage.acquireNativeGroup(second) && !storage.acquireNativeGroup(third));
	storage.releaseNativeGroup(second);
	storage.releaseNativeGroup(third);
	FLOWUI_CHECK(*storage.nativeGroup(first)->privateNativeValue == 1);
	const NativeObjectGroupHandle<DomainOwnedNativeGroup> wrongType{
		first.registration, first.storageDomainIdentity, first.graphicsDomainIdentity,
		first.deviceEpoch};
	storage.releaseNativeGroup(wrongType);
	FLOWUI_CHECK(storage.nativeGroup(first) != nullptr);
	CustomNativeGroup candidate{std::make_unique<int>(4)};
	const std::array wrongDependency{useOf(second)};
	FLOWUI_CHECK(!storage.adoptNativeGroup(std::move(candidate), wrongDependency));
	FLOWUI_CHECK(candidate.privateNativeValue != nullptr);
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 8192,
							   .transientBytesPerWorker = 128});
	FLOWUI_CHECK_THROWS(storage.createRendererBinding(
		{.window = 1, .owner = useOf(second), .framesInFlight = 1, .bindingCapacity = 8}));
	const auto frame = storage.beginFrame(1, {.frameNumber = 1});
	FLOWUI_CHECK_THROWS(storage.trackUses(frame, wrongDependency));
	auto wrongEpoch = first;
	++wrongEpoch.deviceEpoch;
	FLOWUI_CHECK(!storage.nativeGroup(wrongEpoch) && !storage.acquireNativeGroup(wrongEpoch));
	storage.releaseNativeGroup(wrongEpoch);
	storage.trackUses(frame, std::array{useOf(first)});
	storage.cancelFrame(frame);
	storage.releaseNativeGroup(first);
	sameDeviceStorage.releaseNativeGroup(second);
	foreignStorage.releaseNativeGroup(third);
}

void testIndependentOffscreenAccountingScopes() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 8192,
							   .transientBytesPerWorker = 128});
	const auto ordinary = storage.beginFrame(1, {.frameNumber = 11});
	const auto job = storage.beginJob(1, {.frameNumber = 21});
	FLOWUI_CHECK(ordinary.scope == FrameScope::WindowFrame &&
				 job.scope == FrameScope::OffscreenJob);
	FLOWUI_CHECK(ordinary.window == job.window && ordinary.frameSlot == job.frameSlot &&
				 ordinary.epoch != job.epoch);
	const auto windowArena =
		storage.frameArena(ordinary, MemoryClass::FrameTransient).allocate(64, 8);
	const auto jobArena = storage.frameArena(job, MemoryClass::FrameTransient).allocate(64, 8);
	FLOWUI_CHECK(windowArena && jobArena && windowArena != jobArena);
	FLOWUI_CHECK_THROWS(storage.sealFrame(job));
	FLOWUI_CHECK_THROWS(storage.sealJob(ordinary));
	FLOWUI_CHECK_THROWS(storage.beginJob(1, {.frameNumber = 22}));
	const auto ordinaryLease = storage.sealFrame(ordinary);
	const auto jobLease = storage.sealJob(job);
	FLOWUI_CHECK(ordinaryLease.valid() && jobLease.valid() &&
				 ordinaryLease.leaseId != jobLease.leaseId);
	const auto jobReceipt = storage.noteSubmission(jobLease);
	FLOWUI_CHECK(jobReceipt.scope == FrameScope::OffscreenJob && ordinaryLease.valid());
	auto alteredScope = jobReceipt;
	alteredScope.scope = FrameScope::WindowFrame;
	FLOWUI_CHECK_THROWS(
		storage.noteCompleted(renderer::CompletionProofAuthority::observe(alteredScope)));
	storage.noteCompleted(renderer::CompletionProofAuthority::observe(jobReceipt));
	FLOWUI_CHECK(ordinaryLease.valid());
	const auto nextJob = storage.beginJob(1, {.frameNumber = 22});
	storage.cancelFrame(nextJob);
	const auto ordinaryReceipt = storage.noteSubmission(ordinaryLease);
	FLOWUI_CHECK(ordinaryReceipt.scope == FrameScope::WindowFrame);
	storage.noteCompleted(renderer::CompletionProofAuthority::observe(ordinaryReceipt));
	FLOWUI_CHECK(storage.completedSerial() == ordinaryReceipt.serial);
	const auto nextOrdinary = storage.beginFrame(1, {.frameNumber = 12});
	storage.cancelFrame(nextOrdinary);
	FLOWUI_CHECK(operations.shutdownStorage(storage));
}

void testIndependentResourceJobAndReadbackExclusion() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 8192,
							   .transientBytesPerWorker = 128});
	const auto image = storage.createImage(
		{.width = 2,
		 .height = 2,
		 .format = PixelFormat::R8Unorm,
		 .usage = ImageUsage::Sampled | ImageUsage::ColorAttachment | ImageUsage::TransferSource,
		 .sharing = ResourceSharing::WindowLocal,
		 .window = 1});
	const auto view = storage.createImageView(image, {});
	const auto sampler = storage.acquireSampler({});
	const auto texture = storage.createAnonymousTexture({.imageView = view, .sampler = sampler});
	const auto firstPin = FlowUi::test::requireValue(storage.pinTextureForReadback(texture));
	const auto secondPin = FlowUi::test::requireValue(storage.pinTextureForReadback(texture));
	FLOWUI_CHECK(storage.imageReadbackPinned(image));
	storage.releaseReadbackPin(firstPin);
	storage.releaseReadbackPin(firstPin);
	FLOWUI_CHECK(storage.imageReadbackPinned(image));
	const auto frame = storage.beginJob(1, {.frameNumber = 1});
	storage.trackUse(frame, image);
	FLOWUI_CHECK_THROWS(storage.sealJob(frame));
	storage.cancelFrame(frame);
	CustomNativeGroup candidate{std::make_unique<int>(77)};
	const auto group = FlowUi::test::requireValue(
		storage.adoptNativeGroup(std::move(candidate), std::array{useOf(secondPin)}, 1));
	const auto window = FlowUi::test::requireValue(storage.nativeGroupWindow(useOf(group)));
	FLOWUI_CHECK(window == 1);
	auto reserved =
		FlowUi::test::requireValue(storage.reserveJob(std::array{useOf(group), useOf(group)}, 1));
	const auto receipt = reserved.submission();
	FLOWUI_CHECK(receipt.window == InvalidWindowId && receipt.frameSlot == InvalidFrameSlot &&
				 receipt.scope == FrameScope::IndependentJob);
	storage.releaseReadbackPin(secondPin);
	FLOWUI_CHECK(!storage.imageReadbackPinned(image));
	FLOWUI_CHECK(storage.commitJob(std::move(reserved), receipt));
	storage.releaseNativeGroup(group);
	storage.releaseAnonymousTexture(texture);
	storage.releaseImageView(view);
	storage.releaseSampler(sampler);
	storage.releaseImage(image);
	storage.unregisterWindow(1, 0);
	storage.collect();
	FLOWUI_CHECK(storage.nativeGroupRegistrationAlive(useOf(group)));
	FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Image)] == 1);
	storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
	storage.collect();
	FLOWUI_CHECK(!storage.nativeGroupRegistrationAlive(useOf(group)));
	FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Image)] == 0);
	const auto anotherGroup = FlowUi::test::requireValue(
		storage.adoptNativeGroup(CustomNativeGroup{std::make_unique<int>(99)}));
	SubmissionToken noWork{};
	{
		auto abandoned =
			FlowUi::test::requireValue(storage.reserveJob(std::array{useOf(anotherGroup)}));
		noWork = abandoned.submission();
	}
	FLOWUI_CHECK(storage.completedSerial() == noWork.serial);
	FLOWUI_CHECK_THROWS(storage.noteCompleted(renderer::CompletionProofAuthority::observe(noWork)));
	storage.releaseNativeGroup(anotherGroup);
	storage.collect();
}

void testSnapshotTextureFreezesExactBacking() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 8192,
							   .transientBytesPerWorker = 128});
	const auto oldImage = storage.createImage({.width = 2,
											   .height = 3,
											   .layers = 2,
											   .format = PixelFormat::Rgba8Srgb,
											   .type = ImageType::Image2DArray,
											   .usage = ImageUsage::Sampled});
	const auto oldView =
		storage.createImageView(oldImage, {.type = ImageType::Image2DArray, .arrayLayerCount = 2});
	const auto oldSampler = storage.acquireSampler({});
	const ResourceKey key{.domain = ResourceDomain::Internal,
						  .name = storage.intern("snapshot-source")};
	const auto source = storage.publishTexture(
		key, {.imageView = oldView, .sampler = oldSampler, .sourceWidth = 2, .sourceHeight = 3});
	const auto frozen = FlowUi::test::requireValue(storage.snapshotTexture(source));
	const auto originalNativeView = storage.nativeImageView(oldView).nativeImageView;
	const auto replacementImage =
		storage.createImage({.width = 5, .height = 7, .usage = ImageUsage::Sampled});
	const auto replacementView = storage.createImageView(replacementImage, {});
	const auto replacement = storage.replaceTexture(
		key,
		{.imageView = replacementView, .sampler = oldSampler, .sourceWidth = 5, .sourceHeight = 7});
	FLOWUI_CHECK(replacement == source);
	FLOWUI_CHECK(storage.removeTexture(key));
	storage.releaseImageView(oldView);
	storage.releaseImage(oldImage);
	storage.releaseSampler(oldSampler);
	storage.releaseImageView(replacementView);
	storage.releaseImage(replacementImage);
	storage.collect();
	FLOWUI_CHECK(storage.nativeImageView(oldView).nativeImageView == originalNativeView);
	const auto metadata = storage.textureMetadata(frozen);
	FLOWUI_CHECK(metadata.sourceWidth == 2 && metadata.sourceHeight == 3 &&
				 metadata.viewType == ImageType::Image2DArray);
	FLOWUI_CHECK(metadata.arrayLayerCount == 2 && metadata.format == PixelFormat::Rgba8Srgb);
	storage.setFallbackTexture(frozen);
	const auto frame = storage.beginFrame(1, {.frameNumber = 1});
	const auto binding = storage.resolveTexture(frame, frozen);
	FLOWUI_CHECK(binding.nativeImageView == originalNativeView &&
				 binding.format == PixelFormat::Rgba8Srgb);
	storage.cancelFrame(frame);
	storage.releaseAnonymousTexture(frozen);
	FLOWUI_CHECK(operations.shutdownStorage(storage));
	for (const auto live : operations.counters().live)
		FLOWUI_CHECK(live == 0);
}

void testNativeGroupDomainValidation() {
	recording::ResourceOps operations;
	recording::ResourceOps foreignOperations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	DomainOwnedNativeGroup candidate{std::make_unique<int>(42), foreignOperations.domainIdentity(),
									 1};
	FLOWUI_CHECK(!storage.adoptNativeGroup(std::move(candidate)));
	FLOWUI_CHECK(candidate.privateNativeValue != nullptr);
	candidate.ownerDomain = operations.domainIdentity();
	candidate.ownerEpoch = operations.deviceEpoch() + 1;
	FLOWUI_CHECK(!storage.adoptNativeGroup(std::move(candidate)));
	FLOWUI_CHECK(candidate.privateNativeValue != nullptr);
	candidate.ownerEpoch = operations.deviceEpoch();
	const auto adopted = FlowUi::test::requireValue(storage.adoptNativeGroup(std::move(candidate)));
	FLOWUI_CHECK(candidate.privateNativeValue == nullptr);
	FLOWUI_CHECK(storage.nativeGroup(adopted)->graphicsDomainIdentity() ==
				 operations.domainIdentity());
	storage.releaseNativeGroup(adopted);
	storage.collect();
}

struct CostedNativeGroup {
	std::unique_ptr<int> privateNativeValue;
	uint64_t nativeBytes = 64;
	[[nodiscard]] NativeGroupAllocationFacts nativeAllocationFacts() const noexcept {
		return {nativeBytes, NativeCostAccuracy::Known};
	}
};

void testNativeGroupBudgetAndUnknownCosts() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	auto config = configuration();
	config.gpuSoftBudgetBytes = 64;
	storage.initialize(config);
	CostedNativeGroup candidate{std::make_unique<int>(42), 65};
	FLOWUI_CHECK(!storage.adoptNativeGroup(std::move(candidate)));
	FLOWUI_CHECK(candidate.privateNativeValue != nullptr);
	candidate.nativeBytes = 64;
	const auto group = FlowUi::test::requireValue(storage.adoptNativeGroup(std::move(candidate)));
	FLOWUI_CHECK_THROWS(storage.createBuffer({.size = 1, .usage = BufferUsage::Storage}));
	storage.releaseNativeGroup(group);
	FLOWUI_CHECK_THROWS(storage.createBuffer({.size = 1, .usage = BufferUsage::Storage}));
	storage.collect();
	const auto buffer = storage.createBuffer({.size = 64, .usage = BufferUsage::Storage});
	FLOWUI_CHECK(buffer);
	storage.releaseBuffer(buffer);
	storage.collect();
#if FLOW_UI_DEV_MODE
	CustomNativeGroup unknown{std::make_unique<int>(7)};
	const auto unknownGroup =
		FlowUi::test::requireValue(storage.adoptNativeGroup(std::move(unknown)));
	StorageMemorySnapshot snapshot;
	storage.appendMemorySnapshot({.detail = StorageMemoryDetail::IndividualResources,
								  .individualResourceThresholdBytes = UINT64_MAX},
								 snapshot);
	const auto entry =
		std::find_if(snapshot.individualResources.begin(), snapshot.individualResources.end(),
					 [unknownGroup](const ResourceMemoryRecord& record) noexcept {
						 return record.kind == ResourceKind::RendererObject &&
								record.lifetimeId == unknownGroup.registration.packed();
					 });
	FLOWUI_CHECK(entry != snapshot.individualResources.end() && !entry->allocationBytesKnown);
	storage.releaseNativeGroup(unknownGroup);
	storage.collect();
#endif
}

void testNativeTeardownRunsOutsideMetadataLock() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	const auto buffer = storage.createBuffer({.size = 32, .usage = BufferUsage::Storage});
	const auto image = storage.createImage({.width = 2, .height = 2});
	const auto imageView = storage.createImageView(image, {});
	const auto sampler = storage.acquireSampler({});
	operations.setDestructionObserver(
		&storage, +[](void* context) noexcept {
			auto& owner = *static_cast<FlowStorageSystem*>(context);
			std::thread reader([&owner] { static_cast<void>(owner.completedSerial()); });
			reader.join();
		});
	storage.releaseBuffer(buffer);
	storage.releaseImageView(imageView);
	storage.releaseImage(image);
	storage.releaseSampler(sampler);
	storage.collect();
	for (const auto live : operations.counters().live)
		FLOWUI_CHECK(live == 0);
	// Repeat through terminal shutdown rather than ordinary collection.
	const auto terminalBuffer = storage.createBuffer({.size = 32, .usage = BufferUsage::Storage});
	FLOWUI_CHECK(terminalBuffer);
	FLOWUI_CHECK(operations.shutdownStorage(storage));
	for (const auto live : operations.counters().live)
		FLOWUI_CHECK(live == 0);
	operations.setDestructionObserver(nullptr, nullptr);
}

void testArbitraryTypedGroupOwnership() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	const auto buffer = storage.createBuffer({.size = 32, .usage = BufferUsage::Storage});
	CustomNativeGroup candidate{std::make_unique<int>(42)};
	const std::array dependencies{useOf(buffer)};
	const auto group =
		FlowUi::test::requireValue(storage.adoptNativeGroup(std::move(candidate), dependencies));
	FLOWUI_CHECK(!candidate.privateNativeValue);
	FLOWUI_CHECK(*storage.nativeGroup(group)->privateNativeValue == 42);
	storage.releaseBuffer(buffer);
	storage.collect();
	FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Buffer)] == 1);
	storage.releaseNativeGroup(group);
	storage.collect();
	FLOWUI_CHECK(storage.nativeGroup(group) == nullptr);
	FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Buffer)] == 0);
}
/** The worker keeps the actual storage registry locked until acceptance has returned.
 * A blocking commit therefore deadlocks this fixture and is rejected by the CTest timeout. */
struct ContendedRegistry {
	std::binary_semaphore entered{0}, mayFinish{0};
	std::atomic_bool returned{false}, observedReturn{false};
	static void hold(void* context) noexcept {
		auto& state = *static_cast<ContendedRegistry*>(context);
		state.entered.release();
		state.mayFinish.acquire();
		state.observedReturn.store(state.returned.load(std::memory_order_acquire),
								   std::memory_order_release);
	}
};

template <typename Commit>
void commitWhileRegistryHeld(FlowStorageSystem& storage, recording::ResourceOps& operations,
							 Commit&& commit, bool collectAfterCommit = true) {
	ContendedRegistry contention;
	operations.setBufferCreationObserver(&contention, &ContendedRegistry::hold);
	BufferHandle unrelated{};
	std::thread worker(
		[&] { unrelated = storage.createBuffer({.size = 8, .usage = BufferUsage::Storage}); });
	contention.entered.acquire();
	admissionAllocationProbe::allocations = 0;
	admissionAllocationProbe::enabled = true;
	const auto result = commit();
	const auto allocations = admissionAllocationProbe::allocations;
	admissionAllocationProbe::enabled = false;
	contention.returned.store(true, std::memory_order_release);
	contention.mayFinish.release();
	worker.join();
	operations.setBufferCreationObserver(nullptr, nullptr);
	FLOWUI_CHECK(result && allocations == 0);
	FLOWUI_CHECK(contention.observedReturn.load(std::memory_order_acquire));
	storage.releaseBuffer(unrelated);
	if (collectAfterCommit)
		storage.collect();
}

void testAllAcceptedScopesReturnBeforeRegistryUnlock() {
	for (const auto scope : {FrameScope::WindowFrame, FrameScope::OffscreenJob}) {
		recording::ResourceOps operations;
		FlowStorageSystem storage(operations);
		FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
		storage.initialize(configuration());
		storage.registerWindow(1, {.framesInFlight = 1,
								   .initialTextureBindings = 1,
								   .maxTextureBindings = 8,
								   .transientBytesPerFrame = 256,
								   .transientBytesPerWorker = 128});
		const auto buffer = storage.createBuffer({.size = 32, .usage = BufferUsage::Storage});
		const auto frame =
			scope == FrameScope::WindowFrame ? storage.beginFrame(1, {}) : storage.beginJob(1, {});
		storage.trackUse(frame, buffer);
		const auto lease =
			scope == FrameScope::WindowFrame ? storage.sealFrame(frame) : storage.sealJob(frame);
		auto reserved = FlowUi::test::requireValue(storage.reserveSubmission(lease));
		const auto receipt = reserved.submission();
		std::array<std::byte, 32> observed;
		observed.fill(std::byte{0xff});
		const auto native = storage.nativeBuffer(buffer).nativeBuffer;
		std::copy(native.bytes.begin(), native.bytes.end(), observed.begin());
		storage.releaseBuffer(buffer);
		commitWhileRegistryHeld(storage, operations, [&]() noexcept {
			return storage.commitSubmission(std::move(reserved), receipt);
		});
		FLOWUI_CHECK(std::all_of(observed.begin(), observed.end(),
								 [](auto value) { return value == std::byte{0}; }));
		FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Buffer)] ==
					 1);
		storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
		storage.collect();
		FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Buffer)] ==
					 0);
	}
	{
		recording::ResourceOps operations;
		FlowStorageSystem storage(operations);
		FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
		storage.initialize(configuration());
		const auto buffer =
			storage.createBuffer({.size = 32, .usage = BufferUsage::TransferDestination});
		const auto native = storage.nativeBuffer(buffer).nativeBuffer;
		const std::array bytes{std::byte{11}, std::byte{22}, std::byte{33}};
		const auto source = storage.createBlob(bytes, 0);
		const auto ticket = storage.enqueueUpload({.byteCount = bytes.size(),
												   .source = source,
												   .destinationBuffer = buffer,
												   .destination = UploadDestination::Buffer,
												   .releaseSourceWhenComplete = true});
		auto prepared = FlowUi::test::requireValue(storage.prepareUpload());
		FLOWUI_CHECK(prepared);
		const auto receipt = prepared->submission();
		FLOWUI_CHECK(operations.executeTransfer(*prepared->payload()));
		storage.releaseBuffer(buffer);
		commitWhileRegistryHeld(storage, operations, [&]() noexcept {
			return storage.commitUpload(std::move(*prepared), receipt);
		});
		FLOWUI_CHECK(storage.uploadState(ticket) == ResourceState::Uploading);
		FLOWUI_CHECK(std::equal(bytes.begin(), bytes.end(), native.bytes.begin()));
		FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Buffer)] ==
					 1);
		storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
		storage.collect();
		FLOWUI_CHECK(storage.uploadState(ticket) == ResourceState::Ready);
		FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Buffer)] ==
					 0);
	}
	{
		recording::ResourceOps operations;
		FlowStorageSystem storage(operations);
		FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
		storage.initialize(configuration());
		const auto buffer = storage.createBuffer({.size = 32, .usage = BufferUsage::Storage});
		CustomNativeGroup candidate{std::make_unique<int>(42)};
		const auto group = FlowUi::test::requireValue(
			storage.adoptNativeGroup(std::move(candidate), std::array{useOf(buffer)}));
		auto prepared = FlowUi::test::requireValue(storage.reserveJob(std::array{useOf(group)}));
		const auto receipt = prepared.submission();
		const int observed = *storage.nativeGroup(group)->privateNativeValue;
		storage.releaseBuffer(buffer);
		storage.releaseNativeGroup(group);
		commitWhileRegistryHeld(storage, operations, [&]() noexcept {
			return storage.commitJob(std::move(prepared), receipt);
		});
		FLOWUI_CHECK(observed == 42 && storage.nativeGroupRegistrationAlive(useOf(group)));
		FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Buffer)] ==
					 1);
		storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
		storage.collect();
		FLOWUI_CHECK(!storage.nativeGroupRegistrationAlive(useOf(group)));
		FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Buffer)] ==
					 0);
	}
}

void testPooledAdmissionAndForgedAuthority() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 256,
							   .transientBytesPerWorker = 128});
	const auto buffer = storage.createBuffer({.size = 32, .usage = BufferUsage::Storage});
	for (uint32_t iteration = 0; iteration < 32; ++iteration) {
		const auto frame = storage.beginFrame(1, {.frameNumber = iteration + 1});
		storage.trackUse(frame, buffer);
		const auto lease = storage.sealFrame(frame);
		admissionAllocationProbe::allocations = 0;
		admissionAllocationProbe::enabled = iteration != 0;
		auto prepared = storage.reserveSubmission(lease);
		const auto reserveAllocations = admissionAllocationProbe::allocations;
		admissionAllocationProbe::enabled = false;
		FLOWUI_CHECK(prepared && reserveAllocations == 0);
		const auto receipt = prepared->submission();
		if (iteration == 0) {
			SubmissionReservation forged{receipt, lease.leaseId};
			FLOWUI_CHECK(!storage.abortSubmission(std::move(forged)));
			SubmissionReservation forgedQuarantine{receipt, lease.leaseId};
			storage.quarantineSubmission(std::move(forgedQuarantine));
		}
		FLOWUI_CHECK(storage.commitSubmission(std::move(*prepared), receipt));
		storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
		FLOWUI_CHECK_THROWS(
			storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt)));
	}
	storage.releaseBuffer(buffer);
	storage.collect();
	const auto frame = storage.beginFrame(1, {.frameNumber = 33});
	const auto lease = storage.sealFrame(frame);
	auto prepared = FlowUi::test::requireValue(storage.reserveSubmission(lease));
	const auto receipt = prepared.submission();
	SubmissionReservation forgedCommit{receipt, lease.leaseId};
	FLOWUI_CHECK(!storage.commitSubmission(std::move(forgedCommit), receipt));
	FLOWUI_CHECK_THROWS(
		storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt)));
	FLOWUI_CHECK(storage.commitSubmission(std::move(prepared), receipt));
	storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
}

void testImmediateProofAndForeignAdmission() {
	recording::ResourceOps operations, otherOperations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	FlowStorageSystem foreign(otherOperations);
	FlowUi::test::ScopedStorageCleanup foreignCleanup(foreign, otherOperations);
	storage.initialize(configuration());
	foreign.initialize(configuration());
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 256,
							   .transientBytesPerWorker = 128});
	for (uint32_t iteration = 0; iteration < 64; ++iteration) {
		const auto frame = storage.beginFrame(1, {.frameNumber = iteration + 1});
		const auto lease = storage.sealFrame(frame);
		auto prepared = FlowUi::test::requireValue(storage.reserveSubmission(lease));
		const auto receipt = prepared.submission();
		std::binary_semaphore readerStarted{0};
		std::atomic_bool completed{false};
		std::thread proof([&] {
			readerStarted.release();
			while (!completed.load(std::memory_order_acquire)) {
				try {
					storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
					completed.store(true, std::memory_order_release);
				} catch (const FlowUiException&) {
					// A real proof can race acceptance publication; a still-future receipt
					// is rejected and the controlled authority retries after publication.
					std::this_thread::yield();
				}
			}
		});
		readerStarted.acquire();
		const auto committed = storage.commitSubmission(std::move(prepared), receipt);
		proof.join();
		FLOWUI_CHECK(committed && completed.load(std::memory_order_acquire));
		FLOWUI_CHECK(storage.completedSerial() == receipt.serial);
	}
	// A live admission blocks disposal. Abandonment returns the CPU borrower but retains
	// the uncertain record; metadata-only foreign capabilities still reject after shutdown.
	const auto frame = storage.beginFrame(1, {.frameNumber = 65});
	const auto lease = storage.sealFrame(frame);
	auto prepared = FlowUi::test::requireValue(storage.reserveSubmission(lease));
	const auto receipt = prepared.submission();
	FLOWUI_CHECK(!storage.quiesceForTerminalRelease());
	prepared = {};
	FLOWUI_CHECK(operations.shutdownStorage(storage));
	SubmissionReservation closedAdmission{receipt, lease.leaseId};
	FLOWUI_CHECK(!storage.commitSubmission(std::move(closedAdmission), receipt));
	FLOWUI_CHECK(!closedAdmission);
}

void testForeignAcceptedAuthorityNeverAbortsOriginalWork() {
	recording::ResourceOps receiverOperations;
	FlowStorageSystem receiver(receiverOperations);
	FlowUi::test::ScopedStorageCleanup receiverCleanup(receiver, receiverOperations);
	receiver.initialize(configuration());
	for (unsigned scopeIndex = 0; scopeIndex < 3; ++scopeIndex) {
		recording::ResourceOps operations;
		FlowStorageSystem owner(operations);
		FlowUi::test::ScopedStorageCleanup ownerCleanup(owner, operations);
		owner.initialize(configuration());
		const auto buffer = owner.createBuffer(
			{.size = 32, .usage = BufferUsage::Storage | BufferUsage::TransferDestination});
		SubmissionToken receipt{};
		if (scopeIndex == 0) {
			owner.registerWindow(1, {.framesInFlight = 1,
									 .initialTextureBindings = 1,
									 .maxTextureBindings = 8,
									 .transientBytesPerFrame = 256,
									 .transientBytesPerWorker = 128});
			const auto frame = owner.beginFrame(1, {});
			owner.trackUse(frame, buffer);
			const auto lease = owner.sealFrame(frame);
			auto authority = FlowUi::test::requireValue(owner.reserveSubmission(lease));
			receipt = authority.submission();
			owner.releaseBuffer(buffer);
			FLOWUI_CHECK(!receiver.abortSubmission(std::move(authority)) && authority);
			FLOWUI_CHECK(!receiver.commitSubmission(std::move(authority), receipt) && !authority);
		} else if (scopeIndex == 1) {
			const std::array bytes{std::byte{42}};
			const auto source = owner.createBlob(bytes, 0);
			const auto ticket = owner.enqueueUpload({.byteCount = bytes.size(),
													 .source = source,
													 .destinationBuffer = buffer,
													 .destination = UploadDestination::Buffer,
													 .releaseSourceWhenComplete = true});
			auto authority = FlowUi::test::requireValue(owner.prepareUpload());
			FLOWUI_CHECK(authority);
			receipt = authority->submission();
			FLOWUI_CHECK(operations.executeTransfer(*authority->payload()));
			owner.releaseBuffer(buffer);
			FLOWUI_CHECK(!receiver.commitUpload(std::move(*authority), receipt) && !*authority);
			FLOWUI_CHECK(owner.uploadState(ticket) == ResourceState::Uploading);
		} else {
			auto authority =
				FlowUi::test::requireValue(owner.reserveJob(std::array{useOf(buffer)}));
			receipt = authority.submission();
			owner.releaseBuffer(buffer);
			FLOWUI_CHECK(!receiver.commitJob(std::move(authority), receipt) && !authority);
		}
		// The rejected post-native call consumed its RAII owner. It cannot silently
		// abort another registry's possibly accepted work when that local owner dies.
		if (scopeIndex != 0)
			owner.collect();
		FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Buffer)] ==
					 1);
		FLOWUI_CHECK_THROWS(
			owner.noteCompleted(renderer::CompletionProofAuthority::observe(receipt)));
		FLOWUI_CHECK(operations.shutdownStorage(owner));
		for (const auto live : operations.counters().live)
			FLOWUI_CHECK(live == 0);
		auto independent = FlowUi::test::requireValue(receiver.reserveJob({}));
		FLOWUI_CHECK(receiver.abortJob(std::move(independent)));
	}
}

void testQuarantineAndStopReturnBeforeRegistryUnlock() {
	for (unsigned scopeIndex = 0; scopeIndex < 3; ++scopeIndex) {
		recording::ResourceOps operations;
		FlowStorageSystem storage(operations);
		FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
		storage.initialize(configuration());
		const auto buffer = storage.createBuffer(
			{.size = 32, .usage = BufferUsage::Storage | BufferUsage::TransferDestination});
		std::optional<SubmissionReservation> frameAuthority;
		std::optional<FlowStorageSystem::PreparedUpload> transferAuthority;
		std::optional<FlowStorageSystem::PreparedJob> jobAuthority;
		SubmissionToken receipt{};
		if (scopeIndex == 0) {
			storage.registerWindow(1, {.framesInFlight = 1,
									   .initialTextureBindings = 1,
									   .maxTextureBindings = 8,
									   .transientBytesPerFrame = 256,
									   .transientBytesPerWorker = 128});
			const auto frame = storage.beginFrame(1, {});
			storage.trackUse(frame, buffer);
			const auto lease = storage.sealFrame(frame);
			frameAuthority.emplace(FlowUi::test::requireValue(storage.reserveSubmission(lease)));
			receipt = frameAuthority->submission();
		} else if (scopeIndex == 1) {
			const std::array bytes{std::byte{42}};
			const auto source = storage.createBlob(bytes, 0);
			const auto ticket = storage.enqueueUpload({.byteCount = bytes.size(),
													   .source = source,
													   .destinationBuffer = buffer,
													   .destination = UploadDestination::Buffer,
													   .releaseSourceWhenComplete = true});
			transferAuthority = FlowUi::test::requireValue(storage.prepareUpload());
			FLOWUI_CHECK(transferAuthority &&
						 storage.uploadState(ticket) == ResourceState::Uploading);
			receipt = transferAuthority->submission();
			FLOWUI_CHECK(operations.executeTransfer(*transferAuthority->payload()));
		} else {
			jobAuthority.emplace(
				FlowUi::test::requireValue(storage.reserveJob(std::array{useOf(buffer)})));
			receipt = jobAuthority->submission();
		}
		storage.releaseBuffer(buffer);
		commitWhileRegistryHeld(
			storage, operations,
			[&]() noexcept -> Status {
				if (frameAuthority)
					storage.quarantineSubmission(std::move(*frameAuthority));
				else if (transferAuthority)
					storage.quarantineUpload(std::move(*transferAuthority));
				else
					storage.quarantineJob(std::move(*jobAuthority));
				return {};
			},
			false);
		FLOWUI_CHECK(storage.nativeBuffer(buffer).nativeBuffer);
		FLOWUI_CHECK(operations.counters().live[static_cast<size_t>(recording::Family::Buffer)] >=
					 1);
		FLOWUI_CHECK_THROWS(
			storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt)));
		FLOWUI_CHECK(!storage.reserveJob({}));
		FLOWUI_CHECK(operations.shutdownStorage(storage));
		for (const auto live : operations.counters().live)
			FLOWUI_CHECK(live == 0);
	}
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	commitWhileRegistryHeld(storage, operations, [&]() noexcept -> Status {
		storage.stopSubmissionAdmission();
		return {};
	});
	FLOWUI_CHECK(!storage.reserveJob({}));
}

void testImmutableSnapshotPinsOriginalPublicationUntilPhysicalRetirement() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 256,
							   .transientBytesPerWorker = 128});
	const auto image = storage.createImage(
		{.width = 2, .height = 2, .usage = ImageUsage::Sampled | ImageUsage::TransferSource});
	const auto view = storage.createImageView(image, {});
	const auto sampler = storage.acquireSampler({});
	const ResourceKey key{.domain = ResourceDomain::Icon,
						  .name = storage.intern("immutable-region")};
	const auto source = storage.publishTexture(key, {.imageView = view,
													 .sampler = sampler,
													 .uv0x = .25f,
													 .uv0y = .25f,
													 .uv1x = .75f,
													 .uv1y = .75f,
													 .sourceWidth = 1,
													 .sourceHeight = 1});
	// A readback's short write exclusion must not turn into a persistent viewport COW pin.
	const auto observed = FlowUi::test::requireValue(storage.pinTextureForReadback(source));
	FLOWUI_CHECK(storage.imageReadbackPinned(image) && !storage.imageSnapshotPinned(image));
	storage.releaseReadbackPin(observed);
	storage.collect();
	FLOWUI_CHECK(!storage.imageReadbackPinned(image) && !storage.imageSnapshotPinned(image));
	const auto frozen = FlowUi::test::requireValue(storage.snapshotTexture(source));
	FLOWUI_CHECK(storage.imageSnapshotPinned(image));
	const auto oldNativeView = storage.nativeImageView(view).nativeImageView;
	const auto replacementImage = storage.createImage({.width = 3, .height = 3});
	const auto replacementView = storage.createImageView(replacementImage, {});
	FLOWUI_CHECK(storage.replaceTexture(key, {.imageView = replacementView,
											  .sampler = sampler,
											  .sourceWidth = 3,
											  .sourceHeight = 3}) == source);
	FLOWUI_CHECK(!storage.imageSnapshotPinned(replacementImage));
	FLOWUI_CHECK(storage.removeTexture(key));
	storage.releaseImageView(view);
	storage.releaseImage(image);
	storage.releaseImageView(replacementView);
	storage.releaseImage(replacementImage);
	storage.releaseSampler(sampler);
	storage.collect();
	FLOWUI_CHECK(!storage.textureRetirementComplete(source));
	FLOWUI_CHECK(storage.nativeImageView(view).nativeImageView == oldNativeView);
	const auto metadata = storage.textureMetadata(frozen);
	FLOWUI_CHECK(metadata.sourceWidth == 1 && metadata.sourceHeight == 1);
	const auto frame = storage.beginFrame(1, {.frameNumber = 1});
	storage.trackUses(frame, std::array{ResourceUse{ResourceKind::TextureView, frozen.packed()}});
	const auto lease = storage.sealFrame(frame);
	auto authority = FlowUi::test::requireValue(storage.reserveSubmission(lease));
	const auto receipt = authority.submission();
	storage.releaseAnonymousTexture(frozen);
	FLOWUI_CHECK(storage.commitSubmission(std::move(authority), receipt));
	storage.collect();
	FLOWUI_CHECK(storage.imageSnapshotPinned(image));
	FLOWUI_CHECK(!storage.textureRetirementComplete(source) &&
				 !storage.textureRetirementComplete(frozen));
	storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
	storage.collect();
	FLOWUI_CHECK(!storage.imageSnapshotPinned(image));
	FLOWUI_CHECK(storage.textureRetirementComplete(source) &&
				 storage.textureRetirementComplete(frozen));
	for (const auto live : operations.counters().live)
		FLOWUI_CHECK(live == 0);
}

void testImmutableObservationSurvivesSourceWindowClosure() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	const WindowStorageDesc windowConfiguration{.framesInFlight = 1,
												.initialTextureBindings = 1,
												.maxTextureBindings = 8,
												.transientBytesPerFrame = 1024,
												.transientBytesPerWorker = 128};
	storage.registerWindow(1, windowConfiguration);
	storage.registerWindow(2, windowConfiguration);
	const auto image = storage.createImage(
		{.width = 2, .height = 2, .sharing = ResourceSharing::WindowLocal, .window = 2});
	const auto view = storage.createImageView(image, {});
	const auto sampler = storage.acquireSampler({});
	const auto original = storage.createAnonymousTexture({.imageView = view, .sampler = sampler});
	const auto frozen = FlowUi::test::requireValue(storage.snapshotTexture(original));
	const auto readback = FlowUi::test::requireValue(storage.pinTextureForReadback(original));
	storage.releaseAnonymousTexture(original);
	storage.releaseImageView(view);
	storage.releaseSampler(sampler);
	storage.releaseImage(image);
	storage.unregisterWindow(2, 0);
	storage.collect();
	FLOWUI_CHECK(storage.imageSnapshotPinned(image) &&
				 !storage.textureRetirementComplete(original));
	const auto frame = storage.beginFrame(1, {.frameNumber = 1});
	storage.trackUses(frame, std::array{ResourceUse{ResourceKind::TextureView, frozen.packed()}});
	storage.releaseReadbackPin(readback);
	const auto lease = storage.sealFrame(frame);
	auto authority = FlowUi::test::requireValue(storage.reserveSubmission(lease));
	const auto receipt = authority.submission();
	storage.releaseAnonymousTexture(frozen);
	FLOWUI_CHECK(storage.commitSubmission(std::move(authority), receipt));
	storage.collect();
	FLOWUI_CHECK(!storage.textureRetirementComplete(original));
	storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
	storage.collect();
	FLOWUI_CHECK(storage.textureRetirementComplete(original) &&
				 !storage.imageSnapshotPinned(image));
	for (const auto live : operations.counters().live)
		FLOWUI_CHECK(live == 0);
}

void testRendererProducedImagesAreReadyUntilAnUploadIsQueued() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 1024,
							   .transientBytesPerWorker = 128});
	const auto attachment =
		storage.createImage({.width = 2,
							 .height = 2,
							 .usage = ImageUsage::Sampled | ImageUsage::TransferDestination |
									  ImageUsage::ColorAttachment,
							 .sharing = ResourceSharing::WindowLocal,
							 .window = 1});
	const auto copyTarget =
		storage.createImage({.width = 2,
							 .height = 2,
							 .usage = ImageUsage::Sampled | ImageUsage::TransferDestination,
							 .sharing = ResourceSharing::WindowLocal,
							 .access = AccessMode::GpuWrite,
							 .window = 1});
	const auto asset = storage.createImage(
		{.width = 2, .height = 2, .usage = ImageUsage::Sampled | ImageUsage::TransferDestination});
	const std::array images{attachment, copyTarget, asset};
	std::array<ImageViewHandle, 3> views{};
	std::array<TextureHandle, 3> textures{};
	const auto sampler = storage.acquireSampler({});
	for (size_t index = 0; index < images.size(); ++index) {
		views[index] = storage.createImageView(images[index], {});
		textures[index] =
			storage.createAnonymousTexture({.imageView = views[index], .sampler = sampler});
	}
	FLOWUI_CHECK(storage.textureMetadata(textures[0]).state == ResourceState::Ready);
	FLOWUI_CHECK(storage.textureMetadata(textures[1]).state == ResourceState::Ready);
	FLOWUI_CHECK(storage.textureMetadata(textures[2]).state == ResourceState::Queued);
	const auto frame = storage.beginFrame(1, {.frameNumber = 1});
	storage.trackUses(frame,
					  std::array{ResourceUse{ResourceKind::TextureView, textures[0].packed()},
								 ResourceUse{ResourceKind::TextureView, textures[1].packed()}});
	const auto lease = storage.sealFrame(frame);
	FLOWUI_CHECK(lease.valid());
	storage.cancelFrame(frame);
	const std::array<std::byte, 16> pixels{};
	const auto blob = storage.createBlob(pixels, 0);
	std::array<UploadTicket, 3> uploads{};
	for (size_t index = 0; index < images.size(); ++index) {
		uploads[index] = storage.enqueueUpload({.byteCount = pixels.size(),
												.imageRegion = {.width = 2, .height = 2},
												.source = blob,
												.destinationImage = images[index]});
		FLOWUI_CHECK(storage.textureMetadata(textures[index]).state == ResourceState::Queued);
	}
	storage.releaseBlob(blob);
	completeQueuedUploads(storage, operations);
	for (size_t index = 0; index < images.size(); ++index) {
		FLOWUI_CHECK(storage.uploadState(uploads[index]) == ResourceState::Ready);
		FLOWUI_CHECK(storage.textureMetadata(textures[index]).state == ResourceState::Ready);
		storage.releaseAnonymousTexture(textures[index]);
		storage.releaseImageView(views[index]);
		storage.releaseImage(images[index]);
	}
	storage.releaseSampler(sampler);
	storage.collect();
	for (const auto live : operations.counters().live)
		FLOWUI_CHECK(live == 0);
}

void testTerminalStorageAuthorizationAndBorrowers() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	FlowStorageSystem foreign(operations);
	FlowUi::test::ScopedStorageCleanup foreignCleanup(foreign, operations);
	storage.initialize(configuration());
	foreign.initialize(configuration());
	FLOWUI_CHECK(!storage.terminalDisposalComplete());
	const auto buffer = storage.createBuffer({.size = 32, .usage = BufferUsage::Storage});
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 256,
							   .transientBytesPerWorker = 128});
	const auto frame = storage.beginFrame(1, {});
	storage.trackUse(frame, buffer);
	const auto lease = storage.sealFrame(frame);
	auto reservation = FlowUi::test::requireValue(storage.reserveSubmission(lease));
	FLOWUI_CHECK(!storage.quiesceForTerminalRelease());
	FLOWUI_CHECK(storage.terminalCpuBorrowerCount() == 1);
	FLOWUI_CHECK(!storage.terminalReleaseQuiescent());
	FLOWUI_CHECK_THROWS(storage.createBuffer({.size = 8, .usage = BufferUsage::Storage}));
	FLOWUI_CHECK(!storage.reserveSubmission(lease));
	reservation = {};
	FLOWUI_CHECK(storage.quiesceForTerminalRelease());
	FLOWUI_CHECK(storage.terminalCpuBorrowerCount() == 0);
	FLOWUI_CHECK(storage.completedSerial() == 0);
	FLOWUI_CHECK(!storage.terminalDisposalComplete());
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
	FLOWUI_CHECK(!storage.shutdown(renderer::TerminalDisposalAccess{}));
	renderer::TerminalReleaseState state;
	const renderer::TerminalReleaseBinding binding{
		.provider = &operations,
		.graphicsDomainIdentity = storage.graphicsDomainIdentity(),
		.deviceEpoch = storage.graphicsDeviceEpoch(),
		.storageIdentity = foreign.storageDomainIdentity(),
		.storageAttachmentGeneration = 1,
		.attemptIdentity = 1};
	auto permit = FlowUi::test::requireValue(renderer::TerminalReleaseAuthority::prepare(
		state, binding, renderer::TerminalDisposition::Drained,
		renderer::RetirementAssurance::NotApplicable));
	FLOWUI_CHECK(
		renderer::TerminalReleaseAuthority::beginDisposal(state, std::move(permit), binding));
	auto access = FlowUi::test::requireValue(renderer::TerminalReleaseAuthority::access(state));
	FLOWUI_CHECK(!storage.shutdown(access));
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
	FLOWUI_CHECK(operations.shutdownStorage(storage));
	FLOWUI_CHECK(storage.terminalDisposalComplete());
	FLOWUI_CHECK_THROWS(storage.initialize(configuration()));
	FLOWUI_CHECK(!storage.reserveSubmission(lease));
}

void testAuthorizedPartialStorageDisposal() {
	recording::ResourceOps operations;
	for (uint32_t initializationCase = 0; initializationCase < 2; ++initializationCase) {
		FlowStorageSystem storage(operations);
		FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
		if (initializationCase == 1) {
			auto invalid = configuration();
			invalid.cpuSoftBudgetBytes = 0;
			FLOWUI_CHECK_THROWS(storage.initialize(invalid));
		}
		FLOWUI_CHECK(!storage.terminalDisposalComplete());
		FLOWUI_CHECK(operations.shutdownStorage(storage));
		FLOWUI_CHECK(storage.terminalDisposalComplete());
		FLOWUI_CHECK_THROWS(storage.initialize(configuration()));
	}
}

void testEmptyNoArgumentShutdownIsIdempotent() {
	for (const bool initialize : {false, true}) {
		recording::ResourceOps operations;
		{
			FlowStorageSystem storage(operations);
			if (initialize)
				storage.initialize(configuration());
			FLOWUI_CHECK(!storage.terminalDisposalComplete());
			storage.shutdown();
			FLOWUI_CHECK(storage.terminalDisposalComplete());
			storage.shutdown();
			FLOWUI_CHECK(storage.terminalDisposalComplete());
		}
		for (const auto created : operations.counters().created)
			FLOWUI_CHECK(created == 0);
		for (const auto destroyed : operations.counters().destroyed)
			FLOWUI_CHECK(destroyed == 0);
	}
}

void testTerminalUploadResolutionRetainsNativeStaging() {
	for (const bool accepted : {false, true}) {
		recording::ResourceOps operations;
		FlowStorageSystem storage(operations);
		FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
		storage.initialize(configuration());
		const auto destination =
			storage.createBuffer({.size = 32, .usage = BufferUsage::TransferDestination});
		const std::array bytes{std::byte{23}, std::byte{47}};
		const auto source = storage.createBlob(bytes, 0);
		const auto ticket = storage.enqueueUpload({.byteCount = bytes.size(),
												   .source = source,
												   .destinationBuffer = destination,
												   .destination = UploadDestination::Buffer,
												   .releaseSourceWhenComplete = true});
		auto prepared = FlowUi::test::requireValue(storage.prepareUpload());
		FLOWUI_CHECK(prepared);
		const auto receipt = prepared->submission();
		if (accepted) {
			FLOWUI_CHECK(operations.executeTransfer(*prepared->payload()));
			FLOWUI_CHECK(storage.commitUpload(std::move(*prepared), receipt));
		}
		const auto destroyed = operations.counters().destroyed;
		const auto quiesced = storage.quiesceForTerminalRelease();
		FLOWUI_CHECK(bool(quiesced) == accepted);
		admissionAllocationProbe::allocations = 0;
		admissionAllocationProbe::enabled = true;
		Status cancellation{};
		if (accepted)
			storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
		else
			cancellation = storage.abortUpload(std::move(*prepared));
		admissionAllocationProbe::enabled = false;
		FLOWUI_CHECK(cancellation);
		FLOWUI_CHECK(admissionAllocationProbe::allocations == 0);
		FLOWUI_CHECK(storage.quiesceForTerminalRelease());
		FLOWUI_CHECK(storage.uploadState(ticket) ==
					 (accepted ? ResourceState::Ready : ResourceState::Failed));
		FLOWUI_CHECK(storage.completedSerial() == receipt.serial);
		FLOWUI_CHECK(!storage.hasPendingUploads());
		FLOWUI_CHECK(operations.counters().destroyed == destroyed);
		FLOWUI_CHECK(operations.shutdownStorage(storage));
		FLOWUI_CHECK(operations.counters().created == operations.counters().destroyed);
	}
}

void testTerminalQuiescenceRacesAcceptancePublication() {
	recording::ResourceOps operations;
	for (uint32_t iteration = 0; iteration < 128; ++iteration) {
		FlowStorageSystem storage(operations);
		FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
		storage.initialize(configuration());
		storage.registerWindow(1, {.framesInFlight = 1,
								   .initialTextureBindings = 1,
								   .maxTextureBindings = 8,
								   .transientBytesPerFrame = 256,
								   .transientBytesPerWorker = 128});
		const auto frame = storage.beginFrame(1, {.frameNumber = iteration + 1});
		const auto lease = storage.sealFrame(frame);
		auto reservation = FlowUi::test::requireValue(storage.reserveSubmission(lease));
		const auto receipt = reservation.submission();
		std::binary_semaphore start{0};
		std::atomic_bool published{false};
		std::thread publisher([&] {
			start.acquire();
			published.store(bool(storage.commitSubmission(std::move(reservation), receipt)),
							std::memory_order_release);
		});
		start.release();
		const auto firstBarrier = storage.quiesceForTerminalRelease();
		publisher.join();
		FLOWUI_CHECK(published.load(std::memory_order_acquire));
		if (firstBarrier)
			FLOWUI_CHECK(storage.terminalReleaseQuiescent());
		FLOWUI_CHECK(storage.quiesceForTerminalRelease());
		FLOWUI_CHECK(storage.terminalCpuBorrowerCount() == 0);
		FLOWUI_CHECK(storage.completedSerial() == 0);
		FLOWUI_CHECK(!storage.reserveSubmission(lease));
	}
}

void testTerminalPendingWritesReturnWithoutNewAdmission() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 256,
							   .transientBytesPerWorker = 128});
	const auto buffer = storage.createBuffer(
		{.size = 32,
		 .usage = BufferUsage::Storage | BufferUsage::TransferDestination,
		 .memory = MemoryPreference::HostVisible,
		 .access = AccessMode::CpuWrite,
		 .persistentlyMapped = renderer::ActiveGraphicsTypes::supportsDirectMappedWrites});
	const auto frame = storage.beginFrame(1, {});
	const auto write =
		storage.beginBufferWrite(frame, buffer, 0, 4, BufferWriteMode::HostScratchThenCopy);
	FLOWUI_CHECK(!storage.quiesceForTerminalRelease());
	FLOWUI_CHECK(storage.terminalCpuBorrowerCount() == 1);
	FLOWUI_CHECK_THROWS(storage.beginBufferWrite(frame, buffer, 4, 4));
	std::fill_n(write.data, 4, std::byte{23});
	storage.commitBufferWrite(frame, write, 4);
	FLOWUI_CHECK(storage.quiesceForTerminalRelease());
	FLOWUI_CHECK(storage.terminalReleaseQuiescent());
	FLOWUI_CHECK(storage.terminalCpuBorrowerCount() == 0);
	FLOWUI_CHECK(operations.shutdownStorage(storage));
}

struct BlockingTerminalTransfer {
	recording::ResourceOps* operations = nullptr;
	std::binary_semaphore entered{0};
	std::binary_semaphore resume{0};
};

renderer::TransferExecutionResult
executeBlockingTerminalTransfer(void* context, recording::TransferPayload& payload,
								SubmissionToken) noexcept {
	auto& blocking = *static_cast<BlockingTerminalTransfer*>(context);
	blocking.entered.release();
	blocking.resume.acquire();
	const auto status = blocking.operations->executeTransfer(payload);
	return status
			   ? renderer::TransferExecutionResult{{}, renderer::TransferExecutionState::Completed}
			   : renderer::TransferExecutionResult{
					 status.error(), renderer::TransferExecutionState::RejectedNoWork};
}

void testTerminalQuiescenceJoinsExistingUploadPublication() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	const auto buffer = storage.createBuffer(
		{.size = 32, .usage = BufferUsage::Storage | BufferUsage::TransferDestination});
	const std::array bytes{std::byte{31}};
	const auto blob = storage.createBlob(bytes, 0);
	const auto queued = storage.enqueueUpload({.byteCount = bytes.size(),
											   .source = blob,
											   .destinationBuffer = buffer,
											   .destination = UploadDestination::Buffer,
											   .releaseSourceWhenComplete = true});
	BlockingTerminalTransfer blocking;
	blocking.operations = &operations;
	storage.setTransferExecutor({&blocking, executeBlockingTerminalTransfer});
	std::atomic_bool flushSucceeded{false};
	std::atomic_bool barrierFinished{false};
	std::atomic_bool barrierSucceeded{false};
	std::thread publisher([&] {
		try {
			storage.flushUploads();
			flushSucceeded.store(true, std::memory_order_release);
		} catch (const std::exception& error) {
			std::fprintf(stderr, "terminal upload publisher failed: %s\n", error.what());
		}
	});
	blocking.entered.acquire();
	std::thread barrier([&] {
		barrierSucceeded.store(bool(storage.quiesceForTerminalRelease()),
							   std::memory_order_release);
		barrierFinished.store(true, std::memory_order_release);
	});
	bool admissionClosed = false;
	for (uint32_t attempt = 0; attempt < 100000 && !admissionClosed; ++attempt) {
		try {
			const auto temporary = storage.createBlob(bytes, 0);
			storage.releaseBlob(temporary);
		} catch (const FlowUiException&) {
			admissionClosed = true;
		}
		std::this_thread::yield();
	}
	const bool waitedForPublisher = !barrierFinished.load(std::memory_order_acquire);
	blocking.resume.release();
	publisher.join();
	barrier.join();
	FLOWUI_CHECK(admissionClosed && waitedForPublisher);
	FLOWUI_CHECK(flushSucceeded.load(std::memory_order_acquire));
	FLOWUI_CHECK(barrierSucceeded.load(std::memory_order_acquire));
	FLOWUI_CHECK(storage.terminalReleaseQuiescent());
	FLOWUI_CHECK(storage.completedSerial() == 1);
	FLOWUI_CHECK(storage.uploadState(queued) == ResourceState::Ready);
}

void testTerminalQuiescenceJoinsActiveBufferCommit() {
	recording::ResourceOps operations;
	FlowStorageSystem storage(operations);
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, operations);
	storage.initialize(configuration());
	storage.registerWindow(1, {.framesInFlight = 1,
							   .initialTextureBindings = 1,
							   .maxTextureBindings = 8,
							   .transientBytesPerFrame = 256,
							   .transientBytesPerWorker = 128});
	const auto buffer = storage.createBuffer({.size = 32,
											  .usage = BufferUsage::Storage,
											  .memory = MemoryPreference::HostVisible,
											  .access = AccessMode::CpuWrite,
											  .persistentlyMapped = true});
	const auto frame = storage.beginFrame(1, {});
	const auto write =
		storage.beginBufferWrite(frame, buffer, 0, 4, BufferWriteMode::HostScratchThenCopy);
	std::fill_n(write.data, 4, std::byte{19});
	BlockingTerminalTransfer blocking;
	operations.setBufferFlushObserver(&blocking, [](void* context) noexcept {
		auto& state = *static_cast<BlockingTerminalTransfer*>(context);
		state.entered.release();
		state.resume.acquire();
	});
	std::atomic_bool commitSucceeded{false};
	std::atomic_bool barrierFinished{false};
	std::atomic_bool barrierSucceeded{false};
	std::thread publisher([&] {
		try {
			storage.commitBufferWrite(frame, write, 4);
			commitSucceeded.store(true, std::memory_order_release);
		} catch (const std::exception& error) {
			std::fprintf(stderr, "terminal write publisher failed: %s\n", error.what());
		}
	});
	blocking.entered.acquire();
	std::thread barrier([&] {
		barrierSucceeded.store(bool(storage.quiesceForTerminalRelease()),
							   std::memory_order_release);
		barrierFinished.store(true, std::memory_order_release);
	});
	bool admissionClosed = false;
	for (uint32_t attempt = 0; attempt < 100000 && !admissionClosed; ++attempt) {
		try {
			const auto temporary = storage.createBlob({}, 0);
			storage.releaseBlob(temporary);
		} catch (const FlowUiException&) {
			admissionClosed = true;
		}
		std::this_thread::yield();
	}
	const bool waitedForCommit = !barrierFinished.load(std::memory_order_acquire);
	blocking.resume.release();
	publisher.join();
	barrier.join();
	operations.setBufferFlushObserver(nullptr, nullptr);
	FLOWUI_CHECK(admissionClosed && waitedForCommit);
	FLOWUI_CHECK(commitSucceeded.load(std::memory_order_acquire));
	FLOWUI_CHECK(barrierSucceeded.load(std::memory_order_acquire));
	FLOWUI_CHECK(storage.terminalCpuBorrowerCount() == 0);
}

/** Inject the custom-storage contract's scoped failure after the real registry borrows access. */
struct FailingScopedStorage {
	FlowStorageSystem& storage;
	[[nodiscard]] Status quiesceForTerminalRelease() noexcept {
		return storage.quiesceForTerminalRelease();
	}
	[[nodiscard]] uint64_t graphicsDomainIdentity() const noexcept {
		return storage.graphicsDomainIdentity();
	}
	[[nodiscard]] uint64_t graphicsDeviceEpoch() const noexcept {
		return storage.graphicsDeviceEpoch();
	}
	[[nodiscard]] uint64_t storageDomainIdentity() const noexcept {
		return storage.storageDomainIdentity();
	}
	[[nodiscard]] Status shutdown(const renderer::TerminalDisposalAccess& access) noexcept {
		if (const auto begun = storage.beginTerminalDisposal(access); !begun)
			return begun;
		return unexpectedError(
			makeError(ErrorCode::StoragePublicationFailed, ErrorSite::StorageShutdown));
	}
};

int runStorageFatalCase(const char* name) {
	storageFatalHarness::requestedCase = name;
	std::set_terminate([] {
		std::_Exit(storageFatalHarness::observedFatal.load(std::memory_order_acquire) ? 86 : 87);
	});
	recording::ResourceOps operations;
	operations.setDestructionObserver(nullptr, [](void*) noexcept {
		std::fputs("H03_STORAGE_NATIVE_DESTROYED\n", stderr);
		std::fflush(stderr);
	});
	{
		FlowStorageSystem storage(operations);
		storage.initialize(configuration());
		const auto buffer = storage.createBuffer({.size = 32, .usage = BufferUsage::Storage});
		if (!buffer)
			return 2;
		if (std::string_view{name} == "unauthorized-shutdown")
			storage.shutdown();
		else if (std::string_view{name} == "live-reservation") {
			storage.registerWindow(1, {.framesInFlight = 1,
									   .initialTextureBindings = 1,
									   .maxTextureBindings = 8,
									   .transientBytesPerFrame = 256,
									   .transientBytesPerWorker = 128});
			const auto frame = storage.beginFrame(1, {});
			const auto lease = storage.sealFrame(frame);
			auto reservation = FlowUi::test::requireValue(storage.reserveSubmission(lease));
			storage.shutdown();
		} else if (std::string_view{name} == "failed-scoped-fixture-shutdown") {
			FailingScopedStorage facade{storage};
			const auto disposed = FlowUi::test::disposeStorageAfterRetirement(
				facade, &operations, []() noexcept -> Result<renderer::TerminalDisposition> {
					return renderer::TerminalDisposition::NoNativeWork;
				});
			std::fputs("H03_STORAGE_SCOPED_SHUTDOWN_RETURNED\n", stderr);
			std::fflush(stderr);
			std::_Exit(disposed ? 89 : 88);
		} else if (std::string_view{name} == "failed-recording-fixture-shutdown") {
			FailingScopedStorage facade{storage};
			const auto disposed = operations.shutdownStorage(facade);
			std::fputs("H03_STORAGE_SCOPED_SHUTDOWN_RETURNED\n", stderr);
			std::fflush(stderr);
			std::_Exit(disposed ? 89 : 88);
		} else if (std::string_view{name} != "unauthorized-destructor")
			return 2;
	}
	return 3;
}

} // namespace

int main(int argumentCount, char** arguments) {
	if (argumentCount == 3 && std::string_view{arguments[1]} == "--fatal-case")
		return runStorageFatalCase(arguments[2]);
	FlowUi::test::Runner runner;
	runner.run("H03 Q02: terminal barrier races lock-free acceptance publication",
			   testTerminalQuiescenceRacesAcceptancePublication);
	runner.run("H03 S02 I03: authorized storage disposal covers incomplete initialization",
			   testAuthorizedPartialStorageDisposal);
	runner.run("H03 S01: empty no-argument shutdown and repeated disposal are harmless",
			   testEmptyNoArgumentShutdownIsIdempotent);
	runner.run("H03 I04 S03: terminal upload completion retains native staging until disposal",
			   testTerminalUploadResolutionRetainsNativeStaging);
	if constexpr (renderer::ActiveGraphicsTypes::supportsDirectMappedWrites)
		runner.run("H03 Q01: terminal barrier joins an unlocked mapped-buffer commit",
				   testTerminalQuiescenceJoinsActiveBufferCommit);
	runner.run("H03 S01-S03: terminal authority binds exact registry and live admissions",
			   testTerminalStorageAuthorizationAndBorrowers);
	runner.run("H03 Q01 Q04: pending write returns after terminal admission closes",
			   testTerminalPendingWritesReturnWithoutNewAdmission);
	runner.run("H03 Q02 S05: terminal barrier joins in-progress upload publication",
			   testTerminalQuiescenceJoinsExistingUploadPublication);
	runner.run("actual storage supports noninteger native families, uploads, writes and completion",
			   testRealStorageOnNonintegerNativeFamily);
	runner.run("unmapped CPU writes use the same admitted transfer and completion lane",
			   testUnmappedCpuWriteUsesAccountedTransfer);
	runner.run("actual storage supports selected image regions and exact binding acknowledgement",
			   testTextureBindingsAndImageRegionTransfer);
	runner.run("actual storage owns arbitrary typed native groups and dependencies",
			   testArbitraryTypedGroupOwnership);
	runner.run(
		"native groups reject foreign device domains and stale epochs before ownership transfer",
		testNativeGroupDomainValidation);
	runner.run("native_group_handle_provenance", testNativeGroupHandleProvenance);
	runner.run("snapshot_texture_frozen_backing", testSnapshotTextureFreezesExactBacking);
	runner.run("independent_offscreen_accounting_scopes", testIndependentOffscreenAccountingScopes);
	runner.run("independent_resource_job_and_readback_exclusion",
			   testIndependentResourceJobAndReadbackExclusion);
	runner.run("asynchronous_upload_authority_and_retention",
			   testAsynchronousUploadAuthorityAndRetention);
	runner.run("upload_preparation_ordering_and_proofs", testUploadPreparationOrderingAndProofs);
	runner.run("upload_failure_and_uncertain_receipt", testUploadFailureAndUncertainReceipt);
	runner.run("ordinary and terminal native teardown releases the broad metadata lock",
			   testNativeTeardownRunsOutsideMetadataLock);
	runner.run("native group admission accounts private costs and marks unavailable estimates",
			   testNativeGroupBudgetAndUnknownCosts);
	runner.run(
		"independent UI encoders preserve primary ownership and acknowledge exact target plans",
		testIndependentEncoderBindingSinks);
	runner.run("admitted transfer staging obeys GPU budget and remains observable during execution",
			   testTransferStagingBudgetAndObservation);
	runner.run("all native acceptance scopes return without allocation while the registry is held",
			   testAllAcceptedScopesReturnBeforeRegistryUnlock);
	runner.run("admission cells reuse peak storage and reject forged public-token authority",
			   testPooledAdmissionAndForgedAuthority);
	runner.run("immediate exact proof races pooled publication and foreign authorities stay intact",
			   testImmediateProofAndForeignAdmission);
	runner.run("foreign post-native commit consumes owners without false no-work release",
			   testForeignAcceptedAuthorityNeverAbortsOriginalWork);
	runner.run("uncertain acceptance and domain stop publish without waiting for the registry",
			   testQuarantineAndStopReturnBeforeRegistryUnlock);
	runner.run("immutable snapshots retain original atlas publication and image version through "
			   "exact proof",
			   testImmutableSnapshotPinsOriginalPublicationUntilPhysicalRetirement);
	runner.run(
		"immutable read observations survive source window closure in another consumer window",
		testImmutableObservationSurvivesSourceWindowClosure);
	runner.run("renderer-produced attachment and copy images are ready until an upload is queued",
		testRendererProducedImagesAreReadyUntilAnUploadIsQueued);
	return runner.finish();
}
