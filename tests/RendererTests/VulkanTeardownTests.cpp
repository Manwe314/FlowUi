#include "FlowUi/Private/Core/application/AppRuntime.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.hpp"
#include "FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.hpp"
#include "TestHarness.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <thread>
#include <utility>

namespace {
using namespace FlowUi;
namespace renderer = FlowUi::detail::renderer;
namespace storage = FlowUi::detail::storage;

void requireStatus(Status result) {
	if (!result)
		throw FlowUiException(result.error());
}

struct Fixture {
	renderer::VulkanRendererService service{};
	storage::FlowStorageSystem resources{service.resourceOps()};
	bool finished = false;

	Fixture() {
		AppConfig configuration{};
		// Direct offscreen setup bypasses the managed launch's ProviderDefault resolution.
		configuration.renderer.initializationModel = RendererInitializationModel::Immediate;
		configuration.renderer.enableValidation = true;
		requireStatus(service.initializeOffscreenDomain(configuration));
		const auto& context = service.deviceContext();
		VkPhysicalDeviceProperties properties{};
		vkGetPhysicalDeviceProperties(context.phys, &properties);
		std::cout << "H03_NATIVE device=\"" << properties.deviceName
				  << "\" driver=" << properties.driverVersion << " vendor=" << properties.vendorID
				  << " device_id=" << properties.deviceID << " api=" << properties.apiVersion
				  << " validation=" << context.validationEnabled
				  << " synchronization=" << context.synchronizationValidationEnabled << '\n';
		if (std::getenv("FLOWUI_REQUIRE_SYNCHRONIZATION_VALIDATION"))
			FLOWUI_CHECK(context.validationEnabled && context.synchronizationValidationEnabled &&
						 context.debugMessenger != VK_NULL_HANDLE);
		resources.initialize({.initialPersistentCpuBytes = 8192});
		requireStatus(service.attachStorage(resources));
	}
	~Fixture() noexcept {
		if (!finished) {
			const auto result = finish();
			if (!result)
				std::terminate();
		}
	}
	[[nodiscard]] Result<renderer::TerminalReleasePermit> prepare() noexcept {
		const auto quiet = resources.quiesceForTerminalRelease();
		if (!quiet)
			return unexpectedError(quiet.error());
		return service.prepareTerminalRelease();
	}
	[[nodiscard]] Status finish() noexcept {
		if (finished)
			return {};
		if (service.terminalReleaseSnapshot().phase != renderer::TerminalReleasePhase::Disposing) {
			auto permit = prepare();
			if (!permit)
				return unexpectedError(permit.error());
			const auto begin = service.beginTerminalDisposal(std::move(*permit));
			if (!begin)
				return begin;
		}
		if (const auto children = service.releaseTerminalChildren(); !children)
			return children;
		const auto access = service.terminalDisposalAccess();
		if (!access)
			return unexpectedError(access.error());
		if (const auto shutdown = resources.shutdown(*access); !shutdown)
			return shutdown;
		service.detachStorage();
		if (const auto destroyed = service.destroyDrained(); !destroyed)
			return destroyed;
		finished = true;
		if (service.deviceContext().validationErrorCount.load(std::memory_order_relaxed) != 0u)
			return unexpectedError(
				makeError(ErrorCode::InternalInvariantBroken, ErrorSite::VulkanDebugDiagnostic));
		return {};
	}
};

#if FLOWUI_VIEWPORT_INTEROP
void nativeAppCleanupRetriesWhileRootsLive() {
	struct AppObjects {
		VulkanContext* context = nullptr;
		VkDevice device = VK_NULL_HANDLE;
		VkBuffer buffer = VK_NULL_HANDLE;
		uint32_t cleanupCalls = 0;
		bool retryOnce = false;
	};
	AppObjects first{};
	AppObjects second{};
	Fixture fixture;
	auto& context = fixture.service.deviceContext();
	const auto release = +[](void* state) noexcept -> Status {
		auto& objects = *static_cast<AppObjects*>(state);
		++objects.cleanupCalls;
		if (objects.context->device != objects.device || !objects.context->allocator)
			return unexpectedError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppDestroyWindow));
		if (std::exchange(objects.retryOnce, false))
			return unexpectedError(makeError(ErrorCode::CleanupIncomplete, ErrorSite::AppDestroyWindow));
		if (objects.buffer)
			vkDestroyBuffer(objects.device, std::exchange(objects.buffer, VK_NULL_HANDLE), nullptr);
		return {};
	};
	for (auto* objects : {&first, &second}) {
		objects->context = &context;
		objects->device = context.device;
		FLOWUI_CHECK(fixture.service.registerNativeCleanup({objects, release}));
		const VkBufferCreateInfo request{
			.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 32,
			.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
		FLOWUI_CHECK(vkCreateBuffer(context.device, &request, nullptr, &objects->buffer) == VK_SUCCESS);
	}
	first.retryOnce = true;
	const auto failed = fixture.finish();
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::CleanupIncomplete);
	FLOWUI_CHECK(first.buffer && !second.buffer && context.device && context.allocator);
	FLOWUI_CHECK(first.cleanupCalls == 1 && second.cleanupCalls == 1);
	FLOWUI_CHECK(!context.nativeViewportAdmissionOpen);
	FLOWUI_CHECK(!fixture.service.registerNativeCleanup({&second, release}));
	requireStatus(fixture.finish());
	FLOWUI_CHECK(!first.buffer && !second.buffer && !context.device && !context.allocator);
	FLOWUI_CHECK(first.cleanupCalls == 2 && second.cleanupCalls == 1);
}
#endif

