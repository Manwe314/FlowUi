#include "FlowUi/Private/Contracts/renderer/RendererCompletionProof.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/Vma.hpp"
#include "FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.hpp"
#include "HeadlessVulkanFixture.hpp"
#include "TestHarness.hpp"

#include <array>
#include <cstdlib>
#include <limits>
#include <new>
#include <thread>
#include <type_traits>
#include <utility>

namespace allocationProbe {

thread_local bool enabled = false;
thread_local bool failAllocations = false;
thread_local size_t allocationCount = 0;

void observeAllocation() {
	if (!enabled)
		return;
	++allocationCount;
	if (failAllocations)
		throw std::bad_alloc{};
}

class Scope final {
public:
	explicit Scope(bool shouldFail = false) noexcept {
		allocationCount = 0;
		failAllocations = shouldFail;
		enabled = true;
	}
	~Scope() noexcept {
		enabled = false;
		failAllocations = false;
	}
	Scope(const Scope&) = delete;
	Scope& operator=(const Scope&) = delete;
	[[nodiscard]] size_t count() const noexcept { return allocationCount; }
};

} // namespace allocationProbe

// Replace C++ allocation entry points for this executable only. Driver malloc
// traffic is outside this probe; no test allocation assertion runs while enabled.
void* operator new(size_t bytes) {
	allocationProbe::observeAllocation();
	if (void* memory = std::malloc(bytes == 0 ? 1 : bytes))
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

void* operator new(size_t bytes, std::align_val_t alignment) {
	allocationProbe::observeAllocation();
	const size_t alignmentBytes = static_cast<size_t>(alignment);
	const size_t requestedBytes = bytes == 0 ? alignmentBytes : bytes;
	const size_t remainder = requestedBytes % alignmentBytes;
	const size_t padding = remainder == 0 ? 0 : alignmentBytes - remainder;
	if (requestedBytes > std::numeric_limits<size_t>::max() - padding)
		throw std::bad_alloc{};
	if (void* memory = std::aligned_alloc(alignmentBytes, requestedBytes + padding))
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

namespace {

using namespace FlowUi::detail::storage;

static_assert(!std::is_copy_constructible_v<SubmissionReservation>);
static_assert(!std::is_copy_assignable_v<SubmissionReservation>);
static_assert(std::is_nothrow_move_constructible_v<SubmissionReservation>);
static_assert(std::is_nothrow_move_assignable_v<SubmissionReservation>);
static_assert(noexcept(std::declval<FlowStorageSystem&>().commitSubmission(
	std::declval<SubmissionReservation&&>(), std::declval<SubmissionToken>())));

[[nodiscard]] StorageConfig storageConfig() noexcept {
	StorageConfig config{};
	config.initialPersistentCpuBytes = 512;
	config.initialStringBytes = 256;
	config.initialDecodeScratchBytes = 128;
	config.initialUploadStagingBytes = 256;
	config.transientBytesPerFramePerWindow = 128;
	config.transientBytesPerWorker = 64;
	config.initialInstanceBytesPerFrame = 256;
	config.cpuSoftBudgetBytes = 1024 * 1024;
	config.gpuSoftBudgetBytes = 64 * 1024 * 1024;
	config.expectedBlobs = 4;
	config.expectedBuffers = 8;
	config.expectedImages = 4;
	config.expectedImageViews = 4;
	config.expectedSamplers = 4;
	config.expectedTextureViews = 4;
	config.expectedWindows = 2;
	config.expectedBindingsPerWindow = 4;
	return config;
}

[[nodiscard]] WindowStorageDesc windowDesc(uint32_t frameCount = 3) noexcept {
	WindowStorageDesc description{};
	description.framesInFlight = frameCount;
	description.workerCount = 1;
	description.initialTextureBindings = 1;
	description.maxTextureBindings = 4;
	description.transientBytesPerFrame = 128;
	description.transientBytesPerWorker = 64;
	return description;
}

[[nodiscard]] BufferDesc bufferDesc() noexcept {
	BufferDesc description{};
	description.size = 64;
	description.usage = BufferUsage::Storage;
	description.memory = MemoryPreference::HostVisible;
	description.access = AccessMode::CpuWrite;
	description.persistentlyMapped = true;
	return description;
}

[[nodiscard]] uint32_t nativeAllocationCount(FlowUi::test::HeadlessVulkanFixture& vulkan) noexcept {
	VmaTotalStatistics statistics{};
	vmaCalculateStatistics(vulkan.context().allocator, &statistics);
	return statistics.total.statistics.allocationCount;
}

[[nodiscard]] SubmissionReservation reserve(FlowStorageSystem& storage,
											const FrameReadLease& lease) {
	return FlowUi::test::requireValue(storage.reserveSubmission(lease));
}

[[nodiscard]] SubmissionToken accept(FlowStorageSystem& storage, const FrameReadLease& lease) {
	auto reservation = reserve(storage, lease);
	const auto token = reservation.submission();
	FLOWUI_CHECK(storage.commitSubmission(std::move(reservation), token));
	FLOWUI_CHECK(!reservation);
	return token;
}

template <typename Function>
void requireCompletionRejection(Function&& function) {
	try {
		std::forward<Function>(function)();
	} catch (const FlowUi::FlowUiException& exception) {
		FLOWUI_CHECK(exception.error().code == FlowUi::ErrorCode::StoragePublicationFailed);
		FLOWUI_CHECK(exception.error().site == FlowUi::ErrorSite::StorageNoteCompletion);
		return;
	}
	FLOWUI_CHECK(false);
}

void testStaleAndForeignLeases(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	FlowStorageSystem foreignStorage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup foreignStorageCleanup(foreignStorage, vulkan);
	vulkan.configureStorage(foreignStorage);
	storage.initialize(storageConfig());
	foreignStorage.initialize(storageConfig());
	storage.registerWindow(1, windowDesc());
	foreignStorage.registerWindow(1, windowDesc());
	FLOWUI_CHECK(!storage.reserveSubmission({}));
	const auto oldFrame = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 1});
	const auto staleLease = storage.sealFrame(oldFrame);
	storage.cancelFrame(oldFrame);
	FLOWUI_CHECK(!storage.reserveSubmission(staleLease));
	const auto foreignOldFrame = foreignStorage.beginFrame(1, {.frameSlot = 0, .frameNumber = 1});
	const auto foreignStaleLease = foreignStorage.sealFrame(foreignOldFrame);
	foreignStorage.cancelFrame(foreignOldFrame);
	FLOWUI_CHECK(!foreignStorage.reserveSubmission(foreignStaleLease));
	const auto frame = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 2});
	const auto lease = storage.sealFrame(frame);
	const auto foreignFrame = foreignStorage.beginFrame(1, {.frameSlot = 0, .frameNumber = 2});
	const auto foreignLease = foreignStorage.sealFrame(foreignFrame);
	FLOWUI_CHECK(frame.epoch == foreignFrame.epoch);
	FLOWUI_CHECK(lease.leaseId == foreignLease.leaseId);
	FLOWUI_CHECK(frame.domainIdentity != foreignFrame.domainIdentity);
	FLOWUI_CHECK(storage.managerFrameView(frame));
	FLOWUI_CHECK(foreignStorage.managerFrameView(foreignFrame));
	FLOWUI_CHECK(!storage.managerFrameView(foreignFrame));
	FLOWUI_CHECK(!foreignStorage.managerFrameView(frame));
	FLOWUI_CHECK(!storage.reserveSubmission(foreignLease));
	FLOWUI_CHECK(!foreignStorage.reserveSubmission(lease));
	FLOWUI_CHECK(storage.readView(lease).valid());
	auto reservation = reserve(storage, lease);
	FLOWUI_CHECK(reservation.submission().serial == 1);
	FLOWUI_CHECK(storage.abortSubmission(std::move(reservation)));
	storage.cancelFrame(frame);
	foreignStorage.cancelFrame(foreignFrame);
}

