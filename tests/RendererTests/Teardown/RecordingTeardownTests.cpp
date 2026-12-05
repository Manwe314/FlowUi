#include "FlowUi.hpp"
#include "FlowUi/Private/Core/application/AppConstructionBridge.hpp"
#include "FlowUi/Private/Core/errorManagement/ErrorReporting.hpp"
#include "FlowUi/Private/Core/managers/viewports/ViewportManagerAccess.hpp"
#include "FlowUi/Public/Core/managers/ImageManager.hpp"
#include "FlowUi/Public/Core/managers/UiManager.hpp"
#include "TestHarness.hpp"
#include "recording/RecordingRendererService.hpp"
#if FLOWUI_TEST_WRAP_UNREGISTER
#include "../../WindowTests/UnregisterArgumentProbe.hpp"
#endif

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <optional>
#include <string_view>
#include <thread>

namespace {
using namespace FlowUi;
namespace recording = FlowUi::test::recording_resources;
namespace renderer = FlowUi::detail::renderer;
using Service = recording::RendererService;
using Bridge = detail::AppConstructionBridge;
using Event = recording::LifecycleEventKind;
const char* currentScenario = nullptr;
uint32_t traceOrdinal = 0;
bool traceWriteFailed = false;

struct Ledger {
	std::array<recording::LifecycleEvent, 4096> events{};
	size_t count = 0;
	bool overflow = false;
	bool print = false;
	static void observe(void* context, const recording::LifecycleEvent& event) noexcept {
		auto& ledger = *static_cast<Ledger*>(context);
		if (ledger.count == ledger.events.size()) {
			ledger.overflow = true;
			return;
		}
		ledger.events[ledger.count++] = event;
		if (ledger.print) {
			std::fprintf(stdout, "H03_EVENT %u %llu %llu\n", static_cast<unsigned>(event.kind),
						 static_cast<unsigned long long>(event.window),
						 static_cast<unsigned long long>(event.attempt));
			std::fflush(stdout);
		}
	}
	void clear() noexcept {
		count = 0;
		overflow = false;
	}
	[[nodiscard]] size_t first(Event kind, WindowId window = InvalidWindowId) const noexcept {
		for (size_t index = 0; index < count; ++index)
			if (events[index].kind == kind &&
				(window == InvalidWindowId || events[index].window == window))
				return index;
		return count;
	}
	[[nodiscard]] size_t occurrences(Event kind) const noexcept {
		return static_cast<size_t>(
			std::count_if(events.begin(), events.begin() + count,
						  [kind](const auto& event) { return event.kind == kind; }));
	}
};
struct TraceScope {
	Ledger& observed;
	explicit TraceScope(Ledger& ledger) noexcept : observed(ledger) {
		recording::lifecycleEventSink = {&ledger, &Ledger::observe};
	}
	~TraceScope() noexcept {
		recording::lifecycleEventSink = {};
		const auto* directory = std::getenv("FLOWUI_H03_TRACE_DIRECTORY");
		if (!directory || !currentScenario)
			return;
		std::array<char, 2048> path{};
		const auto length = std::snprintf(path.data(), path.size(), "%s/%s-%u.json", directory,
										  currentScenario, traceOrdinal++);
		if (length < 0 || static_cast<size_t>(length) >= path.size()) {
			traceWriteFailed = true;
			return;
		}
		auto* output = std::fopen(path.data(), "w");
		if (!output) {
			traceWriteFailed = true;
			return;
		}
		std::fprintf(output, "{\"scenario\":\"%s\",\"overflow\":%s,\"events\":[", currentScenario,
					 observed.overflow ? "true" : "false");
		for (size_t index = 0; index < observed.count; ++index) {
			const auto& event = observed.events[index];
			std::fprintf(output,
						 "%s{\"sequence\":%zu,\"kind\":%u,\"domain\":%llu,\"epoch\":%llu,"
						 "\"window\":%llu,\"generation\":%llu,\"attempt\":%llu}",
						 index ? "," : "", index, static_cast<unsigned>(event.kind),
						 static_cast<unsigned long long>(event.domainIdentity),
						 static_cast<unsigned long long>(event.deviceEpoch),
						 static_cast<unsigned long long>(event.window),
						 static_cast<unsigned long long>(event.generation),
						 static_cast<unsigned long long>(event.attempt));
		}
		std::fputs("]}\n", output);
		traceWriteFailed |= std::ferror(output) != 0;
		traceWriteFailed |= std::fclose(output) != 0;
	}
};

[[nodiscard]] AppConfig configuration() {
	AppConfig config;
	config.window.width = 160;
	config.window.height = 100;
	config.resources.roots.emplace_back(std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) /
										"assets");
	config.errors.observer.mode = ErrorReportingMode::SinkOnly;
	return config;
}
[[nodiscard]] App application() {
	return test::requireValue(makeApplication(configuration()));
}
[[nodiscard]] Service& service() {
	auto* active = Service::activeService();
	FLOWUI_CHECK(active);
	return *active;
}
[[nodiscard]] detail::storage::ActiveStorageSystem& storageFor(App& app) {
	auto& manager = test::requireValue(app.viewPorts()).get();
	auto* registry = renderer::ViewportManagerAccess::registry(manager);
	FLOWUI_CHECK(registry && registry->storage);
	return *registry->storage;
}
void draw(App& app, WindowId window = InvalidWindowId) {
	if (window == InvalidWindowId)
		window = app.mainWindowId();
	FLOWUI_CHECK(app.beginFrame(window));
	auto& ui = test::requireValue(app.ui(window)).get();
	Clay_ElementDeclaration panel{};
	panel.layout.sizing = {CLAY_SIZING_FIXED(80), CLAY_SIZING_FIXED(60)};
	panel.backgroundColor = {20, 40, 60, 255};
	CLAY(ui.toClaySID("h03/panel"), panel) {}
	FLOWUI_CHECK(app.endFrame(window));
	FLOWUI_CHECK(app.drawFrame(window));
}
void assertRetained(const Ledger& ledger) {
	FLOWUI_CHECK(!ledger.overflow);
	FLOWUI_CHECK(ledger.first(Event::PermitConsumed) == ledger.count);
	FLOWUI_CHECK(ledger.first(Event::AttachmentReleased) == ledger.count);
	FLOWUI_CHECK(ledger.first(Event::HostReleased) == ledger.count);
	FLOWUI_CHECK(ledger.first(Event::RootsDestroyed) == ledger.count);
}
void assertOrdered(const Ledger& ledger, size_t windows) {
	FLOWUI_CHECK(!ledger.overflow);
	FLOWUI_CHECK(ledger.occurrences(Event::PermitIssued) >= 1);
	FLOWUI_CHECK(ledger.occurrences(Event::PermitConsumed) == 1);
	FLOWUI_CHECK(ledger.occurrences(Event::RootsDestroyed) == 1);
	FLOWUI_CHECK(ledger.occurrences(Event::AttachmentReleased) == windows);
	FLOWUI_CHECK(ledger.occurrences(Event::HostReleased) == windows);
	FLOWUI_CHECK(ledger.first(Event::PermitConsumed) < ledger.first(Event::NativePayloadDestroyed));
	FLOWUI_CHECK(ledger.first(Event::ProviderChildrenReleased) <
				 ledger.first(Event::NativePayloadDestroyed));
	FLOWUI_CHECK(ledger.first(Event::NativePayloadDestroyed) <
				 ledger.first(Event::AttachmentReleased));
	FLOWUI_CHECK(ledger.first(Event::StorageDetached) < ledger.first(Event::RootsDestroyed));
	FLOWUI_CHECK(ledger.first(Event::RootsDestroyed) < ledger.first(Event::HostReleased));
	const auto consumed = ledger.first(Event::PermitConsumed);
	for (size_t index = 0; index < ledger.count; ++index)
		if (ledger.events[index].kind == Event::HostReleased)
			FLOWUI_CHECK(ledger.first(Event::AttachmentReleased, ledger.events[index].window) <
						 index);
		else if (ledger.events[index].kind == Event::GraphicsRetired ||
				 ledger.events[index].kind == Event::AcquisitionRetired ||
				 ledger.events[index].kind == Event::PresentationRetired ||
				 ledger.events[index].kind == Event::NativePayloadCreated)
			FLOWUI_CHECK(index < consumed);
}
void finish(App& app, renderer::TerminalReleasePermit&& permit) {
	FLOWUI_CHECK(Bridge::disposeCleanup(app, std::move(permit)));
}

