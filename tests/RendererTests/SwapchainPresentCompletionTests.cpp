#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Swapchain.hpp"
#include "TestHarness.hpp"
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_TIMING_LEVEL >= 1
#include "devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp"
#endif

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <utility>

namespace {

struct PresentRequest {
	VkDevice device = VK_NULL_HANDLE;
	VkSwapchainKHR swapchain = VK_NULL_HANDLE;
	uint64_t presentId = 0;
	uint64_t timeout = 0;
};

struct PresentWaitProbe {
	std::array<PresentRequest, 16> requests{};
	SwapchainGeneration* advanceDuringWait = nullptr;
	uint64_t advancedPresentId = 0;
	size_t requestCount = 0;
	VkResult result = VK_SUCCESS;
	size_t idleRequestCount = 0;
	VkResult idleResult = VK_SUCCESS;
	std::array<VkFence, 16> fenceRequests{};
	size_t fenceRequestCount = 0;
	size_t failingFenceRequest = std::numeric_limits<size_t>::max();
	VkResult fenceResult = VK_SUCCESS;
};

PresentWaitProbe* activeProbe = nullptr;

VKAPI_ATTR VkResult VKAPI_CALL recordPresentWait(VkDevice device, VkSwapchainKHR swapchain,
												 uint64_t presentId, uint64_t timeout) noexcept {
	if (!activeProbe || activeProbe->requestCount == activeProbe->requests.size())
		return VK_ERROR_INITIALIZATION_FAILED;
	activeProbe->requests[activeProbe->requestCount++] = {device, swapchain, presentId, timeout};
	if (activeProbe->advanceDuringWait)
		activeProbe->advanceDuringWait->lastPresentId = activeProbe->advancedPresentId;
	return activeProbe->result;
}

/** This adapter calls only the injected PFN. No sentinel is passed to a Vulkan driver. */
struct Fixture {
	PresentWaitProbe probe{};
	VulkanContext context{};
	std::array<uint64_t, 3> nativeTokens{17, 23, 29};
	Fixture() noexcept {
		activeProbe = &probe;
		context.wsiRetirementMode = WsiRetirementMode::PresentWait;
		context.waitForPresentKHR = &recordPresentWait;
	}
	~Fixture() noexcept { activeProbe = nullptr; }
	[[nodiscard]] VkSwapchainKHR swapchain(size_t index) noexcept {
		return reinterpret_cast<VkSwapchainKHR>(&nativeTokens[index]);
	}
};

#if FLOW_UI_DEV_MODE && FLOWUI_DEV_TIMING_LEVEL >= 1
void testPresentWaitReportsWindowAndResult() {
	using namespace FlowUi::devSystems;
	Fixture fixture;
	DevTiming timing({.cpuLevel = CpuTimingLevel::Summary});
	auto attached = timing.attachCurrentThread("Vulkan retirement timing");
	FLOWUI_CHECK(attached);
	auto& recorder = attached.recorder();
	constexpr WindowFrameKey frame{.window = 7u, .frameNumber = 23u};
	recorder.setFrameContext(frame, 31u);

	SwapchainGeneration generation;
	generation.swapchain.swapchain = fixture.swapchain(0);
	generation.lastPresentId = 2u;
	{
		CpuTimingZone draw(recorder, timing_zones::kWindowFrameDraw);
		fixture.probe.result = VK_TIMEOUT;
		FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context, &recorder, frame.window) ==
			VK_TIMEOUT);
		fixture.probe.result = VK_SUCCESS;
		FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context, &recorder, frame.window) ==
			VK_SUCCESS);
		// The cached present proof avoids a native call and therefore a third Wait record.
		FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context, &recorder, frame.window) ==
			VK_SUCCESS);
	}
	FLOWUI_CHECK(fixture.probe.requestCount == 2u);
	const auto descriptors = timing.descriptorSnapshot();
	const auto descriptor = std::ranges::find(descriptors, "flowui.wait.retire_present_id",
		&TimingZoneDescriptor::name);
	FLOWUI_CHECK(descriptor != descriptors.end());
	FLOWUI_CHECK(descriptor->category == TimingCategory::Wait && descriptor->role == TimingZoneRole::Wait);
	const auto records = timing.drainCompletedRecords();
	FLOWUI_CHECK(records.size() == 3u);
	const auto& draw = records.back();
	FLOWUI_CHECK(draw.typeId == timing_zones::kWindowFrameDraw.typeId);
	for (const auto& wait : std::span(records).first(2)) {
		FLOWUI_CHECK(wait.typeId == descriptor->typeId && wait.parentInvocationId == draw.invocationId);
		FLOWUI_CHECK(wait.frame == frame && wait.appTick == 31u && wait.primaryEntityId == frame.window);
	}
	FLOWUI_CHECK(records.front().flags == timingRecordFlags(TimingRecordFlag::Incomplete));
	FLOWUI_CHECK(records[1].flags == timingRecordFlags(TimingRecordFlag::Completed));
	generation.destroy(fixture.context);
}
#endif