void testMoveAndSingleUse(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(storageConfig());
	storage.registerWindow(1, windowDesc());
	const auto frame = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 1});
	const auto lease = storage.sealFrame(frame);
	auto source = reserve(storage, lease);
	const auto identity = source.submission();
	SubmissionReservation moved{std::move(source)};
	FLOWUI_CHECK(!source);
	FLOWUI_CHECK(moved.submission() == identity);
	FLOWUI_CHECK(moved.readLeaseId() == lease.leaseId);
	SubmissionReservation assigned;
	assigned = std::move(moved);
	FLOWUI_CHECK(!moved);
	FLOWUI_CHECK(assigned.submission() == identity);
	FLOWUI_CHECK(!storage.reserveSubmission(lease));
	FLOWUI_CHECK(!storage.abortSubmission(std::move(source)));
	FLOWUI_CHECK(storage.abortSubmission(std::move(assigned)));
	FLOWUI_CHECK(!assigned);
	FLOWUI_CHECK(!storage.abortSubmission(std::move(assigned)));
	FLOWUI_CHECK(storage.readView(lease).valid());
	auto retry = reserve(storage, lease);
	FLOWUI_CHECK(retry.submission().serial == identity.serial + 1);
	FLOWUI_CHECK(storage.abortSubmission(std::move(retry)));
	storage.cancelFrame(frame);
}

void testAbortedHole(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(storageConfig());
	storage.registerWindow(1, windowDesc());
	const auto firstFrame = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 1});
	const auto first = accept(storage, storage.sealFrame(firstFrame));
	const auto abortedFrame = storage.beginFrame(1, {.frameSlot = 1, .frameNumber = 1});
	auto aborted = reserve(storage, storage.sealFrame(abortedFrame));
	const auto noWork = aborted.submission();
	FLOWUI_CHECK(storage.abortSubmission(std::move(aborted)));
	storage.cancelFrame(abortedFrame);
	const auto lastFrame = storage.beginFrame(1, {.frameSlot = 2, .frameNumber = 1});
	const auto last = accept(storage, storage.sealFrame(lastFrame));
	FLOWUI_CHECK(noWork.serial == first.serial + 1);
	FLOWUI_CHECK(last.serial == noWork.serial + 1);
	requireCompletionRejection([&] {
		storage.noteCompleted(
			::FlowUi::detail::renderer::CompletionProofAuthority::observe(noWork));
	});
	storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(last));
	FLOWUI_CHECK(storage.completedSerial() == 0);
	storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(first));
	FLOWUI_CHECK(storage.completedSerial() == last.serial);
	const auto reused = storage.beginFrame(1, {.frameSlot = 1, .frameNumber = 2});
	storage.cancelFrame(reused);
}

void testOutOfOrderSlotReuse(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(storageConfig());
	storage.registerWindow(1, windowDesc(1));
	storage.registerWindow(2, windowDesc(1));
	const auto firstFrame = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 1});
	const auto first = accept(storage, storage.sealFrame(firstFrame));
	const auto secondFrame = storage.beginFrame(2, {.frameSlot = 0, .frameNumber = 1});
	const auto second = accept(storage, storage.sealFrame(secondFrame));
	storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(second));
	FLOWUI_CHECK(storage.completedSerial() == 0);
	const auto reused = storage.beginFrame(2, {.frameSlot = 0, .frameNumber = 2});
	FLOWUI_CHECK(reused.epoch != secondFrame.epoch);
	FLOWUI_CHECK_THROWS(storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 2}));
	storage.cancelFrame(reused);
	storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(first));
	FLOWUI_CHECK(storage.completedSerial() == second.serial);
}

void testReceiptQuarantine(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	for (uint32_t mismatch = 0; mismatch < 3; ++mismatch) {
		FlowStorageSystem storage{vulkan.resourceOps()};
		FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
		vulkan.configureStorage(storage);
		storage.initialize(storageConfig());
		storage.registerWindow(1, windowDesc());
		storage.registerWindow(2, windowDesc());
		const auto baselineAllocations = nativeAllocationCount(vulkan);
		const auto buffer = storage.createBuffer(bufferDesc());
		const auto frame = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 1});
		storage.trackUse(frame, buffer);
		storage.releaseBuffer(buffer);
		auto reservation = reserve(storage, storage.sealFrame(frame));
		auto receipt = reservation.submission();
		if (mismatch == 0)
			++receipt.domainIdentity;
		else if (mismatch == 1)
			++receipt.domainEpoch;
		else
			++receipt.completionLane;
		const auto committed = storage.commitSubmission(std::move(reservation), receipt);
		FLOWUI_CHECK(!committed);
		FLOWUI_CHECK(committed.error().site == FlowUi::ErrorSite::StorageNoteSubmission);
		FLOWUI_CHECK(!reservation);
		storage.cancelFrame(frame);
		FLOWUI_CHECK(
			storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
		FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations + 1);
		FLOWUI_CHECK_THROWS(storage.beginFrame(2, {.frameSlot = 0, .frameNumber = 1}));
		FLOWUI_CHECK(storage.completedSerial() == 0);
		FLOWUI_CHECK(vulkan.shutdownStorage(storage));
		FLOWUI_CHECK(
			!storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
		FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations);
	}
}

