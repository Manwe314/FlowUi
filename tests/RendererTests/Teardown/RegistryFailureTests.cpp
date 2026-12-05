#include "FlowUi.hpp"
#include "FlowUi/Private/Core/application/AppConstructionBridge.hpp"
#include "FlowUi/Public/Core/managers/UiManager.hpp"
#include "TestHarness.hpp"
#include "recording/RecordingRendererService.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <new>

namespace registryAllocationProbe {
thread_local bool reject = false;
thread_local bool rejectNext = false;
thread_local size_t lastRejectedBytes = 0;
thread_local size_t rejectedAttempts = 0;
void observe(size_t bytes) {
	if (reject || std::exchange(rejectNext, false)) {
		lastRejectedBytes = bytes;
		++rejectedAttempts;
		throw std::bad_alloc{};
	}
}
} // namespace registryAllocationProbe

void* operator new(size_t bytes) {
	registryAllocationProbe::observe(bytes);
	if (auto* memory = std::malloc(bytes ? bytes : 1))
		return memory;
	throw std::bad_alloc{};
}
void* operator new[](size_t bytes) {
	return ::operator new(bytes);
}
void* operator new(size_t bytes, const std::nothrow_t&) noexcept {
	try {
		return ::operator new(bytes);
	} catch (const std::bad_alloc&) {
		return nullptr;
	}
}
void* operator new[](size_t bytes, const std::nothrow_t&) noexcept {
	try {
		return ::operator new[](bytes);
	} catch (const std::bad_alloc&) {
		return nullptr;
	}
}
void operator delete(void* allocation, const std::nothrow_t&) noexcept {
	::operator delete(allocation);
}
void operator delete[](void* allocation, const std::nothrow_t&) noexcept {
	::operator delete[](allocation);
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
	registryAllocationProbe::observe(bytes);
	const auto alignment = static_cast<size_t>(requestedAlignment);
	if (bytes > SIZE_MAX - alignment)
		throw std::bad_alloc{};
	const auto rounded = ((std::max<size_t>(bytes, 1) + alignment - 1) / alignment) * alignment;
	if (auto* memory = std::aligned_alloc(alignment, rounded))
		return memory;
	throw std::bad_alloc{};
}
void* operator new[](size_t bytes, std::align_val_t alignment) {
	return ::operator new(bytes, alignment);
}
void* operator new(size_t bytes, std::align_val_t alignment, const std::nothrow_t&) noexcept {
	try {
		return ::operator new(bytes, alignment);
	} catch (const std::bad_alloc&) {
		return nullptr;
	}
}
void* operator new[](size_t bytes, std::align_val_t alignment, const std::nothrow_t&) noexcept {
	try {
		return ::operator new[](bytes, alignment);
	} catch (const std::bad_alloc&) {
		return nullptr;
	}
}
void operator delete(void* memory, std::align_val_t alignment, const std::nothrow_t&) noexcept {
	::operator delete(memory, alignment);
}
void operator delete[](void* memory, std::align_val_t alignment, const std::nothrow_t&) noexcept {
	::operator delete[](memory, alignment);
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

namespace {
using namespace FlowUi;
namespace recording = test::recording_resources;
using Service = recording::RendererService;
using Bridge = detail::AppConstructionBridge;
using Event = recording::LifecycleEventKind;
bool traceWriteFailed = false;

struct Ledger {
	std::array<recording::LifecycleEvent, 4096> events{};
	size_t count = 0;
	size_t rejectedAllocations = 0;
	bool overflow = false;
	bool rejectAfterFault = false;
	bool print = false;
	static void observe(void* context, const recording::LifecycleEvent& event) noexcept {
		auto& ledger = *static_cast<Ledger*>(context);
		if (ledger.count < ledger.events.size())
			ledger.events[ledger.count++] = event;
		else
			ledger.overflow = true;
		if (ledger.rejectAfterFault && event.kind == Event::Fault)
			registryAllocationProbe::reject = true;
		if (ledger.print) {
			std::fprintf(stdout, "H03_REGISTRY_EVENT:%u\n", static_cast<unsigned>(event.kind));
			std::fflush(stdout);
		}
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
	Ledger& ledger;
	const char* scenario;
	TraceScope(Ledger& observed, const char* name) noexcept : ledger(observed), scenario(name) {
		recording::lifecycleEventSink = {&ledger, &Ledger::observe};
	}
	~TraceScope() noexcept {
		recording::lifecycleEventSink = {};
		const auto* directory = std::getenv("FLOWUI_H03_TRACE_DIRECTORY");
		if (!directory)
			return;
		std::array<char, 2048> path{};
		const auto length =
			std::snprintf(path.data(), path.size(), "%s/%s.json", directory, scenario);
		if (length < 0 || static_cast<size_t>(length) >= path.size()) {
			traceWriteFailed = true;
			return;
		}
		auto* output = std::fopen(path.data(), "w");
		if (!output) {
			traceWriteFailed = true;
			return;
		}
		std::fprintf(
			output, "{\"scenario\":\"%s\",\"overflow\":%s,\"rejectedAllocations\":%zu,\"events\":[",
			scenario, ledger.overflow ? "true" : "false", ledger.rejectedAllocations);
		for (size_t index = 0; index < ledger.count; ++index) {
			const auto& event = ledger.events[index];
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

struct FaultReset {
	Service& provider;
	~FaultReset() noexcept {
		registryAllocationProbe::reject = false;
		provider.clearTerminalFaults();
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

void draw(App& app) {
	FLOWUI_CHECK(app.beginFrame());
	auto& ui = test::requireValue(app.ui()).get();
	Clay_ElementDeclaration panel{};
	panel.layout.sizing = {CLAY_SIZING_FIXED(80), CLAY_SIZING_FIXED(60)};
	panel.backgroundColor = {20, 40, 60, 255};
	CLAY(ui.toClaySID("h03/registry/panel"), panel) {}
	FLOWUI_CHECK(app.endFrame());
	FLOWUI_CHECK(app.drawFrame());
}

void finish(App& app) {
	auto permit = test::requireValue(Bridge::prepareCleanup(app));
	FLOWUI_CHECK(Bridge::disposeCleanup(app, std::move(permit)));
}

void assertFinalOwners(const Ledger& ledger) {
	FLOWUI_CHECK(!ledger.overflow);
	FLOWUI_CHECK(ledger.occurrences(Event::PermitConsumed) == 1);
	FLOWUI_CHECK(ledger.occurrences(Event::RootsDestroyed) == 1);
	FLOWUI_CHECK(ledger.occurrences(Event::NativePayloadCreated) ==
				 ledger.occurrences(Event::NativePayloadDestroyed));
	FLOWUI_CHECK(ledger.first(Event::StorageDetached) < ledger.first(Event::RootsDestroyed));
	for (size_t index = 0; index < ledger.count; ++index) {
		if (ledger.events[index].kind == Event::HostReleased)
			FLOWUI_CHECK(ledger.first(Event::AttachmentReleased, ledger.events[index].window) <
						 index);
	}
}

void failedRollbackRetainsCandidateWithoutAllocation() {
	Ledger ledger;
	TraceScope trace(ledger, "I08.registry-insertion-rollback-retained");
	auto app = test::requireValue(makeApplication(configuration()));
	auto* provider = Service::activeService();
	FLOWUI_CHECK(provider);
	FaultReset reset{*provider};
	draw(app);
	FLOWUI_CHECK(!provider->traces().empty() && !provider->traces().back()->completed);
	const auto* accepted = provider->traces().back().get();
	const auto main = app.mainWindowId();
	const auto candidate = main + 1;
	const auto* mainState = provider->windowForTesting(main);
	FLOWUI_CHECK(mainState && mainState->attachment);
	FLOWUI_CHECK(Bridge::setWindowRegistrationFailureCountdown(app, 1));
	provider->setTerminalFault(Service::TerminalBoundary::TargetRelease, UINT32_MAX);
	registryAllocationProbe::rejectedAttempts = 0;
	ledger.rejectAfterFault = true;
	const auto created = app.createWindow(WindowConfigOverrides{.width = 180, .height = 110});
	registryAllocationProbe::reject = false;
	ledger.rejectAfterFault = false;
	ledger.rejectedAllocations = registryAllocationProbe::rejectedAttempts;
	FLOWUI_CHECK(!created && created.error().code == ErrorCode::AllocationFailed);
	FLOWUI_CHECK(registryAllocationProbe::rejectedAttempts == 0);
	FLOWUI_CHECK(ledger.first(Event::Fault) < ledger.count);
	FLOWUI_CHECK(!app.hasWindow(candidate) && app.hasWindow(main));
	const auto* retained = provider->windowForTesting(candidate);
	FLOWUI_CHECK(retained && retained->attachment && !retained->frames.empty());
	FLOWUI_CHECK(provider->windowForTesting(main) == mainState && mainState->attachment);
	const auto snapshot = provider->terminalReleaseSnapshot();
	FLOWUI_CHECK(snapshot.ownedWindows == 2 && snapshot.readyWindows == 2);
	FLOWUI_CHECK(!accepted->completed);
	FLOWUI_CHECK(ledger.first(Event::PermitConsumed) == ledger.count);
	FLOWUI_CHECK(ledger.first(Event::AttachmentReleased) == ledger.count);
	FLOWUI_CHECK(ledger.first(Event::HostReleased) == ledger.count);
	FLOWUI_CHECK(ledger.first(Event::RootsDestroyed) == ledger.count);
	FLOWUI_CHECK(!app.beginFrame());
	FLOWUI_CHECK(!app.createWindow(WindowConfigOverrides{.width = 200, .height = 120}));
	FLOWUI_CHECK(!accepted->completed);
	provider->clearTerminalFaults();
	finish(app);
	FLOWUI_CHECK(ledger.occurrences(Event::AttachmentReleased) == 2);
	FLOWUI_CHECK(ledger.occurrences(Event::HostReleased) == 2);
	FLOWUI_CHECK(ledger.first(Event::PermitConsumed) < ledger.first(Event::AttachmentReleased));
	FLOWUI_CHECK(ledger.first(Event::RootsDestroyed) < ledger.first(Event::HostReleased));
	assertFinalOwners(ledger);
	std::puts("H03PASS I08.registry-insertion-rollback-retained");
}

void storageConstructionAllocationFailureReleasesPartialOwner() {
	Ledger ledger;
	TraceScope trace(ledger, "I03.real-storage-construction-allocation-failure");
	const auto config = configuration();
	registryAllocationProbe::rejectedAttempts = 0;
	registryAllocationProbe::lastRejectedBytes = 0;
	Service::observeNextStorageConstructionForTesting(
		[]() noexcept { registryAllocationProbe::rejectNext = true; });
	const auto created = makeApplication(config);
	FLOWUI_CHECK(!created && created.error().code == ErrorCode::AllocationFailed);
	FLOWUI_CHECK(!registryAllocationProbe::rejectNext);
	FLOWUI_CHECK(registryAllocationProbe::rejectedAttempts == 1);
	FLOWUI_CHECK(registryAllocationProbe::lastRejectedBytes ==
				 sizeof(detail::storage::ActiveStorageSystem));
	FLOWUI_CHECK(!Service::activeService());
	FLOWUI_CHECK(ledger.occurrences(Event::NativePayloadCreated) == 0);
	FLOWUI_CHECK(ledger.occurrences(Event::AttachmentReleased) == 1);
	FLOWUI_CHECK(ledger.occurrences(Event::RootsDestroyed) == 1);
	FLOWUI_CHECK(ledger.occurrences(Event::HostReleased) == 1);
	FLOWUI_CHECK(ledger.first(Event::PermitConsumed) < ledger.first(Event::AttachmentReleased));
	FLOWUI_CHECK(ledger.first(Event::AttachmentReleased) < ledger.first(Event::RootsDestroyed));
	FLOWUI_CHECK(ledger.first(Event::RootsDestroyed) < ledger.first(Event::HostReleased));
	std::puts("H03PASS I03.real-storage-construction-allocation-failure");
}

void successfulRollbackAllowsAnotherWindow() {
	Ledger ledger;
	TraceScope trace(ledger, "I08.registry-insertion-rollback-success");
	auto app = test::requireValue(makeApplication(configuration()));
	auto* provider = Service::activeService();
	FLOWUI_CHECK(provider);
	draw(app);
	const auto main = app.mainWindowId();
	const auto candidate = main + 1;
	const auto* accepted = provider->traces().back().get();
	FLOWUI_CHECK(!accepted->completed);
	FLOWUI_CHECK(Bridge::setWindowRegistrationFailureCountdown(app, 1));
	const auto created = app.createWindow(WindowConfigOverrides{.width = 180, .height = 110});
	FLOWUI_CHECK(!created && created.error().code == ErrorCode::AllocationFailed);
	FLOWUI_CHECK(!app.hasWindow(candidate) && !provider->windowForTesting(candidate));
	FLOWUI_CHECK(app.hasWindow(main) && provider->windowForTesting(main)->attachment);
	FLOWUI_CHECK(provider->terminalReleaseSnapshot().ownedWindows == 1);
	FLOWUI_CHECK(provider->terminalReleaseSnapshot().readyWindows == 1);
	FLOWUI_CHECK(!accepted->completed);
	FLOWUI_CHECK(ledger.occurrences(Event::AttachmentReleased) == 1);
	FLOWUI_CHECK(ledger.occurrences(Event::HostReleased) == 1);
	FLOWUI_CHECK(ledger.first(Event::AttachmentReleased, candidate) <
				 ledger.first(Event::HostReleased, candidate));
	FLOWUI_CHECK(ledger.first(Event::RootsDestroyed) == ledger.count);
	const auto replacement =
		test::requireValue(app.createWindow(WindowConfigOverrides{.width = 200, .height = 120}));
	FLOWUI_CHECK(replacement != candidate && app.hasWindow(replacement));
	FLOWUI_CHECK(provider->windowForTesting(replacement)->attachment);
	finish(app);
	FLOWUI_CHECK(ledger.occurrences(Event::AttachmentReleased) == 3);
	FLOWUI_CHECK(ledger.occurrences(Event::HostReleased) == 3);
	FLOWUI_CHECK(ledger.first(Event::RootsDestroyed) < ledger.first(Event::HostReleased, main));
	FLOWUI_CHECK(ledger.first(Event::RootsDestroyed) <
				 ledger.first(Event::HostReleased, replacement));
	assertFinalOwners(ledger);
	std::puts("H03PASS I08.registry-insertion-rollback-success");
}

const char* fatalCase = nullptr;
bool observedFatal = false;
void observeFatal(void*, const ErrorEventView& event) noexcept {
	if (event.kind == ErrorEventKind::Fatal) {
		observedFatal = true;
		std::fprintf(stdout, "H03_REGISTRY_FATAL:%s:%u\n", fatalCase,
					 static_cast<unsigned>(event.error.code));
		std::fflush(stdout);
	}
}
[[noreturn]] void expectedTermination() noexcept {
	std::fprintf(stdout, "H03_REGISTRY_TERMINATE:%s:allocation_rejections=%zu\n", fatalCase,
				 registryAllocationProbe::rejectedAttempts);
	std::fflush(stdout);
	std::_Exit(observedFatal && registryAllocationProbe::reject &&
					   registryAllocationProbe::rejectedAttempts == 0
				   ? 86
				   : 87);
}
void diagnosticAllocationPressure() {
	fatalCase = "F08.diagnostic-allocation-pressure";
	std::set_terminate(&expectedTermination);
	Ledger ledger;
	ledger.print = true;
	TraceScope trace(ledger, fatalCase);
	auto config = configuration();
	config.errors.observer.sink.callback = &observeFatal;
	auto app = test::requireValue(makeApplication(config));
	draw(app);
	auto* provider = Service::activeService();
	FLOWUI_CHECK(provider);
	provider->setTerminalFault(Service::TerminalBoundary::Graphics, UINT32_MAX);
	registryAllocationProbe::rejectedAttempts = 0;
	std::fprintf(stdout, "H03_REGISTRY_ARM:%s\n", fatalCase);
	std::fflush(stdout);
	registryAllocationProbe::reject = true;
	app = App{};
}
} // namespace

int main(int argumentCount, char** arguments) {
	if (argumentCount == 3 && std::strcmp(arguments[1], "--fatal-case") == 0 &&
		std::strcmp(arguments[2], "F08.diagnostic-allocation-pressure") == 0) {
		diagnosticAllocationPressure();
		return 88;
	}
	FlowUi::test::Runner runner;
	runner.run("actual storage construction allocation failure releases partial owners",
			   storageConstructionAllocationFailureReleasesPartialOwner);
	runner.run("registry allocation failure retains a failed rollback without allocation",
			   failedRollbackRetainsCandidateWithoutAllocation);
	runner.run("registry allocation failure rolls back and permits later creation",
			   successfulRollbackAllowsAnotherWindow);
	runner.run("registry failure trace evidence was written",
			   [] { FLOWUI_CHECK(!traceWriteFailed); });
	return runner.finish();
}