void normalDestruction() {
	Ledger ledger;
	TraceScope scope(ledger);
	{
		auto app = application();
		draw(app);
		ledger.clear();
	}
	assertOrdered(ledger, 1);
}
void replacementRemainsPinnedByAcceptedFrame() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	auto& provider = service();
	auto& storage = storageFor(app);
	auto& images = test::requireValue(app.images()).get();
	const auto temporaryRoot = std::filesystem::temp_directory_path();
	std::filesystem::path temporaryDirectory;
	for (uint32_t candidate = 0; candidate < 1024; ++candidate) {
		temporaryDirectory =
			temporaryRoot / ("flowui-h03-replacement-" + std::to_string(candidate));
		std::error_code creationError;
		if (std::filesystem::create_directory(temporaryDirectory, creationError))
			break;
		FLOWUI_CHECK(!creationError && candidate + 1 < 1024);
	}
	const auto path = temporaryDirectory / "image.ppm";
	{
		std::ofstream image(path, std::ios::binary);
		image << "P6\n2 1\n255\n";
		constexpr std::array<unsigned char, 6> pixels{255, 0, 0, 0, 255, 0};
		image.write(reinterpret_cast<const char*>(pixels.data()), pixels.size());
		FLOWUI_CHECK(image.good());
	}
	constexpr ResourceKey key{"h03/replaced-in-flight"};
	FLOWUI_CHECK(test::requireValue(images.register_image_file(key, path)));
	FLOWUI_CHECK(provider.drainTransfers());
	const auto original = test::requireValue(images.getTexture(key));
	FLOWUI_CHECK(app.beginFrame());
	auto& ui = test::requireValue(app.ui()).get();
	Clay_ElementDeclaration visual{};
	visual.layout.sizing = {CLAY_SIZING_FIXED(32), CLAY_SIZING_FIXED(16)};
	visual.image.imageData = ui.imageData(original);
	CLAY(CLAY_ID("h03/replaced-image"), visual) {}
	FLOWUI_CHECK(app.endFrame());
	FLOWUI_CHECK(app.drawFrame());
	FLOWUI_CHECK(!provider.traces().back()->completed);
	FLOWUI_CHECK(
		std::ranges::any_of(provider.traces().back()->resources, [&](const auto& resource) {
			return resource.texture == original.handle;
		}));
	const auto receipt = provider.traces().back()->receipt;
	const auto completed = storage.completedSerial();
	const auto previousMetadata = storage.textureMetadata(original.handle);
	auto* window = provider.windowForTesting(app.mainWindowId());
	FLOWUI_CHECK(window && receipt.frameSlot < window->bindings.size());
	FLOWUI_CHECK(original.handle.index < window->bindings[receipt.frameSlot].size());
	const auto& binding = window->bindings[receipt.frameSlot][original.handle.index];
	FLOWUI_CHECK(binding.nativeImageView.resource &&
				 binding.state == detail::storage::ResourceState::Ready);
	const auto originalViewIdentity = binding.nativeImageView.resource->identity;
	const auto originalImageIdentity = binding.nativeImageView.resource->parentIdentity;
	const auto countDestruction = [&](uint64_t identity) {
		return std::ranges::count_if(
			std::span(ledger.events.data(), ledger.count), [identity](const auto& event) {
				return event.kind == Event::NativePayloadDestroyed && event.generation == identity;
			});
	};
	ledger.clear();
	FLOWUI_CHECK(!test::requireValue(images.register_image_file(key, path)));
	const auto replacement = test::requireValue(images.getTexture(key));
	FLOWUI_CHECK(replacement.handle == original.handle);
	FLOWUI_CHECK(storage.textureMetadata(replacement.handle).revision > previousMetadata.revision);
	FLOWUI_CHECK(countDestruction(originalViewIdentity) == 0);
	FLOWUI_CHECK(countDestruction(originalImageIdentity) == 0);
	FLOWUI_CHECK(storage.completedSerial() == completed && receipt.serial > completed);
	std::error_code cleanupError;
	FLOWUI_CHECK(std::filesystem::remove(path, cleanupError) && !cleanupError);
	FLOWUI_CHECK(std::filesystem::remove(temporaryDirectory, cleanupError) && !cleanupError);
	auto permit = test::requireValue(Bridge::prepareCleanup(app));
	FLOWUI_CHECK(provider.traces().back()->completed);
	FLOWUI_CHECK(storage.completedSerial() >= receipt.serial);
	FLOWUI_CHECK(countDestruction(originalViewIdentity) == 0);
	FLOWUI_CHECK(countDestruction(originalImageIdentity) == 0);
	finish(app, std::move(permit));
	FLOWUI_CHECK(countDestruction(originalViewIdentity) == 1);
	FLOWUI_CHECK(countDestruction(originalImageIdentity) == 1);
	assertOrdered(ledger, 1);
}
void initializedWithoutFrame() {
	Ledger ledger;
	TraceScope scope(ledger);
	{
		App empty;
		auto app = application();
		ledger.clear();
	}
	assertOrdered(ledger, 1);
}
void graphicsFailureRetry(bool persistent) {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	draw(app);
	auto& provider = service();
	auto* window = provider.windowForTesting(app.mainWindowId());
	const auto live = provider.resourceOps().counters().live;
	provider.setTerminalFault(Service::TerminalBoundary::Graphics, persistent ? UINT32_MAX : 1);
	ledger.clear();
	const auto failed = Bridge::prepareCleanup(app);
	FLOWUI_CHECK(!failed && window && window->attachment);
	FLOWUI_CHECK(provider.terminalReleaseSnapshot().stage ==
				 renderer::TerminalReleaseStage::Graphics);
	FLOWUI_CHECK(provider.resourceOps().counters().live == live);
	assertRetained(ledger);
	FLOWUI_CHECK(!app.beginFrame());
	if (persistent) {
		FLOWUI_CHECK(!Bridge::prepareCleanup(app));
		assertRetained(ledger);
		provider.clearTerminalFaults();
	}
	auto permit = test::requireValue(Bridge::prepareCleanup(app));
	FLOWUI_CHECK(provider.terminalReleaseSnapshot().disposition ==
				 renderer::TerminalDisposition::Drained);
	finish(app, std::move(permit));
	assertOrdered(ledger, 1);
}
void targetFailureRetry(Service::TerminalBoundary boundary) {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	auto& provider = service();
	if (boundary == Service::TerminalBoundary::Presentation) {
		provider.deferNextPresentation();
		draw(app);
	} else {
		auto* window = provider.windowForTesting(app.mainWindowId());
		FLOWUI_CHECK(window);
		auto acquired = test::requireValue(provider.acquireFrame(*window, app.mainWindowId()));
		FLOWUI_CHECK(acquired);
	}
	provider.setTerminalFault(boundary, 1);
	ledger.clear();
	FLOWUI_CHECK(!Bridge::prepareCleanup(app));
	const auto expected = boundary == Service::TerminalBoundary::Presentation
							  ? renderer::TerminalReleaseStage::Presentation
							  : renderer::TerminalReleaseStage::Acquisition;
	FLOWUI_CHECK(provider.terminalReleaseSnapshot().stage == expected);
	FLOWUI_CHECK(ledger.first(Event::GraphicsRetired) < ledger.count);
	assertRetained(ledger);
	finish(app, test::requireValue(Bridge::prepareCleanup(app)));
	assertOrdered(ledger, 1);
}
void capabilitiesSurviveMoves() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	auto& provider = service();
	auto* window = provider.windowForTesting(app.mainWindowId());
	FLOWUI_CHECK(window);
	auto acquisition = test::requireValue(provider.acquireFrame(*window, app.mainWindowId()));
	renderer::FrameAcquisition moved(std::move(acquisition));
	FLOWUI_CHECK(!acquisition && moved);
	ledger.clear();
	FLOWUI_CHECK(!Bridge::prepareCleanup(app));
	FLOWUI_CHECK(moved && window->acquisitionCapability == &moved && window->attachment);
	assertRetained(ledger);
	moved = {};
	FLOWUI_CHECK(!window->acquisitionCapability);
	finish(app, test::requireValue(Bridge::prepareCleanup(app)));
	assertOrdered(ledger, 1);
}
void cancellationFailureRetainsPrepared() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	FLOWUI_CHECK(app.beginFrame());
	FLOWUI_CHECK(app.endFrame());
	auto& provider = service();
	auto* window = provider.windowForTesting(app.mainWindowId());
	FLOWUI_CHECK(window && window->preparedOwners == 1);
	provider.setTerminalFault(Service::TerminalBoundary::Cancellation, 1);
	ledger.clear();
	FLOWUI_CHECK(!Bridge::prepareCleanup(app));
	FLOWUI_CHECK(window->preparedOwners == 1 && window->attachment);
	assertRetained(ledger);
	finish(app, test::requireValue(Bridge::prepareCleanup(app)));
	assertOrdered(ledger, 1);
}
void nativeLossDoesNotComplete() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	draw(app);
	auto& provider = service();
	auto& storage = storageFor(app);
	const auto completed = storage.completedSerial();
	provider.observeNativeLossForTesting();
	provider.observeNativeLossForTesting();
	ledger.clear();
	auto permit = test::requireValue(Bridge::prepareCleanup(app));
	const auto snapshot = provider.terminalReleaseSnapshot();
	FLOWUI_CHECK(snapshot.authoritativeNativeLoss);
	FLOWUI_CHECK(snapshot.disposition == renderer::TerminalDisposition::DeviceLost);
	FLOWUI_CHECK(storage.completedSerial() == completed);
	FLOWUI_CHECK(!provider.traces().back()->completed);
	finish(app, std::move(permit));
	assertOrdered(ledger, 1);
}
void logicalStopIsNotNativeLoss() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	draw(app);
	auto& provider = service();
	auto& storage = storageFor(app);
	const auto completed = storage.completedSerial();
	provider.markLost();
	ledger.clear();
	auto permit = test::requireValue(Bridge::prepareCleanup(app));
	FLOWUI_CHECK(!provider.terminalReleaseSnapshot().authoritativeNativeLoss);
	FLOWUI_CHECK(provider.terminalReleaseSnapshot().disposition ==
				 renderer::TerminalDisposition::Drained);
	FLOWUI_CHECK(storage.completedSerial() == completed);
	FLOWUI_CHECK(!provider.traces().back()->completed);
	finish(app, std::move(permit));
	assertOrdered(ledger, 1);
}
void consumedAndForeignPermits() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	auto& provider = service();
	ledger.clear();
	auto old = test::requireValue(Bridge::prepareCleanup(app));
	auto current = test::requireValue(Bridge::prepareCleanup(app));
	FLOWUI_CHECK(!provider.beginTerminalDisposal(std::move(old)) && old);
	Service foreign;
	FLOWUI_CHECK(!foreign.beginTerminalDisposal(std::move(current)) && current);
	finish(app, std::move(current));
	FLOWUI_CHECK(!current);
	FLOWUI_CHECK(!provider.beginTerminalDisposal(std::move(current)));
	FLOWUI_CHECK(ledger.occurrences(Event::PermitConsumed) == 1);
}
void wrongStorageAuthorization() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	auto& provider = service();
	detail::storage::ActiveStorageSystem foreign(provider.resourceOps());
	foreign.initialize({});
	const auto actualStorageIdentity = storageFor(app).storageDomainIdentity();
	ledger.clear();
	auto permit = test::requireValue(Bridge::prepareCleanup(app));
	provider.setTerminalFault(Service::TerminalBoundary::ProviderChildren, 1);
	FLOWUI_CHECK(!Bridge::disposeCleanup(app, std::move(permit)));
	auto access = test::requireValue(provider.terminalDisposalAccess());
	FLOWUI_CHECK(!foreign.shutdown(access));
	FLOWUI_CHECK(!renderer::TerminalDisposalAccess{}.validateFor(
		actualStorageIdentity, provider.resourceOps().domainIdentity(),
		provider.resourceOps().deviceEpoch()));
	FLOWUI_CHECK(Bridge::disposeCleanup(app, {}));
}
void multipleWindowsRetainSharedRoots() {
	for (uint32_t variant = 0; variant < 3; ++variant) {
		Ledger ledger;
		TraceScope scope(ledger);
		auto app = application();
		const auto first = test::requireValue(app.createWindow(
			WindowConfigOverrides{.width = variant == 1 ? 200 : 180, .height = 110}));
		const auto second = test::requireValue(app.createWindow(
			WindowConfigOverrides{.width = variant == 1 ? 180 : 200, .height = 120}));
		draw(app, variant == 1 ? second : first);
		draw(app, variant == 1 ? first : second);
		auto& provider = service();
		const auto failing = variant == 0 ? app.mainWindowId() : variant == 1 ? first : second;
		provider.setTerminalFault(Service::TerminalBoundary::Presentation, 1, failing);
		ledger.clear();
		FLOWUI_CHECK(!Bridge::prepareCleanup(app));
		FLOWUI_CHECK(provider.terminalReleaseSnapshot().failingWindow == failing);
		FLOWUI_CHECK(provider.terminalReleaseSnapshot().ownedWindows == 3);
		assertRetained(ledger);
		finish(app, test::requireValue(Bridge::prepareCleanup(app)));
		assertOrdered(ledger, 3);
		FLOWUI_CHECK(ledger.occurrences(Event::GraphicsRetired) == 1);
		FLOWUI_CHECK(ledger.occurrences(Event::AcquisitionRetired) == 3);
		FLOWUI_CHECK(ledger.occurrences(Event::PresentationRetired) == 3);
		std::printf("H03PASS I09.failure-owner-position-%u\n", variant);
	}
}
void failedCreationRetainsCandidate() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	draw(app);
	auto& provider = service();
	provider.setTerminalFault(Service::TerminalBoundary::WindowCreation, 1);
	provider.setTerminalFault(Service::TerminalBoundary::TargetRelease, UINT32_MAX);
	const auto created = app.createWindow(WindowConfigOverrides{.width = 200, .height = 120});
	FLOWUI_CHECK(!created);
	// The failed candidate is still owned even though it never entered ready-window polling.
	FLOWUI_CHECK(provider.terminalReleaseSnapshot().ownedWindows == 2);
	provider.clearTerminalFaults();
	ledger.clear();
	finish(app, test::requireValue(Bridge::prepareCleanup(app)));
	assertOrdered(ledger, 2);
}
void compatibilityAssurance() {
	for (uint32_t variant = 0; variant < 3; ++variant) {
		Ledger ledger;
		TraceScope scope(ledger);
		auto app = application();
		auto& provider = service();
		WindowId compatible = app.mainWindowId();
		if (variant == 2)
			compatible = test::requireValue(
				app.createWindow(WindowConfigOverrides{.width = 180, .height = 110}));
		if (variant == 1)
			provider.setRetirementAssuranceForTesting(renderer::RetirementAssurance::Compatibility);
		if (variant == 2) {
			FLOWUI_CHECK(provider.setWindowRetirementAssuranceForTesting(
				compatible, renderer::RetirementAssurance::Compatibility));
			FLOWUI_CHECK(provider.windowForTesting(app.mainWindowId())->retirementAssurance ==
						 renderer::RetirementAssurance::Exact);
		}
		ledger.clear();
		auto permit = test::requireValue(Bridge::prepareCleanup(app));
		const auto expected = variant == 0 ? renderer::RetirementAssurance::Exact
										   : renderer::RetirementAssurance::Compatibility;
		FLOWUI_CHECK(provider.terminalReleaseSnapshot().assurance == expected);
		FLOWUI_CHECK(!provider.setWindowRetirementAssuranceForTesting(
			compatible, renderer::RetirementAssurance::Exact));
		finish(app, std::move(permit));
		assertOrdered(ledger, variant == 2 ? 2 : 1);
		std::printf("H03PASS W09.%s\n", variant == 0   ? "all-exact-targets"
										: variant == 1 ? "compatibility-target"
													   : "mixed-exact-compatibility-targets");
	}
}
void compatibilityProofSurvivesRetry() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	const auto secondary = test::requireValue(app.createWindowLikeMain());
	auto& provider = service();
	auto* main = provider.windowForTesting(app.mainWindowId());
	FLOWUI_CHECK(main && provider.windowForTesting(secondary));
	FLOWUI_CHECK(provider.setWindowRetirementAssuranceForTesting(
		app.mainWindowId(), renderer::RetirementAssurance::Compatibility));
	FLOWUI_CHECK(provider.windowForTesting(secondary)->retirementAssurance ==
				 renderer::RetirementAssurance::Exact);
	provider.setTerminalFault(Service::TerminalBoundary::Presentation, 1, secondary);
	ledger.clear();
	FLOWUI_CHECK(!Bridge::prepareCleanup(app));
	FLOWUI_CHECK(main->presentationRetirementProven &&
				 main->retirementAssurance == renderer::RetirementAssurance::Compatibility);
	FLOWUI_CHECK(!provider.windowForTesting(secondary)->presentationRetirementProven);
	assertRetained(ledger);
	const auto presentationCalls =
		provider.terminalBoundaryCallCount(Service::TerminalBoundary::Presentation);
	auto permit = test::requireValue(Bridge::prepareCleanup(app));
	FLOWUI_CHECK(provider.terminalReleaseSnapshot().assurance ==
				 renderer::RetirementAssurance::Compatibility);
	FLOWUI_CHECK(provider.terminalBoundaryCallCount(Service::TerminalBoundary::Presentation) ==
				 presentationCalls + 1);
	FLOWUI_CHECK(ledger.occurrences(Event::GraphicsRetired) == 1);
	FLOWUI_CHECK(ledger.occurrences(Event::PresentationRetired) == 2);
	finish(app, std::move(permit));
	assertOrdered(ledger, 2);
}
void moveAssignmentUsesSameCleanup() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	draw(app);
	ledger.clear();
	app = App{};
	assertOrdered(ledger, 1);
}
void repeatedCleanupIsHarmless() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	ledger.clear();
	finish(app, test::requireValue(Bridge::prepareCleanup(app)));
	const auto released = ledger.count;
	FLOWUI_CHECK(Bridge::disposeCleanup(app, {}));
	FLOWUI_CHECK(ledger.count == released);
}
void attemptOverflowRetainsOwners() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	draw(app);
	auto& provider = service();
	auto& storage = storageFor(app);
	const auto completed = storage.completedSerial();
	FLOWUI_CHECK(provider.setTerminalAttemptForTesting(UINT64_MAX));
	ledger.clear();
	const auto failed = Bridge::prepareCleanup(app);
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::IdentitySpaceExhausted);
	FLOWUI_CHECK(provider.terminalReleaseSnapshot().binding.attemptIdentity == UINT64_MAX);
	FLOWUI_CHECK(storage.completedSerial() == completed);
	FLOWUI_CHECK(provider.terminalBoundaryCallCount(Service::TerminalBoundary::Graphics) == 0);
	assertRetained(ledger);
	FLOWUI_CHECK(provider.setTerminalAttemptForTesting(0));
	finish(app, test::requireValue(Bridge::prepareCleanup(app)));
	assertOrdered(ledger, 1);
}