void testInvalidCompletionProofs(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(storageConfig());
	storage.registerWindow(1, windowDesc());
	const auto frame = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 1});
	const auto accepted = accept(storage, storage.sealFrame(frame));
	std::array<SubmissionToken, 6> invalid{};
	invalid.fill(accepted);
	++invalid[0].domainIdentity;
	++invalid[1].domainEpoch;
	++invalid[2].completionLane;
	++invalid[3].serial;
	++invalid[4].window;
	++invalid[5].frameSlot;
	for (const auto proof : invalid) {
		requireCompletionRejection([&] {
			storage.noteCompleted(
				::FlowUi::detail::renderer::CompletionProofAuthority::observe(proof));
		});
		FLOWUI_CHECK(storage.completedSerial() == 0);
	}
	FLOWUI_CHECK_THROWS(storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 2}));
	storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(accepted));
	FLOWUI_CHECK(storage.completedSerial() == accepted.serial);
	requireCompletionRejection([&] {
		storage.noteCompleted(
			::FlowUi::detail::renderer::CompletionProofAuthority::observe(accepted));
	});
	const auto reused = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 2});
	storage.cancelFrame(reused);
}

void testDroppedReservationRetainsResources(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(storageConfig());
	storage.registerWindow(1, windowDesc());
	const auto baselineAllocations = nativeAllocationCount(vulkan);
	const auto buffer = storage.createBuffer(bufferDesc());
	const auto frame = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 1});
	storage.trackUse(frame, buffer);
	storage.releaseBuffer(buffer);
	const auto lease = storage.sealFrame(frame);
	SubmissionToken token;
	{
		auto reservation = reserve(storage, lease);
		token = reservation.submission();
	}
	storage.cancelFrame(frame);
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations + 1);
	FLOWUI_CHECK(!storage.reserveSubmission(lease));
	FLOWUI_CHECK_THROWS(storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 2}));
	requireCompletionRejection([&] {
		storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(token));
	});
	FLOWUI_CHECK(vulkan.shutdownStorage(storage));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations);
	FLOWUI_CHECK(vulkan.shutdownStorage(storage));
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations);
}

void testUncertainAcceptanceQuarantines(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(storageConfig());
	storage.registerWindow(1, windowDesc());
	storage.registerWindow(2, windowDesc());
	const auto baselineAllocations = nativeAllocationCount(vulkan);
	const auto buffer = storage.createBuffer(bufferDesc());
	const auto frame = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 1});
	storage.trackUse(frame, buffer);
	storage.releaseBuffer(buffer);
	auto reservation = reserve(storage, storage.sealFrame(frame));
	const auto token = reservation.submission();
	storage.quarantineSubmission(std::move(reservation));
	FLOWUI_CHECK(!reservation);
	storage.cancelFrame(frame);
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations + 1);
	FLOWUI_CHECK_THROWS(storage.beginFrame(2, {.frameSlot = 0, .frameNumber = 1}));
	requireCompletionRejection([&] {
		storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(token));
	});
	FLOWUI_CHECK(storage.completedSerial() == 0);
	FLOWUI_CHECK(vulkan.shutdownStorage(storage));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations);
}

void testAcceptedResourceRetirement(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(storageConfig());
	storage.registerWindow(1, windowDesc());
	const auto baselineAllocations = nativeAllocationCount(vulkan);
	const auto buffer = storage.createBuffer(bufferDesc());
	const auto frame = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 1});
	const std::array uses{ResourceUse{ResourceKind::GpuBuffer, buffer.packed()},
						  ResourceUse{ResourceKind::GpuBuffer, buffer.packed()}};
	storage.trackUses(frame, uses);
	storage.releaseBuffer(buffer);
	const auto accepted = accept(storage, storage.sealFrame(frame));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations + 1);
	storage.collect();
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations + 1);
	const auto unrelated = storage.createBuffer(bufferDesc());
	FLOWUI_CHECK(unrelated.index != buffer.index);
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations + 2);
	storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(accepted));
	storage.collect();
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations + 1);
	const auto reused = storage.createBuffer(bufferDesc());
	FLOWUI_CHECK(reused.index == buffer.index);
	FLOWUI_CHECK(reused.generation != buffer.generation);
	storage.releaseBuffer(unrelated);
	storage.releaseBuffer(reused);
	storage.collect();
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations);
}

void testCommitDoesNotAllocate(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(storageConfig());
	storage.registerWindow(1, windowDesc());
	const auto baselineAllocations = nativeAllocationCount(vulkan);
	std::array<BufferHandle, 32> buffers{};
	for (auto& buffer : buffers)
		buffer = storage.createBuffer(bufferDesc());
	const auto frame = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 1});
	for (const auto buffer : buffers) {
		storage.trackUse(frame, buffer);
		storage.releaseBuffer(buffer);
	}
	auto reservation = reserve(storage, storage.sealFrame(frame));
	const auto receipt = reservation.submission();
	FlowUi::Status committed;
	size_t commitAllocationCount = 0;
	{
		allocationProbe::Scope probe;
		committed = storage.commitSubmission(std::move(reservation), receipt);
		commitAllocationCount = probe.count();
	}
	FLOWUI_CHECK(committed);
	FLOWUI_CHECK(commitAllocationCount == 0);
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations + buffers.size());
	storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(receipt));
	storage.collect();
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations);
}

