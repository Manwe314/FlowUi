#include "../TestHarness.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Public/App.hpp"
#include "FlowUi/Public/errorManagement/Exception.hpp"
#include "FlowUi/Public/managers/UiManager.hpp"
#if FLOWUI_VIEWPORT_INTEROP
#include "FlowUi/Public/interop/vulkan/Viewport.hpp"
#endif

#include <vulkan/vulkan.h>

#include <array>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <utility>

namespace {
VkResult nextFenceWait = VK_SUCCESS;
VkResult nextQueueSubmit = VK_SUCCESS;
VkResult nextCommandEnd = VK_SUCCESS;
VkResult nextFenceReset = VK_SUCCESS;
uint32_t resetsBeforeFailure = 0;
uint64_t queueSubmitCalls = 0;
VkResult nextEnqueuedPresentResult = VK_SUCCESS;
VkFence rejectedPresentFence = VK_NULL_HANDLE;
uint64_t rejectedPresentFenceWaits = 0;
uint64_t deviceIdleWaits = 0;
VkResult nextCommandPoolCreate = VK_SUCCESS;
VkResult nextShaderCreate = VK_SUCCESS;
uint32_t shaderCreatesBeforeFailure = 0;
uint64_t shaderCreateAttempts = 0;
uint64_t shaderModulesCreated = 0;
uint64_t shaderModulesDestroyed = 0;

struct ConditionalCopyFailure {
	bool* failCopy;
	bool* invoked;
	ConditionalCopyFailure(bool& failure, bool& invocation) noexcept
		: failCopy(&failure), invoked(&invocation) {}
	ConditionalCopyFailure(const ConditionalCopyFailure& source)
		: failCopy(source.failCopy), invoked(source.invoked) {
		if (*failCopy)
			throw 91;
	}
	void operator()(FlowUi::UiManager&, FlowUi::WindowId) const { *invoked = true; }
};

FlowUi::Result<FlowUi::App> application(uint32_t framesInFlight = 2) {
	FlowUi::AppConfig config{};
	config.window.width = 240;
	config.window.height = 160;
	config.window.title = "FlowUi deterministic window recovery";
	config.renderer.enableValidation = false;
	config.renderer.framesInFlight = framesInFlight;
	return FlowUi::makeApplication(config);
}

void verifyManagedPreparationAndClosingRetry(FlowUi::App& app) {
	using namespace FlowUi;
	const auto first = test::requireValue(app.createWindowLikeMain());
	bool failCopy = false;
	bool invoked = false;
	const UiBuildCallback callback = ConditionalCopyFailure(failCopy, invoked);
	failCopy = true;
	const auto rejected = app.createWindow(WindowConfigOverrides{}, callback);
	FLOWUI_CHECK(!rejected && rejected.error().code == ErrorCode::ForeignExceptionObserved);
	failCopy = false;
	const auto second = test::requireValue(app.createWindow(WindowConfigOverrides{}, callback));
	// Callback preparation failed before native creation consumed the next window identity.
	FLOWUI_CHECK(second == first + 1u);
	FLOWUI_CHECK(app.dispatchManagedWindows());
	FLOWUI_CHECK(invoked);

	nextFenceWait = VK_TIMEOUT;
	const auto interrupted = app.destroyWindow(second);
	FLOWUI_CHECK(!interrupted && interrupted.error().code == ErrorCode::VulkanNativeCallFailed);
	FLOWUI_CHECK(nextFenceWait == VK_SUCCESS);
	FLOWUI_CHECK(app.hasWindow(second));
	FLOWUI_CHECK(test::requireValue(app.shouldClose(second)));
	FLOWUI_CHECK(!app.ui(second));
	FLOWUI_CHECK(!app.beginFrame(second));
	FLOWUI_CHECK(app.removeWindowUiCallback(second));
	FLOWUI_CHECK(app.runFrame(first, [](UiManager&, WindowId) {}));
	FLOWUI_CHECK(app.destroyWindow(second));
	FLOWUI_CHECK(!app.hasWindow(second));
	FLOWUI_CHECK(app.destroyWindow(first));
}

void verifyCallbackErrorDoesNotEstablishDeviceLoss(FlowUi::App& app) {
	using namespace FlowUi;
	const auto spoofed = makeError(ErrorCode::VulkanDeviceLost, ErrorSite::AppSubmitFrame);
	const auto failed = app.runFrame([&](UiManager&, WindowId) { throw FlowUiException(spoofed); });
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::VulkanDeviceLost);
	FLOWUI_CHECK(app.runFrame([](UiManager&, WindowId) {}));
}

