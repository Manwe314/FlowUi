#define GLFW_INCLUDE_NONE
#include "FlowUi/Private/Core/application/RuntimeTestAccess.hpp"
#include "FlowUi/Public/Core/application/Flow.hpp"
#include "FlowUi/Public/Providers/renderer/vulkan/Configuration.hpp"
#include "FlowUi/Public/Providers/renderer/vulkan/NativeUse.hpp"
#include "PublicFixture.hpp"

#include <GLFW/glfw3.h>
#include <thread>

namespace {
using namespace FlowUi;
using namespace FlowUi::test::runtime;
using RuntimeAccess = detail::RuntimeTestAccess;

[[nodiscard]] int checkNativeEnvironment() {
	AppConfig config;
	config.window.width = 160;
	config.window.height = 120;
	config.renderer.enableValidation = false;
	const auto status =
		completed(run(config, buildFixture, [](AppService& app) { return app.requestStop(); }));
	if (status)
		return EXIT_SUCCESS;
	const auto message = status.error().message();
	std::fprintf(stderr, "Native runtime prerequisites: %.*s\n", static_cast<int>(message.size()),
				 message.data());
	switch (status.error().code) {
	case ErrorCode::PlatformInitializationFailed:
	case ErrorCode::WindowCreationFailed:
	case ErrorCode::VulkanDeviceUnavailable:
	case ErrorCode::VulkanVersionUnsupported:
	case ErrorCode::VulkanExtensionMissing:
	case ErrorCode::VulkanFeatureMissing:
	case ErrorCode::WindowPresentationUnsupported:
		return 77;
	default:
		return EXIT_FAILURE;
	}
}

struct NativeEvidence {
	detail::renderer::VulkanRendererService* renderer = nullptr;
	std::thread::id thread = std::this_thread::get_id();
	unsigned cleanupCalls = 0;
};

[[nodiscard]] Status observeNativeCleanup(void* context) noexcept {
	auto& evidence = *static_cast<NativeEvidence*>(context);
	FLOWUI_RUNTIME_CHECK(std::this_thread::get_id() == evidence.thread);
	++evidence.cleanupCalls;
	const auto& roots = evidence.renderer->deviceContext();
	FLOWUI_RUNTIME_CHECK(roots.instance && roots.device && roots.graphicsQ);
	const auto retirement = evidence.renderer->terminalReleaseSnapshot();
	FLOWUI_RUNTIME_CHECK(retirement.stage >= detail::renderer::TerminalReleaseStage::Authorization);
	FLOWUI_RUNTIME_CHECK(retirement.pendingOutputs == 0 && retirement.pendingTransfers == 0);
	return {};
}

constexpr unsigned expectedCleanupCalls = FLOWUI_VIEWPORT_INTEROP ? 1u : 0u;

void checkCleanupRegistration(AppService& app, NativeEvidence& evidence) {
	const auto registration = vulkan::registerNativeCleanup(app, {&evidence, observeNativeCleanup});
	if constexpr (FLOWUI_VIEWPORT_INTEROP)
		FLOWUI_RUNTIME_CHECK(registration);
	else
		FLOWUI_RUNTIME_CHECK(!registration &&
							 registration.error().code == ErrorCode::FramePhaseViolation);
}

#if FLOWUI_RUNTIME_NATIVE_FAULTS
struct NativeFaults {
	unsigned createFailures = 0;
	unsigned submitFailures = 0;
	unsigned presentFailures = 0;
	unsigned idleFailures = 0;
	unsigned submitAccepted = 0;
	unsigned presentAttempts = 0;
	unsigned idleSuccessesAfterFailure = 0;
	bool failCreate = false;
	bool failSubmit = false;
	bool failPresent = false;
	bool failIdle = false;
	bool countFrames = false;
} faults;
#endif

#if !FLOWUI_RUNTIME_NATIVE_FAULTS
void verifyManagedWindows() {
	AppConfig config;
	config.renderer.enableValidation = false;
	config.window.width = 320;
	config.window.height = 240;
	vulkan::Options options;
	options.enableValidation = false;
	options.enableDebugUtils = false;
	options.requiredDeviceExtensions.emplace_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
	auto invalidOptions = options;
	invalidOptions.requiredDeviceExtensions.emplace_back();
	unsigned rejectedSetupCalls = 0;
	const auto rejectedOptions = vulkan::run(config, invalidOptions, buildFixture,
											 [&](AppService&) { ++rejectedSetupCalls; });
	FLOWUI_RUNTIME_CHECK(rejectedSetupCalls == 0 &&
						 rejected(rejectedOptions).code == ErrorCode::RendererConfigurationInvalid);

#if FLOW_UI_DEV_MODE
	std::string startupName("A\0B", 3);
	config.ui.defaultFontFamilyKey = ResourceKey::fromName(startupName);
#endif
	NativeEvidence evidence;
	WindowId mainWindow = InvalidWindowId;
	WindowId secondaryWindow = InvalidWindowId;
	unsigned setupCalls = 0, mainPresented = 0, secondaryPresented = 0;
	bool secondaryResized = false;
	const auto result = vulkan::run(config, options, buildFixture, [&](AppService& app) -> Status {
		FLOWUI_RUNTIME_CHECK(++setupCalls == 1 && evidence.thread == std::this_thread::get_id());
#if FLOW_UI_DEV_MODE
		const auto& retained =
			RuntimeAccess::launch(RuntimeAccess::runtime(app)).config.ui.defaultFontFamilyKey;
		FLOWUI_RUNTIME_CHECK(retained.debugName.data() != startupName.data());
		startupName.front() = 'X';
		FLOWUI_RUNTIME_CHECK(retained.value == config.ui.defaultFontFamilyKey.value &&
							 retained.debugName == std::string_view("A\0B", 3));
#endif
		mainWindow = app.mainWindowId();
		FLOWUI_RUNTIME_CHECK(app.hasWindow(mainWindow));
		evidence.renderer = &RuntimeAccess::renderer(RuntimeAccess::runtime(app));
		const auto& configured = evidence.renderer->deviceContext().options;
		FLOWUI_RUNTIME_CHECK(configured.requiredDeviceExtensions ==
							 options.requiredDeviceExtensions);
		FLOWUI_RUNTIME_CHECK(!configured.enableValidation && !configured.enableDebugUtils);
		checkCleanupRegistration(app, evidence);
		const auto requested =
			app.requestWindow(WindowConfigOverrides{.title = "Runtime secondary"}, buildFixture);
		FLOWUI_RUNTIME_CHECK(requested && !app.hasWindow(*requested));
		secondaryWindow = *requested;
		return RuntimeAccess::setFrameObservers(
			app, {}, [&](AppService& ready, WindowId id) -> Status {
				const auto* record = RuntimeAccess::record(RuntimeAccess::runtime(ready), id);
				FLOWUI_RUNTIME_CHECK(record && record->lastSubmissionSerial != 0);
				if (id == mainWindow) {
					++mainPresented;
					if (secondaryResized && !ready.hasWindow(secondaryWindow))
						return ready.requestStop();
				} else if (id == secondaryWindow) {
					++secondaryPresented;
					const auto handle = RuntimeAccess::nativeWindow(ready, id);
					FLOWUI_RUNTIME_CHECK(handle && *handle);
					auto* host = static_cast<GLFWwindow*>(*handle);
					if (secondaryPresented == 1)
						glfwSetWindowSize(host, 288, 180);
					const auto size = ready.windowSize(id);
					FLOWUI_RUNTIME_CHECK(size);
					if (secondaryPresented >= 2 && size->first == 288 && size->second == 180) {
						secondaryResized = true;
						glfwSetWindowShouldClose(host, GLFW_TRUE);
					}
				}
				FLOWUI_RUNTIME_CHECK(mainPresented < 120);
				return {};
			});
	});
	const auto outcome = completed(result);
	if (!outcome) {
		const auto message = outcome.error().message();
		std::fprintf(stderr, "Managed native runtime: %.*s\n", static_cast<int>(message.size()),
					 message.data());
	}
	FLOWUI_RUNTIME_CHECK(outcome && secondaryResized && setupCalls == 1 &&
						 evidence.cleanupCalls == expectedCleanupCalls);
	FLOWUI_RUNTIME_CHECK(mainPresented >= 1 && secondaryPresented >= 2);
	std::printf("main presented %u, secondary presented %u, certified native cleanup %u\n",
				mainPresented, secondaryPresented, evidence.cleanupCalls);
}
#else
void verifyNativeFaults() {
	AppConfig config;
	config.renderer.enableValidation = false;
	config.window.width = 320;
	config.window.height = 240;

	faults.failCreate = true;
	unsigned prematureSetup = 0;
	const auto failedHost = run(config, buildFixture, [&](AppService&) { ++prematureSetup; });
	FLOWUI_RUNTIME_CHECK(!completed(failedHost) &&
						 completed(failedHost).error().code == ErrorCode::WindowCreationFailed &&
						 faults.createFailures == 1 && prematureSetup == 0);

	for (const bool rejectSubmission : {true, false}) {
		faults = {};
		NativeEvidence evidence;
		unsigned presented = 0;
		const auto status = run(config, buildFixture, [&](AppService& app) -> Status {
			evidence.renderer = &RuntimeAccess::renderer(RuntimeAccess::runtime(app));
			checkCleanupRegistration(app, evidence);
			return RuntimeAccess::setFrameObservers(
				app,
				[&](AppService&, WindowId) -> Status {
					faults.countFrames = true;
					faults.failSubmit = rejectSubmission;
					faults.failPresent = !rejectSubmission;
					faults.failIdle = !rejectSubmission;
					return {};
				},
				[&](AppService& ready, WindowId) {
					++presented;
					return ready.requestStop();
				});
		});
		FLOWUI_RUNTIME_CHECK(!completed(status) && evidence.cleanupCalls == expectedCleanupCalls &&
							 presented == 0);
		if (rejectSubmission) {
			FLOWUI_RUNTIME_CHECK(faults.submitFailures == 1 && faults.submitAccepted == 0);
			FLOWUI_RUNTIME_CHECK(faults.presentAttempts == 0);
		} else {
			FLOWUI_RUNTIME_CHECK(faults.submitAccepted == 1 && faults.presentAttempts == 1);
			FLOWUI_RUNTIME_CHECK(faults.presentFailures == 1 && faults.idleFailures == 1);
			FLOWUI_RUNTIME_CHECK(faults.idleSuccessesAfterFailure > 0);
		}
	}
	std::puts("native acquisition rejected, unsubmitted work rejected, accepted work retained "
			  "after presentation fault");
}
#endif
} // namespace

