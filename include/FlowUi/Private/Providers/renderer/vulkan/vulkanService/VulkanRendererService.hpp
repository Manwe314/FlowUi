#pragma once

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererConfigurationValidation.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererRuntimeTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTeardownTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTransferTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererViewportConcept.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/VulkanRendererTypes.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Frames.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Swapchain.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_UiRenderer.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererReadback.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/VulkanResourceOps.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanNativeViewportApi.hpp"
#include <atomic>
#include <optional>
#include <thread>
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanGpuMemoryProbe.hpp"
#endif
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTimingTypes.hpp"
#endif

namespace FlowUi {
class ViewPortManager;
}
namespace FlowUi::detail::storage {
class StorageBinding;
}

#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
namespace FlowUi::devSystems::agentic::frame_capture {
struct AgenticFrameCaptureRequest;
}
#endif

namespace FlowUi::detail::renderer {

/** Sole owner of Vulkan device roots and the resource operations borrowing them. */
class VulkanRendererService final {
public:
	using Manifest = VulkanRendererManifest;
	using GraphicsTypes = Manifest::GraphicsTypes;
	using ResourceOps = Manifest::ResourceOps;
	using NativeViewportApi = VulkanNativeViewportApi;
	using DeviceContext = VulkanContext;
	using UiEncoder = VulkanUiRenderer;
	using FrameState = FrameVk::Frame;
	using NativeResult = VkResult;
	static constexpr std::uint32_t contractRevision = rendererServiceContractRevision;

	/** Selected window rendering state; ordinary application state owns one such record. */
	struct WindowState {
		WindowState() noexcept = default;
		WindowState(const WindowState&) = delete;
		WindowState& operator=(const WindowState&) = delete;
		WindowState(WindowState&&) = delete;
		WindowState& operator=(WindowState&&) = delete;
		WorkReportReservation lifecycleReports{};
		VulkanUiRenderer renderer{};
		SwapchainGeneration swapchain{};
		WindowId windowId = InvalidWindowId;
		std::uint64_t graphicsDomainIdentity = 0;
		std::uint64_t deviceEpoch = 0;
		FrameVk frames{};
		std::vector<SwapchainGeneration> retiredSwapchains{};
		VkSurfaceKHR surface = VK_NULL_HANDLE;
		bool registered = false;
		VkImageLayout prospectiveLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		std::uint32_t recordingImageIndex = 0;
		bool recordingPrepared = false;
		bool observationPreparationInterrupted = false;
		storage::FrameEpoch acceptedFrameEpoch = 0;
		storage::FrameEpoch uncertainFrameEpoch = 0;
		storage::FrameEpoch canceledFrameEpoch = 0;
		bool acquiredForAttempt = false;
		VulkanRendererService* acquisitionOwner = nullptr;
		const FrameAcquisition* acquisitionCapability = nullptr;
		bool requiresTargetReplacement = false;
		std::uint64_t targetGeneration = 0;
		PixelExtent requestedExtent{};
		std::uint32_t pendingOutputs = 0;
		std::uint32_t pendingPreparations = 0;
		bool terminalRetired = false;
		bool referencesReleased = false;
	};

	/** Move-only owner of the sealed attempt and its selected packet encoding. */
	class PreparedSubmission final : public PreparedUiFrame {
	public:
		PreparedSubmission() noexcept = default;
		~PreparedSubmission() noexcept;
		PreparedSubmission(PreparedSubmission&& other) noexcept;
		PreparedSubmission& operator=(PreparedSubmission&& other) noexcept;
		PreparedSubmission(const PreparedSubmission&) = delete;
		PreparedSubmission& operator=(const PreparedSubmission&) = delete;
		/** Borrow the exact sealed accounting capability retained by this owner. */
		[[nodiscard]] const storage::FrameReadLease& readLease() const noexcept { return lease_; }

	private:
		friend class VulkanRendererService;
		void disarm() noexcept;
		VulkanRendererService* owner_ = nullptr;
		WindowState* window_ = nullptr;
		ViewPortManager* viewports_ = nullptr;
		WorkReportReservation reports_{};
		WorkReport report_{};
		storage::FrameReadLease lease_{};
		std::uint64_t targetGeneration_ = 0;
		std::uint64_t deviceEpoch_ = 0;
		bool jobsOnly_ = false;
	};
	using PreparedFrame = PreparedSubmission;