void testConcurrentReservationCapacity(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(storageConfig());
	storage.registerWindow(1, windowDesc());
	storage.registerWindow(2, windowDesc());
	const auto baselineAllocations = nativeAllocationCount(vulkan);
	std::array<BufferHandle, 16> tracked{};
	std::array<BufferHandle, 128> unrelated{};
	for (auto& buffer : tracked)
		buffer = storage.createBuffer(bufferDesc());
	for (auto& buffer : unrelated)
		buffer = storage.createBuffer(bufferDesc());
	const auto firstFrame = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 1});
	const auto secondFrame = storage.beginFrame(2, {.frameSlot = 0, .frameNumber = 1});
	for (size_t bufferIndex = 0; bufferIndex < tracked.size(); ++bufferIndex) {
		storage.trackUse(bufferIndex < tracked.size() / 2 ? firstFrame : secondFrame,
						 tracked[bufferIndex]);
		storage.releaseBuffer(tracked[bufferIndex]);
	}
	auto first = reserve(storage, storage.sealFrame(firstFrame));
	auto second = reserve(storage, storage.sealFrame(secondFrame));
	const auto firstToken = first.submission();
	const auto secondToken = second.submission();
	for (const auto buffer : unrelated)
		storage.releaseBuffer(buffer);
	FlowUi::Status firstCommit;
	FlowUi::Status secondCommit;
	size_t commitAllocations = 0;
	{
		allocationProbe::Scope probe{true};
		secondCommit = storage.commitSubmission(std::move(second), secondToken);
		firstCommit = storage.commitSubmission(std::move(first), firstToken);
		commitAllocations = probe.count();
	}
	FLOWUI_CHECK(firstCommit);
	FLOWUI_CHECK(secondCommit);
	FLOWUI_CHECK(commitAllocations == 0);
	storage.collect();
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations + tracked.size());
	size_t completionAllocations = 0;
	SubmissionSerial watermarkAfterSecond = 0;
	{
		allocationProbe::Scope probe{true};
		storage.noteCompleted(
			::FlowUi::detail::renderer::CompletionProofAuthority::observe(secondToken));
		watermarkAfterSecond = storage.completedSerial();
		storage.noteCompleted(
			::FlowUi::detail::renderer::CompletionProofAuthority::observe(firstToken));
		completionAllocations = probe.count();
	}
	FLOWUI_CHECK(watermarkAfterSecond == 0);
	FLOWUI_CHECK(completionAllocations == 0);
	FLOWUI_CHECK(storage.completedSerial() == secondToken.serial);
	storage.collect();
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations);
}

void testMoveAssignmentRetainsAbandonedAttempt(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(storageConfig());
	storage.registerWindow(1, windowDesc());
	storage.registerWindow(2, windowDesc());
	const auto baselineAllocations = nativeAllocationCount(vulkan);
	const auto firstBuffer = storage.createBuffer(bufferDesc());
	const auto secondBuffer = storage.createBuffer(bufferDesc());
	const auto firstFrame = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 1});
	const auto secondFrame = storage.beginFrame(2, {.frameSlot = 0, .frameNumber = 1});
	storage.trackUse(firstFrame, firstBuffer);
	storage.trackUse(secondFrame, secondBuffer);
	storage.releaseBuffer(firstBuffer);
	storage.releaseBuffer(secondBuffer);
	auto destination = reserve(storage, storage.sealFrame(firstFrame));
	auto source = reserve(storage, storage.sealFrame(secondFrame));
	const auto abandonedToken = destination.submission();
	const auto retainedToken = source.submission();
	destination = std::move(source);
	FLOWUI_CHECK(!source);
	FLOWUI_CHECK(destination.submission() == retainedToken);
	storage.cancelFrame(firstFrame);
	storage.cancelFrame(secondFrame);
	FLOWUI_CHECK(
		storage.validateHandle(ResourceKind::GpuBuffer, firstBuffer.index, firstBuffer.generation));
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::GpuBuffer, secondBuffer.index,
										secondBuffer.generation));
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations + 2);
	FLOWUI_CHECK_THROWS(storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 2}));
	FLOWUI_CHECK_THROWS(storage.beginFrame(2, {.frameSlot = 0, .frameNumber = 2}));
	FLOWUI_CHECK(storage.abortSubmission(std::move(destination)));
	storage.cancelFrame(secondFrame);
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, secondBuffer.index,
										 secondBuffer.generation));
	FLOWUI_CHECK(
		storage.validateHandle(ResourceKind::GpuBuffer, firstBuffer.index, firstBuffer.generation));
	requireCompletionRejection([&] {
		storage.noteCompleted(
			::FlowUi::detail::renderer::CompletionProofAuthority::observe(abandonedToken));
	});
	FLOWUI_CHECK(storage.completedSerial() == 0);
	FLOWUI_CHECK(vulkan.shutdownStorage(storage));
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baselineAllocations);
}

void testReservationAllocationFailure(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	auto configuration = storageConfig();
	configuration.initial_capacities.values[static_cast<size_t>(
		FlowUi::detail::InitialCapacityTarget::storage_completed_submissions)] = 1;
	storage.initialize(configuration);
	storage.registerWindow(1, windowDesc());
	const auto firstFrame = storage.beginFrame(1, {.frameSlot = 0, .frameNumber = 1});
	const auto first = accept(storage, storage.sealFrame(firstFrame));
	const auto nextFrame = storage.beginFrame(1, {.frameSlot = 1, .frameNumber = 1});
	const auto lease = storage.sealFrame(nextFrame);
	size_t failedAllocationCount = 0;
	const auto failed = [&] {
		allocationProbe::Scope probe{true};
		auto result = storage.reserveSubmission(lease);
		failedAllocationCount = probe.count();
		return result;
	}();
	FLOWUI_CHECK(!failed);
	FLOWUI_CHECK(failedAllocationCount > 0);
	FLOWUI_CHECK(storage.readView(lease).valid());
	auto retry = reserve(storage, lease);
	FLOWUI_CHECK(retry.submission().serial == first.serial + 1);
	FLOWUI_CHECK(storage.abortSubmission(std::move(retry)));
	storage.cancelFrame(nextFrame);
	storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(first));
	FLOWUI_CHECK(storage.completedSerial() == first.serial + 1);
}

