#pragma once

#include "FlowUi/Private/Core/Service/utility/EnumFlags.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

#include "devSystems/devInterface/Memory/Workbench/DevMemoryHistoryViewport.hpp"
#include "devSystems/devInterface/Performance/Workbench/DevTimelineViewport.hpp"
#define FLOWUI_INTERNAL_VIEWPORT_MANAGER 1
#include "FlowUi/Private/Core/Runtime/memory/capacity/InitialMemoryCapacity.hpp"
#include "FlowUi/Private/Core/Runtime/memory/capacity/MemoryCapacityProfile.hpp"
#include "FlowUi/Private/Core/Runtime/memory/capacity/MemoryDemandPeaks.hpp"
#include "FlowUi/Public/Core/Service/AppService.hpp"
#include "FlowUi/Private/Contracts/application/RuntimeTurnTypes.hpp"
#include "FlowUi/Private/Contracts/application/RuntimeNotifier.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/application/OrchestratorSelection.hpp"
#include "FlowUi/Private/Core/BootStrap/OwnedLaunch.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/resources/ResourceServiceSelection.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#endif
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/Service/defaults/FlowUiTheme.hpp"
#include "FlowUi/Public/Core/Service/graphics/TextureRef.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/AppConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"
#include "FlowUi/Public/Core/Service/managers/ActionManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ElementManager.hpp"
#include "FlowUi/Public/Core/Service/managers/FontManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ImageManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ThemeManager.hpp"
#include "devSystems/devTooling/bake/DevBakedChanges.hpp"
#if FLOWUI_CONFIG_FSELI
#include "FSEL/StandardIcons.hpp"
#include "FSEL/Theme.hpp"
#endif
#if FLOWUI_CONFIG_ICON_MANAGER
#include "FlowUi/Public/Core/Service/managers/IconManager.hpp"
#endif
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp"
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
#include "devSystems/devAgenticWorkflow/AgenticBuildInfo.hpp"
#include "devSystems/devAgenticWorkflow/AgenticService.hpp"
#include "devSystems/devAgenticWorkflow/frameCapture/AgenticFrameCaptureTypes.hpp"
#endif
#if FLOWUI_CONFIG_DEV_MODE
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
#include "FlowUi/Private/Core/Runtime/input/InputService.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/platform/PlatformProviderService.hpp"
#include "FlowUi/Private/Core/Runtime/windows/WindowPlatformServices.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererInitializationConfig.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererPlatformBridgeSelection.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererServiceSelection.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererWorkReports.hpp"
#include "FlowUi/Private/Contracts/renderer/RetainedRenderPacket.hpp"
#include "FlowUi/Private/Core/Runtime/renderPreparation/UiRenderCompiler.hpp"
#include "FlowUi/Private/Core/Service/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/StorageBinding.hpp"
#include "FlowUi/Private/Core/UserInterface/text/TextLayoutService.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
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
#if FLOWUI_CONFIG_DEV_MODE
							  ,
							  FlowUi::devSystems::DevErrorMonitoring* devErrors
#endif
							  ) noexcept;

	~AppErrorObserver();

	AppErrorObserver(const AppErrorObserver&) = delete;
	AppErrorObserver& operator=(const AppErrorObserver&) = delete;

	void report(const FlowUi::ErrorEventView& event) const noexcept;

#if FLOWUI_CONFIG_DEV_MODE
	void observeForDev(const FlowUi::ErrorEventView& event,
					   const FlowUi::devSystems::DevErrorSourceDescriptor& source,
					   uint64_t occurrence = 0u) const noexcept;
#endif

	static const AppErrorObserver* active() noexcept;

private:
	FlowUi::ErrorObserverConfig config_{};
#if FLOWUI_CONFIG_DEV_MODE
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

#if FLOWUI_CONFIG_DEV_MODE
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
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	devSystems::agentic::AgenticFrameRecord agentic_frame{};
#endif
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::AppTickId dev_drain_tick = 0;
	bool dev_suspending = false;
	bool dev_suspended = false;