	/** Single-use authority to present one accepted image of this graphics domain. */
	class PresentableOutput final {
	public:
		PresentableOutput() noexcept = default;
		~PresentableOutput() noexcept;
		PresentableOutput(PresentableOutput&& other) noexcept;
		PresentableOutput& operator=(PresentableOutput&& other) noexcept;
		PresentableOutput(const PresentableOutput&) = delete;
		PresentableOutput& operator=(const PresentableOutput&) = delete;
		[[nodiscard]] explicit operator bool() const noexcept { return owner_ != nullptr; }

	private:
		friend class VulkanRendererService;
		VulkanRendererService* owner_ = nullptr;
		WindowState* window_ = nullptr;
		storage::SubmissionToken submission_{};
		std::uint32_t imageIndex_ = 0;
		std::uint64_t targetGeneration_ = 0;
		std::uint64_t deviceEpoch_ = 0;
	};
	/** Storage has committed acceptance before this output becomes observable. */
	struct AcceptedSubmission {
		PresentableOutput output{};
		storage::SubmissionToken receipt{};
	};

	VulkanRendererService() noexcept;
	~VulkanRendererService();
	VulkanRendererService(const VulkanRendererService&) = delete;
	VulkanRendererService& operator=(const VulkanRendererService&) = delete;