[[nodiscard]] storage::ImageHandle createUploadDestination(Fixture& fixture) {
	return fixture.resources.createImage({.width = 8,
										  .height = 8,
										  .format = storage::PixelFormat::Rgba8Unorm,
										  .usage = storage::ImageUsage::Sampled |
												   storage::ImageUsage::TransferDestination |
												   storage::ImageUsage::TransferSource});
}

[[nodiscard]] storage::UploadTicket queueImage(Fixture& fixture, storage::ImageHandle image) {
	const std::array<std::byte, 8u * 8u * 4u> pixels{};
	const auto blob = fixture.resources.createBlob(pixels, 0);
	return fixture.resources.enqueueUpload({.byteCount = pixels.size(),
											.imageRegion = {.width = 8, .height = 8},
											.source = blob,
											.destinationImage = image,
											.releaseSourceWhenComplete = true});
}

void queuedWorkDoesNotEscapeDuringTerminalPreparation() {
	Fixture fixture;
	const auto image = createUploadDestination(fixture);
	const auto upload = queueImage(fixture, image);
	const auto before = fixture.resources.completedSerial();
	auto permit = FlowUi::test::requireValue(fixture.prepare());
	const auto snapshot = fixture.service.terminalReleaseSnapshot();
	FLOWUI_CHECK(snapshot.disposition == renderer::TerminalDisposition::NoNativeWork);
	FLOWUI_CHECK(snapshot.assurance == renderer::RetirementAssurance::NotApplicable);
	FLOWUI_CHECK(!fixture.service.progressTransfers());
	FLOWUI_CHECK(fixture.resources.uploadState(upload) == storage::ResourceState::Queued);
	FLOWUI_CHECK(fixture.resources.completedSerial() == before);
	FLOWUI_CHECK(fixture.resources.nativeImage(image).nativeImage != VK_NULL_HANDLE);
	requireStatus(fixture.service.beginTerminalDisposal(std::move(permit)));
	requireStatus(fixture.finish());
}