#endif
#if FLOWUI_CONFIG_DEV_MODE
	std::unique_ptr<devSystems::interface_elements::DevTimelineController> timeline_controller;
	std::unique_ptr<devSystems::interface_elements::DevMemoryHistoryController>
		memory_history_controller;
#endif

#if FLOWUI_CONFIG_DEV_MODE
#endif

	enum class Phase : uint8_t {
		Initializing,
		Attaching,
		Creating,
		Viewports,
		Publishing,
		Idle,
		Building,
		Prepared,
		Stopped,
		Closing
	};
	enum class CloseStage : uint8_t {
		Begin,
		Draining,
		Drained,
		GraphicsDrained,
		ViewportReleased,
		WindowResourcesReleased
	};
	/** Restoring stays disabled until the mixed visibility-change pump has been discarded. */
	enum class InputRoute : uint8_t { Active, Suspended, Restoring };

	detail::renderer::ActiveRendererService::WindowState graphics;
	detail::text::TextLayoutService uiTextLayoutService;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** Shared packet/index demand sampled once per window without duplicate arena ownership. */
	size_t packetResourceCount = 0u, packetResourceCapacity = 0u, packetResourceBuckets = 0u;
#endif
	detail::input::InputState inputState;
	detail::platform::ActivePlatformProviderService::WindowState platformState;
	detail::platform::WindowPlatformServices platformServices;

	FrameInput frameInput{};
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::tooling::DevInspectPointerState inspect_pointer{};
#endif

	UiManager ui;
	AppWindowConfig config{};
#if FLOWUI_CONFIG_DEV_MODE
	DevUiReplayPacket devReplayPacket{};
	DevUiReplayPacket devReplayCandidate{};
	bool devReplayCandidatePending = false;
#endif
	detail::manager_storage::FontFrameView fontFrameView{};
	storage::FrameReadLease storageReadLease{};
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::tooling::DevOverlayCommandBuffer devOverlay{};
	DevUiReplayRequest devReplayRequest{};
#endif
	storage::FrameToken storageFrame{};
	ViewPortManager viewPorts;
	detail::renderer::ActiveRendererService::PreparedFrame preparedUi{};
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::ManualTimingZone frameTotalTiming{};
	devSystems::ManualTimingZone userBuildTiming{};
	devSystems::ManualTimingZone preparedGapTiming{};
#endif
	Clay_RenderCommandArray renderCommands{};
#if FLOWUI_CONFIG_DEV_MODE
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

	struct PendingPresentation {
		storage::SubmissionToken receipt{};
		std::uint64_t graphicsDomainIdentity = 0;
		std::uint64_t deviceEpoch = 0;
		std::uint64_t targetGeneration = 0;

		[[nodiscard]] bool matches(const detail::renderer::RuntimeEvent& event) const noexcept {
			return receipt && receipt.scope == storage::FrameScope::WindowFrame &&
				   receipt.window == event.window && receipt == event.work.receipt &&
				   graphicsDomainIdentity == event.graphicsDomainIdentity &&
				   deviceEpoch == event.deviceEpoch && targetGeneration == event.targetGeneration;
		}
	};

	std::array<PendingPresentation, maximumRendererFramesInFlight> presentations{};
	std::size_t pendingPresentationCount = 0;

	/** Presentation reports may arrive after the submission slot has been reused. */
	void finishPresentation(const detail::renderer::RuntimeEvent& event) noexcept {
		for (std::size_t index = 0; index < pendingPresentationCount; ++index) {
			if (!presentations[index].matches(event))
				continue;
			presentations[index] = presentations[--pendingPresentationCount];
			presentations[pendingPresentationCount] = {};
			if (event.kind == detail::renderer::RuntimeEventKind::Presented)
				++presentedVisibleFrames;
			return;
		}
	}

	WindowId id = InvalidWindowId;
	storage::ActiveStorageSystem* storageSystem = nullptr;
	detail::renderer::ActiveRendererService* rendererService = nullptr;

	uint64_t frameNumber = 0;
	uint64_t offscreenJobNumber = 0;
	storage::SubmissionSerial lastSubmissionSerial = 0;
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::AppTickId timingAppTick = 0u;
#endif

	std::chrono::steady_clock::time_point previousBeginFrameTimestamp{};
	detail::platform::HostTargetSnapshot observedHost{};
	PixelExtent observedFramebufferExtent{};
	detail::platform::PresentationTargetIdentity observedTarget{};
	std::chrono::steady_clock::time_point frameRetryAt{};
	uint64_t acceptedVisibleFrames = 0;
	uint64_t presentedVisibleFrames = 0;
	bool closeRequested = false;
	bool targetPending = false;
	float uiToFramebufferScaleX = 1.0f;
	float uiToFramebufferScaleY = 1.0f;
	Phase phase = Phase::Initializing;
	CloseStage closeStage = CloseStage::Begin;
	InputRoute inputRoute = InputRoute::Active;
	enum class Flag : std::uint8_t {
		storage_registered = 1u << 0u,
		has_previous_begin_frame_timestamp = 1u << 1u,
		framebuffer_resized = 1u << 2u,
		input_registered = 1u << 3u,
		platform_started = 1u << 4u,
		graphics_started = 1u << 5u,
		viewport_started = 1u << 6u,
		partial_graphics = 1u << 7u,
	};
	detail::EnumFlags<Flag> flags{};
	enum class ReleaseStage : uint8_t {
		Active,
		Quiesced,
		ViewportReleased,
		ReferencesReleased,
		Released
	};
	ReleaseStage releaseStage = ReleaseStage::Active;
};