	/** Copy exact native startup requirements before native acquisition. */
	[[nodiscard]] Status configureOptions(const Manifest::Options& options) noexcept;
	/** Bootstrap one typed host attachment before selecting the graphics device. */
	template <typename Bridge, typename Platform>
	[[nodiscard]] Result<DomainInitializationState>
	initializeDomain(Bridge& bridge, Platform& platform,
					 const typename Platform::PresentationTarget& target, WindowState& mainWindow,
					 const AppConfig& requestedConfiguration) noexcept {
		const AppConfig& configuration = requestedConfiguration;
		if (const auto valid = validateRendererConfiguration(configuration.renderer); !valid)
			return unexpectedError(valid.error());
		if (configuration.renderer.initializationModel != RendererInitializationModel::Immediate ||
			snapshot_.state != RendererDomainState::Uninitialized ||
			context_.instance != VK_NULL_HANDLE || mainWindow.surface != VK_NULL_HANDLE)
			return unexpectedError(
				makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::AppInitialize));
		try {
			auto requirements = bridge.queryRequirements(platform, target);
			if (!requirements)
				return unexpectedError(requirements.error());
			if (const auto owned = registerOwnedWindow(mainWindow); !owned)
				return unexpectedError(owned.error());
			mainWindow.windowId = target.identity().window;
			AppConfig nativeConfiguration = configuration;
			nativeConfiguration.renderer.enableValidation =
				configuration.renderer.enableValidation && context_.options.enableValidation;
			nativeConfiguration.renderer.enableDebugUtils =
				configuration.renderer.enableDebugUtils && context_.options.enableDebugUtils;
			context_.createInstance(nativeConfiguration, requirements->instanceExtensions);
			typename Bridge::BootstrapContext bootstrap{context_.instance};
			auto attachment = bridge.attach(platform, target, bootstrap);
			if (!attachment)
				return unexpectedError(attachment.error());
			const auto initialized =
				initializeDevice(configuration, bridge.nativeView(*attachment).surface);
			if (!initialized)
				return unexpectedError(initialized.error());
			mainWindow.surface = attachment->takeSurface();
			return DomainInitializationState::Ready;
		} catch (...) {
			return unexpectedError(detail::currentExceptionError(ErrorSite::AppInitialize));
		}
	}
	/** Initialize a direct provider owner for real offscreen graphics and readback, without WSI. */
	[[nodiscard]] Status initializeOffscreenDomain(const AppConfig& configuration,
												   const Manifest::Options& options = {}) noexcept;
	/** Adopt a domain whose bootstrap required instance creation before surface attachment. */
	[[nodiscard]] Status initializeDevice(const AppConfig& configuration,
										  VkSurfaceKHR bootstrapSurface) noexcept;
	/** Attach a secondary typed host to the already negotiated graphics domain. */
	template <typename Bridge, typename Platform>
	[[nodiscard]] Status attachWindow(Bridge& bridge, Platform& platform,
									  const typename Platform::PresentationTarget& target,
									  WindowState& window) noexcept {
		if (snapshot_.state != RendererDomainState::Ready || window.surface != VK_NULL_HANDLE)
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::AppCreateWindow));
		if (const auto owned = registerOwnedWindow(window); !owned)
			return owned;
		window.windowId = target.identity().window;
		typename Bridge::BootstrapContext bootstrap{context_.instance};
		auto attached = bridge.attach(platform, target, bootstrap);
		if (!attached)
			return unexpectedError(attached.error());
		if (!context_.supportsPresentation(bridge.nativeView(*attached).surface))
			return unexpectedError(
				makeError(ErrorCode::WindowPresentationUnsupported, ErrorSite::AppCreateWindow));
		window.surface = attached->takeSurface();
		return {};
	}
	/** Observe state without touching native objects. */
	[[nodiscard]] RendererRuntimeSnapshot runtimeSnapshot() const noexcept;
	/** Borrow roots for explicit selected native integration. */
	[[nodiscard]] DeviceContext& deviceContext() noexcept;
	/** Observe or retain exact receipts independently of an individual viewport manager. */
	[[nodiscard]] const VulkanNativeViewportUses& nativeViewportUses() const noexcept {
		return context_.nativeViewportUses;
	}
	[[nodiscard]] VulkanNativeViewportUses& nativeViewportUses() noexcept {
		return context_.nativeViewportUses;
	}
	/** Check whether the exact detached native viewport generation has retired. */
	[[nodiscard]] Result<bool> nativeViewportRetired(vulkan::NativeRetirementReceipt receipt) const noexcept;
	/** Enroll a device-scoped app cleanup action while ordinary admission remains open. */
	[[nodiscard]] Result<vulkan::NativeCleanupRegistration>
	registerNativeCleanup(vulkan::NativeCleanupAction action) noexcept;
	/** Remove an app cleanup action after the caller has destroyed its dependent children. */
	[[nodiscard]] Status unregisterNativeCleanup(vulkan::NativeCleanupRegistration registration) noexcept;
	/** Borrow resource operations; storage must detach before roots are destroyed. */
	[[nodiscard]] ResourceOps& resourceOps() noexcept;
	/** Borrow the one shared UI backing, owned and retired through storage. */
	[[nodiscard]] SharedUiByteResources& sharedUiResources() noexcept;
	/** Set optional native diagnostic requirements before native device negotiation. */
	void configureDiagnostics(bool gpuTiming, bool gpuMemory) noexcept;
	/** Observe copied hardware identity after domain initialization. */
	[[nodiscard]] RendererHardwareSnapshot hardwareSnapshot() const noexcept;
	/** Observe dimensions and frame slots without importing a graphics SDK. */
	[[nodiscard]] PixelExtent targetExtent(const WindowState& window) const noexcept;
	/** Observe negotiated output and retained-versus-requested target state. */
	[[nodiscard]] RendererTargetSnapshot targetSnapshot(const WindowState& window) const noexcept;
	[[nodiscard]] std::uint32_t frameSlot(const WindowState& window) const noexcept;
	[[nodiscard]] bool drawable(const WindowState& window) const noexcept;
	/** Advance scheduling only after the attempt has consumed its output obligation. */
	[[nodiscard]] Status advanceFrame(WindowState& window) noexcept;
	/** Observe the negotiated presentation choice in semantic terms. */
	[[nodiscard]] PresentMode presentationMode(const WindowState& window) const noexcept;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** Append app-wide cold cache metadata once, without charging it to every window. */
	void appendDomainMemorySamples(devSystems::MemorySampleSink& sink) const noexcept;
	/** Append semantic renderer observations without exposing encoder/native implementation types.
	 */
	void appendWindowMemorySamples(const WindowState& window, devSystems::MemorySampleSink& sink,
								   const PreparedFrame* prepared) const noexcept;
