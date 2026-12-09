#include "../TestHarness.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.hpp"

#include "FlowUi/Private/Core/application/AppConstructionBridge.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/Vma.hpp"
#include "FlowUi/Public/Core/application/App.hpp"
#include "FlowUi/Public/Core/errorManagement/Exception.hpp"
#include "FlowUi/Public/Core/managers/UiManager.hpp"
#if FLOWUI_TEST_WRAP_UNREGISTER
#include "FlowUi/Private/Core/managers/viewports/ViewportManagerAccess.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/ViewportStorageController.hpp"
#include "UnregisterArgumentProbe.hpp"
#endif
#if FLOWUI_VIEWPORT_INTEROP
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#endif

#include <vulkan/vulkan.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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
uint64_t queuePresentCalls = 0;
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
GLFWwindow* latestCreatedHost = nullptr;
bool latestValidationEnabled = false;
bool latestSynchronizationValidationEnabled = false;
VulkanContext* latestCreatedContext = nullptr;
WsiRetirementMode latestPresentRetirementMode = WsiRetirementMode::LegacyDeviceIdle;
VkResult nextInstanceCreate = VK_SUCCESS;
VkResult nextDeviceCreate = VK_SUCCESS;
VkResult nextAllocatorCreate = VK_SUCCESS;
std::array<uint64_t, 5> rootCreations{};
std::array<uint64_t, 5> rootDestructions{};
std::array<uint8_t, 32> rootDestructionOrder{};
size_t rootDestructionCount = 0;
bool terminalIdleFaultArmed = false;
bool terminalIdleFatalCase = false;
bool terminalIdleFatalObserved = false;
bool terminalIdleOwnersRetained = false;
uint64_t terminalIdleFaultCalls = 0;
VkInstance latestNativeInstance = VK_NULL_HANDLE;
VkDevice latestNativeDevice = VK_NULL_HANDLE;
VmaAllocator latestNativeAllocator = nullptr;
std::atomic_uint64_t observedValidationErrors{0};
std::atomic_uint64_t observedValidationWarnings{0};
enum class StartupChildFault : uint8_t { None, SharedView, SwapchainViews, FramePools };
StartupChildFault startupChildFault = StartupChildFault::None;
bool startupSwapchainCreated = false;
uint32_t startupSuccessfulChildren = 0;
std::array<uint64_t, 3> nativeChildrenCreated{};
std::array<uint64_t, 3> nativeChildrenDestroyed{};
bool armRetirementFailureAfterSwapchainCreation = false;
bool failNextPresentationRetirement = false;
uint32_t presentationRetirementFailures = 0;

/** Observe real provider reports without progressing fences or relying on App's cached counters. */
struct NativeFrameReceiptProbe {
	FlowUi::detail::storage::SubmissionToken receipt{};
	FlowUi::detail::storage::SubmissionToken lostReceipt{};
	FlowUi::WindowId window = FlowUi::InvalidWindowId;
	uint32_t accepted = 0;
	uint32_t completed = 0;
	uint32_t lost = 0;
	static bool observe(void* context,
						const FlowUi::detail::renderer::RuntimeEvent& event) noexcept {
		namespace renderer = FlowUi::detail::renderer;
		auto& probe = *static_cast<NativeFrameReceiptProbe*>(context);
		if (event.kind != renderer::RuntimeEventKind::Work || event.work.window != probe.window ||
			event.work.scope != FlowUi::detail::storage::FrameScope::WindowFrame)
			return true;
		if (event.work.outcome == renderer::WorkReportOutcome::Accepted) {
			probe.receipt = event.work.receipt;
			++probe.accepted;
		} else if (event.work.outcome == renderer::WorkReportOutcome::Completed) {
			++probe.completed;
		} else if (event.work.outcome == renderer::WorkReportOutcome::Lost) {
			probe.lostReceipt = event.work.receipt;
			++probe.lost;
		}
		return true;
	}
};

/** The native debug callback supplies this process-owned context and its trusted selected owner. */
[[nodiscard]] FlowUi::detail::renderer::VulkanRendererService& nativeProvider() {
	FLOWUI_CHECK(latestCreatedContext && latestCreatedContext->nativeLossOwner);
	return *static_cast<FlowUi::detail::renderer::VulkanRendererService*>(
		latestCreatedContext->nativeLossOwner);
}

