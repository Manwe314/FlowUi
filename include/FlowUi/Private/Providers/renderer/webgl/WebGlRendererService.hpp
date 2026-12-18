#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererCompletionProof.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererReadbackTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererRuntimeTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererStorageTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTeardownAuthority.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTransferTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererViewportConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererWorkReports.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/StorageBinding.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/storage/StorageSystemSelection.hpp"
#include "FlowUi/Private/Providers/renderer/webgl/WebGlCanvas.hpp"
#include "FlowUi/Private/Providers/renderer/webgl/WebGlPlatformBridge.hpp"
#include "FlowUi/Private/Providers/renderer/webgl/WebGlRendererFwd.hpp"
#include "FlowUi/Private/Providers/renderer/webgl/WebGlRendererTypes.hpp"
#include "FlowUi/Private/Providers/renderer/webgl/WebGlResourceOps.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/AppConfig.hpp"
#include <GLES3/gl3.h>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace FlowUi::detail::webgl {
namespace renderer = FlowUi::detail::renderer;
namespace render = FlowUi::detail::render;

using WebGlPreparedFrame = WebGlViewportPreparedFrame;

/** Browser presentation and submission authority for the selected FlowStorage domain. */
class RendererService {
public:
	using Manifest = WebGlRendererManifest;
	using GraphicsTypes = Manifest::GraphicsTypes;
	using ResourceOps = webgl::ResourceOps;
	using DeviceContext = WebGlDeviceContext;
	using UiEncoder = WebGlUiEncoder;
	using ViewportRecordingContext = WebGlCommandContext;
	static constexpr uint32_t contractRevision = renderer::rendererServiceContractRevision;

	struct FrameState {
		renderer::WorkReportReservation reports{};
		renderer::WorkReport report{};
		storage::SubmissionToken receipt{};
		uint64_t generation = 0;
		GLsync fence = nullptr;
		bool pending = false;
		bool acquired = false;
	};
	struct WindowState {
		WindowState() noexcept = default;
		WindowState(const WindowState&) = delete;
		WindowState& operator=(const WindowState&) = delete;
		WindowState(WindowState&&) = delete;
		WindowState& operator=(WindowState&&) = delete;
		renderer::WorkReportReservation lifecycleReports{};
		WebGlPlatformBridge::Attachment attachment{};
		std::vector<FrameState> frames;
		std::vector<std::vector<storage::BindingHotRecord>> bindings;
		uint64_t recordedEpoch = 0;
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
		float coverageWidthScale = 1.0f;
		bool analyticCoverage = true;
		bool allowGrowth = true;
		uint32_t pendingOutputs = 0;
		uint32_t preparedOwners = 0;
		bool registered = false;
		bool referencesReleased = false;
		std::optional<PresentMode> pendingConfiguration{};
	};
	/** Owns the one sealed attempt and cancels only proven unsubmitted interests on abandonment. */
	class PreparedSubmission final : public WebGlPreparedFrame {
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
	[[nodiscard]] renderer::ReleaseResult<true> prepareTerminalRelease() noexcept;
	[[nodiscard]] Status beginTerminalDisposal(renderer::TerminalReleasePermit&& permit) noexcept;
	[[nodiscard]] renderer::TerminalReleaseSnapshot terminalReleaseSnapshot() const noexcept;
	[[nodiscard]] Result<renderer::TerminalDisposalAccess> terminalDisposalAccess() const noexcept;
	[[nodiscard]] Status releaseWindowReferences(WindowState&, WindowId,
												 storage::SubmissionSerial) noexcept;
	[[nodiscard]] Status releaseTerminalChildren() noexcept;