#if FLOWUI_RUNTIME_NATIVE_FAULTS
extern "C" GLFWwindow* __real_glfwCreateWindow(int, int, const char*, GLFWmonitor*, GLFWwindow*);
extern "C" GLFWwindow* __wrap_glfwCreateWindow(int width, int height, const char* title,
											   GLFWmonitor* monitor, GLFWwindow* share) {
	if (std::exchange(faults.failCreate, false)) {
		++faults.createFailures;
		return nullptr;
	}
	return __real_glfwCreateWindow(width, height, title, monitor, share);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL __real_vkQueueSubmit(VkQueue, uint32_t,
															   const VkSubmitInfo*, VkFence);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkQueueSubmit(VkQueue queue, uint32_t count,
															   const VkSubmitInfo* submit,
															   VkFence fence) {
	if (std::exchange(faults.failSubmit, false)) {
		++faults.submitFailures;
		return VK_ERROR_OUT_OF_HOST_MEMORY;
	}
	const auto status = __real_vkQueueSubmit(queue, count, submit, fence);
	if (faults.countFrames && status == VK_SUCCESS)
		++faults.submitAccepted;
	return status;
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL __real_vkQueuePresentKHR(VkQueue,
																   const VkPresentInfoKHR*);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL
__wrap_vkQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* present) {
	if (faults.countFrames)
		++faults.presentAttempts;
	if (std::exchange(faults.failPresent, false)) {
		++faults.presentFailures;
		return VK_ERROR_OUT_OF_HOST_MEMORY;
	}
	return __real_vkQueuePresentKHR(queue, present);
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL __real_vkDeviceWaitIdle(VkDevice);
extern "C" VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkDeviceWaitIdle(VkDevice device) {
	if (std::exchange(faults.failIdle, false)) {
		++faults.idleFailures;
		return VK_ERROR_OUT_OF_HOST_MEMORY;
	}
	const auto status = __real_vkDeviceWaitIdle(device);
	if (faults.idleFailures && status == VK_SUCCESS)
		++faults.idleSuccessesAfterFailure;
	return status;
}
#endif

int main() {
	if (const auto environment = checkNativeEnvironment(); environment != EXIT_SUCCESS)
		return environment;
#if FLOWUI_RUNTIME_NATIVE_FAULTS
	verifyNativeFaults();
#else
	verifyManagedWindows();
#endif
	return EXIT_SUCCESS;
}
