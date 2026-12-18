#pragma once

#include "../RecordingResourceOps.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererCompletionProof.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererReadbackTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererRuntimeTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererStorageTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTeardownAuthority.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTransferTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererViewportConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererWorkReports.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/StorageBinding.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/storage/StorageSystemSelection.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/AppConfig.hpp"
#include "RecordingPlatformBridge.hpp"
#include "RecordingRendererFwd.hpp"
#include "RecordingRendererTypes.hpp"
#if defined(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
#include "CpuNativeViewport.hpp"
#endif
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/timing/DevTimingTypes.hpp"
#endif

namespace FlowUi::devSystems {
class DevMonitoringAndReporting;
class DevTimingRecorder;
class DevGpuTiming;
namespace tooling {
struct DevOverlayCommandBuffer;
}
namespace agentic::frame_capture {
struct AgenticFrameCaptureRequest;
}
} // namespace FlowUi::devSystems
namespace FlowUi::test::recording_resources {
namespace renderer = FlowUi::detail::renderer;
namespace render = FlowUi::detail::render;

/** One owned semantic execution trace; no rasterized pixels are advertised. */
struct CommandTrace {
	std::vector<render::RenderPrimitive> primitives;
	std::vector<render::ClipInterval> clipIntervals;
	std::vector<render::PacketResource> resources;
	ViewportId viewport{};
	bool offscreen = false;
	storage::SubmissionToken receipt{};
	PixelExtent extent{};
	WindowId window = InvalidWindowId;
	uint64_t targetGeneration = 0;
	uint64_t frameEpoch = 0;
	uint64_t appTick = 0;
	bool presented = false;
	bool completed = false;
	uint32_t resourceRootCount = 0;
	float coverageWidthScale = 1.0f;
	bool analyticCoverage = true;
	bool useBuildResources = true;
};

using RecordingPreparedFrame = RecordingViewportPreparedFrame;

#if defined(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
/** The optional CPU viewport role has no pass or command-buffer types. */
struct CpuNativeViewportApi {
	using Renderer = RendererService;
	using GraphicsTypes = recording_resources::GraphicsTypes;
	static constexpr uint32_t contractRevision = renderer::nativeViewportContractRevision;
	explicit CpuNativeViewportApi(const RendererService& service) noexcept : service_(service) {}
	[[nodiscard]] Result<cpu::NativeResources>
	getNativeResources(const ViewPortManager& manager) const noexcept;
	[[nodiscard]] bool nativeViewportsAvailable() const noexcept;

private:
	const RendererService& service_;
};
#endif

/** Complete deterministic CPU execution provider for the actual FlowUi library. */
class RendererService {
public:
	using Manifest = SelectedRecordingRendererManifest;
#if defined(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
	using NativeViewportApi = CpuNativeViewportApi;
#endif
	using GraphicsTypes = Manifest::GraphicsTypes;
	using ResourceOps = recording_resources::ResourceOps;
	using DeviceContext = RecordingDeviceContext;
	using UiEncoder = RecordingUiEncoder;
	using ViewportRecordingContext = RecordingCommandContext;
	static constexpr uint32_t contractRevision = renderer::rendererServiceContractRevision;