void observeRelevantNativeDiagnostics(void*, const FlowUi::ErrorEventView& event) noexcept {
	if (event.kind != FlowUi::ErrorEventKind::BackendDiagnostic ||
		event.error.site != FlowUi::ErrorSite::VulkanDebugDiagnostic)
		return;
	const bool error =
		(event.error.nativeCode & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0u;
	const bool warning =
		(event.error.nativeCode & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) != 0u;
	if (error)
		observedValidationErrors.fetch_add(1u, std::memory_order_relaxed);
	if (warning)
		observedValidationWarnings.fetch_add(1u, std::memory_order_relaxed);
	if (!error && !warning)
		return;
	std::fprintf(stdout, "H03_VALIDATION_%s ", error ? "ERROR" : "WARNING");
	if (!event.nativeMessage.empty())
		std::fwrite(event.nativeMessage.data(), 1u, event.nativeMessage.size(), stdout);
	std::fputc('\n', stdout);
	std::fflush(stdout);
}

void observeRootDestruction(uint8_t kind) noexcept {
	++rootDestructions[kind];
	if (rootDestructionCount < rootDestructionOrder.size())
		rootDestructionOrder[rootDestructionCount++] = kind;
}
void terminalIdleFatalObserver(void*, const FlowUi::ErrorEventView& event) noexcept {
	if (event.kind != FlowUi::ErrorEventKind::Fatal)
		return;
	terminalIdleFatalObserved = true;
	// unique_ptr move assignment clears the App facade before deleting its prior runtime.
	// Observe the still-owned native host directly while that runtime destructor executes.
	terminalIdleOwnersRetained = latestNativeDevice && latestNativeAllocator &&
								 latestNativeInstance && latestCreatedHost &&
								 rootCreations[3] > rootDestructions[3] &&
								 rootDestructionCount == 0u && terminalIdleFaultCalls != 0u;
	std::fprintf(stdout, "H03_NATIVE_FATAL:terminal-idle:%u retained=%u\n",
				 static_cast<unsigned>(event.error.code), terminalIdleOwnersRetained ? 1u : 0u);
	std::fflush(stdout);
}
[[noreturn]] void terminalIdleTermination() noexcept {
	std::puts("H03_NATIVE_TERMINATE:terminal-idle");
	std::fflush(stdout);
	std::_Exit(terminalIdleFatalObserved && terminalIdleOwnersRetained ? 86 : 87);
}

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
	config.renderer.enableValidation =
		std::getenv("FLOWUI_REQUIRE_SYNCHRONIZATION_VALIDATION") != nullptr;
	config.renderer.framesInFlight = framesInFlight;
	config.errors.observer.mode = FlowUi::ErrorReportingMode::SinkOnly;
	config.errors.observer.sink.callback = &observeRelevantNativeDiagnostics;
	if (terminalIdleFatalCase) {
		config.errors.observer.mode = FlowUi::ErrorReportingMode::SinkOnly;
		config.errors.observer.sink.callback = &terminalIdleFatalObserver;
	}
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
#if FLOWUI_TEST_WRAP_UNREGISTER
	auto& manager = test::requireValue(app.viewPorts()).get();
	auto* registry = detail::renderer::ViewportManagerAccess::registry(manager);
	FLOWUI_CHECK(registry && registry->storage);
	test::unregisterArgumentProbe::ScopedProbe argumentProbe{*registry->storage, second};
#endif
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
	// Reuse the two-slot window's first frame after later submissions, observing
	// completion beyond the closing target's accepted serial without changing it.
	for (uint32_t frame = 0; frame < 2u; ++frame)
		FLOWUI_CHECK(app.runFrame(first, [](UiManager&, WindowId) {}));
	FLOWUI_CHECK(app.destroyWindow(second));
	FLOWUI_CHECK(!app.hasWindow(second));
#if FLOWUI_TEST_WRAP_UNREGISTER
	const auto& observed = argumentProbe.observe();
	FLOWUI_CHECK(!observed.overflow && observed.successfulCommitCount >= 1u &&
				 observed.callCount == 1u);
	FLOWUI_CHECK(observed.calls[0].returned &&
				 observed.calls[0].argument == observed.acceptedSerial &&
				 observed.calls[0].expectedAcceptedSerial == observed.acceptedSerial &&
				 observed.calls[0].completedWatermark > observed.acceptedSerial);
	std::puts("H03PASS S06.native-unregister-argument-preserves-actual-target-last-use");
#endif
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
	FLOWUI_CHECK(FlowUi::vulkan::createLegacyNativeViewport(manager, ResourceKey{"recovery.native"}, configuration,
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

void verifyRawNativeReceiptsAcrossFailureAndDetach() {
	using namespace FlowUi;
	struct AppObjects {
		VulkanContext* context = nullptr;
		VkDevice device = VK_NULL_HANDLE;
		VkEvent completionMarker = VK_NULL_HANDLE;
		uint32_t cleanups = 0;
	};
	AppObjects objects{};
	auto app = test::requireValue(application(1));
	const auto window = test::requireValue(app.createWindowLikeMain());
	auto& manager = test::requireValue(app.viewPorts(window)).get();
	const auto roots = test::requireValue(vulkan::getNativeResources(manager));
	objects.device = roots.get().device;
	objects.context = latestCreatedContext;
	FLOWUI_CHECK(objects.context && objects.context->device == objects.device);
	FLOWUI_CHECK(vulkan::registerNativeCleanup(app, {&objects, +[](void* user) noexcept -> Status {
		auto& live = *static_cast<AppObjects*>(user);
		if (live.context->device != live.device || !live.context->allocator)
			return unexpectedError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppDestroyWindow));
		++live.cleanups;
		if (live.completionMarker)
			vkDestroyEvent(live.device, std::exchange(live.completionMarker, VK_NULL_HANDLE), nullptr);
		return {};
	}}));
	const VkEventCreateInfo markerRequest{.sType = VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
	FLOWUI_CHECK(vkCreateEvent(objects.device, &markerRequest, nullptr, &objects.completionMarker) ==
				 VK_SUCCESS);

	constexpr ResourceKey key{"recovery.native.raw"};
	const NativeViewportUiSettings settings{
		.pixelExtent = {96, 64}, .sizingPolicy = ViewportSizingPolicy::FixedPixels};
	const vulkan::VulkanNativeViewportSettings native{
		.mode = VulkanViewportMode::SeparatePass, .outputContents = vulkan::OutputContents::Discard,
		.initialAccess = vulkan::OutputAccess::TransferDestination,
		.outputUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
					   VK_IMAGE_USAGE_TRANSFER_DST_BIT};
	std::array<vulkan::NativeUseReceipt, 2> uses{};
	size_t callbacks = 0;
	FLOWUI_CHECK(vulkan::createNativeViewport(manager, key, settings, native,
		[&](const vulkan::RawViewportContext& recording) noexcept -> Result<vulkan::OutputBoundary> {
			if (callbacks >= uses.size() || recording.initialLayout != VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
				return unexpectedError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportRecord));
			const auto retained = vulkan::retainNativeUse(app, recording.useReceipt);
			if (!retained)
				return unexpectedError(retained.error());
			uses[callbacks++] = recording.useReceipt;
			vkCmdSetEvent(recording.commandBuffer, objects.completionMarker, VK_PIPELINE_STAGE_TRANSFER_BIT);
			const VkClearColorValue color{{0.25f, 0.5f, 0.75f, 1.0f}};
			const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
			vkCmdClearColorImage(recording.commandBuffer, recording.outputImage, recording.initialLayout,
								 &color, 1, &range);
			if (callbacks == 1)
				return unexpectedError(makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
			return vulkan::OutputBoundary{.finalLayout = recording.initialLayout,
				.finalStages = VK_PIPELINE_STAGE_TRANSFER_BIT, .finalAccess = VK_ACCESS_TRANSFER_WRITE_BIT};
		}));
	auto draw = [&]() {
		return app.runFrame(window, [&](UiManager& ui, WindowId) {
			Clay_ElementDeclaration image{};
			image.layout.sizing = {CLAY_SIZING_FIXED(96), CLAY_SIZING_FIXED(64)};
			image.image.imageData = ui.imageData(test::requireValue(manager.getTexture(key)));
			CLAY(CLAY_ID("recovery.native.raw.output"), image) {}
		});
	};
	const auto submissionsBeforeFailure = queueSubmitCalls;
	const auto failed = draw();
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::ViewportRecordingFailed);
	FLOWUI_CHECK(queueSubmitCalls == submissionsBeforeFailure && callbacks == 1);
	FLOWUI_CHECK(test::requireValue(vulkan::pollNativeUse(app, uses.front())).state ==
				 vulkan::NativeUseState::Discarded);
	FLOWUI_CHECK(vkGetEventStatus(objects.device, objects.completionMarker) == VK_EVENT_RESET);
	for (uint32_t attempt = 0; callbacks < uses.size() && attempt != 8; ++attempt) {
		FLOWUI_CHECK(app.pollEvents());
		FLOWUI_CHECK(draw());
	}
	FLOWUI_CHECK(callbacks == 2 && uses[0] != uses[1]);
	auto retired = test::requireValue(vulkan::detachNativeViewport(manager, key));
	FLOWUI_CHECK(app.destroyWindow(window));
	FLOWUI_CHECK(test::requireValue(vulkan::pollNativeRetirement(app, retired)));
	FLOWUI_CHECK(test::requireValue(vulkan::pollNativeUse(app, uses.back())).state ==
				 vulkan::NativeUseState::Completed);
	FLOWUI_CHECK(vkGetEventStatus(objects.device, objects.completionMarker) == VK_EVENT_SET);
	FLOWUI_CHECK(vulkan::releaseNativeUse(app, uses.front()));
	auto moved = std::move(app);
	FLOWUI_CHECK(!vulkan::pollNativeUse(app, uses.back()));
	FLOWUI_CHECK(test::requireValue(vulkan::pollNativeUse(moved, uses.back())).retired());
	FLOWUI_CHECK(vulkan::releaseNativeUse(moved, uses.back()));
	FLOWUI_CHECK(vulkan::shutdownApplication(moved));
	FLOWUI_CHECK(objects.cleanups == 1 && !objects.completionMarker);
	std::puts("D02PASS B05/B07 raw viewport cancellation, exact detach proof and public cleanup");
}

void verifyRawNativeUncertainSubmitMaintainsReceipt(bool offscreen) {
	using namespace FlowUi;
	struct AppObjects {
		App* app = nullptr;
		VkDevice device = VK_NULL_HANDLE;
		VkEvent completionMarker = VK_NULL_HANDLE;
		vulkan::NativeUseReceipt use{};
		uint32_t cleanups = 0;
		bool authorizedAtCleanup = false;
	};
	AppObjects objects{};
	auto app = test::requireValue(application(1));
	auto& manager = test::requireValue(app.viewPorts()).get();
	objects.app = &app;
	objects.device = test::requireValue(vulkan::getNativeResources(manager)).get().device;
	FLOWUI_CHECK(vulkan::registerNativeCleanup(app, {&objects, +[](void* user) noexcept -> Status {
		auto& live = *static_cast<AppObjects*>(user);
		if (live.use) {
			const auto use = vulkan::pollNativeUse(*live.app, live.use);
			live.authorizedAtCleanup = use && use->state == vulkan::NativeUseState::TerminalCleanupAuthorized;
		}
		++live.cleanups;
		if (live.completionMarker)
			vkDestroyEvent(live.device, std::exchange(live.completionMarker, VK_NULL_HANDLE), nullptr);
		return {};
	}}));
	const VkEventCreateInfo markerRequest{.sType = VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
	FLOWUI_CHECK(vkCreateEvent(objects.device, &markerRequest, nullptr, &objects.completionMarker) ==
				 VK_SUCCESS);
	constexpr ResourceKey key{"recovery.native.uncertain"};
	const NativeViewportUiSettings settings{
		.pixelExtent = {64, 48}, .sizingPolicy = ViewportSizingPolicy::FixedPixels};
	const vulkan::VulkanNativeViewportSettings native{
		.mode = VulkanViewportMode::SeparatePass, .outputContents = vulkan::OutputContents::Discard,
		.initialAccess = vulkan::OutputAccess::TransferDestination,
		.outputUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
					   VK_IMAGE_USAGE_TRANSFER_DST_BIT};
	FLOWUI_CHECK(vulkan::createNativeViewport(manager, key, settings, native,
		[&](const vulkan::RawViewportContext& recording) noexcept -> Result<vulkan::OutputBoundary> {
			const auto retained = vulkan::retainNativeUse(app, recording.useReceipt);
			if (!retained)
				return unexpectedError(retained.error());
			objects.use = recording.useReceipt;
			vkCmdSetEvent(recording.commandBuffer, objects.completionMarker, VK_PIPELINE_STAGE_TRANSFER_BIT);
			const VkClearColorValue color{{0.25f, 0.5f, 0.75f, 1.0f}};
			const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
			vkCmdClearColorImage(recording.commandBuffer, recording.outputImage, recording.initialLayout,
								 &color, 1, &range);
			return vulkan::OutputBoundary{.finalLayout = recording.initialLayout,
				.finalStages = VK_PIPELINE_STAGE_TRANSFER_BIT, .finalAccess = VK_ACCESS_TRANSFER_WRITE_BIT};
		}));
	if (offscreen) {
		const auto viewport = test::requireValue(manager.getViewPort(key));
		FLOWUI_CHECK(viewport && manager.requestProduction(viewport->imageSource()));
	}
	const auto submitsBefore = queueSubmitCalls;
	nextQueueSubmit = VK_ERROR_DEVICE_LOST;
	const auto submitted = offscreen ? app.pollEvents() : app.runFrame([&](UiManager& ui, WindowId) {
		Clay_ElementDeclaration image{};
		image.layout.sizing = {CLAY_SIZING_FIXED(64), CLAY_SIZING_FIXED(48)};
		image.image.imageData = ui.imageData(test::requireValue(manager.getTexture(key)));
		CLAY(CLAY_ID("recovery.native.uncertain.output"), image) {}
	});
	FLOWUI_CHECK(!submitted && submitted.error().code == ErrorCode::VulkanDeviceLost);
	FLOWUI_CHECK(nextQueueSubmit == VK_SUCCESS && queueSubmitCalls == submitsBefore + 1);
	const auto pending = test::requireValue(vulkan::pollNativeUse(app, objects.use));
	FLOWUI_CHECK(pending.state == vulkan::NativeUseState::Uncertain && pending.offscreen == offscreen);
	FLOWUI_CHECK(!pending.retired() && objects.completionMarker && objects.cleanups == 0);
	FLOWUI_CHECK(!vulkan::getNativeResources(manager));
	FLOWUI_CHECK(vulkan::shutdownApplication(app));
	FLOWUI_CHECK(!objects.completionMarker && objects.cleanups == 1 && objects.authorizedAtCleanup);
	const auto authorized = test::requireValue(vulkan::pollNativeUse(app, objects.use));
	FLOWUI_CHECK(authorized.state == vulkan::NativeUseState::TerminalCleanupAuthorized);
	FLOWUI_CHECK(vulkan::releaseNativeUse(app, objects.use));
	std::printf("D02PASS B06 %s uncertain raw submission through certified disposal\n",
				offscreen ? "offscreen" : "visible");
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

void verifyTerminalMultiwindowResizeRetirement() {
	using namespace FlowUi;
	namespace renderer = FlowUi::detail::renderer;
	FLOWUI_CHECK(nextFenceWait == VK_SUCCESS && nextQueueSubmit == VK_SUCCESS &&
				 nextEnqueuedPresentResult == VK_SUCCESS);
	const auto presentsBeforeInitialization = queuePresentCalls;
	auto app = test::requireValue(application());
	VulkanContext* context = latestCreatedContext;
	FLOWUI_CHECK(context && queuePresentCalls == presentsBeforeInitialization);
	const auto negotiatedRetirementMode = context->wsiRetirementMode;
	// This case requires compatibility retirement after the replacement is owned.
	// PresentWait retires before replacement creation. Select the existing fallback
	// before any presentation; the initial target has no queued WSI obligations yet.
	context->wsiRetirementMode = WsiRetirementMode::LegacyDeviceIdle;
	std::printf("H04_COMPATIBILITY_FIXTURE negotiated=%u selected=%u initial_presentations=%llu\n",
				static_cast<unsigned>(negotiatedRetirementMode),
				static_cast<unsigned>(context->wsiRetirementMode),
				static_cast<unsigned long long>(queuePresentCalls - presentsBeforeInitialization));
	std::fflush(stdout);
	if (std::getenv("FLOWUI_REQUIRE_SYNCHRONIZATION_VALIDATION"))
		FLOWUI_CHECK(latestValidationEnabled && latestSynchronizationValidationEnabled && context &&
					 context->validationEnabled && context->synchronizationValidationEnabled &&
					 context->debugMessenger != VK_NULL_HANDLE);
	const auto second = test::requireValue(app.createWindow("H03 resizable host", 280, 180));
	GLFWwindow* resizedHost = latestCreatedHost;
	FLOWUI_CHECK(resizedHost != nullptr);
	const auto third = test::requireValue(app.createWindow("H03 third host", 300, 200));
	FLOWUI_CHECK(app.runFrame([](UiManager&, WindowId) {}));
	FLOWUI_CHECK(app.runFrame(second, [](UiManager&, WindowId) {}));
	FLOWUI_CHECK(app.runFrame(third, [](UiManager&, WindowId) {}));
	// This real host resize changes the target extent; no native result is injected.
	glfwSetWindowSize(resizedHost, 360, 260);
	auto resized = test::requireValue(app.windowSize(second));
	const auto initialResizeObservation = resized;
	const auto resizeDeadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
	uint32_t resizeEventPolls = 0;
	// The window manager applies this request through native events. Keep the exact
	// extent assertion, but wait for the real host to acknowledge its requested size.
	while ((resized.first != 360 || resized.second != 260) &&
		   std::chrono::steady_clock::now() < resizeDeadline) {
		glfwWaitEventsTimeout(0.01);
		FLOWUI_CHECK(app.pollEvents());
		++resizeEventPolls;
		resized = test::requireValue(app.windowSize(second));
	}
	std::printf("H04_RESIZE initial_width=%d initial_height=%d settled_width=%d "
				"settled_height=%d event_polls=%u\n",
				initialResizeObservation.first, initialResizeObservation.second, resized.first,
				resized.second, resizeEventPolls);
	std::fflush(stdout);
	FLOWUI_CHECK(resized.first == 360 && resized.second == 260);
	FLOWUI_CHECK(app.pollEvents());
	const auto submitsBeforeResizedFrame = queueSubmitCalls;
	FLOWUI_CHECK(app.runFrame(second, [](UiManager&, WindowId) {}));
	uint32_t resizedFrameAttempts = 1;
	const auto resizedFrameDeadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
	// An out-of-date acquisition can recreate the target and return successful
	// Status without submitting. Establish real work before arming retirement failure.
	while (queueSubmitCalls == submitsBeforeResizedFrame &&
		   std::chrono::steady_clock::now() < resizedFrameDeadline) {
		FLOWUI_CHECK(app.pollEvents());
		FLOWUI_CHECK(app.runFrame(second, [](UiManager&, WindowId) {}));
		++resizedFrameAttempts;
	}
	std::printf("H04_RESIZE_FRAME attempts=%u submitted=%llu\n", resizedFrameAttempts,
				static_cast<unsigned long long>(queueSubmitCalls - submitsBeforeResizedFrame));
	std::fflush(stdout);
	FLOWUI_CHECK(queueSubmitCalls > submitsBeforeResizedFrame);
	FLOWUI_CHECK(app.runFrame(third, [](UiManager&, WindowId) {}));
	const auto rootsBeforeRetirementFailure = rootDestructions;
	const auto liveSwapchainsBefore = nativeChildrenCreated[0] - nativeChildrenDestroyed[0];
	const auto failuresBefore = presentationRetirementFailures;
	// An actually enqueued, then reported out-of-date presentation requires the
	// compatibility boundary. Fail it only after the replacement is already owned.
	nextEnqueuedPresentResult = VK_ERROR_OUT_OF_DATE_KHR;
	armRetirementFailureAfterSwapchainCreation = true;
	const auto interruptedReconfiguration = app.runFrame(second, [](UiManager&, WindowId) {});
	FLOWUI_CHECK(!interruptedReconfiguration &&
				 interruptedReconfiguration.error().code == ErrorCode::VulkanNativeCallFailed &&
				 interruptedReconfiguration.error().site == ErrorSite::VulkanSwapchainPresent);
	FLOWUI_CHECK(!armRetirementFailureAfterSwapchainCreation && !failNextPresentationRetirement &&
				 presentationRetirementFailures == failuresBefore + 1u);
	FLOWUI_CHECK(rootDestructions == rootsBeforeRetirementFailure &&
				 nativeChildrenCreated[0] - nativeChildrenDestroyed[0] ==
					 liveSwapchainsBefore + 1u);
	// Another window can still accept real work while both generations of the
	// interrupted window remain owned; no global poll collects the retired one.
	FLOWUI_CHECK(app.runFrame(third, [](UiManager&, WindowId) {}));
	const auto atTerminalEntry =
		test::requireValue(detail::AppConstructionBridge::terminalReleaseSnapshot(app));
	FLOWUI_CHECK(atTerminalEntry.ownedWindows == 3u && atTerminalEntry.pendingGenerations == 4u &&
				 !atTerminalEntry.authoritativeNativeLoss);
	NativeFrameReceiptProbe acceptedAtClose{.window = third};
	renderer::RuntimeEventSink receiptSink{&acceptedAtClose, &NativeFrameReceiptProbe::observe};
	FLOWUI_CHECK(nativeProvider().collectWorkReports({UINT32_MAX}, receiptSink));
	FLOWUI_CHECK(acceptedAtClose.receipt && acceptedAtClose.accepted > acceptedAtClose.completed);
	const auto destroyedSwapchainsBeforePreparation = nativeChildrenDestroyed[0];
	auto permit = test::requireValue(detail::AppConstructionBridge::prepareCleanup(app));
	const auto snapshot =
		test::requireValue(detail::AppConstructionBridge::terminalReleaseSnapshot(app));
	FLOWUI_CHECK(snapshot.phase == renderer::TerminalReleasePhase::Prepared);
	FLOWUI_CHECK(snapshot.disposition == renderer::TerminalDisposition::Drained &&
				 !snapshot.authoritativeNativeLoss);
	FLOWUI_CHECK(snapshot.ownedWindows == 3u && snapshot.readyWindows == 3u);
	FLOWUI_CHECK(snapshot.pendingPreparations == 0u && snapshot.pendingOutputs == 0u &&
				 snapshot.pendingAcquisitions == 0u && snapshot.pendingGenerations == 0u &&
				 snapshot.pendingCpuPublishers == 0u);
	FLOWUI_CHECK(snapshot.assurance == renderer::RetirementAssurance::Compatibility);
	FLOWUI_CHECK(nativeChildrenDestroyed[0] == destroyedSwapchainsBeforePreparation);
	const char* assurance =
		snapshot.assurance == renderer::RetirementAssurance::Exact ? "Exact" : "Compatibility";
	const char* mechanism =
		latestPresentRetirementMode == WsiRetirementMode::PresentFence
			? "PresentFence"
			: (latestPresentRetirementMode == WsiRetirementMode::PresentWait ? "PresentWait"
																			 : "LegacyDeviceIdle");
	std::printf("H03_WSI windows=%u resized_width=%d resized_height=%d assurance=%s "
				"mechanism=%s validation=%u synchronization=%u native_loss=%u attempt=%llu "
				"retired_at_entry=1\n",
				snapshot.ownedWindows, resized.first, resized.second, assurance, mechanism,
				latestValidationEnabled ? 1u : 0u, latestSynchronizationValidationEnabled ? 1u : 0u,
				snapshot.authoritativeNativeLoss ? 1u : 0u,
				static_cast<unsigned long long>(snapshot.binding.attemptIdentity));
	FLOWUI_CHECK(detail::AppConstructionBridge::disposeCleanup(app, std::move(permit)));
	const auto finished =
		test::requireValue(detail::AppConstructionBridge::terminalReleaseSnapshot(app));
	FLOWUI_CHECK(finished.phase == renderer::TerminalReleasePhase::Destroyed &&
				 finished.stage == renderer::TerminalReleaseStage::Complete);
	FLOWUI_CHECK(finished.ownedWindows == 0u && finished.readyWindows == 0u &&
				 finished.pendingTransfers == 0u && finished.pendingReadbacks == 0u);
	FLOWUI_CHECK(!context || context->validationErrorCount.load(std::memory_order_relaxed) == 0u);
	latestCreatedHost = nullptr;
	latestCreatedContext = nullptr;
	std::puts("H03PASS N02.live-current-and-retired-generations-at-terminal-entry");
	std::puts("[PASS] H03 N02 real multiwindow resize and accepted-frame terminal retirement");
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
	FLOWUI_CHECK(app.runFrame([](UiManager&, WindowId) {}));
	NativeFrameReceiptProbe accepted{.window = app.mainWindowId()};
	detail::renderer::RuntimeEventSink sink{&accepted, &NativeFrameReceiptProbe::observe};
	FLOWUI_CHECK(nativeProvider().collectWorkReports({UINT32_MAX}, sink));
	FLOWUI_CHECK(accepted.accepted == 1u && accepted.completed == 0u && accepted.receipt);
	FLOWUI_CHECK(latestNativeDevice && vkDeviceWaitIdle(latestNativeDevice) == VK_SUCCESS);
	// Retire healthy physical work before synthetic loss, without publishing any
	// provider completion. Its accepted receipt must remain logically unresolved.
	FLOWUI_CHECK(nativeProvider().collectWorkReports({UINT32_MAX}, sink));
	FLOWUI_CHECK(accepted.completed == 0u);
	const auto rootsBefore = rootDestructions;
	nextCommandPoolCreate = VK_ERROR_DEVICE_LOST;
	const auto failed = app.createWindowLikeMain();
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::VulkanDeviceLost);
	FLOWUI_CHECK(nextCommandPoolCreate == VK_SUCCESS);
	FLOWUI_CHECK(test::requireValue(app.shouldClose()) && app.hasWindow(app.mainWindowId()));
	FLOWUI_CHECK(!app.beginFrame());
	FLOWUI_CHECK(nativeProvider().collectWorkReports({UINT32_MAX}, sink));
	FLOWUI_CHECK(accepted.accepted == 1u && accepted.completed == 0u && accepted.lost == 1u &&
				 accepted.lostReceipt == accepted.receipt);
	for (const size_t family : {size_t{0}, size_t{1}, size_t{4}})
		FLOWUI_CHECK(rootDestructions[family] == rootsBefore[family]);
	std::puts("H03PASS I07.native-first-frame-retained-through-second-window-factory-failure");
}

void verifyFailedSubmitNeverWaitsAnUnsubmittedFence(FlowUi::App& app) {
	using namespace FlowUi;
	const auto second = test::requireValue(app.createWindowLikeMain());
	FLOWUI_CHECK(app.beginFrame(second));
	FLOWUI_CHECK(app.endFrame(second));
	nextQueueSubmit = VK_ERROR_OUT_OF_HOST_MEMORY;
	// Retain the completed-acquire obligation when its abandoned CPU value first
	// attempts native cancellation after the rejected queue submission.
	nextFenceWait = VK_TIMEOUT;
	const auto failed = app.drawFrame(second);
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::AllocationFailed);
	FLOWUI_CHECK(nextQueueSubmit == VK_SUCCESS && nextFenceWait == VK_SUCCESS);
	FLOWUI_CHECK(test::requireValue(app.shouldClose()));
	FLOWUI_CHECK(test::requireValue(app.shouldClose(second)));
	const auto rootsBefore = rootDestructions;
	const auto graphicsWaitsBefore = deviceIdleWaits;
	nextFenceWait = VK_TIMEOUT;
	const auto interrupted = detail::AppConstructionBridge::prepareCleanup(app);
	const auto blocked =
		test::requireValue(detail::AppConstructionBridge::terminalReleaseSnapshot(app));
	std::printf(
		"H03_W08_ATTEMPT success=%u code=%u site=%u stage=%u acquisitions=%u next_wait=%d\n",
		interrupted ? 1u : 0u, interrupted ? 0u : static_cast<unsigned>(interrupted.error().code),
		interrupted ? 0u : static_cast<unsigned>(interrupted.error().site),
		static_cast<unsigned>(blocked.stage), blocked.pendingAcquisitions,
		static_cast<int>(nextFenceWait));
	FLOWUI_CHECK(!interrupted && interrupted.error().code == ErrorCode::VulkanNativeCallFailed &&
				 interrupted.error().site == ErrorSite::AppAcquireFrame);
	FLOWUI_CHECK(nextFenceWait == VK_SUCCESS && deviceIdleWaits == graphicsWaitsBefore + 1u);
	FLOWUI_CHECK(blocked.ownedWindows == 2u && blocked.pendingAcquisitions == 1u &&
				 blocked.failingWindow == second && !blocked.authoritativeNativeLoss);
	FLOWUI_CHECK(app.hasWindow(second) && rootDestructions == rootsBefore);
	auto permit = test::requireValue(detail::AppConstructionBridge::prepareCleanup(app));
	FLOWUI_CHECK(deviceIdleWaits == graphicsWaitsBefore + 1u);
	FLOWUI_CHECK(detail::AppConstructionBridge::disposeCleanup(app, std::move(permit)));
	std::puts("H03PASS W08.native-acquire-retirement-failure-retains-host-and-retries");
	// Successful domain retirement permits disposal of uncertain work without a
	// fabricated accepted outcome or a wait on the reset, unsubmitted submission fence.
}

void verifyRootFactoryRollback(uint8_t factory) {
	using namespace FlowUi;
	const auto createdBefore = rootCreations;
	const auto destroyedBefore = rootDestructions;
	rootDestructionCount = 0;
	if (factory == 0u)
		nextInstanceCreate = VK_ERROR_OUT_OF_HOST_MEMORY;
	else if (factory == 1u)
		nextDeviceCreate = VK_ERROR_OUT_OF_HOST_MEMORY;
	else
		nextAllocatorCreate = VK_ERROR_OUT_OF_HOST_MEMORY;
	const auto failed = application();
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::AllocationFailed);
	const std::array expectedSites{ErrorSite::VulkanInstanceCreate,
								   ErrorSite::VulkanLogicalDeviceCreate,
								   ErrorSite::VulkanAllocatorCreate};
	FLOWUI_CHECK(failed.error().site == expectedSites[factory]);
	FLOWUI_CHECK(nextInstanceCreate == VK_SUCCESS && nextDeviceCreate == VK_SUCCESS &&
				 nextAllocatorCreate == VK_SUCCESS);
	FLOWUI_CHECK(rootCreations[0] - createdBefore[0] == (factory == 0u ? 0u : 1u));
	FLOWUI_CHECK(rootDestructions[0] - destroyedBefore[0] == (factory == 0u ? 0u : 1u));
	FLOWUI_CHECK(rootCreations[1] - createdBefore[1] == (factory == 2u ? 1u : 0u));
	FLOWUI_CHECK(rootDestructions[1] - destroyedBefore[1] == (factory == 2u ? 1u : 0u));
	FLOWUI_CHECK(rootCreations[4] == createdBefore[4] && rootDestructions[4] == destroyedBefore[4]);
	FLOWUI_CHECK(rootCreations[3] == createdBefore[3] + 1u &&
				 rootDestructions[3] == destroyedBefore[3] + 1u);
	FLOWUI_CHECK(rootDestructionCount == (factory == 0u ? 1u : factory == 1u ? 3u : 4u));
	if (factory == 0u)
		FLOWUI_CHECK(rootDestructionOrder[0] == 3u);
	else if (factory == 1u)
		FLOWUI_CHECK(rootDestructionOrder[0] == 2u && rootDestructionOrder[1] == 0u &&
					 rootDestructionOrder[2] == 3u);
	else
		FLOWUI_CHECK(rootDestructionOrder[0] == 2u && rootDestructionOrder[1] == 1u &&
					 rootDestructionOrder[2] == 0u && rootDestructionOrder[3] == 3u);
	const std::array names{"instance", "device", "allocator"};
	std::printf("H03PASS I02.native-%s-factory-rollback\n", names[factory]);
	const auto retry = application();
	FLOWUI_CHECK(retry);
}

