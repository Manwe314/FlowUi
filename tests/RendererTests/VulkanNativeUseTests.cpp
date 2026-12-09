#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanNativeViewportUses.hpp"
#include "TestHarness.hpp"

#include <array>
#include <vector>

namespace {
using namespace FlowUi;
using namespace FlowUi::detail;
using renderer::VulkanNativeViewportUses;
using vulkan::NativeUseState;

constexpr uint64_t graphicsDomain = 17;
constexpr uint64_t deviceEpoch = 5;
constexpr ViewportId scene{1, 1};
constexpr ViewportId overlay{2, 1};
constexpr storage::FrameToken visibleFrame{
	.window = 2, .frameSlot = 1, .frameNumber = 3, .epoch = 13, .domainIdentity = 42};
constexpr storage::FrameToken hiddenFrame{
	.window = 2, .frameSlot = 1, .frameNumber = 3, .epoch = 14, .domainIdentity = 42,
	.scope = storage::FrameScope::OffscreenJob};
constexpr storage::SubmissionToken visibleSubmission{
	.window = 2, .serial = 21, .frameSlot = 1, .domainIdentity = 42, .domainEpoch = 9,
	.completionLane = 7};
constexpr storage::SubmissionToken hiddenSubmission{
	.window = 2, .serial = 22, .frameSlot = 1, .domainIdentity = 42, .domainEpoch = 9,
	.completionLane = 7, .scope = storage::FrameScope::OffscreenJob};

void exactUseAcrossSharedSubmissions() {
	VulkanNativeViewportUses uses;
	const std::array visibleProducers{scene, overlay};
	const std::array hiddenProducers{scene};
	FLOWUI_CHECK(uses.reserve(visibleFrame, graphicsDomain, deviceEpoch, visibleProducers));
	FLOWUI_CHECK(uses.reserve(hiddenFrame, graphicsDomain, deviceEpoch, hiddenProducers));
	const auto visible = test::requireValue(uses.expose(visibleFrame, scene));
	const auto sibling = test::requireValue(uses.expose(visibleFrame, overlay));
	const auto hidden = test::requireValue(uses.expose(hiddenFrame, scene));
	FLOWUI_CHECK(visible != sibling && sibling != hidden && visible != hidden);
	FLOWUI_CHECK(uses.retain(visible) && uses.retain(sibling) && uses.retain(hidden));
	FLOWUI_CHECK(!uses.retain(visible));
	FLOWUI_CHECK(test::requireValue(uses.poll(visible)).state == NativeUseState::Pending);
	uses.accept(visibleFrame, visibleSubmission);
	uses.accept(hiddenFrame, hiddenSubmission);
	const auto visibleState = test::requireValue(uses.poll(visible));
	const auto hiddenState = test::requireValue(uses.poll(hidden));
	FLOWUI_CHECK(visibleState.frameEpoch == visibleFrame.epoch && !visibleState.offscreen);
	FLOWUI_CHECK(visibleState.source.producer == scene && visibleState.source.window == visibleFrame.window);
	FLOWUI_CHECK(hiddenState.frameEpoch == hiddenFrame.epoch && hiddenState.offscreen);
	FLOWUI_CHECK(hiddenState.submissionSerial == hiddenSubmission.serial);
	FLOWUI_CHECK(test::requireValue(uses.poll(sibling)).submissionSerial == visibleSubmission.serial);
	uses.complete(hiddenSubmission);
	FLOWUI_CHECK(test::requireValue(uses.poll(hidden)).state == NativeUseState::Completed);
	FLOWUI_CHECK(test::requireValue(uses.poll(visible)).state == NativeUseState::Accepted);
	auto impostor = visibleSubmission;
	++impostor.completionLane;
	uses.complete(impostor);
	FLOWUI_CHECK(test::requireValue(uses.poll(visible)).state == NativeUseState::Accepted);
	const auto oldScene = uses.detached({visibleFrame.window, scene, visibleFrame.domainIdentity},
											graphicsDomain, deviceEpoch);
	FLOWUI_CHECK(!uses.retired(oldScene));
	FLOWUI_CHECK(uses.release(visible));
	FLOWUI_CHECK(!uses.poll(visible));
	FLOWUI_CHECK(!uses.retired(oldScene));
	uses.complete(visibleSubmission);
	FLOWUI_CHECK(uses.retired(oldScene));
	FLOWUI_CHECK(test::requireValue(uses.poll(sibling)).state == NativeUseState::Completed);
	FLOWUI_CHECK(uses.release(sibling) && uses.release(hidden));
}

void discardAndUncertainTerminalEvidence() {
	VulkanNativeViewportUses uses;
	const std::array producers{scene};
	FLOWUI_CHECK(uses.reserve(visibleFrame, graphicsDomain, deviceEpoch, producers));
	FLOWUI_CHECK(uses.reserve(hiddenFrame, graphicsDomain, deviceEpoch, producers));
	const auto visible = test::requireValue(uses.expose(visibleFrame, scene));
	const auto hidden = test::requireValue(uses.expose(hiddenFrame, scene));
	FLOWUI_CHECK(uses.retain(visible) && uses.retain(hidden));
	uses.discard(visibleFrame);
	FLOWUI_CHECK(test::requireValue(uses.poll(visible)).state == NativeUseState::Discarded);
	uses.markUncertain(hiddenFrame, hiddenSubmission);
	uses.discard(hiddenFrame);
	uses.complete(hiddenSubmission);
	FLOWUI_CHECK(test::requireValue(uses.poll(hidden)).state == NativeUseState::Uncertain);
	uses.authorizeTerminalCleanup();
	FLOWUI_CHECK(test::requireValue(uses.poll(hidden)).state == NativeUseState::TerminalCleanupAuthorized);
	FLOWUI_CHECK(test::requireValue(uses.poll(visible)).state == NativeUseState::Discarded);
}

void reservationIsAtomicAndDeviceBound() {
	VulkanNativeViewportUses uses;
	VulkanNativeViewportUses otherDomain;
	const std::array producers{scene};
	const std::array duplicates{scene, scene};
	FLOWUI_CHECK(!uses.reserve(visibleFrame, graphicsDomain, deviceEpoch, duplicates));
	FLOWUI_CHECK(!uses.expose(visibleFrame, scene));
	FLOWUI_CHECK(uses.reserve(visibleFrame, graphicsDomain, deviceEpoch, producers));
	FLOWUI_CHECK(otherDomain.reserve(visibleFrame, graphicsDomain + 1u, deviceEpoch, producers));
	const auto local = test::requireValue(uses.expose(visibleFrame, scene));
	const auto foreign = test::requireValue(otherDomain.expose(visibleFrame, scene));
	FLOWUI_CHECK(uses.retain(local));
	FLOWUI_CHECK(!uses.retain(foreign) && !uses.poll(foreign));

	std::vector<ViewportId> full;
	full.reserve(VulkanNativeViewportUses::maximumUses);
	for (uint32_t index = 0; index < VulkanNativeViewportUses::maximumUses; ++index)
		full.emplace_back(ViewportId{index + 1u, 1u});
	const auto rejected = uses.reserve(hiddenFrame, graphicsDomain, deviceEpoch, full);
	FLOWUI_CHECK(!rejected && rejected.error().code == ErrorCode::FrameCapacityExceeded);
	FLOWUI_CHECK(!uses.expose(hiddenFrame, scene));
	uses.discard(visibleFrame);
	FLOWUI_CHECK(uses.release(local));
	FLOWUI_CHECK(uses.reserve(hiddenFrame, graphicsDomain, deviceEpoch, full));
	uses.discard(hiddenFrame);
	FLOWUI_CHECK(uses.reserve(visibleFrame, graphicsDomain, deviceEpoch, producers));
}

void cleanupRetriesOnlyUnfinishedActions() {
	VulkanNativeViewportUses uses;
	struct CleanupState {
		uint32_t calls = 0;
		bool failFirst = false;
	};
	const auto close = +[](void* context) noexcept -> Status {
		auto& state = *static_cast<CleanupState*>(context);
		++state.calls;
		if (state.failFirst && state.calls == 1)
			return unexpectedError(makeError(ErrorCode::CleanupIncomplete, ErrorSite::AppDestroyWindow));
		return {};
	};
	CleanupState oldest{.failFirst = true};
	CleanupState newest{};
	CleanupState removed{};
	FLOWUI_CHECK(uses.registerCleanup(graphicsDomain, deviceEpoch, {&oldest, close}));
	FLOWUI_CHECK(uses.registerCleanup(graphicsDomain, deviceEpoch, {&newest, close}));
	const auto registration = test::requireValue(
		uses.registerCleanup(graphicsDomain, deviceEpoch, {&removed, close}));
	FLOWUI_CHECK(uses.unregisterCleanup(registration));
	FLOWUI_CHECK(!uses.releaseChildren());
	FLOWUI_CHECK(uses.hasCleanupActions());
	FLOWUI_CHECK(newest.calls == 1 && oldest.calls == 1 && removed.calls == 0);
	FLOWUI_CHECK(uses.releaseChildren());
	FLOWUI_CHECK(!uses.hasCleanupActions());
	FLOWUI_CHECK(newest.calls == 1 && oldest.calls == 2 && removed.calls == 0);
}
} // namespace

int main() {
	FlowUi::test::Runner runner;
	runner.run("native receipts bind exact ordinary and hidden submissions", exactUseAcrossSharedSubmissions);
	runner.run("native discarded and uncertain work preserve distinct terminal evidence", discardAndUncertainTerminalEvidence);
	runner.run("native receipt admission is atomic and device-bound", reservationIsAtomicAndDeviceBound);
	runner.run("native cleanup retries only unfinished actions", cleanupRetriesOnlyUnfinishedActions);
	return runner.finish();
}