	struct FrameState {
		renderer::WorkReportReservation presentationReport{};
		storage::SubmissionToken presentationReceipt{};
		renderer::WorkReportReservation reports{};
		renderer::WorkReport report{};
		storage::SubmissionToken receipt{};
		uint64_t traceIndex = 0;
		bool pending = false;
		bool acquired = false;
		bool acquisitionReady = false;
		bool acquisitionPending = false;
		bool presentationPending = false;
		bool presentationReady = false;
	};
	struct WindowState {
		WindowState() noexcept = default;
		WindowState(const WindowState&) = delete;
		WindowState& operator=(const WindowState&) = delete;
		WindowState(WindowState&&) = delete;
		WindowState& operator=(WindowState&&) = delete;
		renderer::WorkReportReservation lifecycleReports{};
		RecordingPlatformBridge::Attachment attachment{};
		std::vector<FrameState> frames;
		std::vector<std::vector<storage::BindingHotRecord>> bindings;
		std::unique_ptr<CommandTrace> recorded;
		UiEncoder encoder{};
		RendererService* acquisitionOwner = nullptr;
		const renderer::FrameAcquisition* acquisitionCapability = nullptr;
		PixelExtent extent{};
		PixelExtent requestedExtent{};
		WindowId windowId = InvalidWindowId;
		uint64_t domainIdentity = 0;
		uint64_t deviceEpoch = 0;
		uint64_t generation = 0;
		uint64_t attemptEpoch = 0;
		uint64_t acceptedFrameEpoch = 0;
		uint64_t uncertainFrameEpoch = 0;
		uint64_t canceledFrameEpoch = 0;
		uint32_t currentFrame = 0;
		PresentMode presentMode = PresentMode::Fifo;
		uint64_t initialInstanceBytes = 0;
		uint64_t lastSubmissionSerial = 0;
		uint64_t boundEpoch = 0;
		uint64_t retiredGeneration = 0;
		uint32_t descriptorCapacity = 0;
		uint32_t resourceRootCount = 0;
		float coverageWidthScale = 1.0f;
		bool analyticCoverage = true;
		bool useBuildResources = true;
		bool allowGrowth = true;
		uint32_t pendingOutputs = 0;
		uint32_t pendingPresentations = 0;
		uint32_t preparedOwners = 0;
		bool registered = false;
		bool referencesReleased = false;
		std::optional<PresentMode> pendingConfiguration{};
		bool acquisitionRetirementProven = false;
		bool presentationRetirementProven = false;
		renderer::RetirementAssurance retirementAssurance = renderer::RetirementAssurance::Exact;
	};
	/** Owns the one sealed attempt and cancels only proven unsubmitted interests on abandonment. */
	class PreparedSubmission final : public RecordingPreparedFrame {
	public:
		PreparedSubmission() noexcept = default;
		~PreparedSubmission() noexcept;
		PreparedSubmission(PreparedSubmission&& other) noexcept;
		PreparedSubmission& operator=(PreparedSubmission&& other) noexcept;
		PreparedSubmission(const PreparedSubmission&) = delete;
		PreparedSubmission& operator=(const PreparedSubmission&) = delete;
		[[nodiscard]] const storage::FrameReadLease& readLease() const noexcept { return lease_; }

	private:
		friend class RendererService;
		RendererService* owner_ = nullptr;
		WindowState* window_ = nullptr;
		ViewPortManager* viewports_ = nullptr;
		storage::FrameToken frame_{};
		storage::FrameReadLease lease_{};
		uint64_t targetGeneration_ = 0;
		uint64_t deviceEpoch_ = 0;
		bool jobsOnly_ = false;
		renderer::WorkReportReservation reports_{};
		mutable renderer::WorkReport report_{};
		std::vector<render::RenderPacket> layers_{};
	};
	using PreparedFrame = PreparedSubmission;
	class PresentableOutput {
	public:
		PresentableOutput() noexcept = default;
		~PresentableOutput() noexcept;
		PresentableOutput(PresentableOutput&& other) noexcept;
		PresentableOutput& operator=(PresentableOutput&& other) noexcept;
		PresentableOutput(const PresentableOutput&) = delete;
		PresentableOutput& operator=(const PresentableOutput&) = delete;
		[[nodiscard]] explicit operator bool() const noexcept { return owner_ != nullptr; }