void verifySharedResourcesBeforeAcceptedUploadFailure() {
	using namespace FlowUi;
	const auto submittedBefore = queueSubmitCalls;
	const auto rootsCreatedBefore = rootCreations;
	const auto rootsDestroyedBefore = rootDestructions;
	startupSwapchainCreated = false;
	startupChildFault = StartupChildFault::SharedView;
	const auto failed = application();
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::AllocationFailed &&
				 failed.error().site == ErrorSite::ResourceCreateImageView);
	FLOWUI_CHECK(startupChildFault == StartupChildFault::None && !startupSwapchainCreated &&
				 queueSubmitCalls == submittedBefore);
	for (const size_t family : {size_t{0}, size_t{1}, size_t{3}, size_t{4}})
		FLOWUI_CHECK(rootCreations[family] - rootsCreatedBefore[family] == 1u &&
					 rootDestructions[family] - rootsDestroyedBefore[family] == 1u);
	FLOWUI_CHECK(!latestNativeDevice && !latestNativeAllocator && !latestNativeInstance &&
				 !latestCreatedHost);
	std::puts("H03PASS I04.native-unsubmitted-shared-resource-rollback");
	const auto retry = application();
	FLOWUI_CHECK(retry);
}

void verifyAcceptedInitializationUploadFailure() {
	using namespace FlowUi;
	const auto submittedBefore = queueSubmitCalls;
	const auto waitsBefore = deviceIdleWaits;
	const auto rootsCreatedBefore = rootCreations;
	const auto rootsDestroyedBefore = rootDestructions;
	startupSwapchainCreated = false;
	nextFenceWait = VK_ERROR_OUT_OF_HOST_MEMORY;
	const auto failed = application();
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::AllocationFailed &&
				 failed.error().site == ErrorSite::ResourceFlushUploads);
	FLOWUI_CHECK(nextFenceWait == VK_SUCCESS && !startupSwapchainCreated &&
				 queueSubmitCalls > submittedBefore && deviceIdleWaits > waitsBefore);
	for (const size_t family : {size_t{0}, size_t{1}, size_t{3}, size_t{4}})
		FLOWUI_CHECK(rootCreations[family] - rootsCreatedBefore[family] == 1u &&
					 rootDestructions[family] - rootsDestroyedBefore[family] == 1u);
	FLOWUI_CHECK(!latestNativeDevice && !latestNativeAllocator && !latestNativeInstance &&
				 !latestCreatedHost);
	std::puts("H03PASS I04.native-accepted-initial-upload-retired-during-rollback");
	const auto retry = application();
	FLOWUI_CHECK(retry);
}

