#include "HeadlessVulkanFixture.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <span>
#include <utility>

#include "FlowUi/Private/Contracts/renderer/RendererCompletionProof.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanGpuMemoryProbe.hpp"
#include "FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevEnvironmentMemoryProbe.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"

namespace {

namespace storage = FlowUi::detail::storage;

storage::StorageConfig config() {
	storage::StorageConfig result{};
	result.initialPersistentCpuBytes = 1024u;
	result.initialStringBytes = 256u;
	result.initialDecodeScratchBytes = 128u;
	result.initialUploadStagingBytes = 192u;
	result.transientBytesPerFramePerWindow = 256u;
	result.transientBytesPerWorker = 96u;
	result.cpuSoftBudgetBytes = 1u << 20u;
	result.gpuSoftBudgetBytes = 1u << 20u;
	result.expectedBindingsPerWindow = 8u;
	return result;
}

void testConsolidatedStorageSnapshot(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	storage::FlowStorageSystem system(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup systemCleanup(system, vulkan);
	vulkan.configureStorage(system);
	system.initialize(config());
	system.registerWindow(7u, storage::WindowStorageDesc{
		.framesInFlight = 1u,
		.workerCount = 1u,
		.initialTextureBindings = 8u,
		.maxTextureBindings = 16u,
		.transientBytesPerFrame = 256u,
		.transientBytesPerWorker = 96u,
	});
	const storage::MemoryBlock persistent = system.allocatePersistent(
		40u, alignof(std::max_align_t), storage::MemoryClass::Persistent, 0u);
	const storage::FrameToken frame = system.beginFrame(
		7u, storage::FrameStorageDesc{.frameSlot = 0u, .frameNumber = 1u});
	FLOWUI_CHECK(system.frameArena(frame, storage::MemoryClass::FrameTransient).allocate(24u) != nullptr);
	FLOWUI_CHECK(system.frameArena(frame, storage::MemoryClass::DecodeTransient).allocate(16u) != nullptr);
	FLOWUI_CHECK(system.frameArena(frame, storage::MemoryClass::UploadStaging).allocate(12u) != nullptr);
	FLOWUI_CHECK(system.workerArena(frame, 0u).allocate(8u) != nullptr);

	storage::StorageMemorySnapshot snapshot{};
	system.appendMemorySnapshot(storage::StorageMemorySnapshotRequest{
		.detail = storage::StorageMemoryDetail::IndividualResources,
	}, snapshot);
	FLOWUI_CHECK(snapshot.mutationSequence != 0u);
	FLOWUI_CHECK(
		snapshot.flags.has_flag(FlowUi::detail::storage::StorageMemorySnapshot::Flag::includes_resource_kinds));
	FLOWUI_CHECK(
		snapshot.flags.has_flag(FlowUi::detail::storage::StorageMemorySnapshot::Flag::includes_windows));
	FLOWUI_CHECK(
		snapshot.flags.has_flag(FlowUi::detail::storage::StorageMemorySnapshot::Flag::includes_individual_resources));
	FLOWUI_CHECK(snapshot.resourceMetadataBytes >= snapshot.resourceMetadataLiveBytes);
	FLOWUI_CHECK(snapshot.windows.size() == 1u);
	FLOWUI_CHECK(snapshot.totals.cpu[static_cast<size_t>(storage::MemoryClass::Persistent)].liveBytes >= 40u);
	FLOWUI_CHECK(snapshot.totals.cpu[static_cast<size_t>(storage::MemoryClass::FrameTransient)].liveBytes >= 24u);
	FLOWUI_CHECK(snapshot.totals.cpu[static_cast<size_t>(storage::MemoryClass::DecodeTransient)].liveBytes >= 16u);
	FLOWUI_CHECK(snapshot.totals.cpu[static_cast<size_t>(storage::MemoryClass::UploadStaging)].liveBytes >= 12u);
	FLOWUI_CHECK(std::any_of(snapshot.allocators.begin(), snapshot.allocators.end(), [](const auto& allocator) {
		return allocator.memoryClass == storage::MemoryClass::UploadStaging &&
			allocator.liveBytes >= 12u && allocator.reservedBytes >= 192u;
	}));

	const uint64_t firstSequence = snapshot.mutationSequence;
	system.appendMemorySnapshot(storage::StorageMemorySnapshotRequest{}, snapshot);
	FLOWUI_CHECK(snapshot.mutationSequence == firstSequence);
	FLOWUI_CHECK(
		!snapshot.flags.has_flag(storage::StorageMemorySnapshot::Flag::includes_individual_resources));
	system.appendMemorySnapshot(storage::StorageMemorySnapshotRequest{
		.includeResourceKinds = false,
		.includeWindows = false,
	}, snapshot);
	FLOWUI_CHECK(!snapshot.flags.has_flag(storage::StorageMemorySnapshot::Flag::includes_resource_kinds));
	FLOWUI_CHECK(!snapshot.flags.has_flag(storage::StorageMemorySnapshot::Flag::includes_windows));
	FLOWUI_CHECK(
		!snapshot.flags.has_flag(storage::StorageMemorySnapshot::Flag::includes_individual_resources));
	FLOWUI_CHECK(snapshot.flags.has_flag(storage::StorageMemorySnapshot::Flag::resource_metadata_estimated));
	system.appendMemorySnapshot(storage::StorageMemorySnapshotRequest{
		.detail = storage::StorageMemoryDetail::IndividualResources,
	}, snapshot);
	FLOWUI_CHECK(snapshot.flags.has_flag(storage::StorageMemorySnapshot::Flag::includes_resource_kinds));
	FLOWUI_CHECK(snapshot.flags.has_flag(storage::StorageMemorySnapshot::Flag::includes_windows));
	FLOWUI_CHECK(
		snapshot.flags.has_flag(storage::StorageMemorySnapshot::Flag::includes_individual_resources));
	FLOWUI_CHECK(snapshot.flags.has_flag(storage::StorageMemorySnapshot::Flag::resource_metadata_estimated));
	system.cancelFrame(frame);
	system.releasePersistent(persistent);
	system.appendMemorySnapshot(storage::StorageMemorySnapshotRequest{}, snapshot);
	FLOWUI_CHECK(snapshot.mutationSequence > firstSequence);
	system.unregisterWindow(7u, 0u);
	FLOWUI_CHECK(vulkan.shutdownStorage(system));
}

void testGpuHeapSnapshot(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowUi::detail::renderer::VulkanGpuMemoryProbe nativeProbe(vulkan.context());
	FlowUi::devSystems::DevEnvironmentMemoryProbe probe;
	FlowUi::devSystems::DevMemoryConfig settings{
		.level = FlowUi::devSystems::MemoryMonitoringLevel::SubsystemCapacity,
		.gpuMemory = true,
		.processMemory = false,
		.detailedGpuStatistics = true,
	};
	probe.setConfig(settings);
	FLOWUI_CHECK(probe.bindGpuProbe(nativeProbe.binding()));
	probe.advanceGpuFrameIndex(3u);
	const auto snapshot = probe.sample(1u, 0u, true);
	FLOWUI_CHECK(snapshot.gpu.available);
	FLOWUI_CHECK(!snapshot.gpu.heaps.empty());
	FLOWUI_CHECK(!snapshot.gpu.detailedStatisticsIncluded);
	FLOWUI_CHECK(snapshot.gpu.sampleSequence == 1u);
	for (const auto& heap : snapshot.gpu.heaps) {
		FLOWUI_CHECK(heap.allocationBytes <= heap.blockBytes);
		FLOWUI_CHECK(heap.heapSizeBytes != 0u);
		if (!snapshot.gpu.budgetAvailable) {
			FLOWUI_CHECK((static_cast<uint16_t>(heap.flags) &
				static_cast<uint16_t>(FlowUi::devSystems::MemorySampleFlag::Estimate)) != 0u);
		}
	}
	settings.level = FlowUi::devSystems::MemoryMonitoringLevel::DeepAllocations;
	probe.setConfig(settings);
	const auto detailed = probe.sample(2u, 0u, true);
	FLOWUI_CHECK(detailed.gpu.available);
	FLOWUI_CHECK(detailed.gpu.sampleSequence == 2u);
	FLOWUI_CHECK(detailed.gpu.detailedStatisticsIncluded == (FLOWUI_DEV_MEMORY_LEVEL >= 4));
	probe.detachGpuProbe();
}

#if FLOWUI_DEV_MEMORY_LEVEL >= 3
using FlowUi::devSystems::MemoryMonitoringLevel;
using FlowUi::devSystems::MemoryOperation;
using FlowUi::devSystems::MemoryOperationRecord;

struct AllocationLifetimeObservation {
	std::array<MemoryOperationRecord, 12u> records{};
	std::size_t count = 0u;
	MemoryMonitoringLevel level = MemoryMonitoringLevel::DetailedLifetimes;

	[[nodiscard]] storage::StorageDevMemoryObserver callback() noexcept {
		return {
			.state = this,
			.accepts = +[](const void* state, uint32_t minimumLevel) noexcept {
				const auto& destination = *static_cast<const AllocationLifetimeObservation*>(state);
				return minimumLevel <= static_cast<uint32_t>(destination.level);
			},
			.record = +[](void* state, const MemoryOperationRecord& event) noexcept {
				auto& destination = *static_cast<AllocationLifetimeObservation*>(state);
				if (destination.count < destination.records.size())
					destination.records[destination.count++] = event;
			},
		};
	}
};

void testAdoptedNativeGroupLifetime(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	constexpr uint64_t ownedBytes = 512u;
	struct AllocationGroup {
		std::unique_ptr<int> owner;

		[[nodiscard]] storage::NativeGroupAllocationFacts nativeAllocationFacts() const noexcept {
			return {.allocatedBytes = ownedBytes, .accuracy = storage::NativeCostAccuracy::Known};
		}
	};
	AllocationLifetimeObservation observation;
	storage::FlowStorageSystem system(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup systemCleanup(system, vulkan);
	vulkan.configureStorage(system);
	auto settings = config();
	settings.devMemoryObserver = observation.callback();
	system.initialize(settings);
	constexpr FlowUi::WindowId window = 7u;
	system.registerWindow(window, {
		.framesInFlight = 1u,
		.initialTextureBindings = 8u,
		.maxTextureBindings = 16u,
		.transientBytesPerFrame = 256u,
		.transientBytesPerWorker = 96u,
	});
	const auto publishAndRetire = [&] {
		const auto group = FlowUi::test::requireValue(system.adoptNativeGroup(
			AllocationGroup{std::make_unique<int>(1)}, {}, window));
		system.releaseNativeGroup(group);
		system.collect();
	};
	publishAndRetire();
	FLOWUI_CHECK(observation.count == 3u);
	const auto& create = observation.records[0];
	const auto& retire = observation.records[1];
	const auto& destroy = observation.records[2];
	FLOWUI_CHECK(create.operation == MemoryOperation::GpuCreate);
	FLOWUI_CHECK(retire.operation == MemoryOperation::GpuRetire);
	FLOWUI_CHECK(destroy.operation == MemoryOperation::GpuDestroy);
	FLOWUI_CHECK(create.lifetime != 0u);
	FLOWUI_CHECK(create.bytesBefore == 0u && create.bytesAfter == ownedBytes);
	FLOWUI_CHECK(retire.bytesBefore == ownedBytes && retire.bytesAfter == ownedBytes);
	FLOWUI_CHECK(destroy.bytesBefore == ownedBytes && destroy.bytesAfter == 0u);
	for (const auto& event : std::span(observation.records).first(observation.count)) {
		FLOWUI_CHECK(event.source == FlowUi::devSystems::memory_sources::kStorageNativeGroupLifetimes.id);
		FLOWUI_CHECK(event.lifetime == create.lifetime);
		FLOWUI_CHECK(event.frame.window == window);
		FLOWUI_CHECK(event.bytesChanged == ownedBytes);
		FLOWUI_CHECK(event.timestampNs != 0u);
	}
	observation.level = MemoryMonitoringLevel::Disabled;
	publishAndRetire();
	FLOWUI_CHECK(observation.count == 3u);
	system.unregisterWindow(window, 0u);
	FLOWUI_CHECK(vulkan.shutdownStorage(system));
}

void testBufferAndImageLifetimes(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	namespace sources = FlowUi::devSystems::memory_sources;
	AllocationLifetimeObservation observation;
	storage::FlowStorageSystem system(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup systemCleanup(system, vulkan);
	vulkan.configureStorage(system);
	auto settings = config();
	settings.devMemoryObserver = observation.callback();
	system.initialize(settings);
	constexpr FlowUi::WindowId window = 7u;
	system.registerWindow(window, {
		.framesInFlight = 1u,
		.initialTextureBindings = 8u,
		.maxTextureBindings = 16u,
		.transientBytesPerFrame = 256u,
		.transientBytesPerWorker = 96u,
	});
	const storage::BufferDesc bufferDesc{
		.size = 128u, .usage = storage::BufferUsage::Storage,
		.sharing = storage::ResourceSharing::WindowLocal, .window = window,
	};
	const storage::ImageDesc imageDesc{
		.width = 4u, .height = 4u, .usage = storage::ImageUsage::Sampled,
		.sharing = storage::ResourceSharing::WindowLocal, .window = window,
	};
	const auto buffer = system.createBuffer(bufferDesc);
	const auto image = system.createImage(imageDesc);
	FLOWUI_CHECK(observation.count == 2u);
	storage::StorageMemorySnapshot snapshot;
	const storage::StorageMemorySnapshotRequest individual{
		.detail = storage::StorageMemoryDetail::IndividualResources,
	};
	system.appendMemorySnapshot(individual, snapshot);
	const auto allocationBytes = [&](storage::ResourceKind kind, uint64_t lifetime) {
		const auto found = std::find_if(snapshot.individualResources.begin(),
										snapshot.individualResources.end(), [&](const auto& resource) {
			return resource.kind == kind && resource.lifetimeId == lifetime;
		});
		FLOWUI_CHECK(found != snapshot.individualResources.end() && found->allocationBytesKnown);
		return found->allocationBytes;
	};
	const auto bufferBytes = allocationBytes(storage::ResourceKind::GpuBuffer, buffer.packed());
	const auto imageBytes = allocationBytes(storage::ResourceKind::GpuImage, image.packed());
	FLOWUI_CHECK(bufferBytes > 0u && imageBytes > 0u);
	FLOWUI_CHECK(snapshot.totals.gpuLiveBytes == bufferBytes + imageBytes);
	const auto check = [&](std::size_t index, FlowUi::devSystems::MemorySourceId source,
						   uint64_t lifetime, MemoryOperation operation, uint64_t bytes,
						   storage::SubmissionSerial serial) {
		const auto& event = observation.records[index];
		FLOWUI_CHECK(event.source == source && event.lifetime == lifetime);
		FLOWUI_CHECK(event.operation == operation && event.frame.window == window);
		FLOWUI_CHECK(event.submissionSerial == serial && event.bytesChanged == bytes);
		FLOWUI_CHECK(event.bytesBefore == (operation == MemoryOperation::GpuCreate ? 0u : bytes));
		FLOWUI_CHECK(event.bytesAfter == (operation == MemoryOperation::GpuDestroy ? 0u : bytes));
	};
	check(0u, sources::kStorageBufferLifetimes.id, buffer.packed(), MemoryOperation::GpuCreate,
		  bufferBytes, 0u);
	check(1u, sources::kStorageImageLifetimes.id, image.packed(), MemoryOperation::GpuCreate,
		  imageBytes, 0u);
	const auto frame = system.beginFrame(window, {.frameNumber = 1u});
	system.trackUse(frame, buffer);
	system.trackUse(frame, image);
	system.releaseBuffer(buffer);
	system.releaseImage(image);
	FLOWUI_CHECK(observation.count == 2u);
	auto reservation = FlowUi::test::requireValue(system.reserveSubmission(system.sealFrame(frame)));
	const auto receipt = reservation.submission();
	FLOWUI_CHECK(system.commitSubmission(std::move(reservation), receipt));
	system.collect();
	FLOWUI_CHECK(observation.count == 4u);
	check(2u, sources::kStorageBufferLifetimes.id, buffer.packed(), MemoryOperation::GpuRetire,
		  bufferBytes, receipt.serial);
	check(3u, sources::kStorageImageLifetimes.id, image.packed(), MemoryOperation::GpuRetire,
		  imageBytes, receipt.serial);
	system.appendMemorySnapshot({}, snapshot);
	FLOWUI_CHECK(snapshot.totals.gpuLiveBytes == 0u);
	FLOWUI_CHECK(snapshot.totals.gpuRetiredBytes == bufferBytes + imageBytes);
	system.noteCompleted(FlowUi::detail::renderer::CompletionProofAuthority::observe(receipt));
	system.collect();
	FLOWUI_CHECK(observation.count == 6u);
	check(4u, sources::kStorageBufferLifetimes.id, buffer.packed(), MemoryOperation::GpuDestroy,
		  bufferBytes, receipt.serial);
	check(5u, sources::kStorageImageLifetimes.id, image.packed(), MemoryOperation::GpuDestroy,
		  imageBytes, receipt.serial);
	system.appendMemorySnapshot({}, snapshot);
	FLOWUI_CHECK(snapshot.totals.gpuRetiredBytes == 0u);
	const auto terminalBuffer = system.createBuffer(bufferDesc);
	const auto terminalImage = system.createImage(imageDesc);
	FLOWUI_CHECK(buffer.index == terminalBuffer.index && buffer.generation != terminalBuffer.generation);
	FLOWUI_CHECK(image.index == terminalImage.index && image.generation != terminalImage.generation);
	FLOWUI_CHECK(vulkan.shutdownStorage(system));
	FLOWUI_CHECK(observation.count == 10u);
	check(8u, sources::kStorageBufferLifetimes.id, terminalBuffer.packed(), MemoryOperation::GpuDestroy,
		  observation.records[6u].bytesChanged, 0u);
	check(9u, sources::kStorageImageLifetimes.id, terminalImage.packed(), MemoryOperation::GpuDestroy,
		  observation.records[7u].bytesChanged, 0u);
}
#if FLOWUI_DEV_MEMORY_LEVEL >= 4
void testPersistentAndStringAllocationLifetimes(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	namespace sources = FlowUi::devSystems::memory_sources;
	AllocationLifetimeObservation observation;
	storage::FlowStorageSystem system(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup systemCleanup(system, vulkan);
	vulkan.configureStorage(system);
	auto settings = config();
	settings.devMemoryObserver = observation.callback();
	system.initialize(settings);
	const auto unobserved = system.allocatePersistent(7u, 1u, storage::MemoryClass::Persistent, 0u);
	const auto label = system.intern("m4 allocation label");
	FLOWUI_CHECK(observation.count == 0u);
	observation.level = MemoryMonitoringLevel::DeepAllocations;
	system.releasePersistent(unobserved);
	FLOWUI_CHECK(observation.count == 0u);
	constexpr FlowUi::WindowId window = 7u;
	system.registerWindow(window, {
		.framesInFlight = 1u,
		.initialTextureBindings = 8u,
		.maxTextureBindings = 16u,
		.transientBytesPerFrame = 256u,
		.transientBytesPerWorker = 96u,
	});
	const storage::AllocationTag tag{
		.memoryClass = storage::MemoryClass::WindowPersistent, .window = window, .debugName = label,
	};
	const std::size_t requestedBytes = 19u;
	const auto block = system.allocatePersistent(requestedBytes, 64u, tag);
	FLOWUI_CHECK(observation.count == 1u);
	const auto& acquire = observation.records[0];
	FLOWUI_CHECK(acquire.source == sources::kStoragePersistentAllocationLifetimes.id);
	FLOWUI_CHECK(acquire.lifetime == block.id && acquire.frame.window == window);
	FLOWUI_CHECK(acquire.debugName == label && acquire.timestampNs != 0u);
	FLOWUI_CHECK(acquire.operation == MemoryOperation::LogicalAllocate);
	FLOWUI_CHECK(acquire.detailLevel == MemoryMonitoringLevel::DeepAllocations);
	FLOWUI_CHECK(acquire.bytesBefore == 0u && acquire.bytesAfter == requestedBytes);
	storage::StorageMemorySnapshot snapshot;
	system.appendMemorySnapshot({}, snapshot);
	constexpr auto windowClass = static_cast<std::size_t>(storage::MemoryClass::WindowPersistent);
	constexpr auto poolClass = static_cast<std::size_t>(storage::MemoryClass::Persistent);
	FLOWUI_CHECK(snapshot.totals.cpu[windowClass].liveBytes == requestedBytes);
	const auto backing = snapshot.totals.cpu[poolClass].reservedBytes;
	FLOWUI_CHECK(backing >= settings.initialPersistentCpuBytes);
	auto forgedBlock = block;
	++forgedBlock.size;
	system.releasePersistent(forgedBlock);
	FLOWUI_CHECK(observation.count == 1u);
	system.releasePersistent(block);
	system.releasePersistent(block);
	FLOWUI_CHECK(observation.count == 2u);
	const auto& release = observation.records[1];
	FLOWUI_CHECK(release.lifetime == acquire.lifetime && release.source == acquire.source);
	FLOWUI_CHECK(release.operation == MemoryOperation::LogicalRelease);
	FLOWUI_CHECK(release.bytesBefore == requestedBytes && release.bytesAfter == 0u);
	system.appendMemorySnapshot({}, snapshot);
	FLOWUI_CHECK(snapshot.totals.cpu[windowClass].liveBytes == 0u);
	FLOWUI_CHECK(snapshot.totals.cpu[poolClass].reservedBytes == backing);
	const auto terminalBlock = system.allocatePersistent(11u, 1u, tag);
	constexpr std::string_view text = "interned once";
	const auto string = system.intern(text);
	FLOWUI_CHECK(system.intern(text) == string);
	FLOWUI_CHECK(observation.count == 4u);
	const auto& stringAcquire = observation.records[3];
	FLOWUI_CHECK(stringAcquire.source == sources::kStorageStringAllocationLifetimes.id);
	FLOWUI_CHECK(stringAcquire.operation == MemoryOperation::LogicalAllocate);
	FLOWUI_CHECK(stringAcquire.bytesAfter == text.size() + 1u);
	FLOWUI_CHECK(vulkan.shutdownStorage(system));
	FLOWUI_CHECK(observation.count == 6u);
	const auto& terminalRelease = observation.records[4];
	FLOWUI_CHECK(terminalRelease.source == acquire.source && terminalRelease.lifetime == terminalBlock.id);
	FLOWUI_CHECK(terminalRelease.operation == MemoryOperation::LogicalRelease);
	const auto& stringRelease = observation.records[5];
	FLOWUI_CHECK(stringRelease.source == stringAcquire.source && stringRelease.lifetime == stringAcquire.lifetime);
	FLOWUI_CHECK(stringRelease.operation == MemoryOperation::LogicalRelease);
	FLOWUI_CHECK(stringRelease.bytesBefore == text.size() + 1u && stringRelease.bytesAfter == 0u);
}
#endif
#endif

} // namespace

int main() {
	try {
		FlowUi::test::HeadlessVulkanFixture vulkan;
		FlowUi::test::Runner runner;
		runner.run("consolidated storage memory snapshot", [&] {
			testConsolidatedStorageSnapshot(vulkan);
		});
		runner.run("gpu heap memory snapshot", [&] {
			testGpuHeapSnapshot(vulkan);
		});
#if FLOWUI_DEV_MEMORY_LEVEL >= 3
		runner.run("adopted native group lifecycle and runtime gate", [&] {
			testAdoptedNativeGroupLifetime(vulkan);
		});
		runner.run("storage buffer and image lifecycles match allocation and completion evidence", [&] {
			testBufferAndImageLifetimes(vulkan);
		});
#if FLOWUI_DEV_MEMORY_LEVEL >= 4
		runner.run("persistent and string pools record occupied allocations at level four", [&] {
			testPersistentAndStringAllocationLifetimes(vulkan);
		});
#endif
#endif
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