void checkedDisposalRetries(Service::TerminalBoundary boundary) {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	draw(app);
	auto& provider = service();
	ledger.clear();
	auto permit = test::requireValue(Bridge::prepareCleanup(app));
	provider.setTerminalFault(boundary, 1);
	FLOWUI_CHECK(!Bridge::disposeCleanup(app, std::move(permit)));
	FLOWUI_CHECK(!permit);
	FLOWUI_CHECK(ledger.first(Event::RootsDestroyed) == ledger.count);
	FLOWUI_CHECK(ledger.first(Event::HostReleased) == ledger.count);
	FLOWUI_CHECK(!Bridge::prepareCleanup(app));
	FLOWUI_CHECK(Bridge::disposeCleanup(app, {}));
	assertOrdered(ledger, 1);
	FLOWUI_CHECK(ledger.occurrences(Event::ProviderChildrenReleased) == 1);
}
void offscreenShutdownAndSpoofedLoss(bool spoofLoss, bool nativeLoss = false) {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	auto& manager = test::requireValue(app.viewPorts()).get();
	uint32_t callbacks = 0;
	FLOWUI_CHECK(test::requireValue(manager.create("h03/offscreen")));
	auto* producer = test::requireValue(manager.getViewPort("h03/offscreen"));
	FLOWUI_CHECK(producer->setPrepareCallback(
		[&callbacks, spoofLoss](CommonViewportContext& context) noexcept -> Status {
			++callbacks;
			if (spoofLoss)
				return unexpectedError(
					makeError(ErrorCode::VulkanDeviceLost, ErrorSite::ViewportPrepare));
			const std::array<ViewportCommand, 1> commands{
				ViewportRectangle{.bounds = {0, 0, 48, 32}}};
			return context.draw(commands);
		}));
	const auto ticket =
		test::requireValue(manager.requestProduction(producer->imageSource(), {48, 32}));
	FLOWUI_CHECK(app.minimize_window(app.mainWindowId()));
	const auto progressed = app.pollEvents();
	if (!spoofLoss)
		FLOWUI_CHECK(progressed);
	FLOWUI_CHECK(callbacks == 1);
	const auto production = test::requireValue(manager.pollProduction(ticket));
	if (spoofLoss) {
		FLOWUI_CHECK(production.state == ViewportProductionState::Failed);
		FLOWUI_CHECK(production.error.code == ErrorCode::VulkanDeviceLost);
		FLOWUI_CHECK(service().runtimeSnapshot().state != renderer::RendererDomainState::Lost);
	} else {
		FLOWUI_CHECK(production.state == ViewportProductionState::Accepted);
		FLOWUI_CHECK(service().traces().back()->offscreen);
		FLOWUI_CHECK(!service().traces().back()->completed);
	}
	auto& storage = storageFor(app);
	const auto completed = storage.completedSerial();
	if (nativeLoss)
		service().observeNativeLossForTesting();
	ledger.clear();
	auto permit = test::requireValue(Bridge::prepareCleanup(app));
	FLOWUI_CHECK(service().terminalReleaseSnapshot().authoritativeNativeLoss == nativeLoss);
	if (nativeLoss) {
		FLOWUI_CHECK(service().terminalReleaseSnapshot().disposition ==
					 renderer::TerminalDisposition::DeviceLost);
		FLOWUI_CHECK(!service().traces().back()->completed);
		FLOWUI_CHECK(storage.completedSerial() == completed);
	} else if (!spoofLoss)
		FLOWUI_CHECK(service().traces().back()->completed);
	finish(app, std::move(permit));
	assertOrdered(ledger, 1);
}
void queuedUploadIsNotAdmittedAtShutdown() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	auto& storage = storageFor(app);
	const auto buffer =
		storage.createBuffer({.size = 32,
							  .usage = detail::storage::BufferUsage::Storage |
									   detail::storage::BufferUsage::TransferDestination,
							  .memory = detail::storage::MemoryPreference::HostVisible,
							  .access = detail::storage::AccessMode::CpuWrite});
	const std::array bytes{std::byte{1}, std::byte{2}};
	const auto blob = storage.createBlob(bytes, 0);
	const auto upload =
		storage.enqueueUpload({.byteCount = bytes.size(),
							   .source = blob,
							   .destinationBuffer = buffer,
							   .destination = detail::storage::UploadDestination::Buffer,
							   .releaseSourceWhenComplete = true});
	FLOWUI_CHECK(storage.queuedUploadCount() != 0);
	const auto completed = storage.completedSerial();
	ledger.clear();
	auto permit = test::requireValue(Bridge::prepareCleanup(app));
	FLOWUI_CHECK(storage.completedSerial() == completed);
	FLOWUI_CHECK(storage.uploadState(upload) != detail::storage::ResourceState::Ready);
	FLOWUI_CHECK(!service().progressTransfers({UINT32_MAX}));
	FLOWUI_CHECK(ledger.first(Event::NativePayloadCreated) == ledger.count);
	finish(app, std::move(permit));
	assertOrdered(ledger, 1);
}
void bootstrapAttachmentFailure() {
	Ledger ledger;
	TraceScope scope(ledger);
	recording::RecordingPlatformBridge::failNextAttachmentForTesting();
	const auto created = makeApplication(configuration());
	FLOWUI_CHECK(!created && created.error().code == ErrorCode::AllocationFailed);
	FLOWUI_CHECK(!Service::activeService());
	FLOWUI_CHECK(ledger.occurrences(Event::HostReleased) == 1);
	FLOWUI_CHECK(ledger.occurrences(Event::AttachmentReleased) == 0);
	FLOWUI_CHECK(ledger.occurrences(Event::RootsDestroyed) == 1);
	FLOWUI_CHECK(ledger.first(Event::RootsDestroyed) < ledger.first(Event::HostReleased));
}
void storageAttachmentFailure() {
	Ledger ledger;
	TraceScope scope(ledger);
	Service::failNextStorageAttachmentForTesting();
	const auto created = makeApplication(configuration());
	FLOWUI_CHECK(!created && created.error().code == ErrorCode::AllocationFailed);
	FLOWUI_CHECK(created.error().site == ErrorSite::StorageInitialize);
	FLOWUI_CHECK(!Service::activeService());
	FLOWUI_CHECK(ledger.occurrences(Event::NativePayloadCreated) ==
				 ledger.occurrences(Event::NativePayloadDestroyed));
	FLOWUI_CHECK(ledger.occurrences(Event::PermitConsumed) == 1);
	FLOWUI_CHECK(ledger.occurrences(Event::AttachmentReleased) == 1);
	FLOWUI_CHECK(ledger.occurrences(Event::RootsDestroyed) == 1);
	FLOWUI_CHECK(ledger.occurrences(Event::HostReleased) == 1);
	FLOWUI_CHECK(ledger.first(Event::AttachmentReleased) < ledger.first(Event::RootsDestroyed));
	FLOWUI_CHECK(ledger.first(Event::RootsDestroyed) < ledger.first(Event::HostReleased));
}
void acceptedInitialUploadRetainedDuringRollback() {
	Ledger ledger;
	TraceScope scope(ledger);
	Service::failNextInitialUploadAfterAcceptanceForTesting();
	const auto created = makeApplication(configuration());
	FLOWUI_CHECK(!created && created.error().code == ErrorCode::AllocationFailed);
	FLOWUI_CHECK(created.error().site == ErrorSite::RendererInitialize);
	FLOWUI_CHECK(!Service::activeService());
	FLOWUI_CHECK(ledger.occurrences(Event::TransferAccepted) == 1);
	FLOWUI_CHECK(ledger.occurrences(Event::TransferCompleted) == 1);
	const auto accepted = ledger.first(Event::TransferAccepted);
	const auto completed = ledger.first(Event::TransferCompleted);
	FLOWUI_CHECK(ledger.events[accepted].generation != 0);
	FLOWUI_CHECK(ledger.events[accepted].generation == ledger.events[completed].generation);
	FLOWUI_CHECK(ledger.events[accepted].domainIdentity == ledger.events[completed].domainIdentity);
	FLOWUI_CHECK(ledger.events[accepted].deviceEpoch == ledger.events[completed].deviceEpoch);
	FLOWUI_CHECK(accepted < ledger.first(Event::AdmissionStopped));
	FLOWUI_CHECK(ledger.first(Event::AdmissionStopped) < completed);
	FLOWUI_CHECK(completed < ledger.first(Event::PermitIssued));
	FLOWUI_CHECK(ledger.occurrences(Event::NativePayloadCreated) ==
				 ledger.occurrences(Event::NativePayloadDestroyed));
	assertOrdered(ledger, 1);
}
void partialNativeAllocationFailures() {
	for (uint64_t checkpoint = 1; checkpoint <= 8; ++checkpoint) {
		Ledger ledger;
		TraceScope scope(ledger);
		Service::failNextServiceResourceCheckpoint(checkpoint);
		{
			auto created = makeApplication(configuration());
			if (created) {
				// Checkpoints after required startup resources may be reached only by later work.
				Service::activeService()->resourceOps().setFailureCountdown(0);
			}
		}
		FLOWUI_CHECK(!Service::activeService());
		FLOWUI_CHECK(ledger.occurrences(Event::NativePayloadCreated) ==
					 ledger.occurrences(Event::NativePayloadDestroyed));
		FLOWUI_CHECK(ledger.occurrences(Event::RootsDestroyed) == 1);
		FLOWUI_CHECK(ledger.occurrences(Event::AttachmentReleased) == 1);
		FLOWUI_CHECK(ledger.occurrences(Event::HostReleased) == 1);
		FLOWUI_CHECK(ledger.first(Event::AttachmentReleased) < ledger.first(Event::HostReleased));
		std::printf("H03PASS I04.native-startup-checkpoint-%llu\n",
					static_cast<unsigned long long>(checkpoint));
	}
}
void noWorkOwnerAuthority() {
	Service owner;
	auto permit = test::requireValue(owner.prepareTerminalRelease());
	const auto observed = owner.terminalReleaseSnapshot();
	FLOWUI_CHECK(observed.disposition == renderer::TerminalDisposition::NoNativeWork);
	FLOWUI_CHECK(observed.assurance == renderer::RetirementAssurance::NotApplicable);
	FLOWUI_CHECK(owner.beginTerminalDisposal(std::move(permit)));
	FLOWUI_CHECK(owner.releaseTerminalChildren());
	FLOWUI_CHECK(owner.destroyDrained());
}
void managerRecordRemovalRetainsFacade() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	auto& manager = test::requireValue(app.viewPorts()).get();
	auto* original = renderer::ViewportManagerAccess::registry(manager);
	FLOWUI_CHECK(original);
	auto& storage = storageFor(app);
	storage.setManagerFailureCountdown(1);
	const auto failed = service().destroyViewportManager(manager);
	FLOWUI_CHECK(!failed);
	FLOWUI_CHECK(renderer::ViewportManagerAccess::registry(manager) == original);
	storage.setManagerFailureCountdown(0);
	FLOWUI_CHECK(service().destroyViewportManager(manager));
	FLOWUI_CHECK(!renderer::ViewportManagerAccess::registry(manager));
	ledger.clear();
	finish(app, test::requireValue(Bridge::prepareCleanup(app)));
	assertOrdered(ledger, 1);
}