void acceptedTransferCompletesOnlyWithNativeRetirement() {
	Fixture fixture;
	const auto image = createUploadDestination(fixture);
	const auto upload = queueImage(fixture, image);
	const auto before = fixture.resources.completedSerial();
	FLOWUI_CHECK(fixture.service.progressTransfers({.maximumCompletions = 1}));
	FLOWUI_CHECK(fixture.service.terminalReleaseSnapshot().pendingTransfers == 1u);
	auto permit = FlowUi::test::requireValue(fixture.prepare());
	FLOWUI_CHECK(fixture.service.terminalReleaseSnapshot().disposition ==
				 renderer::TerminalDisposition::Drained);
	FLOWUI_CHECK(fixture.resources.completedSerial() > before);
	FLOWUI_CHECK(fixture.resources.uploadState(upload) == storage::ResourceState::Ready);
	requireStatus(fixture.service.beginTerminalDisposal(std::move(permit)));
	requireStatus(fixture.finish());
}

void logicalStopDoesNotAuthorizeDeviceLoss() {
	Fixture fixture;
	const auto image = createUploadDestination(fixture);
	const auto upload = queueImage(fixture, image);
	FLOWUI_CHECK(fixture.service.progressTransfers({.maximumCompletions = 1}));
	fixture.service.markLost();
	auto permit = FlowUi::test::requireValue(fixture.prepare());
	const auto snapshot = fixture.service.terminalReleaseSnapshot();
	FLOWUI_CHECK(snapshot.disposition == renderer::TerminalDisposition::Drained);
	FLOWUI_CHECK(!snapshot.authoritativeNativeLoss);
	FLOWUI_CHECK(fixture.resources.uploadState(upload) == storage::ResourceState::Ready);
	requireStatus(fixture.service.beginTerminalDisposal(std::move(permit)));
	requireStatus(fixture.finish());
}

void nativeLossDisposalDoesNotCompleteAcceptedWork() {
	Fixture fixture;
	const auto image = createUploadDestination(fixture);
	const auto upload = queueImage(fixture, image);
	FLOWUI_CHECK(fixture.service.progressTransfers({.maximumCompletions = 1}));
	const auto before = fixture.resources.completedSerial();
	// This is an observation/accounting injection, not physical device loss. Retire the
	// actual healthy driver's work before exercising the injected lifetime disposition.
	FLOWUI_CHECK(vkDeviceWaitIdle(fixture.service.deviceContext().device) == VK_SUCCESS);
	fixture.service.deviceContext().observeNativeResult(VK_ERROR_DEVICE_LOST);
	auto permit = FlowUi::test::requireValue(fixture.prepare());
	const auto snapshot = fixture.service.terminalReleaseSnapshot();
	FLOWUI_CHECK(snapshot.disposition == renderer::TerminalDisposition::DeviceLost);
	FLOWUI_CHECK(snapshot.authoritativeNativeLoss);
	FLOWUI_CHECK(fixture.resources.completedSerial() == before);
	FLOWUI_CHECK(fixture.resources.uploadState(upload) != storage::ResourceState::Ready);
	requireStatus(fixture.service.beginTerminalDisposal(std::move(permit)));
	requireStatus(fixture.finish());
}

struct NativeLossReports {
	ErrorSite firstSite = ErrorSite::None;
	uint32_t lostTransitions = 0;
	uint32_t lostWork = 0;
	uint32_t completedWork = 0;
	bool firstCauseRetained = true;
	static bool observe(void* context, const renderer::RuntimeEvent& event) noexcept {
		auto& reports = *static_cast<NativeLossReports*>(context);
		if (event.kind == renderer::RuntimeEventKind::DomainState &&
			event.domainState == renderer::RendererDomainState::Lost)
			++reports.lostTransitions;
		if (event.kind == renderer::RuntimeEventKind::Work) {
			if (event.work.outcome == renderer::WorkReportOutcome::Completed)
				++reports.completedWork;
			if (event.work.outcome == renderer::WorkReportOutcome::Lost) {
				++reports.lostWork;
				reports.firstCauseRetained &=
					event.work.error.site == reports.firstSite &&
					event.work.error.nativeCode == static_cast<uint32_t>(VK_ERROR_DEVICE_LOST);
			}
		}
		return true;
	}
};

