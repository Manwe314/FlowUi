#include "FlowUi/Private/Contracts/renderer/RendererCompletionProof.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererStorageBridgeConcept.hpp"
#include "FlowUi/Private/Contracts/storage/StorageSystemValidation.hpp"
#include "FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Exception.hpp"
#include "recording/RecordingRendererService.hpp"
#include "support/Results.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <semaphore>
#include <thread>

namespace {
using namespace FlowUi;
using namespace FlowUi::detail::storage;
namespace renderer = FlowUi::detail::renderer;
namespace recording = FlowUi::test::recording_resources;

static_assert(validateStorageSystem<FlowStorageSystem>());
static_assert(!std::is_convertible_v<SubmissionToken, CompletionProof>);
static_assert(!std::is_convertible_v<recording::GraphicsTypes::ImageViewView, std::uintptr_t>);

// Test the selected bridge and vary one requirement at a time without linking a fake provider.
template <class Service>
constexpr bool validBridge =
	renderer::RendererStorageBridgeConcept<typename Service::ResourceOps, recording::GraphicsTypes,
										   Service>;

struct ThrowingRelease : recording::RendererService {
	void releaseSharedResources();
};
struct WrongStartup : recording::RendererService {
	[[nodiscard]] bool initializeSharedResources() noexcept;
};
struct NoTransfer : recording::ResourceOps {
	void prepareTransfer() = delete;
};
struct MissingTransfer : recording::RendererService {
	using ResourceOps = NoTransfer;
};
static_assert(validBridge<recording::RendererService>);
static_assert(!validBridge<ThrowingRelease>);
static_assert(!validBridge<WrongStartup>);
static_assert(renderer::RendererResourceAllocationConcept<NoTransfer, recording::GraphicsTypes>);
static_assert(!validBridge<MissingTransfer>);

constexpr WindowStorageDesc limits{.framesInFlight = 1,
								   .initialTextureBindings = 1,
								   .maxTextureBindings = 8,
								   .transientBytesPerFrame = 256,
								   .transientBytesPerWorker = 128};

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

struct Fixture {
	recording::ResourceOps operations;
	FlowStorageSystem storage{operations};
	Fixture() { storage.initialize(configuration()); }
	~Fixture() {
		FLOWUI_CHECK(operations.shutdownStorage(storage));
		FLOWUI_CHECK(storage.terminalDisposalComplete());
		FLOWUI_CHECK(operations.counters().created == operations.counters().destroyed);
	}
};

/** Fail on any other error, including an unrelated invalid handle or wrong shutdown site. */
void requireRejected(auto operation, ErrorSite site) {
	try {
		operation();
	} catch (const FlowUiException& failure) {
		FLOWUI_CHECK(
			test::sameError(failure.error(), makeError(ErrorCode::StoragePublicationFailed, site)));
		return;
	}
	test::requireCheck(false, "storage operation admitted without authority");
}
struct CustomNativeGroup {
	std::unique_ptr<int> privateNativeValue;
};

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
							 Commit&& commit) {
	ContendedRegistry contention;
	operations.setBufferCreationObserver(&contention, &ContendedRegistry::hold);
	BufferHandle unrelated{};
	std::jthread worker(
		[&] { unrelated = storage.createBuffer({.size = 8, .usage = BufferUsage::Storage}); });
	contention.entered.acquire();
	const auto result = commit();
	contention.returned.store(true, std::memory_order_release);
	contention.mayFinish.release();
	worker.join();
	operations.setBufferCreationObserver(nullptr, nullptr);
	FLOWUI_CHECK(result);
	FLOWUI_CHECK(contention.observedReturn.load(std::memory_order_acquire));
	storage.releaseBuffer(unrelated);

	storage.collect();
}