struct ReleaseObservation {
	App* app = nullptr;
	std::array<uint32_t, 2> order{};
	uint32_t calls = 0;
	uint32_t reported = 0;
	bool reentryRejected = true;
	bool dependenciesAlive = true;
};
struct ReleaseCallbackState {
	ReleaseObservation* observation = nullptr;
	Service::WindowState* window = nullptr;
	Service* provider = nullptr;
	uint32_t ordinal = 0;
	ReleaseCallbackState(ReleaseObservation& observed, Service::WindowState& target, Service& owner,
						 uint32_t identity) noexcept
		: observation(&observed), window(&target), provider(&owner), ordinal(identity) {}
	ReleaseCallbackState(const ReleaseCallbackState&) = delete;
	ReleaseCallbackState& operator=(const ReleaseCallbackState&) = delete;
	~ReleaseCallbackState() noexcept {
		if (observation->calls < observation->order.size())
			observation->order[observation->calls] = ordinal;
		++observation->calls;
		observation->dependenciesAlive &=
			bool(window->attachment) && !window->frames.empty() &&
			provider->resourceOps().counters().live[static_cast<size_t>(recording::Family::Image)] >
				0 &&
			provider->terminalReleaseSnapshot().phase == renderer::TerminalReleasePhase::Disposing;
		observation->reentryRejected &= !Bridge::prepareCleanup(*observation->app);
		observation->reentryRejected &= !observation->app->beginFrame();
		observation->app->reportError(
			makeError(ErrorCode::ResourceInUse, ErrorSite::ViewportDestroy));
	}
};
struct CallbackGroup {
	std::unique_ptr<ReleaseCallbackState> callback;
};
void releaseCallbacksKeepDependenciesAndRejectReentry() {
	ReleaseObservation observation;
	Ledger ledger;
	TraceScope scope(ledger);
	auto config = configuration();
	config.errors.observer.sink = {&observation,
								   [](void* context, const ErrorEventView& event) noexcept {
									   if (event.kind == ErrorEventKind::Reported)
										   ++static_cast<ReleaseObservation*>(context)->reported;
								   }};
	auto app = test::requireValue(makeApplication(config));
	observation.app = &app;
	auto& provider = service();
	auto& storage = storageFor(app);
	auto* window = provider.windowForTesting(app.mainWindowId());
	FLOWUI_CHECK(window);
	const auto image = storage.createImage(
		{.width = 2, .height = 2, .usage = detail::storage::ImageUsage::Sampled});
	CallbackGroup first{std::make_unique<ReleaseCallbackState>(observation, *window, provider, 1)};
	const auto firstGroup = test::requireValue(
		storage.adoptNativeGroup(std::move(first), std::array{detail::storage::useOf(image)}));
	CallbackGroup second{std::make_unique<ReleaseCallbackState>(observation, *window, provider, 2)};
	const auto secondGroup = test::requireValue(storage.adoptNativeGroup(
		std::move(second), std::array{detail::storage::useOf(firstGroup)}));
	FLOWUI_CHECK(secondGroup);
	storage.releaseImage(image);
	ledger.clear();
	finish(app, test::requireValue(Bridge::prepareCleanup(app)));
	FLOWUI_CHECK(observation.calls == 2 && observation.reported == 2);
	FLOWUI_CHECK(observation.order[0] == 2 && observation.order[1] == 1);
	FLOWUI_CHECK(observation.dependenciesAlive && observation.reentryRejected);
	assertOrdered(ledger, 1);
}