namespace detail::app_runtime {

/** The measurements and graphics lifetime used for one frame attempt. */
struct FrameTarget {
	platform::HostTargetSnapshot host{};
	renderer::RendererTargetSnapshot target{};
	renderer::RendererRuntimeSnapshot domain{};
};

[[nodiscard]] inline bool usable(const platform::HostTargetSnapshot& host) noexcept {
	const auto size = host.logicalExtent;
	return host.available && host.drawableExtent.drawable() && std::isfinite(size.width) &&
		   size.width > 0.0f && std::isfinite(size.height) && size.height > 0.0f;
}

[[nodiscard]] inline bool ready(const AppWindow& window, const FrameTarget& frame) noexcept {
	return usable(frame.host) && frame.host.identity == window.observedTarget &&
		   frame.host.identity.window == window.id &&
		   frame.domain.state == renderer::RendererDomainState::Ready &&
		   frame.target.deviceEpoch == frame.domain.deviceEpoch &&
		   frame.target.availability == renderer::TargetAvailability::Ready &&
		   frame.target.targetGeneration != 0 && frame.target.activeExtent.drawable() &&
		   frame.target.requestedExtent == frame.host.drawableExtent;
}

[[nodiscard]] inline bool sameGraphicsLifetime(const FrameTarget& before,
											   const FrameTarget& now) noexcept {
	return now.host.identity == before.host.identity &&
		   now.domain.state == renderer::RendererDomainState::Ready &&
		   now.domain.domainIdentity == before.domain.domainIdentity &&
		   now.domain.deviceEpoch == before.domain.deviceEpoch &&
		   now.target.deviceEpoch == now.domain.deviceEpoch &&
		   now.target.targetGeneration == before.target.targetGeneration;
}

/** Immediate backends can report transient slot contention only at admission. */
struct FrameAdmissionUnavailable final {};

using Manifest = renderer::ActiveRendererManifest;
using Platform = platform::ActivePlatformProviderService;

/** Callback execution must be able to yield at every existing deferral point. */
template <class Host, class Graphics, class Storage>
inline constexpr bool allOperationsMayDefer =
	Host::mayDeferInitialization && Host::mayDeferWindowBinding &&
	Graphics::mayDeferInitializationCancel && Graphics::mayDeferWindowAttach &&
	Graphics::mayDeferSharedResources && Graphics::mayDeferWindowCreation &&
	Graphics::mayDeferViewportInitialization && Graphics::mayDeferWindowCancel &&
	Graphics::mayDeferFrameStart && Graphics::mayDeferWindowDrain &&
	Graphics::mayDeferTerminalRelease && Storage::mayDeferTerminalQuiescence;

static_assert(ActiveExecutionManifest::mode != ExecutionMode::CallbackDriven ||
				  allOperationsMayDefer<Platform, Manifest, storage::ActiveStorageSystem>,
			  "CallbackDriven requires every selected mayDefer flag to be true.");

inline constexpr bool platformMayDefer =
	Platform::mayDeferInitialization || Platform::mayDeferWindowBinding;
inline constexpr bool managersMayDefer =
	Manifest::mayDeferSharedResources || Manifest::mayDeferWindowCreation ||
	Manifest::mayDeferViewportInitialization || Manifest::usesStartupUploadTickets;
inline constexpr bool canCancelWindow = Manifest::mayDeferWindowAttach ||
										Manifest::mayDeferWindowCreation ||
										Manifest::mayDeferViewportInitialization;
inline constexpr bool creationMayDefer = Platform::mayDeferWindowBinding || canCancelWindow;
inline constexpr bool rollbackMayDefer =
	Manifest::mayDeferWindowCancel || Manifest::mayDeferWindowDrain;
inline constexpr bool preparationMayDefer =
	Manifest::mayDeferWindowCancel || storage::ActiveStorageSystem::mayDeferTerminalQuiescence ||
	Manifest::mayDeferTerminalRelease;

template <bool mayDefer>
using Step = std::conditional_t<mayDefer, RuntimeStep, void>;

template <bool mayDefer>
Step<mayDefer> step(RuntimeStep outcome) noexcept {
	if constexpr (mayDefer)
		return outcome;
}

template <bool mayDefer>
[[nodiscard]] StepResult<mayDefer> completedStep() noexcept {
	if constexpr (mayDefer)
		return RuntimeStep::Ready;
	else
		return {};
}

template <bool mayDefer>
[[nodiscard]] StepResult<mayDefer> pendingStep() noexcept {
	if constexpr (mayDefer)
		return RuntimeStep::Pending;
	else
		return unexpectedError(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppDestroyWindow));
}