	private:
		friend class RendererService;
		void reset() noexcept;
		RendererService* owner_ = nullptr;
		WindowState* window_ = nullptr;
		storage::SubmissionToken receipt_{};
		uint64_t targetGeneration_ = 0;
		uint64_t deviceEpoch_ = 0;
		bool presented_ = false;
	};
	struct AcceptedSubmission {
		PresentableOutput output{};
		storage::SubmissionToken receipt{};
	};
	/** Faults are evaluated at real retirement/release boundaries without allocating. */
	enum class TerminalBoundary : uint8_t {
		Graphics,
		Acquisition,
		Presentation,
		Cancellation,
		WindowReferences,
		ProviderChildren,
		TargetRelease,
		RootRelease,
		WindowCreation,
		Submission,
		Count
	};
	void setTerminalFault(TerminalBoundary boundary, uint32_t failures = UINT32_MAX,
						  WindowId window = InvalidWindowId, uint32_t successfulCalls = 0) noexcept;
	void clearTerminalFaults() noexcept;
	/** Set the existing attempt counter for overflow tests, invalidating any unconsumed permit. */
	[[nodiscard]] Status setTerminalAttemptForTesting(uint64_t attempt) noexcept;
	/** Observe actual deterministic retirement-boundary invocations, including failed attempts. */
	[[nodiscard]] uint64_t terminalBoundaryCallCount(TerminalBoundary boundary) const noexcept {
		const auto index = static_cast<size_t>(boundary);
		return index < terminalBoundaryCalls_.size() ? terminalBoundaryCalls_[index] : 0;
	}
	/** Model negotiated resource-retirement assurance before closing admission. */
	void setRetirementAssuranceForTesting(renderer::RetirementAssurance assurance) noexcept;
	/** Model a compatibility fallback affecting one target among otherwise exact targets. */
	[[nodiscard]] Status
	setWindowRetirementAssuranceForTesting(WindowId window,
										   renderer::RetirementAssurance assurance) noexcept;
	/** Trusted deterministic native-loss observation, independent of logical domain stop. */
	void observeNativeLossForTesting(FlowUiError cause = {}) noexcept;
	[[nodiscard]] Result<renderer::TerminalReleasePermit> prepareTerminalRelease() noexcept;
	[[nodiscard]] Status beginTerminalDisposal(renderer::TerminalReleasePermit&& permit) noexcept;
	[[nodiscard]] renderer::TerminalReleaseSnapshot terminalReleaseSnapshot() const noexcept;
	[[nodiscard]] Result<renderer::TerminalDisposalAccess> terminalDisposalAccess() const noexcept;
	[[nodiscard]] Status releaseWindowReferences(WindowState&, WindowId,
												 storage::SubmissionSerial) noexcept;
	[[nodiscard]] Status releaseTerminalChildren() noexcept;

	RendererService() noexcept;
	~RendererService();
	RendererService(const RendererService&) = delete;
	RendererService& operator=(const RendererService&) = delete;
	/** Observe the live fixture through the linked actual-library instance. */
	[[nodiscard]] static RendererService* activeService() noexcept { return active_; }
	/** Arm actual recording-native allocation checkpoints before App initialization. */
	static void failNextServiceResourceCheckpoint(uint64_t countdown) noexcept {
		nextResourceFailureCountdown_ = countdown;
	}
	/** Reject the next real storage-attachment boundary before acquiring its borrow. */
	static void failNextStorageAttachmentForTesting() noexcept { nextStorageAttachFailure_ = true; }
	/** Stop shared-resource startup after the initial upload has a committed native receipt. */
	static void failNextInitialUploadAfterAcceptanceForTesting() noexcept {
		nextInitialUploadFailure_ = true;
	}
	/** Manually reveal ordered CPU execution completion for deterministic conformance. */
	void advanceCompletions(uint32_t maximum = UINT32_MAX) noexcept;
	/** Exercise asynchronous host decisions without inventing acquired images or completion proof.
	 */
	void setNextAcquisitionState(renderer::FrameAcquisitionState state) noexcept {
		nextAcquisitionState_ = state;
	}
	void deferNextPresentation() noexcept { deferNextPresentation_ = true; }
	void advancePresentations() noexcept;
	/** Send an observation through normal sequenced delivery, independently of native progress. */
	[[nodiscard]] Status publishForTesting(renderer::RuntimeEvent event) noexcept {
		auto reporting = workReports_.reserve(1);
		if (!reporting)
			return unexpectedError(reporting.error());
		reporting->publish(std::move(event));
		return {};
	}
	[[nodiscard]] uint64_t acquisitionCleanupCount() const noexcept {
		return acquisitionCleanupCount_;
	}
	[[nodiscard]] uint32_t pendingPresentationCount() const noexcept;
	/** Borrow the actual fixture state for conformance checks; release invalidates this pointer. */
	[[nodiscard]] WindowState* windowForTesting(WindowId id) noexcept;
	[[nodiscard]] std::span<const std::unique_ptr<CommandTrace>> traces() const noexcept {
		return traces_;
	}

