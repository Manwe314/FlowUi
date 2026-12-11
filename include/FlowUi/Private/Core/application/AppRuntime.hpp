#pragma once

#include "FlowUi/Private/Core/utility/EnumFlags.hpp"
#include "FlowUi/Private/Core/errorManagement/ApiBoundary.hpp"

#include "devSystems/devInterface/Memory/Workbench/DevMemoryHistoryViewport.hpp"
#include "devSystems/devInterface/Performance/Workbench/DevTimelineViewport.hpp"
#define FLOWUI_INTERNAL_VIEWPORT_MANAGER 1
#include "FlowUi/Private/Core/memory/capacity/InitialMemoryCapacity.hpp"
#include "FlowUi/Private/Core/memory/capacity/MemoryCapacityProfile.hpp"
#include "FlowUi/Private/Core/memory/capacity/MemoryDemandPeaks.hpp"
#include "FlowUi/Public/Core/application/AppService.hpp"
#include "FlowUi/Private/Contracts/application/RuntimeTurnTypes.hpp"
#include "FlowUi/Private/Core/application/OwnedLaunch.hpp"
#if FLOW_UI_DEV_MODE
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#endif
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/defaults/FlowUiTheme.hpp"
#include "FlowUi/Public/Core/graphics/TextureRef.hpp"
#include "FlowUi/Public/Core/configuration/AppConfig.hpp"
#include "FlowUi/Public/Core/errorManagement/Error.hpp"
#include "FlowUi/Public/Core/managers/ActionManager.hpp"
#include "FlowUi/Public/Core/managers/ElementManager.hpp"
#include "FlowUi/Public/Core/managers/FontManager.hpp"
#include "FlowUi/Public/Core/managers/ImageManager.hpp"
#include "FlowUi/Public/Core/managers/ThemeManager.hpp"
#include "devSystems/devTooling/bake/DevBakedChanges.hpp"
#if COMPILE_FSELI
#include "FSEL/StandardIcons.hpp"
#include "FSEL/Theme.hpp"
#endif
#if FLOWUI_INCLUDE_ICON_MANAGER
#include "FlowUi/Public/Core/managers/IconManager.hpp"
#endif
#include "FlowUi/Public/Core/managers/UiManager.hpp"
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp"
#if FLOW_UI_AGENTIC_WORKFLOW
#include "devSystems/devAgenticWorkflow/AgenticBuildInfo.hpp"
#include "devSystems/devAgenticWorkflow/AgenticService.hpp"
#include "devSystems/devAgenticWorkflow/frameCapture/AgenticFrameCaptureTypes.hpp"
#endif
#if FLOW_UI_DEV_MODE
#include "devSystems/devInterface/Permanents/Backend/DevInterface.hpp"
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#include "devSystems/devMonitoringAndReporting/errors/DevError.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemoryProbe.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevErrorReporting.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevMemoryReporting.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevPerformanceCapture.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevTimingReporting.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevGpuTiming.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTiming.hpp"
#include "devSystems/devTooling/DevTooling.hpp"
#endif
#include "FlowUi/Private/Core/input/InputService.hpp"
#include "FlowUi/Private/Core/providerSelection/platform/PlatformProviderService.hpp"
#include "FlowUi/Private/Core/windows/WindowPlatformServices.hpp"
#include "FlowUi/Private/Core/providerSelection/renderer/RendererInitializationConfig.hpp"
#include "FlowUi/Private/Core/providerSelection/renderer/RendererPlatformBridgeSelection.hpp"
#include "FlowUi/Private/Core/providerSelection/renderer/RendererServiceSelection.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererWorkReports.hpp"
#include "FlowUi/Private/Contracts/renderer/RetainedRenderPacket.hpp"
#include "FlowUi/Private/Core/renderPreparation/UiRenderCompiler.hpp"
#include "FlowUi/Private/Core/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Private/Core/managers/storage/StorageBinding.hpp"
#include "FlowUi/Private/Core/text/TextLayoutService.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace FlowUi::detail::app_runtime {

class AppErrorObserver {
public:
	explicit AppErrorObserver(FlowUi::ErrorObserverConfig config
#if FLOW_UI_DEV_MODE
							  ,
							  FlowUi::devSystems::DevErrorMonitoring* devErrors
#endif
							  ) noexcept;