void trustedNativeLossRetainsFirstCauseAfterNotificationConsumption() {
	struct Source {
		const char* name;
		ErrorSite site;
	};
	const Source sources[]{
		{"window", ErrorSite::VulkanSwapchainPresent},
		{"work", ErrorSite::AppSubmitFrame},
		{"transfer", ErrorSite::ResourceFlushUploads},
		{"readback", ErrorSite::ResourceFlushUploads},
		{"storage", ErrorSite::ResourceCreateBuffer},
		{"viewport", ErrorSite::ViewportRecord},
#if FLOW_UI_AGENTIC_WORKFLOW
		{"capture", ErrorSite::AgenticImage},
#endif
	};
	for (const auto& source : sources) {
		Fixture fixture;
		const auto image = createUploadDestination(fixture);
		const auto upload = queueImage(fixture, image);
		FLOWUI_CHECK(fixture.service.progressTransfers({.maximumCompletions = 1}));
		const auto completed = fixture.resources.completedSerial();
		const auto identity = fixture.service.runtimeSnapshot();
		FLOWUI_CHECK(!identity.lossCause);
		// Inject the shared trusted observation boundary after independent healthy-driver
		// retirement. This verifies source attribution; it is not physical driver-loss coverage.
		FLOWUI_CHECK(vkDeviceWaitIdle(fixture.service.deviceContext().device) == VK_SUCCESS);
		auto& context = fixture.service.deviceContext();
		context.observeNativeResult(VK_ERROR_DEVICE_LOST, source.site);
		context.observeNativeResult(VK_ERROR_DEVICE_LOST, ErrorSite::VulkanContextShutdown);
		FLOWUI_CHECK(context.nativeLossError().site == source.site);
		const auto pending = fixture.service.runtimeSnapshot();
		FLOWUI_CHECK(pending.state == renderer::RendererDomainState::Lost &&
					 pending.lossCause.code == ErrorCode::VulkanDeviceLost &&
					 pending.lossCause.site == source.site &&
					 pending.lossCause.nativeCode == static_cast<uint32_t>(VK_ERROR_DEVICE_LOST));
		FLOWUI_CHECK(fixture.service.terminalReleaseSnapshot().error.site == source.site);
		NativeLossReports reports{.firstSite = source.site};
		renderer::RuntimeEventSink sink{&reports, &NativeLossReports::observe};
		FLOWUI_CHECK(fixture.service.collectWorkReports({UINT32_MAX}, sink));
		FLOWUI_CHECK(reports.lostTransitions == 1u && reports.lostWork == 1u &&
					 reports.completedWork == 0u && reports.firstCauseRetained);
		// Notification delivery has now been consumed. Concurrent duplicate observations
		// retain the first cause and cannot create another domain transition or outcome.
		std::thread firstDuplicate([&context] {
			context.observeNativeResult(VK_ERROR_DEVICE_LOST, ErrorSite::ResourceCreateImage);
		});
		std::thread secondDuplicate([&context] {
			context.observeNativeResult(VK_ERROR_DEVICE_LOST, ErrorSite::AppAcquireFrame);
		});
		firstDuplicate.join();
		secondDuplicate.join();
		FLOWUI_CHECK(fixture.service.collectWorkReports({UINT32_MAX}, sink));
		const auto delivered = fixture.service.runtimeSnapshot();
		FLOWUI_CHECK(delivered.state == renderer::RendererDomainState::Lost &&
					 delivered.lossCause.site == source.site &&
					 delivered.lossCause.nativeCode == pending.lossCause.nativeCode);
		FLOWUI_CHECK(reports.lostTransitions == 1u && reports.lostWork == 1u &&
					 reports.completedWork == 0u && reports.firstCauseRetained);
		auto permit = test::requireValue(fixture.prepare());
		const auto snapshot = fixture.service.terminalReleaseSnapshot();
		FLOWUI_CHECK(snapshot.authoritativeNativeLoss && snapshot.error.site == source.site &&
					 snapshot.error.nativeCode == static_cast<uint32_t>(VK_ERROR_DEVICE_LOST));
		FLOWUI_CHECK(snapshot.binding.graphicsDomainIdentity == identity.domainIdentity &&
					 snapshot.binding.deviceEpoch == identity.deviceEpoch);
		FLOWUI_CHECK(fixture.resources.completedSerial() == completed &&
					 fixture.resources.uploadState(upload) != storage::ResourceState::Ready);
		requireStatus(fixture.service.beginTerminalDisposal(std::move(permit)));
		requireStatus(fixture.finish());
		std::printf("H03PASS C09.trusted-%s-first-cause-and-consumed-notification\n", source.name);
	}
}