#endif
	/** Borrow the selected developer replay/viewport encoder role. */
	[[nodiscard]] UiEncoder& uiEncoder(WindowState& window) noexcept;
	/** Resolve and encode finalized ordered semantics under the active frame target. */
	[[nodiscard]] Result<PreparedFrame> prepare(WindowState& window, ViewPortManager& viewports,
												const storage::FrameToken& frame,
												const render::PacketTarget& expectedTarget,
												render::RenderInput input
#if FLOWUI_CONFIG_DEV_MODE
												,
												devSystems::DevTimingRecorder* timingRecorder
#endif
												) noexcept;
	/** Seal an already encoded explicit viewport job without acquiring a presentation image. */
	[[nodiscard]] Result<PreparedFrame> prepareJobs(WindowState& window, ViewPortManager& viewports,
													const storage::FrameToken& frame) noexcept;
	/** Record only admitted viewport work; this operation never accesses a swapchain image. */
	[[nodiscard]] Result<FrameRecordingResult> recordJobs(WindowState& window,
														  const PreparedFrame& prepared,
														  ViewPortManager& viewports) noexcept;
	/** Submit a viewport-only job with the ordinary accounted completion proof protocol. */
	[[nodiscard]] Result<storage::SubmissionToken> submitJobs(WindowState& window,
															  PreparedFrame&& prepared) noexcept;
	/** Attach storage only to the live domain which supplied its resource operations. */
	[[nodiscard]] Status attachStorage(storage::ActiveStorageSystem& storageSystem) noexcept;
	/** Initialize shared registered fallback resources after storage configuration succeeds. */
	[[nodiscard]] Status initializeSharedResources() noexcept;
	/** Release registered shared resources before storage shutdown. */
	void releaseSharedResources() noexcept;
	/** Prove native graphics completion; presentation retirement is checked separately per target.
	 */
	[[nodiscard]] Status drainDomain() noexcept;
	/** Release the storage borrow after registered resources have been destroyed. */
	void detachStorage() noexcept;
	/** Stop ordinary domain admission while preserving native cleanup mechanics. */
	void beginShutdown() noexcept;
	/** Retire all native obligations without releasing their owners. */
	[[nodiscard]] Result<TerminalReleasePermit> prepareTerminalRelease() noexcept;
	/** Consume one exact certification before releasing any dependent native owner. */
	[[nodiscard]] Status beginTerminalDisposal(TerminalReleasePermit&& permit) noexcept;
	/** Observe terminal progress without acquiring release authority. */
	[[nodiscard]] TerminalReleaseSnapshot terminalReleaseSnapshot() const noexcept;
	/** Borrow the current certified disposal scope while its provider remains alive. */
	[[nodiscard]] Result<TerminalDisposalAccess> terminalDisposalAccess() const noexcept;
	/** Release registered window owner references while targets and storage remain valid. */
	[[nodiscard]] Status releaseWindowReferences(WindowState& window, WindowId windowId,
												 storage::SubmissionSerial lastUse) noexcept;
	/** Release service-owned native children before storage native payload disposal. */
	[[nodiscard]] Status releaseTerminalChildren() noexcept;
	/** Destroy native roots only after storage releases all native payloads. */
	[[nodiscard]] Status destroyDrained() noexcept;
	/** Report uncertain native acceptance as terminal domain loss. */
	void markLost() noexcept;
	/** Reserve accounting, submit once, and commit before returning presentation authority. */
	[[nodiscard]] Result<AcceptedSubmission>
	submit(WindowState& window, PreparedSubmission&& prepared, std::uint32_t imageIndex) noexcept;
	/** Consume and resolve only the sealed attempt which has not escaped to the queue. */
	[[nodiscard]] Status cancelPrepared(PreparedSubmission&& prepared) noexcept;
	/** Consume the authority on success, pending reconfiguration, and every failure. */
	[[nodiscard]] Result<PresentationResult> present(WindowState& window,
													 PresentableOutput&& output) noexcept;
	/** Poll exact frame fences without a device wait or an unbounded completion scan. */
	[[nodiscard]] Result<ProgressReport> progress(WindowState& window,
												  ProgressBudget budget) noexcept;
	/** Deliver cold attributed events with durable false-sink backpressure. */
	[[nodiscard]] Result<ProgressReport> collectWorkReports(ProgressBudget budget,
															RuntimeEventSink& sink) noexcept;
	/** Canonical bounded domain/window/transfer progress and report delivery. */
	[[nodiscard]] Result<ProgressReport> progress(ProgressBudget budget,
												  RuntimeEventSink& sink) noexcept;
	/** Submit and observe a bounded set of independent transfer jobs without waiting for the GPU.
	 */
	[[nodiscard]] Result<ProgressReport> progressTransfers(ProgressBudget budget = {}) noexcept;
	/** Drain owned transfer work during bootstrap or ordered shutdown only. */
	[[nodiscard]] Status drainTransfers() noexcept;
	/** Admit an exact tagged texture observation; allocation/encoding/submission progress
	 * separately. */
	[[nodiscard]] Result<ReadbackTicket> requestReadback(const ReadbackRequest& request) noexcept;
	/** Move ready owned pixels once, or observe pending/cancelled/failed/consumed state. */
	[[nodiscard]] Result<ReadbackPoll> pollReadback(ReadbackTicket ticket) noexcept;
	[[nodiscard]] Status cancelReadback(ReadbackTicket ticket) noexcept;
	[[nodiscard]] Status releaseReadback(ReadbackTicket ticket) noexcept;
	/** Progress bounded independent readback jobs without a window acquire or CPU wait. */
	[[nodiscard]] Result<ProgressReport> progressReadbacks(ProgressBudget budget = {}) noexcept;
	/** Release caller interests after ordered domain drain or authoritative domain loss. */
	void releaseReadbacks() noexcept;
	/** Resolve independent readbacks during bootstrap/shutdown; ordinary progress never waits. */
	[[nodiscard]] Status drainReadbacks() noexcept;
	/** Wait for exact reusable slot evidence before any frame mutation. */
	[[nodiscard]] Status beginFrame(WindowState& window) noexcept;
	/** Cancel only proven unsubmitted work; accepted and uncertain interests remain retained. */
	[[nodiscard]] Status cancelFrame(WindowState& window, const storage::FrameToken& frame,
									 ViewPortManager& viewports) noexcept;
	/** Observe only whether a borrowed frame view has accepted or uncertain durable work. */
	[[nodiscard]] bool frameWorkEscaped(const WindowState& window,
										const storage::FrameToken& frame) const noexcept;
	/** Acquire a drawable image without publishing submission or presentation authority. */
	[[nodiscard]] Result<FrameAcquisition> acquireFrame(WindowState& window, WindowId id) noexcept;
	/** Encode all admitted viewport and UI work with a prospective access journal. */
	[[nodiscard]] Result<FrameRecordingResult>
	recordFrame(WindowState& window, WindowId id, std::uint32_t imageIndex,
				const PreparedFrame& prepared, ViewPortManager& viewports
#if FLOWUI_CONFIG_DEV_MODE
				,
				devSystems::DevMonitoringAndReporting& monitoring,
				devSystems::WindowFrameKey timingFrame, devSystems::AppTickId tick
#endif
				) noexcept;

	/** Reject a window from another live graphics domain before native access. */
	[[nodiscard]] Status validateWindowDomain(const WindowState& window) noexcept;
	/** Create complete window resources transactionally using the selected host attachment. */
	[[nodiscard]] Status createWindow(WindowState& window, WindowId windowId,
									  const WindowConfig& nativeConfig,
									  const RendererConfig& rendererConfig,
									  const UiConfig& uiConfig, const ResourceConfig& resources,
									  PixelExtent extent, std::uint64_t instanceBytes,
									  std::uint32_t descriptorCapacity, bool allowGrowth) noexcept;
	/** Resolve accepted work before releasing a window's registered resource owners. */
	[[nodiscard]] Status drainWindow(WindowState& window, WindowId windowId
#if FLOWUI_CONFIG_DEV_MODE
									 ,
									 devSystems::DevGpuTiming* timing = nullptr
#endif
									 ) noexcept;
	/** Retire previous target generations using presentation completion evidence. */
	[[nodiscard]] Status collectRetiredTargets(WindowState& window, WindowId windowId) noexcept;
	/** Release eligible window resources and their host attachment, including partial creation. */
	[[nodiscard]] Status releaseWindow(WindowState& window, WindowId windowId,
									   storage::SubmissionSerial lastUse) noexcept;
	/** Replace a drawable target generation while preserving accepted uses and native retirement.
	 */
	[[nodiscard]] Result<bool> requestTargetConfiguration(WindowState& window, WindowId windowId,
														  const WindowConfig& nativeConfig,
														  const RendererConfig& rendererConfig,
														  PixelExtent extent,
														  storage::SubmissionSerial lastUse
#if FLOWUI_CONFIG_DEV_MODE
														  ,
														  devSystems::DevGpuTiming* timing = nullptr
#endif
														  ) noexcept;