	~AppErrorObserver();

	AppErrorObserver(const AppErrorObserver&) = delete;
	AppErrorObserver& operator=(const AppErrorObserver&) = delete;

	void report(const FlowUi::ErrorEventView& event) const noexcept;

#if FLOW_UI_DEV_MODE
	void observeForDev(const FlowUi::ErrorEventView& event,
					   const FlowUi::devSystems::DevErrorSourceDescriptor& source,
					   uint64_t occurrence = 0u) const noexcept;
#endif

	static const AppErrorObserver* active() noexcept;

private:
	FlowUi::ErrorObserverConfig config_{};
#if FLOW_UI_DEV_MODE
	FlowUi::devSystems::DevErrorMonitoring* devErrors_ = nullptr;
#endif
	static std::atomic<const AppErrorObserver*> active_;
};

} // namespace FlowUi::detail::app_runtime

namespace FlowUi {

namespace storage = detail::storage;

inline constexpr uint32_t kUiTextureDescriptorCapacity = 256u;

struct AppWindowConfig {
	WindowConfig native{};
	RendererConfig renderer{};
	UiConfig ui{};
	uint32_t uiTextureDescriptorCapacity = kUiTextureDescriptorCapacity;
};

/* Compose native-window overrides without changing the owning application defaults. */
WindowConfig mergeWindowConfig(const WindowConfig& base, const WindowConfigOverrides& overrides);

#if FLOW_UI_DEV_MODE
struct DevUiReplayRequest {
	std::vector<uint32_t> commandIds{};
	Clay_BoundingBox sourceRootBounds{};
	uint64_t key = 0u;
	uint32_t rootCommandId = 0u;
};

struct DevReplayStorageContext;

struct DevUiReplayPacket {
	std::vector<Clay_RenderCommand> commands{};
	std::vector<std::string> textByCommand{};
	std::vector<TextureRef> textureByCommand{};
	std::shared_ptr<const detail::render::RetainedRenderPacket> publication{};
	Clay_RenderCommandArray commandArray{};
	Clay_BoundingBox sourceRootBounds{};
	uint64_t requestKey = 0u;
	uint64_t captureSerial = 0u;

	void clearCommands() noexcept {
		commands.clear();
		textByCommand.clear();
		textureByCommand.clear();
		publication.reset();
		commandArray = {};
	}

	void rebindPayloads() noexcept {
		for (size_t commandIndex = 0u; commandIndex < commands.size(); ++commandIndex) {
			Clay_RenderCommand& command = commands[commandIndex];
			command.userData = nullptr;
			if (command.commandType == CLAY_RENDER_COMMAND_TYPE_TEXT) {
				const std::string& text = textByCommand[commandIndex];
				command.renderData.text.stringContents = Clay_StringSlice{
					.length = static_cast<int32_t>(text.size()),
					.chars = text.data(),
					.baseChars = text.data(),
				};
			} else if (command.commandType == CLAY_RENDER_COMMAND_TYPE_IMAGE) {
				command.renderData.image.imageData = &textureByCommand[commandIndex];
			}
		}
		commandArray = Clay_RenderCommandArray{
			.capacity = static_cast<int32_t>(commands.size()),
			.length = static_cast<int32_t>(commands.size()),
			.internalArray = commands.data(),
		};
	}
};
#endif

/** Stable native, renderer, and UI record for one managed window. */
struct AppWindow {
	detail::WindowBuild build;
#if FLOW_UI_AGENTIC_WORKFLOW
	devSystems::agentic::AgenticFrameRecord agentic_frame{};
#endif
#if FLOW_UI_DEV_MODE
	bool dev_suspended = false;
#endif
#if FLOW_UI_DEV_MODE
	std::unique_ptr<devSystems::interface_elements::DevTimelineController> timeline_controller;
	std::unique_ptr<devSystems::interface_elements::DevMemoryHistoryController>
		memory_history_controller;
#endif

#if FLOW_UI_DEV_MODE
#endif

	enum class Phase : uint8_t { Initializing, Idle, Building, Prepared, Stopped, Closing };
	enum class CloseStage : uint8_t { Begin, GraphicsDrained, WindowResourcesReleased };