void authorityRejectsForeignAndStaleScopes() {
	Fixture first;
	Fixture second;
	auto older = FlowUi::test::requireValue(first.prepare());
	auto current = FlowUi::test::requireValue(first.prepare());
	FLOWUI_CHECK(!first.service.beginTerminalDisposal(std::move(older)));
	FLOWUI_CHECK(!second.service.beginTerminalDisposal(std::move(current)));
	FLOWUI_CHECK(current);
	requireStatus(first.service.beginTerminalDisposal(std::move(current)));
	FLOWUI_CHECK(!current);
	const auto access = FlowUi::test::requireValue(first.service.terminalDisposalAccess());
	FLOWUI_CHECK(!second.resources.shutdown(access));
	FLOWUI_CHECK(first.service.resourceOps().ready() && second.service.resourceOps().ready());
	requireStatus(first.finish());
	requireStatus(second.finish());
}

struct GroupProbe {
	renderer::VulkanRendererService* service = nullptr;
	VkImage requiredNativeImage = VK_NULL_HANDLE;
	uint32_t destroyed = 0;
	bool rootsAlive = false;
	bool certified = false;
	bool dependenciesAlive = true;
};

struct NativeGroup {
	GroupProbe* probe = nullptr;
	uint64_t domain = 0;
	uint64_t epoch = 0;
	NativeGroup() noexcept = default;
	NativeGroup(NativeGroup&& other) noexcept
		: probe(std::exchange(other.probe, nullptr)), domain(other.domain), epoch(other.epoch) {}
	NativeGroup& operator=(NativeGroup&& other) noexcept {
		if (this != &other) {
			release();
			probe = std::exchange(other.probe, nullptr);
			domain = other.domain;
			epoch = other.epoch;
		}
		return *this;
	}
	~NativeGroup() noexcept { release(); }
	[[nodiscard]] uint64_t graphicsDomainIdentity() const noexcept { return domain; }
	[[nodiscard]] uint64_t graphicsDeviceEpoch() const noexcept { return epoch; }

private:
	void release() noexcept {
		if (probe) {
			++probe->destroyed;
			probe->rootsAlive = probe->service->resourceOps().ready();
			probe->certified = probe->service->terminalReleaseSnapshot().phase ==
							   renderer::TerminalReleasePhase::Disposing;
			if (probe->requiredNativeImage != VK_NULL_HANDLE && probe->rootsAlive) {
				VkMemoryRequirements requirements{};
				vkGetImageMemoryRequirements(probe->service->deviceContext().device,
											 probe->requiredNativeImage, &requirements);
				probe->dependenciesAlive &= requirements.size != 0;
			}
			probe = nullptr;
		}
	}
};

void nativeGroupDisposesBeforeLiveRootsExactlyOnce() {
	GroupProbe probe;
	Fixture fixture;
	probe.service = &fixture.service;
	const auto buffer =
		fixture.resources.createBuffer({.size = 256,
										.usage = storage::BufferUsage::TransferDestination,
										.memory = storage::MemoryPreference::DeviceLocal});
	NativeGroup candidate;
	candidate.probe = &probe;
	candidate.domain = fixture.service.resourceOps().domainIdentity();
	candidate.epoch = fixture.service.resourceOps().deviceEpoch();
	const std::array dependencies{storage::useOf(buffer)};
	const auto group = FlowUi::test::requireValue(
		fixture.resources.adoptNativeGroup(std::move(candidate), dependencies));
	FLOWUI_CHECK(group && !candidate.probe);
	fixture.resources.releaseBuffer(buffer);
	FLOWUI_CHECK(probe.destroyed == 0u);
	requireStatus(fixture.finish());
	FLOWUI_CHECK(probe.destroyed == 1u && probe.rootsAlive && probe.certified);
	FLOWUI_CHECK(!fixture.service.resourceOps().ready());
	requireStatus(fixture.finish());
	FLOWUI_CHECK(probe.destroyed == 1u);
}