void completedBeforeLossRemainsCompleted() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	draw(app);
	auto& provider = service();
	auto& storage = storageFor(app);
	auto* window = provider.windowForTesting(app.mainWindowId());
	FLOWUI_CHECK(window);
	provider.advanceCompletions();
	FLOWUI_CHECK(provider.progress(*window, {UINT32_MAX}));
	FLOWUI_CHECK(provider.traces().front()->completed);
	draw(app);
	const auto completed = storage.completedSerial();
	FLOWUI_CHECK(!provider.traces().back()->completed);
	provider.observeNativeLossForTesting();
	auto permit = test::requireValue(Bridge::prepareCleanup(app));
	FLOWUI_CHECK(storage.completedSerial() == completed);
	FLOWUI_CHECK(provider.traces().front()->completed && !provider.traces().back()->completed);
	finish(app, std::move(permit));
}

[[nodiscard]] Service::PreparedFrame prepareExternalFrame(App& app) {
	auto& provider = service();
	auto* window = provider.windowForTesting(app.mainWindowId());
	FLOWUI_CHECK(window && provider.beginFrame(*window));
	auto& manager = test::requireValue(app.viewPorts()).get();
	auto& storage = storageFor(app);
	const auto frame = storage.beginFrame(
		app.mainWindowId(), {.frameSlot = provider.frameSlot(*window), .frameNumber = 100});
	FLOWUI_CHECK(provider.beginViewportFrame(manager, frame.frameSlot));
	const detail::render::PacketTarget target{frame.domainIdentity, frame.window, frame.epoch, 0,
											  provider.targetExtent(*window)};
	return test::requireValue(provider.prepare(*window, manager, frame, target, {}
#if FLOW_UI_DEV_MODE
											   ,
											   nullptr
#endif
											   ));
}
void recordExternalFrame(App& app, const Service::PreparedFrame& prepared,
						 const renderer::FrameAcquisition& acquisition) {
	auto& provider = service();
	auto* window = provider.windowForTesting(app.mainWindowId());
	auto& manager = test::requireValue(app.viewPorts()).get();
	FLOWUI_CHECK(window);
	FLOWUI_CHECK(provider.recordFrame(*window, app.mainWindowId(), acquisition.imageIndex, prepared,
									  manager
#if FLOW_UI_DEV_MODE
									  ,
									  test::requireValue(app.devMonitoring()).get(),
									  devSystems::WindowFrameKey{app.mainWindowId(), 100}, 100
#endif
									  ));
}
void externalPreparedBorrower(bool dropPrepared = false) {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	auto prepared = prepareExternalFrame(app);
	std::optional<Service::PreparedFrame> moved{std::move(prepared)};
	FLOWUI_CHECK(!prepared.readLease() && moved->readLease());
	ledger.clear();
	FLOWUI_CHECK(!Bridge::prepareCleanup(app));
	FLOWUI_CHECK(moved->readLease() &&
				 service().terminalReleaseSnapshot().pendingPreparations == 1);
	assertRetained(ledger);
	if (dropPrepared)
		moved.reset();
	else
		FLOWUI_CHECK(service().cancelPrepared(std::move(*moved)) && !moved->readLease());
	FLOWUI_CHECK(service().terminalReleaseSnapshot().pendingPreparations == 0);
	finish(app, test::requireValue(Bridge::prepareCleanup(app)));
	assertOrdered(ledger, 1);
}
void externalOutputBorrower(bool uncertainSubmission) {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	auto& provider = service();
	auto& storage = storageFor(app);
	auto* window = provider.windowForTesting(app.mainWindowId());
	FLOWUI_CHECK(window);
	auto prepared = prepareExternalFrame(app);
	auto acquisition = test::requireValue(provider.acquireFrame(*window, app.mainWindowId()));
	recordExternalFrame(app, prepared, acquisition);
	const auto completed = storage.completedSerial();
	if (uncertainSubmission)
		provider.setTerminalFault(Service::TerminalBoundary::Submission, 1);
	auto submission = provider.submit(*window, std::move(prepared), acquisition.imageIndex);
	ledger.clear();
	if (uncertainSubmission) {
		FLOWUI_CHECK(!submission && window->uncertainFrameEpoch != 0);
		acquisition = {};
		auto permit = test::requireValue(Bridge::prepareCleanup(app));
		FLOWUI_CHECK(storage.completedSerial() == completed);
		FLOWUI_CHECK(provider.terminalReleaseSnapshot().disposition ==
					 renderer::TerminalDisposition::Drained);
		FLOWUI_CHECK(!provider.terminalReleaseSnapshot().authoritativeNativeLoss);
		finish(app, std::move(permit));
	} else {
		FLOWUI_CHECK(submission && submission->output);
		FLOWUI_CHECK(!Bridge::prepareCleanup(app));
		FLOWUI_CHECK(submission->output && window->pendingOutputs == 1);
		assertRetained(ledger);
		submission->output = {};
		FLOWUI_CHECK(storage.completedSerial() == completed &&
					 window->frames[window->currentFrame].pending);
		finish(app, test::requireValue(Bridge::prepareCleanup(app)));
	}
	assertOrdered(ledger, 1);
}
void reportBackpressureDoesNotAuthorizeRelease() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	draw(app);
	auto& provider = service();
	auto& storage = storageFor(app);
	const auto completed = storage.completedSerial();
	uint32_t observations = 0;
	renderer::RuntimeEventSink blocked{&observations,
									   [](void* context, const renderer::RuntimeEvent&) noexcept {
										   ++*static_cast<uint32_t*>(context);
										   return false;
									   }};
	const auto delivery = test::requireValue(provider.collectWorkReports({UINT32_MAX}, blocked));
	FLOWUI_CHECK(observations != 0 && delivery.remaining && delivery.deliveredReports == 0);
	FLOWUI_CHECK(storage.completedSerial() == completed && !provider.traces().back()->completed);
	provider.setTerminalFault(Service::TerminalBoundary::Graphics, 1);
	ledger.clear();
	FLOWUI_CHECK(!Bridge::prepareCleanup(app));
	FLOWUI_CHECK(storage.completedSerial() == completed);
	assertRetained(ledger);
	finish(app, test::requireValue(Bridge::prepareCleanup(app)));
	assertOrdered(ledger, 1);
}