void verifyUnblockedPublication() {
	for (const auto scope : {FrameScope::WindowFrame, FrameScope::OffscreenJob}) {
		Fixture fixture;
		auto& storage = fixture.storage;
		auto& operations = fixture.operations;
		storage.registerWindow(1, limits);
		const auto buffer = storage.createBuffer({.size = 32, .usage = BufferUsage::Storage});
		const auto frame =
			scope == FrameScope::WindowFrame ? storage.beginFrame(1, {}) : storage.beginJob(1, {});
		storage.trackUse(frame, buffer);
		const auto lease =
			scope == FrameScope::WindowFrame ? storage.sealFrame(frame) : storage.sealJob(frame);
		auto reserved = test::requireValue(storage.reserveSubmission(lease));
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
		Fixture fixture;
		auto& storage = fixture.storage;
		auto& operations = fixture.operations;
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
		auto prepared = test::requireValue(storage.prepareUpload());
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
		Fixture fixture;
		auto& storage = fixture.storage;
		auto& operations = fixture.operations;
		const auto buffer = storage.createBuffer({.size = 32, .usage = BufferUsage::Storage});
		CustomNativeGroup candidate{std::make_unique<int>(42)};
		const auto group = test::requireValue(
			storage.adoptNativeGroup(std::move(candidate), std::array{useOf(buffer)}));
		auto prepared = test::requireValue(storage.reserveJob(std::array{useOf(group)}));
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

void verifyForgedAuthority() {
	Fixture fixture;
	auto& storage = fixture.storage;
	storage.registerWindow(1, limits);
	const auto buffer = storage.createBuffer({.size = 32, .usage = BufferUsage::Storage});
	for (uint32_t iteration = 0; iteration < 32; ++iteration) {
		const auto frame = storage.beginFrame(1, {.frameNumber = iteration + 1});
		storage.trackUse(frame, buffer);
		const auto lease = storage.sealFrame(frame);
		auto prepared = storage.reserveSubmission(lease);
		FLOWUI_CHECK(prepared);
		const auto receipt = prepared->submission();
		if (iteration == 0) {
			SubmissionReservation forged{receipt, lease.leaseId};
			FLOWUI_CHECK(!storage.abortSubmission(std::move(forged)));
			SubmissionReservation forgedQuarantine{receipt, lease.leaseId};
			storage.quarantineSubmission(std::move(forgedQuarantine));
		}
		FLOWUI_CHECK(storage.commitSubmission(std::move(*prepared), receipt));
		storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
		requireRejected(
			[&] { storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt)); },
			ErrorSite::StorageNoteCompletion);
	}
	storage.releaseBuffer(buffer);
	storage.collect();
	const auto frame = storage.beginFrame(1, {.frameNumber = 33});
	const auto lease = storage.sealFrame(frame);
	auto prepared = test::requireValue(storage.reserveSubmission(lease));
	const auto receipt = prepared.submission();
	SubmissionReservation forgedCommit{receipt, lease.leaseId};
	FLOWUI_CHECK(!storage.commitSubmission(std::move(forgedCommit), receipt));
	requireRejected(
		[&] { storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt)); },
		ErrorSite::StorageNoteCompletion);
	FLOWUI_CHECK(storage.commitSubmission(std::move(prepared), receipt));
	storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
}