void registeredReplacementRetainsAcceptedNativeReadbackUntilTerminalClose() {
	GroupProbe probe;
	Fixture fixture;
	const auto original = createUploadDestination(fixture);
	const auto upload = queueImage(fixture, original);
	requireStatus(fixture.service.drainTransfers());
	FLOWUI_CHECK(fixture.resources.uploadState(upload) == storage::ResourceState::Ready);
	const auto originalView = fixture.resources.createImageView(original, {});
	const auto originalSampler = fixture.resources.acquireSampler({});
	const storage::ResourceKey key{.domain = storage::ResourceDomain::Image,
								   .name =
									   fixture.resources.intern("h03.native.replaced-in-flight")};
	const auto publication = fixture.resources.publishTexture(key, {.imageView = originalView,
																	.sampler = originalSampler,
																	.sourceWidth = 8,
																	.sourceHeight = 8});
	const auto originalRevision = fixture.resources.textureMetadata(publication).revision;
	const auto originalNativeImage = fixture.resources.nativeImage(original).nativeImage;
	const auto originalNativeView = fixture.resources.nativeImageView(originalView).nativeImageView;
	FLOWUI_CHECK(originalNativeImage != VK_NULL_HANDLE && originalNativeView != VK_NULL_HANDLE);
	TextureRef source{};
	source.handle = publication;
	source.storageDomainIdentity = fixture.resources.storageDomainIdentity();
	const auto completedBefore = fixture.resources.completedSerial();
	const auto readback = test::requireValue(fixture.service.requestReadback({.source = source}));
	FLOWUI_CHECK(fixture.resources.imageReadbackPinned(original));
	const auto admitted =
		test::requireValue(fixture.service.progressReadbacks({.maximumCompletions = 1}));
	const auto pending = test::requireValue(fixture.service.pollReadback(readback));
	FLOWUI_CHECK(admitted.remaining && admitted.deliveredCompletions == 0);
	FLOWUI_CHECK(pending.state == renderer::ReadbackState::Pending &&
				 pending.submissionSerial > completedBefore);
	struct ReadbackReports {
		storage::SubmissionSerial serial;
		uint32_t accepted = 0;
		uint32_t completed = 0;
		static bool observe(void* context, const renderer::RuntimeEvent& event) noexcept {
			auto& reports = *static_cast<ReadbackReports*>(context);
			if (event.kind == renderer::RuntimeEventKind::Work &&
				event.work.receipt.serial == reports.serial &&
				event.work.scope == storage::FrameScope::IndependentJob) {
				reports.accepted += event.work.outcome == renderer::WorkReportOutcome::Accepted;
				reports.completed += event.work.outcome == renderer::WorkReportOutcome::Completed;
			}
			return true;
		}
	} reports{pending.submissionSerial};
	renderer::RuntimeEventSink reportSink{&reports, &ReadbackReports::observe};
	FLOWUI_CHECK(
		fixture.service.collectWorkReports({.maximumCompletions = UINT32_MAX}, reportSink));
	std::printf("H03_N01_PENDING serial=%llu before=%llu completed=%llu state=%u "
				"write_exclusion=%u delivered=%u accepted_reports=%u completed_reports=%u\n",
				static_cast<unsigned long long>(pending.submissionSerial),
				static_cast<unsigned long long>(completedBefore),
				static_cast<unsigned long long>(fixture.resources.completedSerial()),
				static_cast<unsigned>(pending.state),
				fixture.resources.imageReadbackPinned(original) ? 1u : 0u,
				admitted.deliveredCompletions, reports.accepted, reports.completed);
	FLOWUI_CHECK(fixture.resources.completedSerial() == completedBefore);
	// The short write exclusion is handed to durable native-group/job dependencies at admission.
	FLOWUI_CHECK(!fixture.resources.imageReadbackPinned(original));
	FLOWUI_CHECK(reports.accepted == 1 && reports.completed == 0);

	const auto replacement = fixture.resources.createImage({.width = 4, .height = 4});
	const auto replacementView = fixture.resources.createImageView(replacement, {});
	const auto replacementSampler = fixture.resources.acquireSampler({});
	FLOWUI_CHECK(fixture.resources.replaceTexture(key, {.imageView = replacementView,
														.sampler = replacementSampler,
														.sourceWidth = 4,
														.sourceHeight = 4}) == publication);
	FLOWUI_CHECK(fixture.resources.textureMetadata(publication).revision > originalRevision);
	const auto currentSource =
		test::requireValue(fixture.resources.nativeTextureSource(publication));
	FLOWUI_CHECK(currentSource.nativeAccess.image ==
				 fixture.resources.nativeImage(replacement).nativeImage);
	FLOWUI_CHECK(currentSource.nativeAccess.image != originalNativeImage);
	fixture.resources.releaseImageView(originalView);
	fixture.resources.releaseImage(original);
	fixture.resources.releaseSampler(originalSampler);
	fixture.resources.collect();
	FLOWUI_CHECK(fixture.resources.nativeImage(original).nativeImage == originalNativeImage &&
				 fixture.resources.nativeImageView(originalView).nativeImageView ==
					 originalNativeView);
	FLOWUI_CHECK(!fixture.resources.imageReadbackPinned(original) &&
				 !fixture.resources.imageReadbackPinned(replacement));
	FLOWUI_CHECK(fixture.resources.completedSerial() == completedBefore);

	// The accepted independent job alone established retention above. Add a registered callback
	// only afterward to verify terminal callback -> dependency -> graphics-root ordering.
	probe.service = &fixture.service;
	probe.requiredNativeImage = originalNativeImage;
	NativeGroup candidate;
	candidate.probe = &probe;
	candidate.domain = fixture.service.resourceOps().domainIdentity();
	candidate.epoch = fixture.service.resourceOps().deviceEpoch();
	const std::array dependencies{storage::useOf(originalView)};
	FLOWUI_CHECK(fixture.resources.adoptNativeGroup(std::move(candidate), dependencies));
	fixture.resources.releaseImageView(replacementView);
	fixture.resources.releaseImage(replacement);
	fixture.resources.releaseSampler(replacementSampler);

	auto permit = test::requireValue(fixture.prepare());
	FLOWUI_CHECK(fixture.service.terminalReleaseSnapshot().disposition ==
				 renderer::TerminalDisposition::Drained);
	FLOWUI_CHECK(fixture.resources.completedSerial() >= pending.submissionSerial);
	FLOWUI_CHECK(probe.destroyed == 0 &&
				 fixture.resources.nativeImageView(originalView).nativeImageView ==
					 originalNativeView);
	requireStatus(fixture.service.beginTerminalDisposal(std::move(permit)));
	requireStatus(fixture.finish());
	std::printf(
		"H03_N01_TERMINAL groups_destroyed=%u roots_alive=%u certified=%u dependency_alive=%u\n",
		probe.destroyed, probe.rootsAlive ? 1u : 0u, probe.certified ? 1u : 0u,
		probe.dependenciesAlive ? 1u : 0u);
	FLOWUI_CHECK(probe.destroyed == 1 && probe.rootsAlive && probe.certified &&
				 probe.dependenciesAlive);
	FLOWUI_CHECK(fixture.resources.nativeImage(original).nativeImage == VK_NULL_HANDLE &&
				 fixture.resources.nativeImage(replacement).nativeImage == VK_NULL_HANDLE);
	FLOWUI_CHECK(fixture.resources.terminalDisposalComplete());
	requireStatus(fixture.finish());
	FLOWUI_CHECK(probe.destroyed == 1);
	std::puts("H03PASS N01.native-publication-replacement-retains-accepted-readback");
}

