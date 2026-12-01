#include "TestHarness.hpp"
#include "recording/RecordingPlatformBridge.hpp"

#include <thread>

namespace {
using namespace FlowUi;
namespace recording = FlowUi::test::recording_resources;

void testTypedHostLifecycleAndUnits() {
	recording::RecordingPlatformProviderService platform;
	recording::RecordingPlatformProviderService foreign;
	recording::RecordingWindowState state;
	InputSink sink;
	FLOWUI_CHECK(sink.initialize(32));
	FLOWUI_CHECK(platform.initialize({}) && foreign.initialize({}));
	FLOWUI_CHECK(platform.initializeWindow(state, 1, {.width = 320, .height = 200}, sink));
	FLOWUI_CHECK(platform.windowReady(state) && !platform.shouldClose(state));
	const auto target = platform.presentationTarget(state);
	FLOWUI_CHECK(platform.validatePresentationTarget(target));
	FLOWUI_CHECK(!foreign.validatePresentationTarget(target));
	FLOWUI_CHECK(platform.resize(state, {200.5f, 100.25f}, {401, 201}, {1.5f, 1.25f}));
	const auto snapshot = platform.hostTargetSnapshot(state);
	FLOWUI_CHECK(snapshot.logicalExtent == LogicalExtent2D{200.5f, 100.25f});
	FLOWUI_CHECK(snapshot.drawableExtent == PixelExtent{401, 201});
	FLOWUI_CHECK(snapshot.contentScale == Point2D{1.5f, 1.25f});
	bool wrongThreadRejected = false;
	std::thread worker([&] {
		const auto status = platform.validatePresentationTarget(target);
		wrongThreadRejected = !status && status.error().code == ErrorCode::WrongThread;
	});
	worker.join();
	FLOWUI_CHECK(wrongThreadRejected);
	FLOWUI_CHECK(platform.minimizeWindow(state));
	FLOWUI_CHECK(platform.isMinimized(state) && !platform.hostTargetSnapshot(state).available);
	FLOWUI_CHECK(platform.requestFocus(state));
	FLOWUI_CHECK(platform.isFocused(state) && platform.isVisible(state));
	FLOWUI_CHECK(platform.requestWindowClose(state) && platform.shouldClose(state));
	platform.setShouldClose(state, false);
	FLOWUI_CHECK(!platform.shouldClose(state));
	platform.quiesceWindow(state);
	FLOWUI_CHECK(!platform.queueInput(state, KeyEvent{}));
	platform.shutdownWindow(state);
	FLOWUI_CHECK(!platform.validatePresentationTarget(target));
	FLOWUI_CHECK(platform.initializeWindow(state, 1, {.width = 128, .height = 96}, sink));
	FLOWUI_CHECK(!platform.validatePresentationTarget(target));
	FLOWUI_CHECK(platform.presentationTarget(state).identity().generation !=
				 target.identity().generation);
	platform.shutdownWindow(state);
	platform.shutdown();
	foreign.shutdown();
	FLOWUI_CHECK(!platform.ready());
}

void testActualQueuedInputAndSharedClipboard() {
	recording::RecordingPlatformProviderService platform;
	recording::RecordingWindowState first, second;
	InputSink firstSink, secondSink;
	FLOWUI_CHECK(firstSink.initialize(8) && secondSink.initialize(8));
	FLOWUI_CHECK(platform.initialize({}));
	FLOWUI_CHECK(platform.initializeWindow(first, 1, {}, firstSink));
	FLOWUI_CHECK(platform.initializeWindow(second, 2, {}, secondSink));
	FLOWUI_CHECK(platform.setClipboardText(first, "shared recording clipboard"));
	FLOWUI_CHECK(FlowUi::test::requireValue(platform.clipboardText(second)) ==
				 "shared recording clipboard");
	FLOWUI_CHECK(platform.queueInput(first, KeyEvent{.key = Key::A, .pressed = true}));
	FLOWUI_CHECK(!platform.queueInput(first, KeyEvent{.target = 2}));
	FLOWUI_CHECK(platform.pollEvents());
	FLOWUI_CHECK(platform.eventPumpCount() == 1);
	FLOWUI_CHECK(platform.refreshInput(first));
	FLOWUI_CHECK(platform.eventPumpCount() == 1);
	for (size_t eventIndex = 1; eventIndex < firstSink.capacity(); ++eventIndex)
		FLOWUI_CHECK(firstSink.key({.target = 1}));
	FLOWUI_CHECK(!firstSink.key({.target = 1}));
	FLOWUI_CHECK(platform.queueInput(first, TextInputEvent{.codepoint = U'A'}));
	const auto overflow = platform.pollEvents();
	FLOWUI_CHECK(!overflow && overflow.error().code == ErrorCode::PlatformInputQueueOverflow);
	platform.shutdownWindow(first);
	platform.shutdownWindow(second);
	platform.shutdown();
}

void testTypedAttachmentRollbackAndRelease() {
	recording::RecordingPlatformProviderService platform;
	recording::RecordingWindowState state;
	recording::RecordingPlatformBridge bridge;
	InputSink sink;
	FLOWUI_CHECK(sink.initialize());
	FLOWUI_CHECK(platform.initialize({}));
	FLOWUI_CHECK(platform.initializeWindow(state, 1, {}, sink));
	const auto target = platform.presentationTarget(state);
	FLOWUI_CHECK(bridge.queryRequirements(platform, target));
	recording::RecordingPlatformBridge::BootstrapContext invalid{};
	FLOWUI_CHECK(!bridge.attach(platform, target, invalid));
	recording::RecordingPlatformBridge::BootstrapContext context{42, 1};
	auto attachment = FlowUi::test::requireValue(bridge.attach(platform, target, context));
	FLOWUI_CHECK(bridge.nativeView(attachment).identity == target.identity());
	auto moved = std::move(attachment);
	FLOWUI_CHECK(!attachment && moved);
	bridge.release(moved, {43, 1});
	FLOWUI_CHECK(moved);
	FLOWUI_CHECK(platform.resize(state, {320, 200}, {}, {2, 2}));
	const auto refresh = FlowUi::test::requireValue(
		bridge.refresh(platform, target, moved, platform.hostTargetSnapshot(state)));
	FLOWUI_CHECK(refresh == recording::RecordingPlatformBridge::AttachmentUpdate::Unavailable);
	platform.shutdownWindow(state);
	FLOWUI_CHECK(platform.initializeWindow(state, 1, {}, sink));
	const auto replacement = platform.presentationTarget(state);
	const auto reattach = FlowUi::test::requireValue(
		bridge.refresh(platform, replacement, moved, platform.hostTargetSnapshot(state)));
	FLOWUI_CHECK(reattach ==
				 recording::RecordingPlatformBridge::AttachmentUpdate::ReattachmentRequired);
	bridge.release(moved, {42, 1, true});
	FLOWUI_CHECK(!moved);
	platform.shutdownWindow(state);
	platform.shutdown();
}
} // namespace

int main() {
	FlowUi::test::Runner runner;
	runner.run("typed host lifecycle keeps logical, drawable and recommendation units separate",
			   testTypedHostLifecycleAndUnits);
	runner.run("real queued input pumps once and CPU-host clipboard is shared across windows",
			   testActualQueuedInputAndSharedClipboard);
	runner.run("typed attachments validate identities, move ownership and consume exact release",
			   testTypedAttachmentRollbackAndRelease);
	return runner.finish();
}