	RendererService() noexcept = default;
	~RendererService();
	RendererService(const RendererService&) = delete;
	RendererService& operator=(const RendererService&) = delete;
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
		if (auto status = canvas_.initialize(target.canvasSelector()); !status)
			return unexpectedError(status.error());
		window.attachment = std::move(*attachment);
		snapshot_ = {context_.domainIdentity, context_.deviceEpoch,
					 renderer::RendererDomainState::Ready, false};
		publishDomainEvent();
		return renderer::DomainInitializationState::Ready;
	}
	template <class Bridge, class Platform>
	[[nodiscard]] StepResult<true> attachWindow(Bridge& bridge, Platform& platform,
												const typename Platform::PresentationTarget& target,
												WindowState& window) noexcept {
		if (snapshot_.state != renderer::RendererDomainState::Ready || window.attachment)
			return unexpectedError(
				makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::AppCreateWindow));
		window.windowId = target.identity().window;
		if (const auto owned = trackOwnedWindow(window); !owned)
			return unexpectedError(owned.error());
		typename Bridge::BootstrapContext bootstrap{context_.domainIdentity, context_.deviceEpoch};
		auto attachment = bridge.attach(platform, target, bootstrap);
		if (!attachment)
			return unexpectedError(attachment.error());
		window.attachment = std::move(*attachment);
		return RuntimeStep::Ready;
	}
	/** Advance durable deferred bootstrap ownership without blocking the host. */
	[[nodiscard]] Result<renderer::DomainInitializationState> pollInitialization() noexcept;
	/** Cancel a pending owned bootstrap before host/native target destruction. */
	[[nodiscard]] StepResult<true> cancelInitialization() noexcept;
	[[nodiscard]] renderer::RendererRuntimeSnapshot runtimeSnapshot() const noexcept {
		return snapshot_;
	}
	[[nodiscard]] ResourceOps& resourceOps() noexcept { return operations_; }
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
	[[nodiscard]] StepResult<true> initializeSharedResources() noexcept;
	void releaseSharedResources() noexcept;
	void beginShutdown() noexcept;
	[[nodiscard]] StepResult<true> cancelWindowInitialization(WindowState&, WindowId) noexcept;
	/** Submit bounded CPU-native transfers and deliver only previously executed completion
	 * evidence. */
	[[nodiscard]] Result<renderer::ProgressReport>
	progressTransfers(renderer::ProgressBudget budget) noexcept;
	/** Finish transfer work during owned initialization or domain teardown. */
	[[nodiscard]] Status drainTransfers() noexcept;
	/** One outstanding observation of a retained CPU publication. */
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
	[[nodiscard]] StepResult<true> createWindow(WindowState&, WindowId, const WindowConfig&,
												const RendererConfig&, const UiConfig&,
												const ResourceConfig&, PixelExtent, uint64_t,
												uint32_t, bool) noexcept;
	[[nodiscard]] StepResult<true> drainWindow(WindowState&, WindowId) noexcept;
	[[nodiscard]] Status collectRetiredTargets(WindowState&, WindowId) noexcept;
	[[nodiscard]] Status releaseWindow(WindowState&, WindowId, storage::SubmissionSerial) noexcept;
	[[nodiscard]] Result<bool> requestTargetConfiguration(WindowState&, WindowId,
														  const WindowConfig&,
														  const RendererConfig&, PixelExtent,
														  storage::SubmissionSerial) noexcept;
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
	[[nodiscard]] StepResult<true> beginFrame(WindowState&) noexcept;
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
												const render::PacketTarget&,
												render::RenderInput) noexcept;
	[[nodiscard]] Result<renderer::FrameRecordingResult>
	recordFrame(WindowState&, WindowId, uint32_t, const PreparedFrame&, ViewPortManager&) noexcept;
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
	/** Draw a common viewport into the selected frame slot before sampling it in the UI. */
	[[nodiscard]] Status drawViewport(const render::RenderPacket& packet,
									  const std::array<float, 4>& clearColor,
									  storage::ImageHandle destination) noexcept;
	void cancelViewport(ViewPortManager&, uint64_t) noexcept;
	[[nodiscard]] StepResult<true> initializeViewportManager(ViewPortManager&,
															 storage::StorageBinding&, WindowId,
															 uint32_t,
															 MissingVisualPolicy) noexcept;
	[[nodiscard]] Status destroyViewportManager(ViewPortManager&) noexcept;
	[[nodiscard]] Status beginViewportFrame(ViewPortManager&, uint32_t) noexcept;

private:
	[[nodiscard]] Status trackOwnedWindow(WindowState& window) noexcept;
	[[nodiscard]] Status applyBindings(WindowState&,
									   const storage::PreparedTextureBindings&) noexcept;
	[[nodiscard]] bool completed(FrameState& frame) noexcept;
	[[nodiscard]] Result<storage::SubmissionToken>
	submitWork(WindowState& window, PreparedSubmission&& submission,
			   std::optional<uint32_t> presentationSlot) noexcept;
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
	WebGlCanvas canvas_{};
	renderer::ReadbackTicket readbackTicket_{};
	renderer::ReadbackPoll readback_{};
	uint64_t nextReadback_ = 1;
	WebGlPlatformBridge::Attachment pendingAttachment_{};
	platform::BrowserPlatformProviderService* pendingPlatform_ = nullptr;
	platform::BrowserPlatformProviderService::PresentationTarget pendingTarget_{};
	WindowState* pendingWindow_ = nullptr;
	ResourceOps operations_{};
	DeviceContext context_{};
	renderer::RendererRuntimeSnapshot snapshot_{};
	storage::ActiveStorageSystem* storage_ = nullptr;
	std::vector<WindowState*> windows_;
	std::vector<WindowState*> ownedWindows_;
	renderer::TerminalReleaseState terminalState_{};
	renderer::TerminalReleaseSnapshot terminalSnapshot_{};
	uint64_t terminalAttempt_ = 0;
	uint64_t storageAttachmentGeneration_ = 0;
	uint64_t ownedWindowRevision_ = 0;
	bool terminalPreparing_ = false;
	bool terminalDisposing_ = false;
	bool terminalChildrenReleased_ = false;
	bool graphicsRetirementProven_ = false;
	bool nativeLossObserved_ = false;
	bool nativeWorkMayHaveEscaped_ = false;
	struct PendingTransfer {
		renderer::WorkReportReservation reports{};
		renderer::WorkReport report{};
		storage::SubmissionToken receipt{};
		bool terminalRetired = false;
	};
	renderer::WorkReportQueue workReports_{};
	renderer::WorkReportReservation domainLifecycle_{};
	std::vector<PendingTransfer> pendingTransfers_;
	storage::UploadTicket fallbackUpload_{};
	storage::BlobHandle fallbackUploadBlob_{};
	storage::ImageHandle fallbackImage_{};
	storage::ImageViewHandle fallbackView_{};
	storage::SamplerHandle fallbackSampler_{};
	storage::TextureHandle fallbackTexture_{};
	bool collectHardwareName_ = false;
	size_t windowProgressCursor_ = 0;
	uint64_t pendingFrameCount_ = 0;
};
} // namespace FlowUi::detail::webgl

#include "FlowUi/Private/Providers/renderer/webgl/WebGlViewportController.hpp"