Fixture* fatalFixture = nullptr;
storage::ImageHandle fatalImage{};
bool nativeFatalObserved = false;
bool nativePrerequisitesRetained = false;

void nativeFatalObserver(void*, const ErrorEventView& event) noexcept {
	if (event.kind != ErrorEventKind::Fatal)
		return;
	nativeFatalObserved = true;
	nativePrerequisitesRetained =
		fatalFixture && fatalFixture->service.resourceOps().ready() &&
		fatalFixture->resources.nativeImage(fatalImage).nativeImage != VK_NULL_HANDLE;
	std::fprintf(stdout, "H03_NATIVE_FATAL:early-detach:%u retained=%u\n",
				 static_cast<unsigned>(event.error.code), nativePrerequisitesRetained ? 1u : 0u);
	std::fflush(stdout);
}

[[noreturn]] void nativeTermination() noexcept {
	std::puts("H03_NATIVE_TERMINATE:early-detach");
	std::fflush(stdout);
	std::_Exit(nativeFatalObserved && nativePrerequisitesRetained ? 86 : 87);
}

[[noreturn]] void nativeEarlyDetachFatal() {
	std::set_terminate(&nativeTermination);
	ErrorObserverConfig configuration;
	configuration.sink.callback = &nativeFatalObserver;
	detail::app_runtime::AppErrorObserver observer(configuration
#if FLOW_UI_DEV_MODE
												   ,
												   nullptr
#endif
	);
	Fixture fixture;
	fatalFixture = &fixture;
	fatalImage = createUploadDestination(fixture);
	std::puts("H03_NATIVE_FAULT_ARMED");
	std::fflush(stdout);
	fixture.service.detachStorage();
	std::puts("H03_NATIVE_UNEXPECTED_RETURN");
	std::fflush(stdout);
	std::_Exit(88);
}
} // namespace

