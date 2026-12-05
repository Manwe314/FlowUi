#include "FlowUi.hpp"
#include "FlowUi/Private/Core/application/AppConstructionBridge.hpp"
#include "FlowUi/Public/Core/managers/UiManager.hpp"
#include "TestHarness.hpp"
#include "recording/RecordingLifecycleTrace.hpp"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <thread>

namespace {
using namespace FlowUi;
using Bridge = detail::AppConstructionBridge;
namespace recording = test::recording_resources;

[[nodiscard]] App application() {
	AppConfig configuration;
	configuration.window.width = 160;
	configuration.window.height = 100;
	configuration.errors.observer.mode = ErrorReportingMode::SinkOnly;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	return test::requireValue(makeApplication(configuration));
}

struct ReplayBarrier {
	std::atomic_bool entered = false;
	std::atomic_bool callbackEntered = false;
	std::atomic_bool releaseBorrow = false;
	std::atomic_bool stopGate = false;
	std::atomic_bool admissionStopped = false;
	std::atomic_bool preparationReturned = false;
	std::atomic_bool retainedBeforeNativeWait = false;
	std::atomic_bool borrowerSucceeded = false;
	std::atomic_uint32_t nativeWaits = 0;
	static void observe(void* context, const recording::LifecycleEvent& event) noexcept {
		auto& barrier = *static_cast<ReplayBarrier*>(context);
		if (event.kind == recording::LifecycleEventKind::AdmissionStopped) {
			barrier.admissionStopped.store(true, std::memory_order_release);
			barrier.stopGate.store(true, std::memory_order_release);
			barrier.stopGate.notify_all();
		}
		if (event.kind == recording::LifecycleEventKind::GraphicsRetired)
			barrier.nativeWaits.fetch_add(1, std::memory_order_relaxed);
	}
	static void holdBorrow(void* context) noexcept {
		auto& barrier = *static_cast<ReplayBarrier*>(context);
		barrier.callbackEntered.store(true, std::memory_order_release);
		barrier.entered.store(true, std::memory_order_release);
		barrier.entered.notify_all();
		while (!barrier.releaseBorrow.load(std::memory_order_acquire))
			barrier.releaseBorrow.wait(false, std::memory_order_acquire);
	}
};

struct TraceScope {
	explicit TraceScope(ReplayBarrier& barrier) noexcept {
		recording::lifecycleEventSink = {&barrier, &ReplayBarrier::observe};
	}
	~TraceScope() noexcept { recording::lifecycleEventSink = {}; }
};

void replayBorrowIsJoinedBeforeNativeRetirement() {
	ReplayBarrier barrier;
	TraceScope trace(barrier);
	auto app = application();
	FLOWUI_CHECK(app.beginFrame());
	FLOWUI_CHECK(app.endFrame());
	FLOWUI_CHECK(app.drawFrame());
	std::jthread borrower([&] {
		const auto result =
			Bridge::withReplayStorageBorrow(app, &barrier, &ReplayBarrier::holdBorrow);
		barrier.borrowerSucceeded.store(bool(result), std::memory_order_release);
		barrier.entered.store(true, std::memory_order_release);
		barrier.entered.notify_all();
	});
	while (!barrier.entered.load(std::memory_order_acquire))
		barrier.entered.wait(false, std::memory_order_acquire);
	FLOWUI_CHECK(barrier.callbackEntered.load(std::memory_order_acquire));
	std::jthread release([&] {
		while (!barrier.stopGate.load(std::memory_order_acquire))
			barrier.stopGate.wait(false, std::memory_order_acquire);
		barrier.retainedBeforeNativeWait.store(
			barrier.admissionStopped.load(std::memory_order_acquire) &&
				!barrier.preparationReturned.load(std::memory_order_acquire) &&
				barrier.nativeWaits.load(std::memory_order_acquire) == 0,
			std::memory_order_release);
		barrier.releaseBorrow.store(true, std::memory_order_release);
		barrier.releaseBorrow.notify_all();
	});
	auto permit = Bridge::prepareCleanup(app);
	barrier.preparationReturned.store(true, std::memory_order_release);
	barrier.stopGate.store(true, std::memory_order_release);
	barrier.stopGate.notify_all();
	borrower.join();
	release.join();
	FLOWUI_CHECK(permit && barrier.borrowerSucceeded.load(std::memory_order_acquire));
	FLOWUI_CHECK(barrier.retainedBeforeNativeWait.load(std::memory_order_acquire));
	FLOWUI_CHECK(barrier.nativeWaits.load(std::memory_order_acquire) == 1);
	std::atomic_uint32_t lateBorrows = 0;
	FLOWUI_CHECK(!Bridge::withReplayStorageBorrow(
		app, &lateBorrows, +[](void* context) noexcept {
			static_cast<std::atomic_uint32_t*>(context)->fetch_add(1, std::memory_order_relaxed);
		}));
	FLOWUI_CHECK(lateBorrows.load(std::memory_order_relaxed) == 0);
	FLOWUI_CHECK(Bridge::disposeCleanup(app, std::move(*permit)));
	std::puts("H03PASS Q08.active-replay-borrower-before-native-retirement");
}

void activeManagedCallbackCannotStartTeardown() {
	struct CallbackState {
		WindowId window = InvalidWindowId;
		bool invoked = false;
		bool rejected = false;
	} state;
	auto app = application();
	UiBuildCallback callback = [&](UiManager& ui, WindowId window) {
		state.invoked = true;
		FLOWUI_CHECK(window == state.window);
		auto attempted = Bridge::prepareCleanup(app);
		state.rejected = !attempted && attempted.error().code == ErrorCode::FramePhaseViolation;
		Clay_ElementDeclaration panel{};
		panel.layout.sizing = {CLAY_SIZING_FIXED(60), CLAY_SIZING_FIXED(40)};
		panel.backgroundColor = {20, 40, 60, 255};
		CLAY(ui.toClaySID("h03/active-callback"), panel) {}
	};
	state.window = test::requireValue(app.createWindow(WindowConfigOverrides{}, callback));
	FLOWUI_CHECK(app.dispatchManagedWindows());
	FLOWUI_CHECK(state.invoked && state.rejected);
	FLOWUI_CHECK(app.beginFrame());
	FLOWUI_CHECK(app.endFrame());
	FLOWUI_CHECK(app.drawFrame());
	auto permit = test::requireValue(Bridge::prepareCleanup(app));
	FLOWUI_CHECK(Bridge::disposeCleanup(app, std::move(permit)));
	std::puts("H03PASS Q08.active-callback-reentry-before-admission-close");
}
} // namespace

int main() {
	FlowUi::test::Runner runner;
	runner.run("Q08.actual-replay-borrower-barrier", replayBorrowIsJoinedBeforeNativeRetirement);
	runner.run("Q08.active-managed-callback-rejects-teardown",
			   activeManagedCallbackCannotStartTeardown);
	return runner.finish();
}
