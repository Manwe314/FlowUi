#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/Vk_Swapchain.hpp"
#include "TestHarness.hpp"

#include <array>
#include <cstdint>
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
	std::array<uint64_t, 2> nativeTokens{17, 23};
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
		fixture.probe.idleResult = VK_ERROR_DEVICE_LOST;
		FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_ERROR_DEVICE_LOST);
		FLOWUI_CHECK(generation.presentIdleRequired && generation.presentPending[0] == 1u);
		fixture.probe.idleResult = VK_SUCCESS;
		FLOWUI_CHECK(generation.waitForPresentCompletion(fixture.context) == VK_SUCCESS);
		FLOWUI_CHECK(fixture.probe.requestCount == 1 && fixture.probe.idleRequestCount == 2);
		FLOWUI_CHECK(generation.lastCompletedPresentId == 0);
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
#if FLOWUI_TEST_WRAP_DEVICE_WAIT_IDLE
	runner.run("legacy retirement waits for pending presents and preserves failed waits",
			   testLegacyRetirementTracksPendingPresents);
	runner.run("queued rejection retirement follows generation ownership",
			   testRejectedPresentationUsesCompatibilityRetirement);
	runner.run("unwaitable present IDs retire without manufacturing KHR proof",
			   testOutOfDatePresentWaitUsesCompatibilityRetirement);
#endif
	return runner.finish();
}