void testProofCachingAndMonotonicIds() {
	Fixture fixture;
	SwapchainGeneration generation;
	generation.swapchain.swapchain = fixture.swapchain(0);
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(fixture.probe.requestCount == 0);
	generation.lastPresentId = 7;
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(generation.lastPresentId == 7 && generation.lastCompletedPresentId == 7);
	FLOWUI_CHECK(fixture.probe.requestCount == 1);
	FLOWUI_CHECK(fixture.probe.requests[0].swapchain == fixture.swapchain(0));
	FLOWUI_CHECK(fixture.probe.requests[0].device == VK_NULL_HANDLE);
	FLOWUI_CHECK(fixture.probe.requests[0].presentId == 7);
	FLOWUI_CHECK(fixture.probe.requests[0].timeout == UINT64_MAX);
	// A successful pre-retirement wait supplies the evidence for later generation cleanup.
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(fixture.probe.requestCount == 1);
	++generation.lastPresentId;
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(fixture.probe.requestCount == 2);
	FLOWUI_CHECK(fixture.probe.requests[1].presentId == 8);
	FLOWUI_CHECK(generation.lastPresentId == 8 && generation.lastCompletedPresentId == 8);
	generation.destroy(fixture.context);
	FLOWUI_CHECK(generation.swapchain.swapchain == VK_NULL_HANDLE);
	FLOWUI_CHECK(generation.lastPresentId == 0 && generation.lastCompletedPresentId == 0);
}

void testFailedWaitNeverCreatesProof() {
	Fixture fixture;
	SwapchainGeneration generation;
	generation.swapchain.swapchain = fixture.swapchain(0);
	generation.lastPresentId = 4;
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	generation.lastPresentId = 5;
	for (const VkResult failed : {VK_TIMEOUT, VK_ERROR_DEVICE_LOST}) {
		fixture.probe.result = failed;
		const auto before = fixture.probe.requestCount;
		FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == failed);
		FLOWUI_CHECK(fixture.probe.requestCount == before + 1);
		FLOWUI_CHECK(generation.lastPresentId == 5 && generation.lastCompletedPresentId == 4);
	}
	fixture.probe.result = VK_SUCCESS;
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(generation.lastCompletedPresentId == 5);
	const auto completedCount = fixture.probe.requestCount;
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(fixture.probe.requestCount == completedCount);
	generation.destroy(fixture.context);
}

void testProofIsForExactRequestedId() {
	Fixture fixture;
	SwapchainGeneration generation;
	generation.swapchain.swapchain = fixture.swapchain(0);
	generation.lastPresentId = 12;
	fixture.probe.advanceDuringWait = &generation;
	fixture.probe.advancedPresentId = 13;
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(generation.lastPresentId == 13);
	FLOWUI_CHECK(generation.lastCompletedPresentId == 12);
	fixture.probe.advanceDuringWait = nullptr;
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(fixture.probe.requests[1].presentId == 13);
	FLOWUI_CHECK(generation.lastCompletedPresentId == 13);
	generation.destroy(fixture.context);
}