void testTransferCompletionSharesLane(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(storageConfig());
	std::array<std::byte, 4> bytes{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}};
	auto description = bufferDesc();
	description.usage = description.usage | BufferUsage::TransferDestination;
	const auto destination = storage.createBuffer(description);
	const auto source = storage.createBlob(bytes, 0);
	const auto upload = storage.enqueueUpload({.byteCount = bytes.size(),
											   .source = source,
											   .destinationBuffer = destination,
											   .destination = UploadDestination::Buffer});
	storage.flushUploads();
	FLOWUI_CHECK(storage.uploadState(upload) == ResourceState::Ready);
	FLOWUI_CHECK(storage.completedSerial() == 1);
	storage.registerWindow(1, windowDesc());
	const auto frame = storage.beginFrame(1, {.frameNumber = 1});
	auto reservation = reserve(storage, storage.sealFrame(frame));
	FLOWUI_CHECK(reservation.submission().serial == 2);
	FLOWUI_CHECK(storage.abortSubmission(std::move(reservation)));
	storage.cancelFrame(frame);
	FLOWUI_CHECK(storage.completedSerial() == 2);
	storage.releaseBuffer(destination);
	storage.releaseBlob(source);
	storage.collect();
}

void testTransferRejectionReleasesInterests(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	using namespace FlowUi::detail::renderer;
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	storage.initialize(storageConfig());
	storage.setTransferExecutor(
		{nullptr, +[](void*, VulkanTransferPayload&, SubmissionToken token) noexcept {
			 return TransferExecutionResult{
				 FlowUi::makeError(FlowUi::ErrorCode::ResourceCreationFailed,
								   FlowUi::ErrorSite::ResourceFlushUploads, token.serial),
				 TransferExecutionState::RejectedNoWork};
		 }});
	const auto baseline = nativeAllocationCount(vulkan);
	const std::array<std::byte, 4> bytes{};
	auto description = bufferDesc();
	description.usage = description.usage | BufferUsage::TransferDestination;
	const auto destination = storage.createBuffer(description);
	const auto source = storage.createBlob(bytes, 0);
	const auto upload = storage.enqueueUpload({.byteCount = bytes.size(),
											   .source = source,
											   .destinationBuffer = destination,
											   .destination = UploadDestination::Buffer});
	storage.releaseBuffer(destination);
	storage.releaseBlob(source);
	FLOWUI_CHECK_THROWS(storage.flushUploads());
	FLOWUI_CHECK(storage.uploadState(upload) == ResourceState::Failed);
	FLOWUI_CHECK(storage.completedSerial() == 1);
	storage.collect();
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baseline);
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, destination.index,
										 destination.generation));
	FLOWUI_CHECK(storage.readBlob(source).empty());
}

void testTransferUncertaintyRetainsInterests(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	using namespace FlowUi::detail::renderer;
	const auto baseline = nativeAllocationCount(vulkan);
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	storage.initialize(storageConfig());
	storage.setTransferExecutor(
		{nullptr, +[](void*, VulkanTransferPayload&, SubmissionToken token) noexcept {
			 return TransferExecutionResult{
				 FlowUi::makeError(FlowUi::ErrorCode::VulkanDeviceLost,
								   FlowUi::ErrorSite::ResourceFlushUploads, token.serial),
				 TransferExecutionState::Uncertain};
		 }});
	const std::array<std::byte, 4> bytes{};
	auto description = bufferDesc();
	description.usage = description.usage | BufferUsage::TransferDestination;
	const auto destination = storage.createBuffer(description);
	const auto source = storage.createBlob(bytes, 0);
	const auto upload = storage.enqueueUpload({.byteCount = bytes.size(),
											   .source = source,
											   .destinationBuffer = destination,
											   .destination = UploadDestination::Buffer});
	storage.releaseBuffer(destination);
	storage.releaseBlob(source);
	FLOWUI_CHECK_THROWS(storage.flushUploads());
	FLOWUI_CHECK(storage.completedSerial() == 0);
	FLOWUI_CHECK(storage.uploadState(upload) == ResourceState::Uploading);
	storage.collect();
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baseline + 2);
	FLOWUI_CHECK(storage.readBlob(source).size() == bytes.size());
	FLOWUI_CHECK(
		storage.validateHandle(ResourceKind::GpuBuffer, destination.index, destination.generation));
	FLOWUI_CHECK(vulkan.shutdownStorage(storage));
	FLOWUI_CHECK(nativeAllocationCount(vulkan) == baseline);
}