void verifyRecordingFailureRetriesItsWindow(FlowUi::App& app) {
	using namespace FlowUi;
	const auto second = test::requireValue(app.createWindowLikeMain());
	FLOWUI_CHECK(app.beginFrame(second));
	FLOWUI_CHECK(app.endFrame(second));
	nextCommandEnd = VK_ERROR_OUT_OF_HOST_MEMORY;
	const auto submittedBefore = queueSubmitCalls;
	const auto interrupted = app.drawFrame(second);
	FLOWUI_CHECK(!interrupted && interrupted.error().code == ErrorCode::AllocationFailed);
	FLOWUI_CHECK(nextCommandEnd == VK_SUCCESS && queueSubmitCalls == submittedBefore);
	FLOWUI_CHECK(!test::requireValue(app.shouldClose(second)) &&
				 !test::requireValue(app.shouldClose()));
	FLOWUI_CHECK(app.runFrame(second, [](UiManager&, WindowId) {}));
	FLOWUI_CHECK(app.runFrame([](UiManager&, WindowId) {}));
	FLOWUI_CHECK(app.destroyWindow(second));
	const auto replacement = test::requireValue(app.createWindowLikeMain());
	FLOWUI_CHECK(app.runFrame(replacement, [](UiManager&, WindowId) {}));
	FLOWUI_CHECK(app.destroyWindow(replacement));
}