void verifyFirstWindowOwningFactoryRollback(StartupChildFault fault) {
	using namespace FlowUi;
	const auto createdBefore = nativeChildrenCreated;
	const auto destroyedBefore = nativeChildrenDestroyed;
	startupSwapchainCreated = false;
	startupSuccessfulChildren = 1u;
	startupChildFault = fault;
	const auto failed = application();
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::AllocationFailed);
	FLOWUI_CHECK(failed.error().site == (fault == StartupChildFault::SwapchainViews
											 ? ErrorSite::VulkanSwapchainCreate
											 : ErrorSite::VulkanFramesInitialize));
	FLOWUI_CHECK(startupChildFault == StartupChildFault::None && startupSuccessfulChildren == 0u);
	FLOWUI_CHECK(nativeChildrenCreated[0] - createdBefore[0] == 1u);
	FLOWUI_CHECK(nativeChildrenCreated[1] > createdBefore[1]);
	for (size_t family = 0; family < nativeChildrenCreated.size(); ++family)
		FLOWUI_CHECK(nativeChildrenCreated[family] - createdBefore[family] ==
					 nativeChildrenDestroyed[family] - destroyedBefore[family]);
	FLOWUI_CHECK(!latestNativeDevice && !latestNativeAllocator && !latestNativeInstance &&
				 !latestCreatedHost);
	std::printf("H03PASS I05.native-first-window-%s-partial-factory-rollback\n",
				fault == StartupChildFault::SwapchainViews ? "swapchain" : "frames");
	const auto retry = application();
	FLOWUI_CHECK(retry);
}