void testAtlasAliasPhysicalUploadAdmission(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	storage.initialize(storageConfig());
	storage.registerWindow(1u, windowDesc(2u));
	const auto image = storage.createImage({.width = 1u,
											.height = 1u,
											.layers = 1u,
											.format = PixelFormat::Rgba8Unorm,
											.type = ImageType::Image2DArray});
	const auto view =
		storage.createImageView(image, {.type = ImageType::Image2DArray, .arrayLayerCount = 1u});
	const auto sampler = storage.acquireSampler({});
	const auto atlas = storage.createAnonymousTexture({.imageView = view, .sampler = sampler});
	const std::array bytes{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{255}};
	const auto source = storage.createBlob(bytes, 0u);
	const auto upload = storage.enqueueUpload({.byteCount = bytes.size(),
											   .imageRegion = {.width = 1u, .height = 1u},
											   .source = source,
											   .destinationImage = image,
											   .releaseSourceWhenComplete = true});
	const auto frame = storage.beginFrame(1u, {.frameSlot = 0u, .frameNumber = 1u});
	FLOWUI_CHECK(storage.uploadState(upload) == ResourceState::Queued);
	const std::array exactUses{useOf(atlas), useOf(view), useOf(sampler), useOf(image)};
	storage.trackUses(frame, exactUses);
	const auto queuedSource = FlowUi::test::requireValue(storage.nativeTextureSource(atlas));
	FLOWUI_CHECK(queuedSource.unacceptedTransfers == 1u);
	FLOWUI_CHECK_THROWS(storage.sealFrame(frame));
	auto preparation = FlowUi::test::requireValue(storage.prepareUpload());
	FLOWUI_CHECK(preparation.has_value());
	FLOWUI_CHECK_THROWS(storage.sealFrame(frame));
	const auto receipt = preparation->submission();
	struct FenceOwner {
		VkDevice device;
		VkFence fence = VK_NULL_HANDLE;
		~FenceOwner() noexcept {
			if (fence)
				vkDestroyFence(device, fence, nullptr);
		}
	} uploadFence{vulkan.context().device};
	VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
	FLOWUI_CHECK(vkCreateFence(uploadFence.device, &fenceInfo, nullptr, &uploadFence.fence) ==
				 VK_SUCCESS);
	const VkCommandBuffer commandBuffer = preparation->payload()->commandBuffer();
	VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
	submit.commandBufferCount = 1u;
	submit.pCommandBuffers = &commandBuffer;
	FLOWUI_CHECK(vkQueueSubmit(vulkan.context().graphicsQ, 1u, &submit, uploadFence.fence) ==
				 VK_SUCCESS);
	FLOWUI_CHECK(storage.commitUpload(std::move(*preparation), receipt));
	const auto accepted = FlowUi::test::requireValue(storage.nativeTextureSource(atlas));
	FLOWUI_CHECK(accepted.state == ResourceState::Uploading);
	FLOWUI_CHECK(accepted.pendingTransfers == 1u && accepted.unacceptedTransfers == 0u);
	FLOWUI_CHECK(accepted.imageView == view && accepted.sampler == sampler);
	FLOWUI_CHECK(accepted.publicationRevision == storage.textureMetadata(atlas).revision);
	FLOWUI_CHECK(storage.uploadState(upload) == ResourceState::Uploading);
	FLOWUI_CHECK(storage.completedSerial() == 0u);
	FLOWUI_CHECK(storage.sealFrame(frame).valid());
	FLOWUI_CHECK_THROWS(storage.trackUses(frame, exactUses));
	storage.cancelFrame(frame);
	FLOWUI_CHECK(vkWaitForFences(uploadFence.device, 1u, &uploadFence.fence, VK_TRUE, UINT64_MAX) ==
				 VK_SUCCESS);
	storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(receipt));
	FLOWUI_CHECK(storage.uploadState(upload) == ResourceState::Ready);
	const auto nextFrame = storage.beginFrame(1u, {.frameSlot = 1u, .frameNumber = 2u});
	FLOWUI_CHECK(FlowUi::test::requireValue(storage.nativeTextureSource(atlas)).state ==
				 ResourceState::Ready);
	const auto frozen = FlowUi::test::requireValue(storage.snapshotTexture(atlas));
	FLOWUI_CHECK(frozen != atlas);
	FLOWUI_CHECK(FlowUi::test::requireValue(storage.nativeTextureSource(frozen)).imageView ==
				 accepted.imageView);
	FLOWUI_CHECK(!storage.nativeTextureSource({}));
	FLOWUI_CHECK(!storage.nativeTextureSource(TextureHandle{atlas.index, atlas.generation + 1u}));
	storage.cancelFrame(nextFrame);
	storage.releaseAnonymousTexture(frozen);
	storage.releaseAnonymousTexture(atlas);
	storage.releaseImageView(view);
	storage.releaseSampler(sampler);
	storage.releaseImage(image);
	storage.collect();
}

struct NativeGroupObservation {
	FlowStorageSystem* storage = nullptr;
	int* destroyed = nullptr;
	bool queryFromWorker = false;
	~NativeGroupObservation() noexcept {
		if (queryFromWorker) {
			std::thread worker([this] { static_cast<void>(storage->completedSerial()); });
			worker.join();
		}
		++*destroyed;
	}
};

struct CpuNativeGroup {
	std::unique_ptr<NativeGroupObservation> object;
};

struct OtherNativeGroup {
	std::unique_ptr<NativeGroupObservation> object;
};

struct DescriptorSetOwner final {
	std::array<VkDescriptorSet, 2> sets{};
	VkDevice device = VK_NULL_HANDLE;
	VkDescriptorPool pool = VK_NULL_HANDLE;
	VkDescriptorSetLayout layout = VK_NULL_HANDLE;

	explicit DescriptorSetOwner(VkDevice nativeDevice) : device(nativeDevice) {
		VkDescriptorSetLayoutBinding binding{};
		binding.binding = 0u;
		binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		binding.descriptorCount = 4u;
		binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
		VkDescriptorSetLayoutCreateInfo layoutInfo{
			VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
		layoutInfo.bindingCount = 1u;
		layoutInfo.pBindings = &binding;
		FLOWUI_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layout) ==
					 VK_SUCCESS);
		try {
			const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8u};
			VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
			poolInfo.maxSets = 2u;
			poolInfo.poolSizeCount = 1u;
			poolInfo.pPoolSizes = &poolSize;
			FLOWUI_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool) == VK_SUCCESS);
			const std::array layouts{layout, layout};
			VkDescriptorSetAllocateInfo allocateInfo{
				VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
			allocateInfo.descriptorPool = pool;
			allocateInfo.descriptorSetCount = 2u;
			allocateInfo.pSetLayouts = layouts.data();
			FLOWUI_CHECK(vkAllocateDescriptorSets(device, &allocateInfo, sets.data()) ==
						 VK_SUCCESS);
		} catch (...) {
			if (pool)
				vkDestroyDescriptorPool(device, pool, nullptr);
			vkDestroyDescriptorSetLayout(device, layout, nullptr);
			throw;
		}
	}
	~DescriptorSetOwner() noexcept {
		vkDestroyDescriptorPool(device, pool, nullptr);
		vkDestroyDescriptorSetLayout(device, layout, nullptr);
	}
	DescriptorSetOwner(const DescriptorSetOwner&) = delete;
	DescriptorSetOwner& operator=(const DescriptorSetOwner&) = delete;
};

struct DescriptorSetGroup {
	std::unique_ptr<DescriptorSetOwner> owner;
};