#if FLOWUI_VIEWPORT_INTEROP
struct NativeRetryState {
	uint32_t callbackCount = 0;
	bool rejectRecording = true;
};
struct NativeRetryCallback {
	std::unique_ptr<NativeRetryState> state;
	[[nodiscard]] FlowUi::Status operator()(const FlowUi::ViewPortRenderContext& context) noexcept {
		++state->callbackCount;
		VkClearAttachment attachment{};
		attachment.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		attachment.clearValue.color = {{0.25f, 0.5f, 0.75f, 1.0f}};
		const VkClearRect rectangle{
			.rect = {.extent = context.extent}, .baseArrayLayer = 0, .layerCount = 1};
		vkCmdClearAttachments(context.commandBuffer, 1, &attachment, 1, &rectangle);
		if (state->rejectRecording)
			return FlowUi::unexpectedError(FlowUi::makeError(
				FlowUi::ErrorCode::ViewportRecordingFailed, FlowUi::ErrorSite::ViewportRecord));
		return {};
	}
	[[nodiscard]] FlowUi::Result<FlowUi::VulkanViewportPassResult>
	operator()(FlowUi::VulkanSeparatePassContext& context) noexcept {
		++state->callbackCount;
		VkImageMemoryBarrier dependency{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
		dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		dependency.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		dependency.oldLayout = context.initialLayout;
		dependency.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		dependency.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		dependency.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		dependency.image = context.outputImage;
		dependency.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		vkCmdPipelineBarrier(context.commandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
							 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
							 &dependency);
		const VkClearColorValue color{{0.25f, 0.5f, 0.75f, 1.0f}};
		vkCmdClearColorImage(context.commandBuffer, context.outputImage, dependency.newLayout,
							 &color, 1, &dependency.subresourceRange);
		if (state->rejectRecording)
			return FlowUi::unexpectedError(FlowUi::makeError(
				FlowUi::ErrorCode::ViewportRecordingFailed, FlowUi::ErrorSite::ViewportRecord));
		return FlowUi::VulkanViewportPassResult{.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
												.finalStages = VK_PIPELINE_STAGE_TRANSFER_BIT,
												.finalAccess = VK_ACCESS_TRANSFER_WRITE_BIT};
	}
};

void verifyNativeRecordingRejectionRetries(FlowUi::VulkanViewportMode mode) {
	using namespace FlowUi;
	auto app = test::requireValue(application(1));
	const auto second = test::requireValue(app.createWindowLikeMain());
	auto& manager = test::requireValue(app.viewPorts()).get();
	auto state = std::make_unique<NativeRetryState>();
	auto* observed = state.get();
	const VulkanViewportCreateInfo configuration{
		.common = {.logicalExtent = {96, 64},
				   .pixelExtent = {96, 64},
				   .sizingPolicy = ViewportSizingPolicy::FixedPixels},
		.mode = mode,
		.outputUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
					   VK_IMAGE_USAGE_TRANSFER_DST_BIT};
	FLOWUI_CHECK(manager.createNativeViewPort(ResourceKey{.name = "recovery.native"}, configuration,
											  NativeRetryCallback{std::move(state)}));
	auto* viewport = test::requireValue(manager.getViewPort("recovery.native"));
	FLOWUI_CHECK(viewport);
	const auto originalMetrics = viewport->metrics();
	auto draw = [&]() -> Status {
		const auto began = app.beginFrame();
		if (!began)
			return began;
		auto& ui = test::requireValue(app.ui()).get();
		Clay_ElementDeclaration image{};
		image.layout.sizing = {CLAY_SIZING_FIXED(96), CLAY_SIZING_FIXED(64)};
		image.image.imageData = ui.imageData(viewport->textureRef());
		CLAY(CLAY_ID("recovery.native.output"), image) {}
		const auto ended = app.endFrame();
		if (!ended)
			return ended;
		return app.drawFrame();
	};
	const auto acceptedBefore =
		test::requireValue(app.rendererDiagnostics()).acceptedSubmissionCount;
	const auto submittedBefore = queueSubmitCalls;
	const auto rejected = draw();
	FLOWUI_CHECK(!rejected && rejected.error().code == ErrorCode::ViewportRecordingFailed);
	FLOWUI_CHECK(observed->callbackCount == 1 && queueSubmitCalls == submittedBefore);
	FLOWUI_CHECK(viewport->metrics().targetGeneration == originalMetrics.targetGeneration &&
				 viewport->metrics().pixelExtent == originalMetrics.pixelExtent);
	FLOWUI_CHECK(!test::requireValue(app.shouldClose()) &&
				 !test::requireValue(app.shouldClose(second)));
	FLOWUI_CHECK(test::requireValue(app.rendererDiagnostics()).acceptedSubmissionCount ==
				 acceptedBefore);
	observed->rejectRecording = false;
	FLOWUI_CHECK(draw());
	FLOWUI_CHECK(app.pollEvents());
	FLOWUI_CHECK(observed->callbackCount == 2 &&
				 test::requireValue(app.rendererDiagnostics()).acceptedSubmissionCount ==
					 acceptedBefore + 1);
	FLOWUI_CHECK(app.runFrame(second, [](UiManager&, WindowId) {}));
	FLOWUI_CHECK(!test::requireValue(app.shouldClose()) &&
				 !test::requireValue(app.shouldClose(second)));
}
#endif

void verifyOutOfDatePresentRetiresItsQueuedWork(FlowUi::App& app) {
	using namespace FlowUi;
	const auto waitsBefore = rejectedPresentFenceWaits;
	const auto idleWaitsBefore = deviceIdleWaits;
	nextEnqueuedPresentResult = VK_ERROR_OUT_OF_DATE_KHR;
	rejectedPresentFence = VK_NULL_HANDLE;
	FLOWUI_CHECK(app.runFrame([](UiManager&, WindowId) {}));
	FLOWUI_CHECK(nextEnqueuedPresentResult == VK_SUCCESS);
	if (rejectedPresentFence != VK_NULL_HANDLE)
		FLOWUI_CHECK(rejectedPresentFenceWaits > waitsBefore);
	else
		FLOWUI_CHECK(deviceIdleWaits > idleWaitsBefore);
	rejectedPresentFence = VK_NULL_HANDLE;
	FLOWUI_CHECK(app.runFrame([](UiManager&, WindowId) {}));
}

void verifyNativeDeviceLossStopsSharedScope(FlowUi::App& app) {
	using namespace FlowUi;
	const auto second = test::requireValue(app.createWindowLikeMain());
	FLOWUI_CHECK(app.runFrame(second, [](UiManager&, WindowId) {}));
	nextFenceWait = VK_ERROR_DEVICE_LOST;
	const auto lost = app.destroyWindow(second);
	FLOWUI_CHECK(!lost && lost.error().code == ErrorCode::VulkanDeviceLost);
	FLOWUI_CHECK(nextFenceWait == VK_SUCCESS);
	FLOWUI_CHECK(test::requireValue(app.shouldClose()));
	FLOWUI_CHECK(test::requireValue(app.shouldClose(second)));
	FLOWUI_CHECK(!app.beginFrame());
	FLOWUI_CHECK(!app.createWindowLikeMain());
	FLOWUI_CHECK(!app.destroyWindow(second));
}

void verifyBeginFrameFenceLossStopsSharedScope(FlowUi::App& app) {
	using namespace FlowUi;
	const auto second = test::requireValue(app.createWindowLikeMain());
	FLOWUI_CHECK(app.runFrame(second, [](UiManager&, WindowId) {}));
	nextFenceWait = VK_ERROR_DEVICE_LOST;
	const auto lost = app.beginFrame(second);
	FLOWUI_CHECK(!lost && lost.error().code == ErrorCode::VulkanDeviceLost &&
				 lost.error().site == ErrorSite::AppAcquireFrame);
	FLOWUI_CHECK(nextFenceWait == VK_SUCCESS);
	FLOWUI_CHECK(test::requireValue(app.shouldClose()) &&
				 test::requireValue(app.shouldClose(second)));
	FLOWUI_CHECK(!app.beginFrame() && !app.beginFrame(second));
}

void verifyAcquireFenceResetLossStopsSharedScope(FlowUi::App& app) {
	using namespace FlowUi;
	const auto second = test::requireValue(app.createWindowLikeMain());
	FLOWUI_CHECK(app.beginFrame(second));
	FLOWUI_CHECK(app.endFrame(second));
	const auto submitsBeforeLoss = queueSubmitCalls;
	nextFenceReset = VK_ERROR_DEVICE_LOST;
	resetsBeforeFailure = 0;
	const auto lost = app.drawFrame(second);
	FLOWUI_CHECK(!lost && lost.error().code == ErrorCode::VulkanDeviceLost &&
				 lost.error().site == ErrorSite::AppAcquireFrame);
	FLOWUI_CHECK(nextFenceReset == VK_SUCCESS && queueSubmitCalls == submitsBeforeLoss);
	FLOWUI_CHECK(test::requireValue(app.shouldClose()) &&
				 test::requireValue(app.shouldClose(second)));
	FLOWUI_CHECK(!app.beginFrame() && !app.beginFrame(second));
}

void verifySubmitFenceResetLossRejectsWithoutQueueWork(FlowUi::App& app) {
	using namespace FlowUi;
	const auto second = test::requireValue(app.createWindowLikeMain());
	FLOWUI_CHECK(app.beginFrame(second));
	FLOWUI_CHECK(app.endFrame(second));
	const auto submitsBeforeLoss = queueSubmitCalls;
	nextFenceReset = VK_ERROR_DEVICE_LOST;
	// Acquisition resets its fence first; reject the separate submission-fence reset.
	resetsBeforeFailure = 1;
	const auto lost = app.drawFrame(second);
	FLOWUI_CHECK(!lost && lost.error().code == ErrorCode::VulkanDeviceLost &&
				 lost.error().site == ErrorSite::AppSubmitFrame);
	FLOWUI_CHECK(nextFenceReset == VK_SUCCESS && resetsBeforeFailure == 0 &&
				 queueSubmitCalls == submitsBeforeLoss);
	FLOWUI_CHECK(test::requireValue(app.shouldClose()) &&
				 test::requireValue(app.shouldClose(second)));
	FLOWUI_CHECK(!app.beginFrame() && !app.beginFrame(second));
}

void verifyShaderFactoryRollback(VkResult injectedResult, FlowUi::ErrorCode expectedError) {
	using namespace FlowUi;
	const auto attemptsBefore = shaderCreateAttempts;
	const auto createdBefore = shaderModulesCreated;
	const auto destroyedBefore = shaderModulesDestroyed;
	nextShaderCreate = injectedResult;
	shaderCreatesBeforeFailure = 1;
	const auto failed = application();
	FLOWUI_CHECK(!failed && failed.error().code == expectedError);
	FLOWUI_CHECK(nextShaderCreate == VK_SUCCESS && shaderCreatesBeforeFailure == 0);
	FLOWUI_CHECK(shaderCreateAttempts == attemptsBefore + 2 &&
				 shaderModulesCreated == createdBefore + 1 &&
				 shaderModulesDestroyed == destroyedBefore + 1);
	// A failed cold pipeline must leave neither native module ownership nor a live App behind.
	const auto retry = application();
	FLOWUI_CHECK(retry);
}

void verifyFrameInitializationLossStopsExistingWindows(FlowUi::App& app) {
	using namespace FlowUi;
	const auto second = test::requireValue(app.createWindowLikeMain());
	nextCommandPoolCreate = VK_ERROR_DEVICE_LOST;
	const auto failed = app.createWindowLikeMain();
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::VulkanDeviceLost);
	FLOWUI_CHECK(nextCommandPoolCreate == VK_SUCCESS);
	FLOWUI_CHECK(test::requireValue(app.shouldClose()) &&
				 test::requireValue(app.shouldClose(second)));
	FLOWUI_CHECK(!app.beginFrame() && !app.beginFrame(second));
}