void testGenerationMoveKeepsProofWithItsOwner() {
	Fixture fixture;
	SwapchainGeneration source;
	source.swapchain.swapchain = fixture.swapchain(0);
	source.lastPresentId = 17;
	FLOWUI_CHECK(source.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	SwapchainGeneration moved(std::move(source));
	FLOWUI_CHECK(source.swapchain.swapchain == VK_NULL_HANDLE);
	FLOWUI_CHECK(source.lastPresentId == 0 && source.lastCompletedPresentId == 0);
	FLOWUI_CHECK(moved.swapchain.swapchain == fixture.swapchain(0));
	FLOWUI_CHECK(moved.lastPresentId == 17 && moved.lastCompletedPresentId == 17);
	FLOWUI_CHECK(moved.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(fixture.probe.requestCount == 1);
	SwapchainGeneration replacement;
	replacement.swapchain.swapchain = fixture.swapchain(1);
	replacement.lastPresentId = 3;
	FLOWUI_CHECK(replacement.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	replacement = std::move(moved);
	FLOWUI_CHECK(replacement.swapchain.swapchain == fixture.swapchain(0));
	FLOWUI_CHECK(replacement.lastPresentId == 17 && replacement.lastCompletedPresentId == 17);
	FLOWUI_CHECK(moved.swapchain.swapchain == fixture.swapchain(1));
	FLOWUI_CHECK(moved.lastPresentId == 3 && moved.lastCompletedPresentId == 3);
	FLOWUI_CHECK(replacement.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(moved.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(fixture.probe.requestCount == 2);
	replacement.destroy(fixture.context);
	moved.destroy(fixture.context);
}

void testNoUnsupportedCompletionSubstitution() {
	Fixture fixture;
	FLOWUI_CHECK(!fixture.context.supportsExactPresentCompletion());
	SwapchainGeneration generation;
	generation.swapchain.swapchain = fixture.swapchain(0);
	generation.lastPresentId = 9;
	fixture.context.waitForPresentKHR = nullptr;
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) ==
				 VK_ERROR_FEATURE_NOT_PRESENT);
	FLOWUI_CHECK(generation.lastCompletedPresentId == 0);
	fixture.context.wsiRetirementMode = WsiRetirementMode::LegacyDeviceIdle;
	FLOWUI_CHECK(!fixture.context.supportsExactPresentCompletion());
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(generation.lastCompletedPresentId == 0);
	// The fence mode does not consume or manufacture KHR present-ID proof.
	fixture.context.wsiRetirementMode = WsiRetirementMode::PresentFence;
	FLOWUI_CHECK(fixture.context.supportsExactPresentCompletion());
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(generation.lastCompletedPresentId == 0 && fixture.probe.requestCount == 0);
	generation.destroy(fixture.context);
}

#if FLOWUI_TEST_WRAP_DEVICE_WAIT_IDLE
void testPresentFenceRetainsExactPendingRequest(VkResult failure) {
	Fixture fixture;
	fixture.context.wsiRetirementMode = WsiRetirementMode::PresentFence;
	SwapchainGeneration generation;
	generation.swapchain.swapchain = fixture.swapchain(0);
	generation.presentComplete = {reinterpret_cast<VkFence>(&fixture.nativeTokens[0]),
								  reinterpret_cast<VkFence>(&fixture.nativeTokens[1])};
	generation.presentPending = {1u, 1u};
	fixture.probe.failingFenceRequest = 1u;
	fixture.probe.fenceResult = failure;
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == failure);
	FLOWUI_CHECK(!fixture.context.authoritativeDeviceLost());
	FLOWUI_CHECK(generation.presentPending[0] == 0u && generation.presentPending[1] == 1u);
	FLOWUI_CHECK(fixture.probe.fenceRequestCount == 2u);
	FLOWUI_CHECK(!generation.compatibilityRetirementUsed);
	fixture.probe.failingFenceRequest = std::numeric_limits<size_t>::max();
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(generation.presentPending[0] == 0u && generation.presentPending[1] == 0u);
	FLOWUI_CHECK(fixture.probe.fenceRequestCount == 3u);
	FLOWUI_CHECK(fixture.probe.fenceRequests[2] == generation.presentComplete[1]);
	FLOWUI_CHECK(fixture.probe.idleRequestCount == 0u && fixture.probe.requestCount == 0u);
	generation.destroy(fixture.context);
}

void testPresentFenceLossIsNotCompletionProof() {
	Fixture fixture;
	fixture.context.wsiRetirementMode = WsiRetirementMode::PresentFence;
	SwapchainGeneration generation;
	generation.swapchain.swapchain = fixture.swapchain(0);
	generation.presentComplete = {reinterpret_cast<VkFence>(&fixture.nativeTokens[0])};
	generation.presentPending = {1u};
	fixture.probe.failingFenceRequest = 0u;
	fixture.probe.fenceResult = VK_ERROR_DEVICE_LOST;
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_ERROR_DEVICE_LOST);
	FLOWUI_CHECK(fixture.context.authoritativeDeviceLost());
	FLOWUI_CHECK(generation.presentPending[0] == 1u && generation.lastCompletedPresentId == 0u);
	FLOWUI_CHECK(!generation.compatibilityRetirementUsed);
	// This intercepted fixture has no driver work; destroying it cannot fake native retirement.
	generation.destroy(fixture.context);
}

void testUncertainPresentFenceUsesCompatibilityWithoutWaitingUnsubmittedFence() {
	Fixture fixture;
	fixture.context.wsiRetirementMode = WsiRetirementMode::PresentFence;
	SwapchainGeneration generation;
	generation.swapchain.swapchain = fixture.swapchain(0);
	generation.targetGeneration = 99u;
	generation.presentComplete = {reinterpret_cast<VkFence>(&fixture.nativeTokens[0])};
	generation.presentPending = {0u};
	generation.presentIdleRequired = true;
	fixture.probe.idleResult = VK_TIMEOUT;
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_TIMEOUT);
	FLOWUI_CHECK(generation.presentIdleRequired && !generation.presentationRetired);
	FLOWUI_CHECK(fixture.probe.fenceRequestCount == 0u);
	fixture.probe.idleResult = VK_SUCCESS;
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(generation.compatibilityRetirementUsed && generation.presentationRetired);
	SwapchainGeneration retired(std::move(generation));
	FLOWUI_CHECK(retired.targetGeneration == 99u && retired.compatibilityRetirementUsed);
	FLOWUI_CHECK(retired.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(fixture.probe.idleRequestCount == 2u && fixture.probe.requestCount == 0u);
	FLOWUI_CHECK(fixture.probe.fenceRequestCount == 0u);
	retired.destroy(fixture.context);
}

void testLegacyRetirementTracksPendingPresents() {
	Fixture fixture;
	fixture.context.wsiRetirementMode = WsiRetirementMode::LegacyDeviceIdle;
	SwapchainGeneration generation;
	generation.swapchain.swapchain = fixture.swapchain(0);
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(fixture.probe.idleRequestCount == 0);
	generation.presentPending = {1u, 0u, 1u};
	fixture.probe.idleResult = VK_ERROR_DEVICE_LOST;
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_ERROR_DEVICE_LOST);
	FLOWUI_CHECK(generation.presentPending[0] == 1u && generation.presentPending[2] == 1u);
	fixture.probe.idleResult = VK_SUCCESS;
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(fixture.probe.idleRequestCount == 2);
	FLOWUI_CHECK(generation.presentPending[0] == 0u && generation.presentPending[2] == 0u);
	FLOWUI_CHECK(generation.lastCompletedPresentId == 0);
	FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(fixture.probe.idleRequestCount == 2);
	generation.destroy(fixture.context);
}