#if FLOWUI_CONFIG_DEV_MODE
	/** Connect native timestamp and allocator probes to the shared monitoring/reporting owners. */
	[[nodiscard]] Status
	initializeDiagnostics(devSystems::DevMonitoringAndReporting& monitoring,
						  devSystems::DevTimingRecorder& timingRecorder) noexcept;
	/** Detach borrowed diagnostic callbacks before selected roots and producers are released. */
	void releaseDiagnostics() noexcept;
	/** Publish observation provenance only for the exact storage-committed accepted receipt. */
	[[nodiscard]] Status
	markObservationSubmitted(WindowState& window, const storage::SubmissionToken& receipt,
							 devSystems::DevMonitoringAndReporting& monitoring) noexcept;
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	/** Configure bounded native readback before target creation. */
	[[nodiscard]] Status configureReadback(bool enabled) noexcept;
	/** Admit the selected semantic readback request for one unsubmitted frame. */
	[[nodiscard]] Status beginReadback(
		WindowState& window, WindowId windowId,
		const devSystems::agentic::frame_capture::AgenticFrameCaptureRequest& request) noexcept;
	/** Discard only proven unsubmitted readback interests. */
	void cancelReadback(WindowId windowId, std::uint32_t frameSlot) noexcept;
	/** Retain provisional native buffers before submission acceptance becomes uncertain. */
	void quarantineReadback(WindowState& window, WindowId windowId) noexcept;