struct DestructivePhaseObservation {
	std::array<uint64_t, 6> boundaries{};
	std::array<uint64_t, static_cast<size_t>(recording::Family::Count)> publications{};
	Service* provider = nullptr;
	uint64_t allocationAttempts = 0;
	size_t submissions = 0;
	bool observed = false;
	bool unchanged = false;
};
constexpr std::array observedNonReleaseBoundaries{
	Service::TerminalBoundary::Graphics,	   Service::TerminalBoundary::Acquisition,
	Service::TerminalBoundary::Presentation,   Service::TerminalBoundary::Submission,
	Service::TerminalBoundary::WindowCreation, Service::TerminalBoundary::Cancellation};
struct DestructivePhaseState {
	DestructivePhaseObservation* observation;
	explicit DestructivePhaseState(DestructivePhaseObservation& observed) noexcept
		: observation(&observed) {}
	~DestructivePhaseState() noexcept {
		auto& observed = *observation;
		auto& provider = *observed.provider;
		observed.observed = true;
		observed.unchanged =
			provider.terminalReleaseSnapshot().phase == renderer::TerminalReleasePhase::Disposing &&
			provider.traces().size() == observed.submissions &&
			provider.resourceOps().counters().operationAttempts == observed.allocationAttempts &&
			provider.resourceOps().counters().created == observed.publications;
		for (size_t index = 0; index < observedNonReleaseBoundaries.size(); ++index)
			observed.unchanged &=
				provider.terminalBoundaryCallCount(observedNonReleaseBoundaries[index]) ==
				observed.boundaries[index];
	}
};
struct DestructivePhaseGroup {
	std::unique_ptr<DestructivePhaseState> state;
};
void consumedPermitPerformsOnlyCertifiedRelease() {
	DestructivePhaseObservation observation;
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	draw(app);
	auto& provider = service();
	observation.provider = &provider;
	DestructivePhaseGroup callback{std::make_unique<DestructivePhaseState>(observation)};
	FLOWUI_CHECK(storageFor(app).adoptNativeGroup(std::move(callback)));
	ledger.clear();
	auto permit = test::requireValue(Bridge::prepareCleanup(app));
	for (size_t index = 0; index < observedNonReleaseBoundaries.size(); ++index)
		observation.boundaries[index] =
			provider.terminalBoundaryCallCount(observedNonReleaseBoundaries[index]);
	FLOWUI_CHECK(observation.boundaries[0] == 1u && observation.boundaries[1] == 1u &&
				 observation.boundaries[2] == 1u && observation.boundaries[3] != 0u);
	observation.allocationAttempts = provider.resourceOps().counters().operationAttempts;
	observation.publications = provider.resourceOps().counters().created;
	observation.submissions = provider.traces().size();
	finish(app, std::move(permit));
	FLOWUI_CHECK(observation.observed && observation.unchanged);
	assertOrdered(ledger, 1);
}