	template <class Bridge, class Platform>
	[[nodiscard]] Result<renderer::DomainInitializationState>
	initializeDomain(Bridge& bridge, Platform& platform,
					 const typename Platform::PresentationTarget& target, WindowState& window,
					 const AppConfig& config) noexcept {
		if (snapshot_.state != renderer::RendererDomainState::Uninitialized)
			return unexpectedError(
				makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppInitialize));
		if (!operations_.ready())
			return unexpectedError(
				makeError(ErrorCode::IdentitySpaceExhausted, ErrorSite::AppInitialize));
		window.windowId = target.identity().window;
		if (const auto owned = trackOwnedWindow(window); !owned)
			return unexpectedError(owned.error());
		auto lifecycle = workReports_.reserve(5);
		if (!lifecycle)
			return unexpectedError(lifecycle.error());
		domainLifecycle_ = std::move(*lifecycle);
		auto requirements = bridge.queryRequirements(platform, target);
		if (!requirements)
			return unexpectedError(requirements.error());
		context_ = {operations_.domainIdentity(), operations_.deviceEpoch()};
#if defined(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
		context_.nativeViewportService = this;
#endif
		typename Bridge::BootstrapContext bootstrap{context_.domainIdentity, context_.deviceEpoch};
		auto attachment = bridge.attach(platform, target, bootstrap);
		if (!attachment)
			return unexpectedError(attachment.error());
		if (config.renderer.initializationModel == RendererInitializationModel::Deferred) {
			pendingAttachment_ = std::move(*attachment);
			pendingWindow_ = &window;
			pendingPlatform_ = &platform;
			pendingTarget_ = target;
			snapshot_ = {context_.domainIdentity, context_.deviceEpoch,
						 renderer::RendererDomainState::Initializing, false};
			publishDomainEvent();
			return renderer::DomainInitializationState::Pending;
		}
		window.attachment = std::move(*attachment);
		snapshot_ = {context_.domainIdentity, context_.deviceEpoch,
					 renderer::RendererDomainState::Ready, false};
		publishDomainEvent();
		return renderer::DomainInitializationState::Ready;
	}
	template <class Bridge, class Platform>
	[[nodiscard]] Status attachWindow(Bridge& bridge, Platform& platform,
									  const typename Platform::PresentationTarget& target,
									  WindowState& window) noexcept {
		if (snapshot_.state != renderer::RendererDomainState::Ready || window.attachment)
			return unexpectedError(
				makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::AppCreateWindow));
		window.windowId = target.identity().window;
		if (const auto owned = trackOwnedWindow(window); !owned)
			return owned;
		typename Bridge::BootstrapContext bootstrap{context_.domainIdentity, context_.deviceEpoch};
		auto attachment = bridge.attach(platform, target, bootstrap);
		if (!attachment)
			return unexpectedError(attachment.error());
		window.attachment = std::move(*attachment);
		return {};
	}
	/** Advance durable deferred bootstrap ownership without blocking the host. */
	[[nodiscard]] Result<renderer::DomainInitializationState> pollInitialization() noexcept;
	/** Cancel a pending owned bootstrap before host/native target destruction. */
	[[nodiscard]] Status cancelInitialization() noexcept;
	[[nodiscard]] renderer::RendererRuntimeSnapshot runtimeSnapshot() const noexcept {
		return snapshot_;
	}
	/** Observe the next App storage-construction argument boundary without instance state. */
	static void observeNextStorageConstructionForTesting(void (*observer)() noexcept) noexcept {
		nextStorageConstructionObserver_ = observer;
	}
	[[nodiscard]] ResourceOps& resourceOps() noexcept {
		if (const auto observer = std::exchange(nextStorageConstructionObserver_, nullptr))
			observer();
		return operations_;
	}
	/** Accept the selected package's empty typed options before root initialization. */
	[[nodiscard]] Status configureOptions(const Manifest::Options&) noexcept {
		if (snapshot_.state != renderer::RendererDomainState::Uninitialized)
			return unexpectedError(
				makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::AppInitialize));
		return {};
	}
	[[nodiscard]] DeviceContext& deviceContext() noexcept { return context_; }
	[[nodiscard]] Status attachStorage(storage::ActiveStorageSystem& storage) noexcept;
	void detachStorage() noexcept;
	[[nodiscard]] Status initializeSharedResources() noexcept;
	void releaseSharedResources() noexcept;
	void beginShutdown() noexcept;
	[[nodiscard]] Status drainDomain() noexcept;
	/** Submit bounded CPU-native transfers and deliver only previously executed completion
	 * evidence. */
	[[nodiscard]] Result<renderer::ProgressReport>
	progressTransfers(renderer::ProgressBudget budget) noexcept;
	/** Finish transfer work during owned initialization or domain teardown. */
	[[nodiscard]] Status drainTransfers() noexcept;
	/** Pixel capture is explicitly unsupported by this nonvisual recording package. */
	[[nodiscard]] Result<renderer::ReadbackTicket>
	requestReadback(const renderer::ReadbackRequest&) noexcept;
	[[nodiscard]] Result<renderer::ReadbackPoll> pollReadback(renderer::ReadbackTicket) noexcept;
	[[nodiscard]] Status cancelReadback(renderer::ReadbackTicket) noexcept;
	[[nodiscard]] Status releaseReadback(renderer::ReadbackTicket) noexcept;
	[[nodiscard]] Status destroyDrained() noexcept;
	/** Retain the first checked failure for this domain independently of report collection. */
	void markLost(FlowUiError cause = {}) noexcept;
	[[nodiscard]] renderer::RendererHardwareSnapshot hardwareSnapshot() const noexcept;
	void configureDiagnostics(bool gpuTiming, bool gpuMemory) noexcept;
	[[nodiscard]] Status createWindow(WindowState&, WindowId, const WindowConfig&,
									  const RendererConfig&, const UiConfig&, const ResourceConfig&,
									  PixelExtent, uint64_t, uint32_t, bool) noexcept;
	[[nodiscard]] Status drainWindow(WindowState&, WindowId
#if FLOWUI_CONFIG_DEV_MODE
									 ,
									 devSystems::DevGpuTiming* timing = nullptr
#endif
									 ) noexcept;
	[[nodiscard]] Status collectRetiredTargets(WindowState&, WindowId) noexcept;
	[[nodiscard]] Status releaseWindow(WindowState&, WindowId, storage::SubmissionSerial) noexcept;
	[[nodiscard]] Result<bool> requestTargetConfiguration(WindowState&, WindowId,
														  const WindowConfig&,
														  const RendererConfig&, PixelExtent,
														  storage::SubmissionSerial
#if FLOWUI_CONFIG_DEV_MODE
														  ,
														  devSystems::DevGpuTiming* timing = nullptr
#endif
														  ) noexcept;
	[[nodiscard]] PixelExtent targetExtent(const WindowState& window) const noexcept {
		return window.extent;
	}
	[[nodiscard]] renderer::RendererTargetSnapshot
	targetSnapshot(const WindowState& window) const noexcept;
	[[nodiscard]] uint32_t frameSlot(const WindowState& window) const noexcept {
		return window.currentFrame;
	}
	[[nodiscard]] bool drawable(const WindowState& window) const noexcept {
		return window.registered && !window.pendingConfiguration &&
			   window.requestedExtent.drawable() && window.extent.drawable();
	}
	[[nodiscard]] PresentMode presentationMode(const WindowState& window) const noexcept {
		return window.presentMode;
	}
	[[nodiscard]] Status advanceFrame(WindowState& window) noexcept;
	[[nodiscard]] UiEncoder& uiEncoder(WindowState& window) noexcept { return window.encoder; }
	[[nodiscard]] const UiEncoder& uiEncoder(const WindowState& window) const noexcept {
		return window.encoder;
	}
	[[nodiscard]] Status beginFrame(WindowState&) noexcept;
	[[nodiscard]] Result<renderer::FrameAcquisition> acquireFrame(WindowState&, WindowId) noexcept;
	[[nodiscard]] Status cancelFrame(WindowState&, const storage::FrameToken&,
									 ViewPortManager&) noexcept;
	[[nodiscard]] bool frameWorkEscaped(const WindowState& window,
										const storage::FrameToken& frame) const noexcept {
		return frame && frame.window == window.windowId && storage_ &&
			   frame.domainIdentity == storage_->storageDomainIdentity() &&
			   (frame.epoch <= window.acceptedFrameEpoch ||
				frame.epoch == window.uncertainFrameEpoch);
	}
	[[nodiscard]] Result<PreparedFrame> prepare(WindowState&, ViewPortManager&,
												const storage::FrameToken&,
												const render::PacketTarget&, render::RenderInput
#if FLOWUI_CONFIG_DEV_MODE
												,
												devSystems::DevTimingRecorder*
#endif
												) noexcept;
	[[nodiscard]] Result<renderer::FrameRecordingResult>
	recordFrame(WindowState&, WindowId, uint32_t, const PreparedFrame&, ViewPortManager&
#if FLOWUI_CONFIG_DEV_MODE
				,
				devSystems::DevMonitoringAndReporting&, devSystems::WindowFrameKey,
				devSystems::AppTickId
#endif
				) noexcept;
	[[nodiscard]] Result<AcceptedSubmission> submit(WindowState&, PreparedSubmission&&,
													uint32_t) noexcept;
	[[nodiscard]] Status cancelPrepared(PreparedSubmission&&) noexcept;
	/** Seal a viewport-only attempt without acquiring any presentation image. */
	[[nodiscard]] Result<PreparedFrame> prepareJobs(WindowState&, ViewPortManager&,
													const storage::FrameToken&) noexcept;
	/** Record only demanded offscreen producers for the sealed job. */
	[[nodiscard]] Result<renderer::FrameRecordingResult>
	recordJobs(WindowState&, const PreparedFrame&, ViewPortManager&) noexcept;
	/** Accept a job and publish its completion receipt without presentation authority. */
	[[nodiscard]] Result<storage::SubmissionToken> submitJobs(WindowState&,
															  PreparedFrame&&) noexcept;
	[[nodiscard]] Result<renderer::PresentationResult> present(WindowState&,
															   PresentableOutput&&) noexcept;
	[[nodiscard]] Result<renderer::ProgressReport> progress(WindowState&,
															renderer::ProgressBudget) noexcept;
	/** Deliver durable runtime events without transferring or implying native completion authority.
	 */
	[[nodiscard]] Result<renderer::ProgressReport>
	collectWorkReports(renderer::ProgressBudget budget, renderer::RuntimeEventSink& sink) noexcept {
		return workReports_.collect(budget, sink);
	}
	[[nodiscard]] Result<renderer::ProgressReport>
	progress(renderer::ProgressBudget budget, renderer::RuntimeEventSink& sink) noexcept;

	[[nodiscard]] renderer::RendererViewportCapabilities viewportCapabilities() const noexcept;
	[[nodiscard]] Status validateViewport(const ViewPortCreateInfo&, PixelExtent) const noexcept;

	[[nodiscard]] Status prepareCommonViewport(WindowState&, ViewPortManager&,
											   const storage::FrameToken&) noexcept;
	[[nodiscard]] Status encodeCommonViewport(ViewPortManager&,
											  const storage::FrameToken&) noexcept;
	[[nodiscard]] Status recordViewport(ViewPortManager&, const ViewportRecordingContext&) noexcept;
	void cancelViewport(ViewPortManager&, uint64_t) noexcept;
	[[nodiscard]] Status initializeViewportManager(ViewPortManager&, storage::StorageBinding&,
												   WindowId, uint32_t,
												   MissingVisualPolicy) noexcept;
	[[nodiscard]] Status destroyViewportManager(ViewPortManager&) noexcept;
	[[nodiscard]] Status beginViewportFrame(ViewPortManager&, uint32_t) noexcept;