void testAlternateBindingPartialAcknowledgement(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	storage.initialize(storageConfig());
	storage.registerWindow(1u, windowDesc(2u));
	struct TextureResources {
		TextureHandle texture;
		ImageHandle image;
		ImageViewHandle view;
	};
	const auto createTexture = [&]() {
		const auto image =
			storage.createImage({.width = 1u, .height = 1u, .usage = ImageUsage::Sampled});
		const auto view = storage.createImageView(image, {});
		const auto sampler = storage.acquireSampler({});
		const auto texture =
			storage.createAnonymousTexture({.imageView = view, .sampler = sampler});
		storage.releaseImageView(view);
		storage.releaseSampler(sampler);
		storage.releaseImage(image);
		return TextureResources{texture, image, view};
	};
	const auto fallback = createTexture();
	storage.setFallbackTexture(fallback.texture);
	const auto firstTexture = createTexture();
	const auto primaryGroup = FlowUi::test::requireValue(storage.adoptNativeGroup(
		DescriptorSetGroup{std::make_unique<DescriptorSetOwner>(vulkan.context().device)}, {}, 1u));
	const auto primary = storage.createRendererBinding(
		{.window = 1u, .owner = useOf(primaryGroup), .framesInFlight = 2u, .bindingCapacity = 4u});
	const auto additionalGroup = FlowUi::test::requireValue(storage.adoptNativeGroup(
		DescriptorSetGroup{std::make_unique<DescriptorSetOwner>(vulkan.context().device)}, {}, 1u));
	const auto additional = storage.createRendererBinding({.window = 1u,
														   .owner = useOf(additionalGroup),
														   .framesInFlight = 2u,
														   .bindingCapacity = 4u,
														   .activateForWindow = false});
	const auto* primaryNative = storage.nativeGroup(primaryGroup);
	const auto* additionalNative = storage.nativeGroup(additionalGroup);
	FLOWUI_CHECK(primaryNative && additionalNative);
	storage.releaseNativeGroup(primaryGroup);
	storage.releaseNativeGroup(additionalGroup);
	const auto writeBindings = [&](VkDescriptorSet target,
								   std::span<const DescriptorWriteRecord> records) {
		std::array<VkDescriptorImageInfo, 4> images{};
		std::array<VkWriteDescriptorSet, 4> writes{};
		FLOWUI_CHECK(records.size() <= writes.size());
		for (size_t recordIndex = 0u; recordIndex < records.size(); ++recordIndex) {
			images[recordIndex] = {records[recordIndex].nativeSampler,
								   records[recordIndex].nativeImageView,
								   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
			writes[recordIndex] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
								   .dstSet = target,
								   .dstBinding = 0u,
								   .dstArrayElement = records[recordIndex].descriptorIndex,
								   .descriptorCount = 1u,
								   .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
								   .pImageInfo = &images[recordIndex]};
		}
		vkUpdateDescriptorSets(vulkan.context().device, static_cast<uint32_t>(records.size()),
							   writes.data(), 0u, nullptr);
	};
	const auto frame = storage.beginFrame(1u, {.frameSlot = 0u, .frameNumber = 1u});
	const std::array requested{firstTexture.texture};
	const auto primaryPlan = storage.prepareTextureBindings(frame, requested);
	FLOWUI_CHECK(primaryPlan.targetBundle == primary && primaryPlan.dirtyBindings.size() == 2u);
	writeBindings(primaryNative->owner->sets[0], primaryPlan.dirtyBindings);
	storage.acknowledgeTextureBindings(frame, primaryPlan.dirtyBindings);
	const auto additionalPlan = storage.prepareTextureBindings(frame, requested, additional);
	FLOWUI_CHECK(additionalPlan.dirtyBindings.size() == 2u);
	const auto applied = additionalPlan.dirtyBindings.first(1u);
	FLOWUI_CHECK(applied[0].descriptorIndex == 0u);
	writeBindings(additionalNative->owner->sets[0], applied);
	storage.acknowledgeTextureBindings(frame, applied, additional);
	FLOWUI_CHECK_THROWS(
		storage.acknowledgeTextureBindings(frame, primaryPlan.dirtyBindings, additional));
	storage.releaseAnonymousTexture(firstTexture.texture);
	storage.cancelFrame(frame);
	storage.collect();
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::ImageView, firstTexture.view.index,
										firstTexture.view.generation));
	storage.releaseRendererBinding(primary);
	storage.collect();
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::ImageView, firstTexture.view.index,
										 firstTexture.view.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuImage, firstTexture.image.index,
										 firstTexture.image.generation));
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::RendererBinding, additional.index,
										additional.generation));
	const auto secondTexture = createTexture();
	const auto retryFrame = storage.beginFrame(1u, {.frameSlot = 0u, .frameNumber = 2u});
	const std::array retryRequested{secondTexture.texture};
	const auto retry = storage.prepareTextureBindings(retryFrame, retryRequested, additional);
	FLOWUI_CHECK(retry.dirtyBindings.size() == 1u);
	FLOWUI_CHECK(retry.dirtyBindings[0].descriptorIndex != 0u);
	writeBindings(additionalNative->owner->sets[0], retry.dirtyBindings);
	storage.acknowledgeTextureBindings(retryFrame, retry.dirtyBindings, additional);
	storage.acknowledgeTextureBindings(retryFrame, retry.dirtyBindings, additional);
	storage.releaseAnonymousTexture(secondTexture.texture);
	storage.cancelFrame(retryFrame);
	storage.collect();
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::ImageView, secondTexture.view.index,
										secondTexture.view.generation));
	storage.releaseRendererBinding(additional);
	storage.collect();
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::ImageView, secondTexture.view.index,
										 secondTexture.view.generation));
	storage.releaseAnonymousTexture(fallback.texture);
}