#include "UnregisterFailureChecks.hpp"

struct FatalReentryState {
	App* app;
	explicit FatalReentryState(App& observed) noexcept : app(&observed) {}
	~FatalReentryState() noexcept { *app = App{}; }
};
struct FatalReentryGroup {
	std::unique_ptr<FatalReentryState> state;
};

/** A registry remains attached after its only target was released, with an arbitrary native child.
 */
struct DirectOwnerFixture {
	recording::RecordingPlatformProviderService platform;
	InputSink input;
	recording::RecordingPlatformProviderService::WindowState host;
	Service::WindowState window;
	std::unique_ptr<Service> provider = std::make_unique<Service>();
	detail::storage::ActiveStorageSystem storage{provider->resourceOps()};
	detail::storage::BufferHandle buffer{};
	DirectOwnerFixture() {
		FLOWUI_CHECK(platform.initialize({}) && input.initialize());
		FLOWUI_CHECK(platform.initializeWindow(host, 503, WindowConfig{}, input));
		recording::RecordingPlatformBridge bridge;
		FLOWUI_CHECK(provider->initializeDomain(bridge, platform, platform.presentationTarget(host),
												window, configuration()));
		FLOWUI_CHECK(provider->releaseWindow(window, 503, 0));
		storage.initialize({});
		FLOWUI_CHECK(provider->attachStorage(storage));
		buffer = storage.createBuffer({.size = 32,
									   .usage = detail::storage::BufferUsage::Storage,
									   .memory = detail::storage::MemoryPreference::HostVisible,
									   .access = detail::storage::AccessMode::CpuWrite});
		FLOWUI_CHECK(buffer);
	}
};