#if FLOWUI_CONFIG_DEV_MODE
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** Report actual app-wide owned CPU trace backing separately from per-window payloads. */
	void appendDomainMemorySamples(devSystems::MemorySampleSink& sink) const noexcept;
	/** Report per-window slot, binding and in-progress trace backing. */
	void appendWindowMemorySamples(const WindowState& window, devSystems::MemorySampleSink& sink,
								   const PreparedFrame* prepared) const noexcept;
#endif
	[[nodiscard]] Status initializeDiagnostics(devSystems::DevMonitoringAndReporting&,
											   devSystems::DevTimingRecorder&) noexcept;
	[[nodiscard]] Status markObservationSubmitted(WindowState&, const storage::SubmissionToken&,
												  devSystems::DevMonitoringAndReporting&) noexcept;
	[[nodiscard]] Result<uint64_t> progressObservations(WindowState&, WindowId,
														devSystems::DevGpuTiming&, uint64_t,
														uint64_t, bool, bool) noexcept;
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	[[nodiscard]] Status configureReadback(bool) noexcept;
	[[nodiscard]] Status
	beginReadback(WindowState&, WindowId,
				  const devSystems::agentic::frame_capture::AgenticFrameCaptureRequest&) noexcept;
	void cancelReadback(WindowId, uint32_t) noexcept;
	void quarantineReadback(WindowState&, WindowId) noexcept;
	[[nodiscard]] renderer::RendererReadbackSnapshot readbackSnapshot() const noexcept {
		return {0, readbackFailures_};
	}