void testTypedNativeGroups(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(storageConfig());
	storage.registerWindow(1, windowDesc());
	int destroyed = 0;
	const auto buffer = storage.createBuffer(bufferDesc());
	CpuNativeGroup candidate{std::make_unique<NativeGroupObservation>()};
	candidate.object->storage = &storage;
	candidate.object->destroyed = &destroyed;
	candidate.object->queryFromWorker = true;
	const std::array childDependencies{useOf(buffer), useOf(buffer)};
	const auto child = FlowUi::test::requireValue(
		storage.adoptNativeGroup(std::move(candidate), childDependencies));
	FLOWUI_CHECK(!candidate.object);
	FLOWUI_CHECK(storage.nativeGroup(child) && storage.nativeGroup(child)->object);
	const NativeObjectGroupHandle<OtherNativeGroup> wrongType{child.registration};
	FLOWUI_CHECK(storage.nativeGroup(wrongType) == nullptr);
	CpuNativeGroup parentCandidate{std::make_unique<NativeGroupObservation>()};
	parentCandidate.object->storage = &storage;
	parentCandidate.object->destroyed = &destroyed;
	const std::array parentDependencies{useOf(child)};
	const auto parent = FlowUi::test::requireValue(
		storage.adoptNativeGroup(std::move(parentCandidate), parentDependencies));
	const auto frame = storage.beginFrame(1, {.frameNumber = 1});
	const std::array uses{useOf(parent), useOf(parent)};
	storage.trackUses(frame, uses);
	storage.releaseNativeGroup(parent);
	storage.releaseNativeGroup(child);
	storage.releaseBuffer(buffer);
	const auto receipt = accept(storage, storage.sealFrame(frame));
	storage.collect();
	FLOWUI_CHECK(destroyed == 0);
	FLOWUI_CHECK(storage.nativeGroup(parent) == nullptr);
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
	storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(receipt));
	storage.collect();
	FLOWUI_CHECK(destroyed == 2);
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
	CpuNativeGroup nextCandidate{std::make_unique<NativeGroupObservation>()};
	nextCandidate.object->storage = &storage;
	nextCandidate.object->destroyed = &destroyed;
	const auto next =
		FlowUi::test::requireValue(storage.adoptNativeGroup(std::move(nextCandidate)));
	FLOWUI_CHECK(next.registration.generation != child.registration.generation);
	FLOWUI_CHECK(storage.nativeGroup(child) == nullptr);
	FLOWUI_CHECK(vulkan.shutdownStorage(storage));
	FLOWUI_CHECK(destroyed == 3);
}

void testNativeGroupAdoptionFailurePreservesOwner(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage{vulkan.resourceOps()};
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(storageConfig());
	int destroyed = 0;
	CpuNativeGroup candidate{std::make_unique<NativeGroupObservation>()};
	candidate.object->storage = &storage;
	candidate.object->destroyed = &destroyed;
	const auto buffer = storage.createBuffer(bufferDesc());
	const std::array dependencies{useOf(buffer),
								  useOf(BufferHandle{buffer.index, buffer.generation + 1})};
	const auto failed = storage.adoptNativeGroup(std::move(candidate), dependencies);
	FLOWUI_CHECK(!failed);
	FLOWUI_CHECK(candidate.object != nullptr && destroyed == 0);
	storage.releaseBuffer(buffer);
	storage.collect();
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
	candidate.object.reset();
	FLOWUI_CHECK(destroyed == 1);
}

} // namespace

int main() {
	try {
		FlowUi::test::HeadlessVulkanFixture vulkan;
		std::cout << "Actual storage protocol on " << vulkan.deviceName()
				  << "; completion evidence is controlled by this test; atlas uploads use real GPU "
					 "transfers.\n";
		FlowUi::test::Runner runner;
		runner.run("SYN-01 stale and foreign lease admission",
				   [&] { testStaleAndForeignLeases(vulkan); });
		runner.run("SYN-12 move-only single-use reservation",
				   [&] { testMoveAndSingleUse(vulkan); });
		runner.run("SYN-04/SYN-10 no-work hole progression", [&] { testAbortedHole(vulkan); });
		runner.run("SYN-09 exact out-of-order window slot reuse",
				   [&] { testOutOfOrderSlotReuse(vulkan); });
		runner.run("SYN-07 foreign domain/epoch/lane receipt quarantine",
				   [&] { testReceiptQuarantine(vulkan); });
		runner.run("SYN-08 foreign/future/duplicate completion rejection",
				   [&] { testInvalidCompletionProofs(vulkan); });
		runner.run("SYN-12 abandoned admission retains resource holds",
				   [&] { testDroppedReservationRetainsResources(vulkan); });
		runner.run("SYN-06 uncertain acceptance retains resources",
				   [&] { testUncertainAcceptanceQuarantines(vulkan); });
		runner.run("RES-05 accepted resources retire only after proof",
				   [&] { testAcceptedResourceRetirement(vulkan); });
		runner.run("SYN-03 accepted commit performs zero C++ allocations",
				   [&] { testCommitDoesNotAllocate(vulkan); });
		runner.run("SYN-03 concurrent admissions preserve retirement capacity",
				   [&] { testConcurrentReservationCapacity(vulkan); });
		runner.run("SYN-12 move overwrite retains abandoned attempt",
				   [&] { testMoveAssignmentRetainsAbandonedAttempt(vulkan); });
		runner.run("SYN-02 allocation failure preserves admission retry",
				   [&] { testReservationAllocationFailure(vulkan); });
		runner.run("REV3-L05 alternate native binding partial acknowledgement and retry",
				   [&] { testAlternateBindingPartialAcknowledgement(vulkan); });
		runner.run("REV3-V09 required atlas aliases admit accepted uploads before completion",
				   [&] { testAtlasAliasPhysicalUploadAdmission(vulkan); });
		runner.run("SYN-18 actual transfers share frame completion lane",
				   [&] { testTransferCompletionSharesLane(vulkan); });
		runner.run("RES-10 rejected transfer releases provisional interests",
				   [&] { testTransferRejectionReleasesInterests(vulkan); });
		runner.run("SYN-06 uncertain transfer retains staging and resources",
				   [&] { testTransferUncertaintyRetainsInterests(vulkan); });
		runner.run(
			"RES-06 typed arbitrary native groups retain dependencies and retire outside locks",
			[&] { testTypedNativeGroups(vulkan); });
		runner.run("RES-06 failed native adoption preserves caller ownership",
				   [&] { testNativeGroupAdoptionFailurePreservesOwner(vulkan); });
		return runner.finish();
	} catch (const FlowUi::test::VulkanUnavailable& error) {
#ifdef FLOWUI_TEST_REQUIRE_VULKAN_DEVICE
		std::cerr << "FAIL: " << error.what() << '\n';
		return 1;
#else
		std::cout << "SKIP: " << error.what() << '\n';
		return 77;
#endif
	}
}