int main(int argumentCount, char** arguments) {
	if (argumentCount == 3 && std::strcmp(arguments[1], "--fatal-case") == 0) {
		if (std::strcmp(arguments[2], "early-detach") != 0)
			return 2;
		nativeEarlyDetachFatal();
	}
	FlowUi::test::Runner runner;
	runner.run("H03 Q03/L01 queued Vulkan work is not submitted by terminal preparation",
			   queuedWorkDoesNotEscapeDuringTerminalPreparation);
	runner.run("H03 L04/N01 accepted Vulkan transfer retires before native disposal",
			   acceptedTransferCompletesOnlyWithNativeRetirement);
	runner.run("H03 C07/L08 logical stop can retire without authoritative device loss",
			   logicalStopDoesNotAuthorizeDeviceLoss);
	runner.run("H03 L09 injected native-loss accounting cannot fabricate transfer completion",
			   nativeLossDisposalDoesNotCompleteAcceptedWork);
	runner.run("H03 C09 trusted source categories preserve first native cause after notification",
			   trustedNativeLossRetainsFirstCauseAfterNotificationConsumption);
	runner.run("H03 C03/C04/C05 foreign and stale native disposal scopes reject before mutation",
			   authorityRejectsForeignAndStaleScopes);
	runner.run("H03 S04/N01 registered native groups dispose once while roots remain alive",
			   nativeGroupDisposesBeforeLiveRootsExactlyOnce);
#if FLOWUI_VIEWPORT_INTEROP
	runner.run("D02 B09/B10 application Vulkan cleanup retries before roots retire",
			   nativeAppCleanupRetriesWhileRootsLive);
#endif
	runner.run(
		"H03 N01 registered native replacement retains accepted readback through terminal close",
		registeredReplacementRetainsAcceptedNativeReadbackUntilTerminalClose);
	return runner.finish();
}