void testMiddleRetiredGenerationFailureRetainsLaterOwners() {
	Fixture fixture;
	fixture.context.wsiRetirementMode = WsiRetirementMode::PresentFence;
	std::array<SwapchainGeneration, 3> generations;
	std::array<uint64_t, 3> nativeFences{31, 37, 41};
	for (size_t index = 0; index < generations.size(); ++index) {
		generations[index].targetGeneration = 100u + index;
		generations[index].swapchain.swapchain = fixture.swapchain(index);
		generations[index].presentComplete = {reinterpret_cast<VkFence>(&nativeFences[index])};
		generations[index].presentPending = {1u};
	}
	SwapchainGeneration middle(std::move(generations[1]));
	FLOWUI_CHECK(middle.targetGeneration == 101u && generations[1].presentPending.empty());
	fixture.probe.failingFenceRequest = 1u;
	fixture.probe.fenceResult = VK_ERROR_OUT_OF_HOST_MEMORY;
	FLOWUI_CHECK(generations[0].waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(middle.waitForPresentCompletion(fixture.context) == VK_ERROR_OUT_OF_HOST_MEMORY);
	FLOWUI_CHECK(!fixture.context.authoritativeDeviceLost());
	FLOWUI_CHECK(generations[0].presentPending[0] == 0u);
	FLOWUI_CHECK(!middle.presentationRetired && middle.presentPending[0] == 1u);
	FLOWUI_CHECK(!generations[2].presentationRetired && generations[2].presentPending[0] == 1u);
	FLOWUI_CHECK(middle.swapchain.swapchain && generations[2].swapchain.swapchain);
	FLOWUI_CHECK(fixture.probe.fenceRequestCount == 2u);
	fixture.probe.failingFenceRequest = std::numeric_limits<size_t>::max();
	FLOWUI_CHECK(generations[0].waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(fixture.probe.fenceRequestCount == 2u);
	FLOWUI_CHECK(middle.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(generations[2].waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(fixture.probe.fenceRequestCount == 4u);
	FLOWUI_CHECK(fixture.probe.fenceRequests[1] == fixture.probe.fenceRequests[2]);
	FLOWUI_CHECK(fixture.probe.fenceRequests[3] == reinterpret_cast<VkFence>(&nativeFences[2]));
	FLOWUI_CHECK(middle.presentPending[0] == 0u && generations[2].presentPending[0] == 0u);
	for (auto& generation : generations)
		generation.destroy(fixture.context);
	middle.destroy(fixture.context);
}

void testRejectedPresentationUsesCompatibilityRetirement() {
	Fixture fixture;
	SwapchainGeneration generation;
	generation.swapchain.swapchain = fixture.swapchain(0);
	generation.presentPending = {1u};
	generation.presentIdleRequired = true;
	SwapchainGeneration moved(std::move(generation));
	FLOWUI_CHECK(!generation.presentIdleRequired && moved.presentIdleRequired);
	FLOWUI_CHECK(moved.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
	FLOWUI_CHECK(fixture.probe.idleRequestCount == 1 && fixture.probe.requestCount == 0);
	FLOWUI_CHECK(!moved.presentIdleRequired && moved.presentPending[0] == 0u);
	FLOWUI_CHECK(moved.lastCompletedPresentId == 0);
	moved.destroy(fixture.context);
}

void testOutOfDatePresentWaitUsesCompatibilityRetirement() {
	for (const VkResult rejection : {VK_ERROR_OUT_OF_DATE_KHR, VK_ERROR_SURFACE_LOST_KHR}) {
		Fixture fixture;
		SwapchainGeneration generation;
		generation.swapchain.swapchain = fixture.swapchain(0);
		generation.lastPresentId = 7;
		generation.presentPending = {1u};
		fixture.probe.result = rejection;
		fixture.probe.idleResult = VK_TIMEOUT;
		FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_TIMEOUT);
		FLOWUI_CHECK(!fixture.context.authoritativeDeviceLost());
		FLOWUI_CHECK(generation.presentIdleRequired && generation.presentPending[0] == 1u);
		fixture.probe.idleResult = VK_SUCCESS;
		FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
		FLOWUI_CHECK(fixture.probe.requestCount == 1 && fixture.probe.idleRequestCount == 2);
		FLOWUI_CHECK(generation.lastCompletedPresentId == 0);
		FLOWUI_CHECK(generation.compatibilityRetirementUsed &&
					 !fixture.context.authoritativeDeviceLost());
		FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
		FLOWUI_CHECK(fixture.probe.requestCount == 1 && fixture.probe.idleRequestCount == 2);
		std::printf("H03PASS W05.%s-nonloss-fallback-preserves-owners\n",
					rejection == VK_ERROR_SURFACE_LOST_KHR ? "surface-lost" : "out-of-date");
		generation.destroy(fixture.context);
	}
}
#endif

} // namespace

#if FLOWUI_TEST_WRAP_DEVICE_WAIT_IDLE
extern "C" VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkDeviceWaitIdle(VkDevice device) {
	if (!activeProbe || device != VK_NULL_HANDLE)
		return VK_ERROR_INITIALIZATION_FAILED;
	++activeProbe->idleRequestCount;
	return activeProbe->idleResult;
}
extern "C" VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkWaitForFences(VkDevice device,
																 uint32_t fenceCount,
																 const VkFence* fences,
																 VkBool32 waitAll,
																 uint64_t timeout) {
	if (!activeProbe || device != VK_NULL_HANDLE || fenceCount != 1u || !fences ||
		waitAll != VK_TRUE || timeout != UINT64_MAX ||
		activeProbe->fenceRequestCount == activeProbe->fenceRequests.size())
		return VK_ERROR_INITIALIZATION_FAILED;
	const size_t request = activeProbe->fenceRequestCount++;
	activeProbe->fenceRequests[request] = fences[0];
	return request == activeProbe->failingFenceRequest ? activeProbe->fenceResult : VK_SUCCESS;
}
#endif

int main() {
	FlowUi::test::Runner runner;
	runner.run("successful present proof is reused without resetting monotonic IDs",
			   testProofCachingAndMonotonicIds);
	runner.run("timeout and loss outcomes never become completion proof",
			   testFailedWaitNeverCreatesProof);
	runner.run("proof belongs to the exact native wait request", testProofIsForExactRequestedId);
	runner.run("move ownership preserves each swapchain generation's completion proof",
			   testGenerationMoveKeepsProofWithItsOwner);
	runner.run("unsupported completion and fence modes never invent KHR evidence",
			   testNoUnsupportedCompletionSubstitution);
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_TIMING_LEVEL >= 1
	runner.run("D03 measures each native present wait and attributes its real outcome",
			   testPresentWaitReportsWindowAndResult);
#endif
#if FLOWUI_TEST_WRAP_DEVICE_WAIT_IDLE
	runner.run("H03 W02/W03 present-fence timeout preserves exact failed requests",
			   [] { testPresentFenceRetainsExactPendingRequest(VK_TIMEOUT); });
	runner.run("H03 W03 present-fence allocation failure preserves exact failed requests",
			   [] { testPresentFenceRetainsExactPendingRequest(VK_ERROR_OUT_OF_HOST_MEMORY); });
	runner.run("H03 W03 present-fence unknown failure preserves exact failed requests",
			   [] { testPresentFenceRetainsExactPendingRequest(VK_ERROR_UNKNOWN); });
	runner.run("H03 W03/C09 present-fence device loss supplies no successful proof",
			   testPresentFenceLossIsNotCompletionProof);
	runner.run("H03 W05/W06/W07 uncertain presentation retires without an unsubmitted-fence wait",
			   testUncertainPresentFenceUsesCompatibilityWithoutWaitingUnsubmittedFence);
	runner.run("legacy retirement waits for pending presents and preserves failed waits",
			   testLegacyRetirementTracksPendingPresents);
	runner.run("H03 W07 middle-generation failure preserves earlier proof and later owners",
			   testMiddleRetiredGenerationFailureRetainsLaterOwners);
	runner.run("queued rejection retirement follows generation ownership",
			   testRejectedPresentationUsesCompatibilityRetirement);
	runner.run("unwaitable present IDs retire without manufacturing KHR proof",
			   testOutOfDatePresentWaitUsesCompatibilityRetirement);
#endif
	return runner.finish();
}