const char* fatalCase = nullptr;
bool sawFatal = false;
void fatalObserver(void*, const ErrorEventView& event) noexcept {
	if (event.kind == ErrorEventKind::Fatal) {
		sawFatal = true;
		std::fprintf(stdout, "H03_FATAL:%s:%u\n", fatalCase,
					 static_cast<unsigned>(event.error.code));
		std::fflush(stdout);
		if (std::strcmp(fatalCase, "F08.observer-reentry") == 0)
			detail::terminateForFatalError(event.error);
	}
}
[[noreturn]] void expectedTermination() noexcept {
	std::fprintf(stdout, "H03_TERMINATE:%s\n", fatalCase ? fatalCase : "unexpected");
	std::fflush(stdout);
	std::_Exit(sawFatal ? 86 : 87);
}
void runFatal(std::string_view selected) {
	fatalCase = selected.data();
	std::set_terminate(&expectedTermination);
	Ledger ledger;
	ledger.print = true;
	TraceScope scope(ledger);
	auto config = configuration();
	config.errors.observer.sink.callback = &fatalObserver;
	auto app = test::requireValue(makeApplication(config));
	auto& provider = service();
	if (selected == "F02.presentation")
		provider.deferNextPresentation();
	if (selected == "F02.acquisition") {
		auto* window = provider.windowForTesting(app.mainWindowId());
		FLOWUI_CHECK(window);
		auto acquired = test::requireValue(provider.acquireFrame(*window, app.mainWindowId()));
		FLOWUI_CHECK(acquired);
	} else
		draw(app);
	std::optional<DirectOwnerFixture> directOwner;
	if (selected == "F04.early-detach" || selected == "F04.direct-renderer")
		directOwner.emplace();
	ledger.clear();
	std::puts("H03_FAULT_ARMED");
	std::fflush(stdout);
	if (selected == "F01.graphics")
		provider.setTerminalFault(Service::TerminalBoundary::Graphics);
	else if (selected == "F02.presentation")
		provider.setTerminalFault(Service::TerminalBoundary::Presentation);
	else if (selected == "F02.acquisition")
		provider.setTerminalFault(Service::TerminalBoundary::Acquisition);
	else if (selected == "F03.acquisition" || selected == "F03.lost-acquisition") {
		auto* window = provider.windowForTesting(app.mainWindowId());
		FLOWUI_CHECK(window);
		provider.advanceCompletions();
		FLOWUI_CHECK(provider.progress(*window, {UINT32_MAX}));
		auto acquisition = test::requireValue(provider.acquireFrame(*window, app.mainWindowId()));
		if (selected == "F03.lost-acquisition")
			provider.observeNativeLossForTesting();
		app = App{};
	} else if (selected == "F03.prepared" || selected == "F03.lost-prepared") {
		auto prepared = prepareExternalFrame(app);
		FLOWUI_CHECK(prepared.readLease());
		if (selected == "F03.lost-prepared")
			provider.observeNativeLossForTesting();
		app = App{};
	} else if (selected == "F03.output" || selected == "F03.lost-output") {
		auto* window = provider.windowForTesting(app.mainWindowId());
		FLOWUI_CHECK(window);
		auto prepared = prepareExternalFrame(app);
		auto acquisition = test::requireValue(provider.acquireFrame(*window, app.mainWindowId()));
		recordExternalFrame(app, prepared, acquisition);
		auto accepted = test::requireValue(
			provider.submit(*window, std::move(prepared), acquisition.imageIndex));
		FLOWUI_CHECK(accepted.output);
		if (selected == "F03.lost-output")
			provider.observeNativeLossForTesting();
		app = App{};
	} else if (selected == "F06.reentry") {
		FatalReentryGroup group{std::make_unique<FatalReentryState>(app)};
		FLOWUI_CHECK(storageFor(app).adoptNativeGroup(std::move(group)));
	} else if (selected == "F04.roots")
		provider.setTerminalFault(Service::TerminalBoundary::RootRelease);
	else if (selected == "F04.early-detach") {
		directOwner->provider->detachStorage();
		std::_Exit(88);
	} else if (selected == "F04.direct-renderer") {
		directOwner->provider.reset();
		std::_Exit(88);
	} else if (selected == "F05.thread") {
		std::thread other([owned = std::move(app)]() mutable { owned = App{}; });
		other.join();
	} else if (selected == "F07.move") {
		provider.setTerminalFault(Service::TerminalBoundary::Graphics);
		app = App{};
	} else if (selected == "F08.observer-reentry") {
		provider.setTerminalFault(Service::TerminalBoundary::Graphics);
	} else
		FLOWUI_CHECK(false && "Unknown fatal scenario");
	// An unexpected normal return must never be accepted as a fatal-policy pass.
}
} // namespace

int main(int argumentCount, char** arguments) {
	if (argumentCount == 3 && std::strcmp(arguments[1], "--fatal-case") == 0) {
		runFatal(arguments[2]);
		return 88;
	}
	FlowUi::test::Runner runner;
	const auto run = [&runner](const char* id, const auto& operation) {
		runner.run(id, [&] {
			currentScenario = id;
			operation();
			std::printf("H03PASS %s\n", id);
		});
	};
	run("L01.initialized-no-frame", initializedWithoutFrame);
	run("L02.accepted-frame-ordered-disposal", normalDestruction);
	run("L02.replaced-resource-pinned-by-accepted-frame", replacementRemainsPinnedByAcceptedFrame);
	run("L05.one-shot-graphics-retry", [] { graphicsFailureRetry(false); });
	run("L06.persistent-graphics-retention", [] { graphicsFailureRetry(true); });
	run("L12.graphics-before-presentation-failure",
		[] { targetFailureRetry(Service::TerminalBoundary::Presentation); });
	run("W08.acquire-without-submit-retention",
		[] { targetFailureRetry(Service::TerminalBoundary::Acquisition); });
	run("Q06.moved-acquisition-borrower", capabilitiesSurviveMoves);
	run("Q05.failed-prepared-cancellation", cancellationFailureRetainsPrepared);
	run("L09.native-loss-is-disposal", nativeLossDoesNotComplete);
	run("L08.logical-stop-can-drain", logicalStopIsNotNativeLoss);
	run("C05.stale-moved-consumed-permits", consumedAndForeignPermits);
	run("C04.foreign-storage-rejected", wrongStorageAuthorization);
	run("I09.multiwindow-retains-shared-roots", multipleWindowsRetainSharedRoots);
	run("I10.failed-provider-rollback-owned", failedCreationRetainsCandidate);
	run("W09.compatibility-assurance", compatibilityAssurance);
	run("W09.prior-compatibility-proof-retry", compatibilityProofSurvivesRetry);
	run("F07.successful-move-cleanup", moveAssignmentUsesSameCleanup);
	run("F06.idempotent-completed-cleanup", repeatedCleanupIsHarmless);
	run("C05.provider-attempt-overflow-retains-owners", attemptOverflowRetainsOwners);
	run("S08.provider-child-release-retry",
		[] { checkedDisposalRetries(Service::TerminalBoundary::ProviderChildren); });
	run("S08.window-reference-release-retry",
		[] { checkedDisposalRetries(Service::TerminalBoundary::WindowReferences); });
	run("C06.target-release-certified-retry",
		[] { checkedDisposalRetries(Service::TerminalBoundary::TargetRelease); });
	run("F04.checked-root-release-retry",
		[] { checkedDisposalRetries(Service::TerminalBoundary::RootRelease); });
	run("L03.offscreen-without-acquisition", [] { offscreenShutdownAndSpoofedLoss(false); });
	run("L09.accepted-offscreen-authoritative-loss",
		[] { offscreenShutdownAndSpoofedLoss(false, true); });
	run("C08.callback-loss-is-not-native-loss", [] { offscreenShutdownAndSpoofedLoss(true); });
	run("Q03.queued-upload-not-submitted", queuedUploadIsNotAdmittedAtShutdown);
	run("I01.bootstrap-attachment-failure", bootstrapAttachmentFailure);
	run("I04.partial-native-allocation-cleanup", partialNativeAllocationFailures);
	run("I03.real-storage-attachment-failure", storageAttachmentFailure);
	run("I04.accepted-initial-upload-retained-during-rollback",
		acceptedInitialUploadRetainedDuringRollback);
	run("W09.no-wsi-no-native-work-authority", noWorkOwnerAuthority);
	run("S07.manager-removal-retains-facade", managerRecordRemovalRetainsFacade);
	run("S04.native-groups-before-borrowed-targets",
		releaseCallbacksKeepDependenciesAndRejectReentry);
	run("L10.earlier-completion-survives-later-loss", completedBeforeLossRemainsCompleted);
	run("Q06.external-prepared-borrower", [] { externalPreparedBorrower(false); });
	run("Q06.dropped-prepared-borrower", [] { externalPreparedBorrower(true); });
	run("Q07.output-discard-keeps-accepted-work", [] { externalOutputBorrower(false); });
	run("L07.uncertain-submit-terminal-retention", [] { externalOutputBorrower(true); });
	run("F08.report-backpressure-retains-authority", reportBackpressureDoesNotAuthorizeRelease);
	run("L14.consumed-permit-has-no-new-waits-submissions-or-publications",
		consumedPermitPerformsOnlyCertifiedRelease);
	run("S06.actual-unregister-failure-retains-host-and-retries-registration",
		actualUnregisterFailureRetainsHostAndRegistrationUntilRetry);
	const auto result = runner.finish();
	return result != 0 || traceWriteFailed ? 1 : 0;
}