/** Select the call instruction as well as the success type. */
template <class Operation>
[[nodiscard]] bool pendingOperation(Operation&& operation) {
	if constexpr (std::same_as<std::invoke_result_t<Operation>, void>) {
		std::forward<Operation>(operation)();
		return false;
	} else {
		static_assert(std::same_as<std::invoke_result_t<Operation>, RuntimeStep>);
		return std::forward<Operation>(operation)() == RuntimeStep::Pending;
	}
}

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

	/** Stable package-selected execution settings for the owner driver. */
	[[nodiscard]] const ExecutionOptions& executionOptions() const noexcept {
		return launch_.config.execution;
	}
	/** Bind the calling thread before transferring the cold owner to the host. */
	[[nodiscard]] Status bindOwnerThread() noexcept;
	/** Attach a generation-only wake hint to a bound, still cold callback run. */
	[[nodiscard]] Status installNotifier(RuntimeNotifier notifier) noexcept;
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
	enum class StartupStage : uint8_t {
		Cold,
		Platform,
		MainTarget,
		Resources,
		Renderer,
		RendererPending,
		RendererCanceling,
		Managers,
		SharedResources,
		Graphics,
		Viewports,
		Uploads,
		Setup
	};

	struct PendingWindowRequest {
		WindowConfig config;
		WindowBuild build;
		WindowId id;
		bool canceled = false;
	};

	/** Provider-bearing state engaged on the bound owner thread during startup. */
	struct RuntimeState {
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::DevMonitoringAndReporting devMonitoring;
	devSystems::DevTooling devTooling;
	std::shared_ptr<DevReplayStorageContext> replayStorageContext;
	devSystems::DevInterface devInterface{};
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	std::unique_ptr<devSystems::agentic::AgenticWorkflowService> agentic_service;
#endif
	devSystems::DevErrorThreadAttachment platformErrorAttachment;
#endif
	detail::app_runtime::AppErrorObserver errorObserver;
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::DevTimingThreadAttachment platformTimingAttachment;
	devSystems::AppTickId appTick = 0u;
#if FLOWUI_CONFIG_DEV_ERROR_LEVEL >= 2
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
	ResourceLayout resourceLayout;
	[[no_unique_address]] ActiveResourceService resourceService;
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
#if FLOWUI_CONFIG_ICON_MANAGER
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
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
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
	enum class CleanupPhase : uint8_t {
		Running,
		AdmissionStopped,
		Windows,
		Storage,
		Proof,
		Prepared,
		Disposing,
		Destroyed
	};
	enum class DisposalStage : uint8_t {
		Reports,
		StorageEntry,
		Children,
		Tooling,
		References,
		Storage,
		Graphics,
		Roots,
		FinalReports,
		Platform
	};
	CleanupPhase cleanupPhase = CleanupPhase::Running;
	bool resourceServiceActive = false;
	bool cleanupEntered = false;
	uint32_t runtimeOperationDepth = 0;
	DisposalStage disposalStage = DisposalStage::Reports;
	std::uint64_t cleanupProgress = 0;
	std::thread::id platformThread = std::this_thread::get_id();

	explicit RuntimeState(AppConfig& initialConfig);
	[[noreturn]] void failUnprovedRelease(FlowUiError error) const noexcept;

#if FLOWUI_CONFIG_DEV_MODE
	devSystems::DevTimingRecorder& timingRecorder() noexcept;

	devSystems::DevErrorRecorder& errorRecorder() noexcept;

#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	static void sample_app_memory(const void* owner,
								  devSystems::MemoryProbeContext& context) noexcept;
	static void sampleElementMemory(const void* owner,
									devSystems::MemoryProbeContext& context) noexcept;
	static void sampleFontMemory(const void* owner,
								 devSystems::MemoryProbeContext& context) noexcept;