[[noreturn]] void verifyActualTerminalIdleFatal() {
	std::set_terminate(&terminalIdleTermination);
	// Select the fatal observer before construction, but arm native failure only after
	// healthy initialization and independent real retirement of all initialization work.
	terminalIdleFatalCase = true;
	auto app = FlowUi::test::requireValue(application());
	FLOWUI_CHECK(latestNativeDevice);
	if (std::getenv("FLOWUI_REQUIRE_SYNCHRONIZATION_VALIDATION"))
		FLOWUI_CHECK(latestValidationEnabled && latestSynchronizationValidationEnabled &&
					 latestCreatedContext && latestCreatedContext->debugMessenger);
	FLOWUI_CHECK(vkDeviceWaitIdle(latestNativeDevice) == VK_SUCCESS);
	rootDestructionCount = 0;
	std::puts("H03_NATIVE_FAULT_ARMED");
	std::fflush(stdout);
	terminalIdleFaultArmed = true;
	app = FlowUi::App{};
	std::puts("H03_NATIVE_UNEXPECTED_RETURN");
	std::fflush(stdout);
	std::_Exit(88);
}
} // namespace

extern "C" VKAPI_ATTR VkResult VKAPI_CALL __real_vkDeviceWaitIdle(VkDevice device);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__real_vkCreateInstance(const VkInstanceCreateInfo* configuration,
						const VkAllocationCallbacks* allocations, VkInstance* instance);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__wrap_vkCreateInstance(const VkInstanceCreateInfo* configuration,
						const VkAllocationCallbacks* allocations, VkInstance* instance) {
	if (nextInstanceCreate != VK_SUCCESS)
		return std::exchange(nextInstanceCreate, VK_SUCCESS);
	const auto result = __real_vkCreateInstance(configuration, allocations, instance);
	if (result == VK_SUCCESS) {
		++rootCreations[0];
		latestNativeInstance = *instance;
		latestValidationEnabled = false;
		latestSynchronizationValidationEnabled = false;
		latestCreatedContext = nullptr;
		for (uint32_t layer = 0; layer < configuration->enabledLayerCount; ++layer)
			latestValidationEnabled =
				latestValidationEnabled || std::strcmp(configuration->ppEnabledLayerNames[layer],
													   "VK_LAYER_KHRONOS_validation") == 0;
		for (auto* extension = static_cast<const VkBaseInStructure*>(configuration->pNext);
			 extension; extension = extension->pNext) {
			if (extension->sType == VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT) {
				const auto* debug =
					reinterpret_cast<const VkDebugUtilsMessengerCreateInfoEXT*>(extension);
				latestCreatedContext = static_cast<VulkanContext*>(debug->pUserData);
			}
			if (extension->sType != VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT)
				continue;
			const auto* features = reinterpret_cast<const VkValidationFeaturesEXT*>(extension);
			for (uint32_t feature = 0; feature < features->enabledValidationFeatureCount; ++feature)
				latestSynchronizationValidationEnabled =
					latestSynchronizationValidationEnabled ||
					features->pEnabledValidationFeatures[feature] ==
						VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
		}
	}
	return result;
}
extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__real_vkCreateSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR* configuration,
							const VkAllocationCallbacks* allocations, VkSwapchainKHR* swapchain);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__wrap_vkCreateSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR* configuration,
							const VkAllocationCallbacks* allocations, VkSwapchainKHR* swapchain) {
	const auto result = __real_vkCreateSwapchainKHR(device, configuration, allocations, swapchain);
	if (result == VK_SUCCESS) {
		++nativeChildrenCreated[0];
		startupSwapchainCreated = true;
		if (armRetirementFailureAfterSwapchainCreation) {
			armRetirementFailureAfterSwapchainCreation = false;
			failNextPresentationRetirement = true;
		}
	}
	return result;
}
extern "C" VKAPI_ATTR void VKAPI_CALL __real_vkDestroySwapchainKHR(
	VkDevice device, VkSwapchainKHR swapchain, const VkAllocationCallbacks* allocations);