	detail::renderer::ActiveRendererService::WindowState graphics;
	detail::text::TextLayoutService uiTextLayoutService;
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
	/** Shared packet/index demand sampled once per window without duplicate arena ownership. */
	size_t packetResourceCount = 0u, packetResourceCapacity = 0u, packetResourceBuckets = 0u;
#endif
	detail::input::InputState inputState;
	detail::platform::ActivePlatformProviderService::WindowState platformState;
	detail::platform::WindowPlatformServices platformServices;

	FrameInput frameInput{};
#if FLOW_UI_DEV_MODE
	devSystems::tooling::DevInspectPointerState inspect_pointer{};
#endif

	UiManager ui;
	AppWindowConfig config{};
#if FLOW_UI_DEV_MODE
	DevUiReplayPacket devReplayPacket{};
	DevUiReplayPacket devReplayCandidate{};
	bool devReplayCandidatePending = false;
#endif
	detail::manager_storage::FontFrameView fontFrameView{};
	storage::FrameReadLease storageReadLease{};
#if FLOW_UI_DEV_MODE
	devSystems::tooling::DevOverlayCommandBuffer devOverlay{};
	DevUiReplayRequest devReplayRequest{};
#endif
	storage::FrameToken storageFrame{};
	ViewPortManager viewPorts;
	detail::renderer::ActiveRendererService::PreparedFrame preparedUi{};
#if FLOW_UI_DEV_MODE
	devSystems::ManualTimingZone frameTotalTiming{};
	devSystems::ManualTimingZone userBuildTiming{};
	devSystems::ManualTimingZone preparedGapTiming{};
#endif
	Clay_RenderCommandArray renderCommands{};
#if FLOW_UI_DEV_MODE
	devSystems::WindowFrameKey timingFrame{};
#endif
	AppWindow(WindowId windowId, AppWindowConfig windowConfig, const AppConfig& appConfig)
		: id(windowId), config(std::move(windowConfig)),
		  inputState(appConfig.errors.policy.inputTextQueueCapacity,
					 appConfig.errors.policy.inputQueueOverflow) {}
	AppWindow(const AppWindow&) = delete;
	AppWindow& operator=(const AppWindow&) = delete;
	AppWindow(AppWindow&&) = delete;
	AppWindow& operator=(AppWindow&&) = delete;

	WindowId id = InvalidWindowId;
	storage::ActiveStorageSystem* storageSystem = nullptr;
	detail::renderer::ActiveRendererService* rendererService = nullptr;

	uint64_t frameNumber = 0;
	uint64_t offscreenJobNumber = 0;
	storage::SubmissionSerial lastSubmissionSerial = 0;
#if FLOW_UI_DEV_MODE
	devSystems::AppTickId timingAppTick = 0u;
#endif

	std::chrono::steady_clock::time_point previousBeginFrameTimestamp{};
	PixelExtent observedFramebufferExtent{};
	detail::platform::PresentationTargetIdentity observedTarget{};
	std::chrono::steady_clock::time_point frameRetryAt{};
	uint64_t acceptedVisibleFrames = 0;
	uint64_t presentedVisibleFrames = 0;
	bool closeRequested = false;
	float uiToFramebufferScaleX = 1.0f;
	float uiToFramebufferScaleY = 1.0f;
	Phase phase = Phase::Initializing;
	CloseStage closeStage = CloseStage::Begin;
	enum class Flag : std::uint8_t {
		storage_registered = 1u << 0u,
		has_previous_begin_frame_timestamp = 1u << 1u,
		framebuffer_resized = 1u << 2u,
	};
	detail::EnumFlags<Flag> flags{};
};

namespace detail::app_runtime {

/** Convert recoverable service errors at the existing throwing App boundary. */
inline void requireSuccess(Status status) {
	if (!status)
		throw FlowUiException(status.error());
}

/** Move a service result through the existing throwing App boundary. */
template <typename Value>
[[nodiscard]] Value requireValue(Result<Value> result) {
	if (!result)
		throw FlowUiException(result.error());
	return std::move(*result);
}

template <typename Operation>
Status runLocalOperation(Operation&& operation, ErrorSite site = ErrorSite::AppConstruct) noexcept {
	try {
		std::forward<Operation>(operation)();
		return {};
	} catch (...) {
		return unexpectedError(detail::currentExceptionError(site));
	}
}

} // namespace detail::app_runtime

namespace detail {

/** Cold launch owner and serialized Core driver for one admitted native run. */
class AppRuntime final {
public:
	/** Retain launch data without constructing any provider state. */
	explicit AppRuntime(OwnedLaunch&& launch) noexcept;
	/** Release a cold owner or an owner with certified terminal retirement. */
	~AppRuntime() noexcept;