#endif

#if FLOWUI_CONFIG_DEV_MODE
	/** Resolve selected observation work after native completion without exposing fences to
	 * consumers. */
	[[nodiscard]] Result<std::uint64_t>
	progressObservations(WindowState& window, WindowId windowId, devSystems::DevGpuTiming& timing,
						 std::uint64_t firstAppTick, std::uint64_t endAppTickExclusive,
						 bool collectTimings, bool completeReadbacks) noexcept;
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	/** Observe retained readback memory and failures without exposing native capture
	 * implementation. */
	[[nodiscard]] RendererReadbackSnapshot readbackSnapshot() const noexcept;
#endif

	/** Selected native recording details never enter the shared viewport contract. */
	struct ViewportRecordingContext {
		VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
		uint32_t frameSlot = 0;
#if FLOWUI_CONFIG_DEV_MODE
		devSystems::DevTimingRecorder* timing = nullptr;
		devSystems::GpuTimingCommandContext* gpuTiming = nullptr;
#endif
	};
	/** Observe the implemented common vocabulary and active device target limits. */
	[[nodiscard]] RendererViewportCapabilities viewportCapabilities() const noexcept;
	/** Validate common coordinate, output, and color settings before resource mutation. */
	[[nodiscard]] Status validateViewport(const ViewPortCreateInfo& settings,
										  PixelExtent extent) const noexcept;
	/** Prepare native common target encoders before core executes semantic callbacks. */
	[[nodiscard]] Status prepareCommonViewport(WindowState& window, ViewPortManager& viewports,
											   const storage::FrameToken& frame) noexcept;
	/** Consume finalized common job packets and register all uses before sealing. */
	[[nodiscard]] Status encodeCommonViewport(ViewPortManager& viewports,
											  const storage::FrameToken& frame) noexcept;
	/** Record the admitted common/native outputs in the selected submission's command buffer. */
	[[nodiscard]] Status recordViewport(ViewPortManager& viewports,
										const ViewportRecordingContext& recording) noexcept;
	/** Discard only an unsubmitted attempt's prospective viewport states. */
	void cancelViewport(ViewPortManager& viewports, uint64_t frameEpoch) noexcept;

	/** Attach a manager to this exact selected graphics domain. */
	[[nodiscard]] Status initializeViewportManager(ViewPortManager& viewports,
												   storage::StorageBinding& binding,
												   WindowId window, uint32_t frames,
												   MissingVisualPolicy policy) noexcept;
	/** Prepare a reusable window-local viewport frame slot after completion evidence. */
	[[nodiscard]] Status beginViewportFrame(ViewPortManager& viewports,
											uint32_t frameSlot) noexcept;
	/** Release a drained viewport manager before its graphics roots or storage disappear. */
	[[nodiscard]] Status destroyViewportManager(ViewPortManager& viewports) noexcept;