extern "C" VKAPI_ATTR void VKAPI_CALL __wrap_vkDestroySwapchainKHR(
	VkDevice device, VkSwapchainKHR swapchain, const VkAllocationCallbacks* allocations) {
	if (swapchain)
		++nativeChildrenDestroyed[0];
	__real_vkDestroySwapchainKHR(device, swapchain, allocations);
}
extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__real_vkCreateImageView(VkDevice device, const VkImageViewCreateInfo* configuration,
						 const VkAllocationCallbacks* allocations, VkImageView* view);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__wrap_vkCreateImageView(VkDevice device, const VkImageViewCreateInfo* configuration,
						 const VkAllocationCallbacks* allocations, VkImageView* view) {
	if (startupChildFault == StartupChildFault::SharedView && !startupSwapchainCreated) {
		startupChildFault = StartupChildFault::None;
		return VK_ERROR_OUT_OF_HOST_MEMORY;
	}
	if (startupChildFault == StartupChildFault::SwapchainViews && startupSwapchainCreated) {
		if (startupSuccessfulChildren == 0u) {
			startupChildFault = StartupChildFault::None;
			return VK_ERROR_OUT_OF_HOST_MEMORY;
		}
		--startupSuccessfulChildren;
	}
	const auto result = __real_vkCreateImageView(device, configuration, allocations, view);
	if (result == VK_SUCCESS)
		++nativeChildrenCreated[1];
	return result;
}
extern "C" VKAPI_ATTR void VKAPI_CALL __real_vkDestroyImageView(
	VkDevice device, VkImageView view, const VkAllocationCallbacks* allocations);