void verifyFailedSubmitNeverWaitsAnUnsubmittedFence(FlowUi::App& app) {
	using namespace FlowUi;
	const auto second = test::requireValue(app.createWindowLikeMain());
	FLOWUI_CHECK(app.beginFrame(second));
	FLOWUI_CHECK(app.endFrame(second));
	nextQueueSubmit = VK_ERROR_OUT_OF_HOST_MEMORY;
	const auto failed = app.drawFrame(second);
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::AllocationFailed);
	FLOWUI_CHECK(nextQueueSubmit == VK_SUCCESS);
	FLOWUI_CHECK(test::requireValue(app.shouldClose()));
	FLOWUI_CHECK(test::requireValue(app.shouldClose(second)));
	// Scope shutdown drains the real device, then completes the conservatively
	// registered storage token. It must never wait the reset, unsubmitted fence.
}
} // namespace

extern "C" VKAPI_ATTR VkResult VKAPI_CALL __real_vkDeviceWaitIdle(VkDevice device);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkDeviceWaitIdle(VkDevice device) {
	++deviceIdleWaits;
	return __real_vkDeviceWaitIdle(device);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__real_vkQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* presentInfo);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__wrap_vkQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* presentInfo) {
	const auto result = __real_vkQueuePresentKHR(queue, presentInfo);
	if (nextEnqueuedPresentResult == VK_SUCCESS ||
		(result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR))
		return result;
	for (auto* extension = static_cast<const VkBaseInStructure*>(presentInfo->pNext); extension;
		 extension = extension->pNext) {
		if (extension->sType == VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT) {
			const auto* fenceInfo =
				reinterpret_cast<const VkSwapchainPresentFenceInfoEXT*>(extension);
			if (fenceInfo->swapchainCount != 0)
				rejectedPresentFence = fenceInfo->pFences[0];
		}
	}
	return std::exchange(nextEnqueuedPresentResult, VK_SUCCESS);
}
extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__real_vkCreateCommandPool(VkDevice device, const VkCommandPoolCreateInfo* createInfo,
						   const VkAllocationCallbacks* allocator, VkCommandPool* commandPool);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__wrap_vkCreateCommandPool(VkDevice device, const VkCommandPoolCreateInfo* createInfo,
						   const VkAllocationCallbacks* allocator, VkCommandPool* commandPool) {
	if (nextCommandPoolCreate != VK_SUCCESS) {
		*commandPool = VK_NULL_HANDLE;
		return std::exchange(nextCommandPoolCreate, VK_SUCCESS);
	}
	return __real_vkCreateCommandPool(device, createInfo, allocator, commandPool);
}
extern "C" VKAPI_ATTR VkResult VKAPI_CALL __real_vkWaitForFences(VkDevice device,
																 uint32_t fenceCount,
																 const VkFence* fences,
																 VkBool32 waitAll,
																 uint64_t timeout);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkWaitForFences(VkDevice device,
																 uint32_t fenceCount,
																 const VkFence* fences,
																 VkBool32 waitAll,
																 uint64_t timeout) {
	if (rejectedPresentFence != VK_NULL_HANDLE)
		for (uint32_t index = 0; index < fenceCount; ++index)
			if (fences[index] == rejectedPresentFence)
				++rejectedPresentFenceWaits;
	if (nextFenceWait != VK_SUCCESS)
		return std::exchange(nextFenceWait, VK_SUCCESS);
	return __real_vkWaitForFences(device, fenceCount, fences, waitAll, timeout);
}
extern "C" VKAPI_ATTR VkResult VKAPI_CALL __real_vkQueueSubmit(VkQueue queue, uint32_t submitCount,
															   const VkSubmitInfo* submissions,
															   VkFence fence);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkQueueSubmit(VkQueue queue, uint32_t submitCount,
															   const VkSubmitInfo* submissions,
															   VkFence fence) {
	++queueSubmitCalls;
	if (nextQueueSubmit != VK_SUCCESS)
		return std::exchange(nextQueueSubmit, VK_SUCCESS);
	return __real_vkQueueSubmit(queue, submitCount, submissions, fence);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL __real_vkResetFences(VkDevice device, uint32_t fenceCount,
															   const VkFence* fences);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkResetFences(VkDevice device, uint32_t fenceCount,
															   const VkFence* fences) {
	if (nextFenceReset != VK_SUCCESS) {
		if (resetsBeforeFailure == 0)
			return std::exchange(nextFenceReset, VK_SUCCESS);
		--resetsBeforeFailure;
	}
	return __real_vkResetFences(device, fenceCount, fences);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL __real_vkCreateShaderModule(
	VkDevice device, const VkShaderModuleCreateInfo* createInfo,
	const VkAllocationCallbacks* allocationCallbacks, VkShaderModule* module);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkCreateShaderModule(
	VkDevice device, const VkShaderModuleCreateInfo* createInfo,
	const VkAllocationCallbacks* allocationCallbacks, VkShaderModule* module) {
	++shaderCreateAttempts;
	if (nextShaderCreate != VK_SUCCESS) {
		if (shaderCreatesBeforeFailure == 0) {
			if (module)
				*module = VK_NULL_HANDLE;
			return std::exchange(nextShaderCreate, VK_SUCCESS);
		}
		--shaderCreatesBeforeFailure;
	}
	const VkResult result =
		__real_vkCreateShaderModule(device, createInfo, allocationCallbacks, module);
	if (result == VK_SUCCESS && module && *module != VK_NULL_HANDLE)
		++shaderModulesCreated;
	return result;
}
extern "C" VKAPI_ATTR void VKAPI_CALL __real_vkDestroyShaderModule(
	VkDevice device, VkShaderModule module, const VkAllocationCallbacks* allocationCallbacks);
extern "C" VKAPI_ATTR void VKAPI_CALL __wrap_vkDestroyShaderModule(
	VkDevice device, VkShaderModule module, const VkAllocationCallbacks* allocationCallbacks) {
	if (module != VK_NULL_HANDLE)
		++shaderModulesDestroyed;
	__real_vkDestroyShaderModule(device, module, allocationCallbacks);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL __real_vkEndCommandBuffer(VkCommandBuffer command);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkEndCommandBuffer(VkCommandBuffer command) {
	if (nextCommandEnd != VK_SUCCESS)
		return std::exchange(nextCommandEnd, VK_SUCCESS);
	return __real_vkEndCommandBuffer(command);
}

int main() {
	try {
		auto initialized = application();
		if (!initialized) {
			switch (initialized.error().code) {
			case FlowUi::ErrorCode::PlatformInitializationFailed:
			case FlowUi::ErrorCode::VulkanDeviceUnavailable:
			case FlowUi::ErrorCode::VulkanVersionUnsupported:
			case FlowUi::ErrorCode::VulkanExtensionMissing:
			case FlowUi::ErrorCode::VulkanFeatureMissing:
			case FlowUi::ErrorCode::WindowPresentationUnsupported:
				return 77;
			default:
				return 1;
			}
		}
		{
			auto app = std::move(*initialized);
			const auto probe = app.createWindowLikeMain();
			if (!probe && probe.error().code == FlowUi::ErrorCode::WindowPresentationUnsupported)
				return 77;
			FLOWUI_CHECK(probe);
			FLOWUI_CHECK(app.destroyWindow(*probe));
			verifyManagedPreparationAndClosingRetry(app);
			verifyCallbackErrorDoesNotEstablishDeviceLoss(app);
			verifyRecordingFailureRetriesItsWindow(app);
			verifyOutOfDatePresentRetiresItsQueuedWork(app);
			verifyNativeDeviceLossStopsSharedScope(app);
		}
		{
			auto app = FlowUi::test::requireValue(application());
			verifyFailedSubmitNeverWaitsAnUnsubmittedFence(app);
		}
		{
			auto app = FlowUi::test::requireValue(application(1));
			verifyBeginFrameFenceLossStopsSharedScope(app);
		}
		{
			auto app = FlowUi::test::requireValue(application());
			verifyAcquireFenceResetLossStopsSharedScope(app);
		}
		{
			auto app = FlowUi::test::requireValue(application());
			verifySubmitFenceResetLossRejectsWithoutQueueWork(app);
		}
		{
			auto app = FlowUi::test::requireValue(application());
			verifyFrameInitializationLossStopsExistingWindows(app);
		}
#if FLOWUI_VIEWPORT_INTEROP
		verifyNativeRecordingRejectionRetries(FlowUi::VulkanViewportMode::InPass);
		verifyNativeRecordingRejectionRetries(FlowUi::VulkanViewportMode::SeparatePass);
#endif
		verifyShaderFactoryRollback(VK_ERROR_OUT_OF_HOST_MEMORY,
									FlowUi::ErrorCode::AllocationFailed);
		verifyShaderFactoryRollback(VK_ERROR_DEVICE_LOST, FlowUi::ErrorCode::VulkanDeviceLost);
		return 0;
	} catch (const std::exception& error) {
		std::fprintf(stderr, "%s\n", error.what());
		return 2;
	}
}