	AppRuntime(const AppRuntime&) = delete;
	AppRuntime& operator=(const AppRuntime&) = delete;
	AppRuntime(AppRuntime&&) = delete;
	AppRuntime& operator=(AppRuntime&&) = delete;

	/** Bind the calling thread before transferring the cold owner to the host. */
	[[nodiscard]] Status bindOwnerThread() noexcept;
	/** Run one serialized owner turn and at most one ordered visible sweep. */
	[[nodiscard]] RuntimeProgress advance(FrameOpportunity opportunity) noexcept;
	/** Latch stop and optionally preserve a failure attributed by the host. */
	[[nodiscard]] Status requestStop(FlowUiError cause = {}) noexcept;

private:
	friend class ::FlowUi::AppService;
	friend struct NativeAppAccess;
	friend struct DevAppAccess;
	friend struct RuntimeTestAccess;

	enum class Phase { Cold, Starting, Running, Stopping, Stopped };
	enum class StartupStage { Platform, Renderer, RendererPending, Managers, Setup };

	struct PendingWindowRequest {
		WindowConfig config;
		WindowBuild build;
		WindowId id;
		bool canceled = false;
	};

	/** Provider-bearing state engaged on the bound owner thread during startup. */
	struct RuntimeState {
#if FLOW_UI_DEV_MODE
	devSystems::DevMonitoringAndReporting devMonitoring;
	devSystems::DevTooling devTooling;
	std::shared_ptr<DevReplayStorageContext> replayStorageContext;
	devSystems::DevInterface devInterface{};
#if FLOW_UI_AGENTIC_WORKFLOW
	std::unique_ptr<devSystems::agentic::AgenticWorkflowService> agentic_service;
#endif
	devSystems::DevErrorThreadAttachment platformErrorAttachment;
#endif
	detail::app_runtime::AppErrorObserver errorObserver;
#if FLOW_UI_DEV_MODE
	devSystems::DevTimingThreadAttachment platformTimingAttachment;
	devSystems::AppTickId appTick = 0u;
#if FLOWUI_DEV_ERROR_LEVEL >= 2
	struct DeliveredRendererEvent {
		detail::renderer::RuntimeEvent event;
		devSystems::AppTickId deliveryTick;
	};
	std::vector<DeliveredRendererEvent> rendererEventEvidence;
	size_t rendererEvidenceHead = 0;
	std::optional<devSystems::AppTickId> rendererEvidenceMissingThroughTick;
	bool collectingRendererEvidence = false;
	void recordRendererEvidence(const detail::renderer::RuntimeEvent& event) noexcept;
#endif
#endif
	AppConfig& config;
	RendererDiagnosticsSnapshot rendererDiagnostics{};
	detail::renderer::ActiveRendererService rendererService;
	detail::renderer::ActiveRendererPlatformBridge platformBridge;
	std::unique_ptr<storage::ActiveStorageSystem> storageSystem;
	storage::StorageBinding storageBinding;
	storage::StorageConfig storageConfig{};

	FontManager fonts;
	ImageManager imageManager;
	ThemeManager themeManager;
	ElementManager elementManager;
	ActionManager actionManager;
#if FLOWUI_INCLUDE_ICON_MANAGER
	IconManager icons;
#endif