extern "C" VKAPI_ATTR void VKAPI_CALL __wrap_vkDestroyImageView(
	VkDevice device, VkImageView view, const VkAllocationCallbacks* allocations) {
	if (view)
		++nativeChildrenDestroyed[1];
	__real_vkDestroyImageView(device, view, allocations);
}
extern "C" VKAPI_ATTR void VKAPI_CALL
__real_vkDestroyInstance(VkInstance instance, const VkAllocationCallbacks* allocations);
extern "C" VKAPI_ATTR void VKAPI_CALL
__wrap_vkDestroyInstance(VkInstance instance, const VkAllocationCallbacks* allocations) {
	if (instance)
		observeRootDestruction(0u);
	if (instance == latestNativeInstance)
		latestNativeInstance = VK_NULL_HANDLE;
	__real_vkDestroyInstance(instance, allocations);
}
extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__real_vkCreateDevice(VkPhysicalDevice physicalDevice, const VkDeviceCreateInfo* configuration,
					  const VkAllocationCallbacks* allocations, VkDevice* device);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__wrap_vkCreateDevice(VkPhysicalDevice physicalDevice, const VkDeviceCreateInfo* configuration,
					  const VkAllocationCallbacks* allocations, VkDevice* device) {
	if (nextDeviceCreate != VK_SUCCESS)
		return std::exchange(nextDeviceCreate, VK_SUCCESS);
	const auto result = __real_vkCreateDevice(physicalDevice, configuration, allocations, device);
	if (result == VK_SUCCESS) {
		++rootCreations[1];
		latestNativeDevice = *device;
	}
	return result;
}
extern "C" VKAPI_ATTR void VKAPI_CALL
__real_vkDestroyDevice(VkDevice device, const VkAllocationCallbacks* allocations);
extern "C" VKAPI_ATTR void VKAPI_CALL
__wrap_vkDestroyDevice(VkDevice device, const VkAllocationCallbacks* allocations) {
	if (device)
		observeRootDestruction(1u);
	if (device == latestNativeDevice)
		latestNativeDevice = VK_NULL_HANDLE;
	__real_vkDestroyDevice(device, allocations);
}
extern "C" VKAPI_ATTR void VKAPI_CALL __real_vkDestroySurfaceKHR(
	VkInstance instance, VkSurfaceKHR surface, const VkAllocationCallbacks* allocations);