#if FLOWUI_CONFIG_ICON_MANAGER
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
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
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

	app_runtime::Step<app_runtime::platformMayDefer> initializePlatform(AppRuntime& runtime);
	[[nodiscard]] renderer::DomainInitializationState initializeRenderer(
		const renderer::RendererInitializationConfig& initialization);
	void initializeStorageAndManagers(AppService& owner, AppWindow& main);
	void initializeUiResources(AppWindow& main);
	app_runtime::Step<app_runtime::managersMayDefer> initializeManagers(AppRuntime& runtime);
	void validateTarget(const AppWindow& window) const;

	void requireQuiescent() const;
	void checkDomainLoss(const renderer::RendererRuntimeSnapshot& domain);
	void requireGraphicsRunning();
	void stopWindowRendering(AppWindow& window) noexcept;

	void requirePlatformThread() const;

	app_runtime::Step<app_runtime::Platform::mayDeferWindowBinding>
	initializeWindowPlatform(AppWindow& window);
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

	[[nodiscard]] StepResult<app_runtime::rollbackMayDefer>
	destroyUnsubmittedWindow(AppWindow& window) noexcept;

	WindowId reserveWindowId();

	void startWindow(PendingWindowRequest request);
	app_runtime::Step<app_runtime::creationMayDefer> createWindow(AppRuntime& runtime);

	void suspendInput(AppWindow& window) noexcept;
	[[nodiscard]] bool acceptsInput(const AppWindow& window) const noexcept;
	void pollEventsAndAdvanceSharedManagers(AppRuntime& runtime, FrameOpportunity opportunity);
	void progressRendererWork(AppRuntime& runtime, FrameOpportunity opportunity);
	void collectRendererReports(bool draining = false);
	[[nodiscard]] static bool
	acceptRendererEvent(void* state, const detail::renderer::RuntimeEvent& event) noexcept;


	void cancelStorageFrame(
		AppWindow& window
#if FLOWUI_CONFIG_DEV_MODE
		,
		devSystems::TimingRecordFlag timingResult = devSystems::TimingRecordFlag::Canceled
#endif
		) noexcept;
	/** Return only proven unsubmitted ownership, preserving the frame on failure. */
	[[nodiscard]] Status tryCancelStorageFrame(
		AppWindow& window
#if FLOWUI_CONFIG_DEV_MODE
		,
		devSystems::TimingRecordFlag timingResult = devSystems::TimingRecordFlag::Canceled
#endif
		) noexcept;

	app_runtime::Step<app_runtime::Manifest::mayDeferWindowDrain>
	drainWindowGraphics(AppWindow& window);

	void collectRetiredSwapchains(AppWindow& window);

	[[nodiscard]] app_runtime::FrameTarget sampleTarget(const AppWindow& window) const noexcept;
	[[nodiscard]] bool canPresent(const AppWindow& window,
								  const app_runtime::FrameTarget& frame) const noexcept;
	[[nodiscard]] bool stillCurrent(AppWindow& window,
									const app_runtime::FrameTarget& admitted) const noexcept;
	[[nodiscard]] bool reconcileTarget(AppWindow& window, const platform::HostTargetSnapshot& host);

	app_runtime::Step<app_runtime::Manifest::mayDeferFrameStart>
	beginFrame(WindowId id, const app_runtime::FrameTarget& admitted);
	void endFrame(WindowId id, const app_runtime::FrameTarget& admitted);
	[[nodiscard]] WindowFrameOutcome drawFrame(WindowId id, AppRuntime& runtime,
											   const app_runtime::FrameTarget& admitted);

	app_runtime::Step<app_runtime::Manifest::mayDeferWindowDrain> destroyWindow(WindowId id);

	/** Revoke partial construction before releasing the target or any borrowed state. */
	[[nodiscard]] StepResult<app_runtime::Manifest::mayDeferWindowCancel>
	cancelWindowConstruction(AppWindow& window) noexcept;
	/** Prepare terminal disposal without destroying unresolved dependencies. */
	[[nodiscard]] renderer::ReleaseResult<app_runtime::preparationMayDefer>
	prepareCleanup() noexcept;
	[[nodiscard]] StepResult<app_runtime::preparationMayDefer> shutdownChecked() noexcept;
	/** Resume only after the provider has consumed the release permit. */
	[[nodiscard]] Status disposeCleanup() noexcept;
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
	enum class FrameCheck : uint8_t { Predict, Admit };
	[[nodiscard]] std::optional<app_runtime::FrameTarget>
	frameForBuild(const AppWindow& window, FrameCheck check,
				  std::chrono::steady_clock::time_point now) const noexcept;
	[[nodiscard]] Result<WindowFrameOutcome>
	executeWindowFrame(AppWindow& window, const app_runtime::FrameTarget& admitted) noexcept;
	[[nodiscard]] RuntimeProgress advanceRetirement() noexcept;
	[[nodiscard]] RuntimeWake collectWakeDemand() const noexcept;
	void rememberFailure(FlowUiError cause) noexcept;

	struct NoNotifier {};
	using WakeSource =
		std::conditional_t<ActiveExecutionManifest::mode == ExecutionMode::CallbackDriven ||
							   ActiveResourceService::mayDeferPreparation,
						   RuntimeNotifier, NoNotifier>;

	template <class Provider, class Source = WakeSource>
	void bindNotifier(Provider& provider) const noexcept {
		if constexpr (std::same_as<Source, RuntimeNotifier> && requires(const Source& source) {
						  { provider.installNotifier(source) } noexcept -> std::same_as<void>;
					  })
			provider.installNotifier(notifier_);
	}

	OwnedLaunch launch_;
	[[no_unique_address]] WakeSource notifier_{};
	AppService service_;
	std::optional<RuntimeState> state_;
	std::thread::id ownerThread_;
	FlowUiError terminalFailure_{};
	Phase phase_ = Phase::Cold;
	StartupStage startupStage_ = StartupStage::Cold;
	bool servicesReady_ = false;
	bool stopRequested_ = false;
	bool advancing_ = false;
	uint8_t retirementFailures_ = 0;

	using FrameObserver = ::FlowUi::detail::OwnedCallback<Status(AppService&, WindowId)>;
	FrameObserver afterLayout_;
	FrameObserver afterPresent_;
	void (*beforePresent_)(AppRuntime&, WindowId) noexcept = nullptr;
	void (*startupCheckpoint_)(AppRuntime&, bool afterInitialTarget) noexcept = nullptr;
};

} // namespace detail
} // namespace FlowUi