	detail::input::InputService inputService;
	detail::platform::ActivePlatformProviderService platformService;
	std::chrono::steady_clock::time_point previousInputTickTimestamp{};
	std::unordered_map<WindowId, std::unique_ptr<AppWindow>> windows;
	/** Stable owner for a serialized creation or failed rollback not yet in the registry. */
	std::unique_ptr<AppWindow> pendingWindow;
	/** Private deterministic failure point immediately before final window registry insertion. */
	uint32_t windowRegistrationFailureCountdown = 0;
	std::vector<PendingWindowRequest> windowRequests;
	std::vector<WindowId> dispatch_order;
	enum class NativeWindowOperation : uint8_t { Close, Minimize, MaximizeRestore, Fullscreen, Title, Input };
	struct PendingWindowOperation {
		WindowId window_id = InvalidWindowId;
		NativeWindowOperation operation = NativeWindowOperation::Close;
		std::string title{};
		WindowInputConfig input{};
	};
	std::vector<PendingWindowOperation> pending_window_operations;
#if FLOW_UI_AGENTIC_WORKFLOW
	enum class DispatchFlag : std::uint8_t { advancing_agentic = 1u << 0u };
	detail::EnumFlags<DispatchFlag> dispatch_flags{};
#endif
	bool runnableMaintenance = false;
	bool pendingMaintenance = false;
	::FlowUi::detail::MemoryDemandPeaks capacity_demand{};
	WindowId mainWindowId = MainWindowId;
	WindowId nextWindowId = MainWindowId + 1;
	WindowId activeWindowFrame = InvalidWindowId;
	FlowUiError sharedGraphicsFailure{};
	enum class LifecycleFlag : std::uint8_t {
		window_ids_exhausted = 1u << 0u,
		fonts_initialized = 1u << 1u,
		images_initialized = 1u << 2u,
		icons_initialized = 1u << 3u,
	};
	detail::EnumFlags<LifecycleFlag> lifecycle_flags{};
	enum class CleanupPhase : uint8_t { Running, AdmissionStopped, Prepared, Disposing, Destroyed };
	CleanupPhase cleanupPhase = CleanupPhase::Running;
	bool cleanupEntered = false;
	uint32_t runtimeOperationDepth = 0;
	uint8_t cleanupDisposalStep = 0;
	std::thread::id platformThread = std::this_thread::get_id();

	explicit RuntimeState(AppConfig& initialConfig);
	[[noreturn]] void failUnprovedRelease(FlowUiError error) const noexcept;

#if FLOW_UI_DEV_MODE
	devSystems::DevTimingRecorder& timingRecorder() noexcept;

	devSystems::DevErrorRecorder& errorRecorder() noexcept;

#if FLOWUI_DEV_MEMORY_LEVEL >= 2
	static void sample_app_memory(const void* owner,
								  devSystems::MemoryProbeContext& context) noexcept;
	static void sampleElementMemory(const void* owner,
									devSystems::MemoryProbeContext& context) noexcept;
	static void sampleFontMemory(const void* owner,
								 devSystems::MemoryProbeContext& context) noexcept;
#if FLOWUI_INCLUDE_ICON_MANAGER
	static void sampleIconMemory(const void* owner,
								 devSystems::MemoryProbeContext& context) noexcept;
#endif
	static void sampleActionMemory(const void* owner,
								   devSystems::MemoryProbeContext& context) noexcept;
	static void sampleThemeMemory(const void* owner,
								  devSystems::MemoryProbeContext& context) noexcept;
	static void sampleDevToolingMemory(const void* owner,
									   devSystems::MemoryProbeContext& context) noexcept;
	static void sampleWindowMemory(const void* owner,
								   devSystems::MemoryProbeContext& context) noexcept;
#if FLOW_UI_AGENTIC_WORKFLOW
	static void sample_agentic_memory(const void* owner,
									  devSystems::MemoryProbeContext& context) noexcept;
#endif
	void registerAppMemoryProbes();
	void registerWindowMemoryProbe(AppWindow& window);
	void unregisterWindowMemoryProbe(AppWindow& window) noexcept;
	void unregisterAppMemoryProbes() noexcept;
#endif
#endif

	AppWindow& requireWindow(WindowId id);

	const AppWindow& requireWindow(WindowId id) const;

	AppWindow& mainWindow();
	const AppWindow& mainWindow() const;

	void initializeDefaultFont();

	void initializePlatform();
	[[nodiscard]] renderer::DomainInitializationState initializeRenderer(
		const renderer::RendererInitializationConfig& initialization);
	void initializeManagers(AppService& owner);

	void requireQuiescent() const;
	void requireGraphicsRunning() const;
	void stopWindowRendering(AppWindow& window) noexcept;

	void requirePlatformThread() const;

	void initializeWindowPlatform(AppWindow& window);
	void attachPlatformServices(AppWindow& window);
	void quiesceWindowPlatform(AppWindow& window) noexcept;