private:
	/** Reset the command pool and begin the window or viewport-job recording. */
	[[nodiscard]] Status beginCommandRecording(FrameVk::Frame& frame, WindowId window) noexcept;
	/** Retire presentation on the selected native target with its window attribution. */
	[[nodiscard]] VkResult waitForTargetPresentation(SwapchainGeneration& generation,
												 WindowId window) noexcept;
	[[nodiscard]] Status releaseReadbackOwners() noexcept;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	/** Resolve a timing submission once the service has proved native completion. */
	void resolveIndependentGpuTiming(devSystems::VulkanIndependentGpuQueries& queries) noexcept;
#endif
	[[nodiscard]] TerminalReleaseBinding terminalBinding() const noexcept;
	[[nodiscard]] Status registerOwnedWindow(WindowState& window) noexcept;
	[[nodiscard]] Status retireWindow(WindowState& window, WindowId windowId,
									  bool terminalRelease) noexcept;
	[[nodiscard]] VkResult observeNativeResult(VkResult result) noexcept {
		context_.observeNativeResult(result);
		return result;
	}
	/** Adopt an atomic provider loss observation on the service owner thread, outside storage
	 * locks. */
	void adoptPendingNativeLoss() noexcept;
	WorkReportQueue workReports_{};
	std::vector<std::unique_ptr<VulkanReadbackRecord>> readbacks_{};
	uint64_t nextReadbackIdentity_ = 1, reservedReadbackBytes_ = 0;
	size_t readbackProgressCursor_ = 0;
	WorkReportReservation domainLifecycleReports_{};
	std::vector<WindowState*> activeWindows_{};
	std::vector<WindowState*> ownedWindows_{};
	uint64_t ownedWindowRevision_ = 0;
	uint64_t storageAttachmentGeneration_ = 0;
	uint64_t nativeViewportStorageIdentity_ = 0;
	uint64_t terminalAttempt_ = 0;
	TerminalReleaseState terminalState_{};
	TerminalReleaseSnapshot terminalSnapshot_{};
	std::thread::id ownerThread_ = std::this_thread::get_id();
	bool terminalPreparing_ = false;
	bool terminalChildrenReleased_ = false;
	bool nativeGraphicsRetired_ = false;
	size_t windowProgressCursor_ = 0;
	static void acquisitionLifetime(void* context, const FrameAcquisition* acquisition,
									AcquisitionLifetimeAction action) noexcept;
	[[nodiscard]] Status cancelAcquisition(WindowState& window) noexcept;
	void consumeAcquisition(WindowState& window) noexcept;
	DeviceContext context_{};
	ResourceOps resourceOps_;
	SharedUiByteResources sharedUiResources_{};
	storage::ActiveStorageSystem* storage_ = nullptr;
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::DevMonitoringAndReporting* monitoring_ = nullptr;
	devSystems::DevTimingRecorder* timingRecorder_ = nullptr;
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	std::optional<devSystems::VulkanGpuTiming> gpuTiming_{};
#endif
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
	std::optional<VulkanGpuMemoryProbe> gpuMemoryProbe_{};
#endif
#endif
	RendererRuntimeSnapshot snapshot_{};
	struct PendingTransferCompletion {
		storage::SubmissionToken receipt{};
		VkFence fence = VK_NULL_HANDLE;
		WorkReportReservation reports{};
		WorkReport report{};
		bool accepted = false;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		devSystems::VulkanIndependentGpuQueries gpuQueries{};
#endif
	};
	std::vector<PendingTransferCompletion> pendingTransfers_{};
	size_t transferProgressCursor_ = 0;
	std::atomic_bool nativeLossPending_{false};
};

} // namespace FlowUi::detail::renderer