extern "C" VKAPI_ATTR void VKAPI_CALL __wrap_vkDestroySurfaceKHR(
	VkInstance instance, VkSurfaceKHR surface, const VkAllocationCallbacks* allocations) {
	if (surface)
		observeRootDestruction(2u);
	__real_vkDestroySurfaceKHR(instance, surface, allocations);
}
extern "C" VkResult __real_vmaCreateAllocator(const VmaAllocatorCreateInfo* configuration,
											  VmaAllocator* allocator);
extern "C" VkResult __wrap_vmaCreateAllocator(const VmaAllocatorCreateInfo* configuration,
											  VmaAllocator* allocator) {
	if (nextAllocatorCreate != VK_SUCCESS)
		return std::exchange(nextAllocatorCreate, VK_SUCCESS);
	const auto result = __real_vmaCreateAllocator(configuration, allocator);
	if (result == VK_SUCCESS) {
		++rootCreations[4];
		latestNativeAllocator = *allocator;
	}
	return result;
}
extern "C" void __real_vmaDestroyAllocator(VmaAllocator allocator);
extern "C" void __wrap_vmaDestroyAllocator(VmaAllocator allocator) {
	if (allocator)
		observeRootDestruction(4u);
	if (allocator == latestNativeAllocator)
		latestNativeAllocator = nullptr;
	__real_vmaDestroyAllocator(allocator);
}
extern "C" GLFWwindow* __real_glfwCreateWindow(int width, int height, const char* title,
											   GLFWmonitor* monitor, GLFWwindow* share);
extern "C" GLFWwindow* __wrap_glfwCreateWindow(int width, int height, const char* title,
											   GLFWmonitor* monitor, GLFWwindow* share) {
	latestCreatedHost = __real_glfwCreateWindow(width, height, title, monitor, share);
	if (latestCreatedHost)
		++rootCreations[3];
	return latestCreatedHost;
}
extern "C" void __real_glfwDestroyWindow(GLFWwindow* window);
extern "C" void __wrap_glfwDestroyWindow(GLFWwindow* window) {
	if (window)
		observeRootDestruction(3u);
	if (window == latestCreatedHost)
		latestCreatedHost = nullptr;
	__real_glfwDestroyWindow(window);
}
extern "C" VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkDeviceWaitIdle(VkDevice device) {
	++deviceIdleWaits;
	if (terminalIdleFaultArmed) {
		++terminalIdleFaultCalls;
		std::puts("H03_NATIVE_TERMINAL_IDLE_REQUEST");
		std::fflush(stdout);
		return VK_ERROR_OUT_OF_HOST_MEMORY;
	}
	if (failNextPresentationRetirement) {
		failNextPresentationRetirement = false;
		++presentationRetirementFailures;
		return VK_TIMEOUT;
	}
	return __real_vkDeviceWaitIdle(device);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__real_vkQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* presentInfo);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__wrap_vkQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* presentInfo) {
	++queuePresentCalls;
	latestPresentRetirementMode = WsiRetirementMode::LegacyDeviceIdle;
	for (auto* extension = static_cast<const VkBaseInStructure*>(presentInfo->pNext); extension;
		 extension = extension->pNext) {
		if (extension->sType == VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT)
			latestPresentRetirementMode = WsiRetirementMode::PresentFence;
		else if (extension->sType == VK_STRUCTURE_TYPE_PRESENT_ID_KHR)
			latestPresentRetirementMode = WsiRetirementMode::PresentWait;
	}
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
	if (startupChildFault == StartupChildFault::FramePools && startupSwapchainCreated) {
		if (startupSuccessfulChildren == 0u) {
			startupChildFault = StartupChildFault::None;
			return VK_ERROR_OUT_OF_HOST_MEMORY;
		}
		--startupSuccessfulChildren;
	}
	if (nextCommandPoolCreate != VK_SUCCESS) {
		*commandPool = VK_NULL_HANDLE;
		return std::exchange(nextCommandPoolCreate, VK_SUCCESS);
	}
	const auto result = __real_vkCreateCommandPool(device, createInfo, allocator, commandPool);
	if (result == VK_SUCCESS)
		++nativeChildrenCreated[2];
	return result;
}
extern "C" VKAPI_ATTR void VKAPI_CALL __real_vkDestroyCommandPool(
	VkDevice device, VkCommandPool commandPool, const VkAllocationCallbacks* allocations);
extern "C" VKAPI_ATTR void VKAPI_CALL __wrap_vkDestroyCommandPool(
	VkDevice device, VkCommandPool commandPool, const VkAllocationCallbacks* allocations) {
	if (commandPool)
		++nativeChildrenDestroyed[2];
	__real_vkDestroyCommandPool(device, commandPool, allocations);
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

int main(int argumentCount, char** arguments) {
	try {
		if (argumentCount == 3 && std::strcmp(arguments[1], "--fatal-case") == 0) {
			if (std::strcmp(arguments[2], "terminal-idle") != 0)
				return 2;
			verifyActualTerminalIdleFatal();
		}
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
		verifyTerminalMultiwindowResizeRetirement();
		verifyRootFactoryRollback(0u);
		verifyRootFactoryRollback(1u);
		verifyRootFactoryRollback(2u);
		verifySharedResourcesBeforeAcceptedUploadFailure();
		verifyAcceptedInitializationUploadFailure();
		verifyFirstWindowOwningFactoryRollback(StartupChildFault::SwapchainViews);
		verifyFirstWindowOwningFactoryRollback(StartupChildFault::FramePools);
#if FLOWUI_VIEWPORT_INTEROP
		verifyNativeRecordingRejectionRetries(FlowUi::VulkanViewportMode::InPass);
		verifyNativeRecordingRejectionRetries(FlowUi::VulkanViewportMode::SeparatePass);
			verifyRawNativeReceiptsAcrossFailureAndDetach();
			verifyRawNativeUncertainSubmitMaintainsReceipt(false);
			verifyRawNativeUncertainSubmitMaintainsReceipt(true);
#endif
		verifyShaderFactoryRollback(VK_ERROR_OUT_OF_HOST_MEMORY,
									FlowUi::ErrorCode::AllocationFailed);
		verifyShaderFactoryRollback(VK_ERROR_DEVICE_LOST, FlowUi::ErrorCode::VulkanDeviceLost);
		std::printf("H03_VALIDATION_SUMMARY errors=%llu warnings=%llu\n",
					static_cast<unsigned long long>(
						observedValidationErrors.load(std::memory_order_relaxed)),
					static_cast<unsigned long long>(
						observedValidationWarnings.load(std::memory_order_relaxed)));
		FLOWUI_CHECK(observedValidationErrors.load(std::memory_order_relaxed) == 0u);
		return 0;
	} catch (const std::exception& error) {
		std::fprintf(stderr, "%s\n", error.what());
		return 2;
	}
}