void verifyFrozenPublication() {
	Fixture fixture;
	auto& storage = fixture.storage;
	auto& operations = fixture.operations;
	storage.registerWindow(1, limits);
	const auto image = storage.createImage(
		{.width = 2, .height = 2, .usage = ImageUsage::Sampled | ImageUsage::TransferSource});
	const auto view = storage.createImageView(image, {});
	const auto sampler = storage.acquireSampler({});
	const FlowUi::detail::storage::ResourceKey key{
		.domain = FlowUi::detail::storage::ResourceDomain::Icon,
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
	const auto observed = test::requireValue(storage.pinTextureForReadback(source));
	FLOWUI_CHECK(storage.imageReadbackPinned(image) && !storage.imageSnapshotPinned(image));
	storage.releaseReadbackPin(observed);
	storage.collect();
	FLOWUI_CHECK(!storage.imageReadbackPinned(image) && !storage.imageSnapshotPinned(image));
	const auto frozen = test::requireValue(storage.snapshotTexture(source));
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
	auto authority = test::requireValue(storage.reserveSubmission(lease));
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

void verifyStagingLifetime() {
	for (const bool accepted : {false, true}) {
		Fixture fixture;
		auto& storage = fixture.storage;
		auto& operations = fixture.operations;
		const auto destination =
			storage.createBuffer({.size = 32, .usage = BufferUsage::TransferDestination});
		const std::array bytes{std::byte{23}, std::byte{47}};
		const auto source = storage.createBlob(bytes, 0);
		const auto ticket = storage.enqueueUpload({.byteCount = bytes.size(),
												   .source = source,
												   .destinationBuffer = destination,
												   .destination = UploadDestination::Buffer,
												   .releaseSourceWhenComplete = true});
		auto prepared = test::requireValue(storage.prepareUpload());
		FLOWUI_CHECK(prepared);
		const auto receipt = prepared->submission();
		if (accepted) {
			FLOWUI_CHECK(operations.executeTransfer(*prepared->payload()));
			FLOWUI_CHECK(storage.commitUpload(std::move(*prepared), receipt));
		}
		const auto destroyed = operations.counters().destroyed;
		const auto quiesced = storage.quiesceForTerminalRelease();
		FLOWUI_CHECK(bool(quiesced) == accepted);
		Status cancellation{};
		if (accepted)
			storage.noteCompleted(renderer::CompletionProofAuthority::observe(receipt));
		else
			cancellation = storage.abortUpload(std::move(*prepared));
		FLOWUI_CHECK(cancellation);

		FLOWUI_CHECK(storage.quiesceForTerminalRelease());
		FLOWUI_CHECK(storage.uploadState(ticket) ==
					 (accepted ? ResourceState::Ready : ResourceState::Failed));
		FLOWUI_CHECK(storage.completedSerial() == receipt.serial);
		FLOWUI_CHECK(!storage.hasPendingUploads());
		FLOWUI_CHECK(operations.counters().destroyed == destroyed);
	}
}

void verifyQuiescenceRace() {
	for (uint32_t iteration = 0; iteration < 128; ++iteration) {
		Fixture fixture;
		auto& storage = fixture.storage;
		storage.registerWindow(1, limits);
		const auto frame = storage.beginFrame(1, {.frameNumber = iteration + 1});
		const auto lease = storage.sealFrame(frame);
		auto reservation = test::requireValue(storage.reserveSubmission(lease));
		const auto receipt = reservation.submission();
		std::binary_semaphore start{0};
		std::atomic_bool published{false};
		std::jthread publisher([&] {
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

/** Force overlap at a real native write. The terminal barrier must close admission first,
 * wait for publication to return, and only then allow disposal. */
struct Publication {
	std::binary_semaphore entered{0};
	std::binary_semaphore resume{0};

	static void suspend(void* context) noexcept {
		auto& gate = *static_cast<Publication*>(context);
		gate.entered.release();
		gate.resume.acquire();
	}
};

void verifyTerminalBarrier() {
	Fixture fixture;
	auto& storage = fixture.storage;
	storage.registerWindow(1, limits);
	const auto buffer = storage.createBuffer({.size = 32,
											  .usage = BufferUsage::Storage,
											  .memory = MemoryPreference::HostVisible,
											  .access = AccessMode::CpuWrite,
											  .persistentlyMapped = true});
	const auto frame = storage.beginFrame(1, {});
	const auto write =
		storage.beginBufferWrite(frame, buffer, 0, 4, BufferWriteMode::HostScratchThenCopy);
	std::fill_n(write.data, 4, std::byte{19});
	Publication gate;
	fixture.operations.setBufferFlushObserver(&gate, Publication::suspend);
	std::jthread publisher([&] { storage.commitBufferWrite(frame, write, 4); });
	FLOWUI_CHECK(gate.entered.try_acquire_for(std::chrono::seconds(5)));
	std::atomic_bool finished{false};
	Status quiesced;
	std::jthread barrier([&] {
		quiesced = storage.quiesceForTerminalRelease();
		finished.store(true, std::memory_order_release);
	});
	bool closed = false;
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	constexpr std::array bytes{std::byte{42}};
	while (!closed && std::chrono::steady_clock::now() < deadline) {
		try {
			const auto temporary = storage.createBlob(bytes, 0);
			storage.releaseBlob(temporary);
		} catch (const FlowUiException& error) {
			closed = test::sameError(error.error(), makeError(ErrorCode::StoragePublicationFailed,
															  ErrorSite::StorageShutdown));
			break;
		}
		std::this_thread::yield();
	}
	const bool waited = !finished.load(std::memory_order_acquire);
	gate.resume.release();
	publisher.join();
	barrier.join();
	fixture.operations.setBufferFlushObserver(nullptr, nullptr);
	FLOWUI_CHECK(closed && waited && quiesced);
	FLOWUI_CHECK(storage.terminalCpuBorrowerCount() == 0);
}

void verifyDisposalAuthority() {
	Fixture fixture;
	Fixture other;
	auto& storage = fixture.storage;
	storage.registerWindow(1, limits);
	auto buffer = storage.createBuffer({.size = 32, .usage = BufferUsage::Storage});
	const auto frame = storage.beginFrame(1, {});
	storage.trackUse(frame, buffer);
	auto reservation = test::requireValue(storage.reserveSubmission(storage.sealFrame(frame)));
	FLOWUI_CHECK(!storage.quiesceForTerminalRelease());
	FLOWUI_CHECK(storage.terminalCpuBorrowerCount() == 1);
	reservation = {};
	FLOWUI_CHECK(storage.quiesceForTerminalRelease());
	FLOWUI_CHECK(storage.terminalCpuBorrowerCount() == 0);
	FLOWUI_CHECK(!storage.shutdown(renderer::TerminalDisposalAccess{}));

	renderer::TerminalReleaseState state;
	const renderer::TerminalReleaseBinding binding{
		.provider = &fixture.operations,
		.graphicsDomainIdentity = storage.graphicsDomainIdentity(),
		.deviceEpoch = storage.graphicsDeviceEpoch(),
		.storageIdentity = other.storage.storageDomainIdentity(),
		.storageAttachmentGeneration = 1,
		.attemptIdentity = 1};
	auto permit = test::requireValue(renderer::TerminalReleaseAuthority::prepare(
		state, binding, renderer::TerminalDisposition::Drained,
		renderer::RetirementAssurance::NotApplicable));
	FLOWUI_CHECK(
		renderer::TerminalReleaseAuthority::beginDisposal(state, std::move(permit), binding));
	const auto access = test::requireValue(renderer::TerminalReleaseAuthority::access(state));
	FLOWUI_CHECK(!storage.shutdown(access));
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
	renderer::TerminalReleaseAuthority::finish(state);
}
} // namespace

int main() {
	using namespace FlowUi::test;
	verifyUnblockedPublication();
	checkpoint("storage.publication");
	verifyForgedAuthority();
	checkpoint("storage.authority");
	verifyFrozenPublication();
	checkpoint("storage.retirement");
	verifyStagingLifetime();
	checkpoint("storage.staging");
	verifyQuiescenceRace();
	verifyTerminalBarrier();
	verifyDisposalAuthority();
	checkpoint("storage.recording");
	return finish();
}