#endif
	/** Stage a deep-owned semantic viewport trace before its frame is admitted. */
	[[nodiscard]] Status recordViewportTrace(const detail::render::RenderPacket& packet,
											 ViewportId viewport,
											 uint64_t targetGeneration) noexcept;
	/** Publish only traces whose enclosing submission was committed to storage. */
	void acceptViewportTraces(WindowId window, uint64_t epoch,
							  storage::SubmissionToken receipt) noexcept;
	/** Discard a proven unsubmitted attempt without touching accepted traces. */
	void cancelViewportTraces(WindowId window, uint64_t epoch) noexcept;

private:
	[[nodiscard]] Status trackOwnedWindow(WindowState& window) noexcept;
	[[nodiscard]] Status terminalBoundary(TerminalBoundary boundary,
										  WindowId window = InvalidWindowId) noexcept;
	void traceLifecycle(LifecycleEventKind kind,
						const WindowState* window = nullptr) const noexcept;
	[[nodiscard]] Status applyBindings(WindowState&,
									   const storage::PreparedTextureBindings&) noexcept;
	void completePresentation(WindowState& window, FrameState& frame) noexcept;
	[[nodiscard]] Status applyConfiguration(WindowState& window, PresentMode mode,
										   renderer::WorkReportReservation& reporting) noexcept;
	[[nodiscard]] Result<renderer::FrameRecordingResult>
	recordingFailure(const PreparedFrame& prepared, FlowUiError error) noexcept;
	void publishDomainEvent() noexcept;
	void publishWindowEvent(WindowState& window,
							renderer::TargetAvailability availability) noexcept;
	static void acquisitionLifetime(void* context, const renderer::FrameAcquisition* acquisition,
									renderer::AcquisitionLifetimeAction action) noexcept;
	void cancelAcquisition(WindowState& window) noexcept;
	[[nodiscard]] Status cancelOwner(PreparedSubmission&) noexcept;
	[[nodiscard]] Status validateWindow(const WindowState&, WindowId) const noexcept;
	[[nodiscard]] static renderer::TransferExecutionResult
	executeTransfer(void*, TransferPayload&, storage::SubmissionToken) noexcept;
	inline static RendererService* active_ = nullptr;
	inline static uint64_t nextResourceFailureCountdown_ = 0;
	inline static bool nextStorageAttachFailure_ = false;
	inline static void (*nextStorageConstructionObserver_)() noexcept = nullptr;
	inline static bool nextInitialUploadFailure_ = false;
	RecordingPlatformBridge::Attachment pendingAttachment_{};
	RecordingPlatformProviderService* pendingPlatform_ = nullptr;
	RecordingPlatformProviderService::PresentationTarget pendingTarget_{};
	WindowState* pendingWindow_ = nullptr;
	ResourceOps operations_{};
	DeviceContext context_{};
	renderer::RendererRuntimeSnapshot snapshot_{};
	storage::ActiveStorageSystem* storage_ = nullptr;
	std::vector<WindowState*> windows_;
	std::vector<WindowState*> ownedWindows_;
	renderer::TerminalReleaseState terminalState_{};
	renderer::TerminalReleaseSnapshot terminalSnapshot_{};
	struct TerminalFault {
		WindowId window = InvalidWindowId;
		uint32_t failures = 0;
		uint32_t successfulCalls = 0;
	};
	std::array<TerminalFault, static_cast<size_t>(TerminalBoundary::Count)> terminalFaults_{};
	std::array<uint64_t, static_cast<size_t>(TerminalBoundary::Count)> terminalBoundaryCalls_{};
	uint64_t terminalAttempt_ = 0;
	uint64_t storageAttachmentGeneration_ = 0;
	uint64_t ownedWindowRevision_ = 0;
	bool terminalPreparing_ = false;
	bool terminalDisposing_ = false;
	bool terminalChildrenReleased_ = false;
	bool graphicsRetirementProven_ = false;
	bool nativeLossObserved_ = false;
	bool nativeWorkMayHaveEscaped_ = false;
	renderer::RetirementAssurance retirementAssurance_ = renderer::RetirementAssurance::Exact;
	std::vector<std::unique_ptr<CommandTrace>> traces_;
	std::vector<std::unique_ptr<CommandTrace>> pendingViewportTraces_;
	struct PendingTransfer {
		renderer::WorkReportReservation reports{};
		renderer::WorkReport report{};
		storage::SubmissionToken receipt{};
		bool terminalRetired = false;
	};
	renderer::WorkReportQueue workReports_{};
	renderer::WorkReportReservation domainLifecycle_{};
	std::vector<PendingTransfer> pendingTransfers_;
	storage::BlobHandle fallbackUploadBlob_{};
	storage::ImageHandle fallbackImage_{};
	storage::ImageViewHandle fallbackView_{};
	storage::SamplerHandle fallbackSampler_{};
	storage::TextureHandle fallbackTexture_{};
	uint64_t readyThroughSerial_ = 0;
	size_t revealedTraceCount_ = 0;
	uint64_t readbackFailures_ = 0;
	bool gpuMemoryRequested_ = false;
	size_t windowProgressCursor_ = 0;
	uint64_t pendingFrameCount_ = 0;
	uint64_t acquisitionCleanupCount_ = 0;
	uint32_t pendingPresentationCount_ = 0;
	renderer::FrameAcquisitionState nextAcquisitionState_ = renderer::FrameAcquisitionState::Ready;
	bool deferNextPresentation_ = false;
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::DevMonitoringAndReporting* monitoring_ = nullptr;
	devSystems::DevTimingRecorder* timingRecorder_ = nullptr;
#endif
};
} // namespace FlowUi::test::recording_resources

#include "RecordingViewportController.hpp"