	[[nodiscard]] Result<WindowOperationCapabilities>
	window_operation_capabilities(WindowId window_id) const noexcept;
	[[nodiscard]] Status request_window_operation(WindowId window_id,
												  NativeWindowOperation operation) noexcept;
	[[nodiscard]] Status execute_window_operation(WindowId window_id,
												  NativeWindowOperation operation,
												  std::string title = {},
												  const WindowInputConfig& input = {}) noexcept;
	[[nodiscard]] Status install_default_window_shortcuts(AppWindow& window);
	void drain_window_operations() noexcept;

	[[nodiscard]] Status destroyUnsubmittedWindow(AppWindow& window) noexcept;

	WindowId reserveWindowId();

	void createWindow(PendingWindowRequest request);

	void pollEventsAndAdvanceSharedManagers();
	void progressRendererWork();
	void collectRendererReports(bool draining = false);
	[[nodiscard]] static bool
	acceptRendererEvent(void* state, const detail::renderer::RuntimeEvent& event) noexcept;


	void cancelStorageFrame(
		AppWindow& window
#if FLOW_UI_DEV_MODE
		,
		devSystems::TimingRecordFlag timingResult = devSystems::TimingRecordFlag::Canceled
#endif
		) noexcept;
	/** Return only proven unsubmitted ownership, preserving the frame on failure. */
	[[nodiscard]] Status tryCancelStorageFrame(
		AppWindow& window
#if FLOW_UI_DEV_MODE
		,
		devSystems::TimingRecordFlag timingResult = devSystems::TimingRecordFlag::Canceled
#endif
		) noexcept;


	void completeAllSubmissionsAfterIdle();

	void drainWindowGraphics(AppWindow& window);

	void collectRetiredSwapchains(AppWindow& window);

	void beginFrame(WindowId id);

	void endFrame(WindowId id);

	[[nodiscard]] WindowFrameOutcome drawFrame(WindowId id, AppRuntime& runtime);

	bool recreateSwapchainIfNeeded(AppWindow& window);

	void destroyWindow(WindowId id);

	/** Prepare terminal disposal without destroying unresolved dependencies. */
	[[nodiscard]] Result<detail::renderer::TerminalReleasePermit> prepareCleanup() noexcept;
	[[nodiscard]] Status shutdownChecked() noexcept;
	/** Consume prepared eligibility and release children before their prerequisites. */
	[[nodiscard]] Status
	disposePreparedCleanup(detail::renderer::TerminalReleasePermit&& permit) noexcept;
	};

	[[nodiscard]] Status checkOwnerThread() const noexcept;
	[[nodiscard]] RuntimeState& requireReadyState();
	[[nodiscard]] const RuntimeState& requireReadyState() const;
	[[nodiscard]] bool hasPendingWindow(WindowId window) const noexcept;
	[[nodiscard]] Result<WindowId> enqueueWindow(WindowConfig config, WindowBuild build);
	[[nodiscard]] Status requestWindowClose(WindowId window);
	[[nodiscard]] Result<RuntimeStep> progressStartup() noexcept;
	void commitWindowRequests(size_t requestCount);
	void retireClosedWindows();
	[[nodiscard]] bool canBuild(const AppWindow& window,
								std::chrono::steady_clock::time_point now) const noexcept;
	[[nodiscard]] Result<WindowFrameOutcome> executeWindowFrame(AppWindow& window) noexcept;
	[[nodiscard]] RuntimeProgress advanceRetirement() noexcept;
	[[nodiscard]] RuntimeWake collectWakeDemand() const noexcept;
	void rememberFailure(FlowUiError cause) noexcept;

	OwnedLaunch launch_;
	AppService service_;
	std::optional<RuntimeState> state_;
	std::thread::id ownerThread_;
	FlowUiError terminalFailure_{};
	Phase phase_ = Phase::Cold;
	StartupStage startupStage_ = StartupStage::Platform;
	bool servicesReady_ = false;
	bool stopRequested_ = false;
	bool advancing_ = false;
	uint8_t retirementFailures_ = 0;

	using FrameObserver = std::move_only_function<Status(AppService&, WindowId)>;
	FrameObserver afterLayout_;
	FrameObserver afterPresent_;
	void (*beforePresent_)(AppRuntime&, WindowId) noexcept = nullptr;
	void (*startupCheckpoint_)(AppRuntime&, bool afterInitialTarget) noexcept = nullptr;
};

} // namespace detail
} // namespace FlowUi
