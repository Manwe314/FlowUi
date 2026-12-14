#pragma once

#include "../RecordingResourceOps.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererServiceRuntimeConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererServiceWorkConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererStorageBridgeConcept.hpp"
#include "FlowUi/Private/Core/providerSelection/storage/StorageSystemSelection.hpp"
#include "H04StorageBridgeContractTests.hpp"

#include <array>
#include <type_traits>

namespace FlowUi::test::h04_service_contract {
namespace renderer = detail::renderer;
namespace storage = detail::storage;
namespace render = detail::render;
namespace recording = recording_resources;

/** Declaration-only interfaces isolate the contract from provider implementation and drivers. */
struct StableWindow {
	StableWindow() noexcept = default;
	~StableWindow() noexcept = default;
	StableWindow(const StableWindow&) = delete;
	StableWindow& operator=(const StableWindow&) = delete;
	StableWindow(StableWindow&&) = delete;
	StableWindow& operator=(StableWindow&&) = delete;
};

template <typename State = StableWindow>
struct WindowFixture {
	struct Manifest {
		static constexpr bool mayDeferWindowAttach = false;
		static constexpr bool mayDeferWindowCreation = false;
		static constexpr bool mayDeferViewportInitialization = false;
		static constexpr bool mayDeferWindowCancel = false;
		static constexpr bool mayDeferFrameStart = false;
		static constexpr bool mayDeferWindowDrain = false;
	};
	using WindowState = State;
	[[nodiscard]] Status createWindow(WindowState&, WindowId, const WindowConfig&,
									  const RendererConfig&, const UiConfig&, const ResourceConfig&,
									  PixelExtent, uint64_t, uint32_t, bool) noexcept;
	[[nodiscard]] Status drainWindow(WindowState&, WindowId
#if FLOW_UI_DEV_MODE
									 ,
									 devSystems::DevGpuTiming* = nullptr
#endif
									 ) noexcept;
	[[nodiscard]] Status collectRetiredTargets(WindowState&, WindowId) noexcept;
	[[nodiscard]] Status releaseWindow(WindowState&, WindowId, storage::SubmissionSerial) noexcept;
	[[nodiscard]] Status releaseWindowReferences(WindowState&, WindowId,
												 storage::SubmissionSerial) noexcept;
	[[nodiscard]] Result<bool> requestTargetConfiguration(WindowState&, WindowId,
														  const WindowConfig&,
														  const RendererConfig&, PixelExtent,
														  storage::SubmissionSerial
#if FLOW_UI_DEV_MODE
														  ,
														  devSystems::DevGpuTiming* = nullptr
#endif
														  ) noexcept;
	[[nodiscard]] PixelExtent targetExtent(const WindowState&) const noexcept;
	[[nodiscard]] renderer::RendererTargetSnapshot
	targetSnapshot(const WindowState&) const noexcept;
	[[nodiscard]] bool drawable(const WindowState&) const noexcept;
	[[nodiscard]] uint32_t frameSlot(const WindowState&) const noexcept;
	[[nodiscard]] Status beginFrame(WindowState&) noexcept;
	[[nodiscard]] Status advanceFrame(WindowState&) noexcept;
	[[nodiscard]] Result<renderer::FrameAcquisition> acquireFrame(WindowState&, WindowId) noexcept;
	[[nodiscard]] Result<renderer::ProgressReport> progress(WindowState&,
															renderer::ProgressBudget) noexcept;
#if FLOW_UI_DEV_MODE
	[[nodiscard]] PresentMode presentationMode(const WindowState&) const noexcept;
#endif
};
static_assert(renderer::RendererWindowRuntimeConcept<WindowFixture<>>);

struct DomainManifest {
	static constexpr bool usesStartupUploadTickets = false;
	static constexpr bool mayDeferTerminalRelease = false;
	static constexpr auto initializationModel = RendererInitializationModel::Immediate;
	struct Options {};
};
struct DomainFixture {
	using Manifest = DomainManifest;
	using GraphicsTypes = recording::GraphicsTypes;
	using ResourceOps = recording::ResourceOps;
	static constexpr uint32_t contractRevision = renderer::rendererServiceContractRevision;
	DomainFixture() = default;
	~DomainFixture() noexcept = default;
	DomainFixture(const DomainFixture&) = delete;
	DomainFixture& operator=(const DomainFixture&) = delete;
	DomainFixture(DomainFixture&&) = delete;
	DomainFixture& operator=(DomainFixture&&) = delete;
	[[nodiscard]] Status configureOptions(const Manifest::Options&) noexcept;
	[[nodiscard]] renderer::RendererRuntimeSnapshot runtimeSnapshot() const noexcept;
	[[nodiscard]] ResourceOps& resourceOps() noexcept;
	[[nodiscard]] Status attachStorage(storage::ActiveStorageSystem&) noexcept;
	void detachStorage() noexcept;
	void beginShutdown() noexcept;
	[[nodiscard]] Result<renderer::TerminalReleasePermit> prepareTerminalRelease() noexcept;
	[[nodiscard]] Status beginTerminalDisposal(renderer::TerminalReleasePermit&&) noexcept;
	[[nodiscard]] renderer::TerminalReleaseSnapshot terminalReleaseSnapshot() const noexcept;
	[[nodiscard]] Result<renderer::TerminalDisposalAccess> terminalDisposalAccess() const noexcept;
	[[nodiscard]] Status releaseTerminalChildren() noexcept;
	[[nodiscard]] Result<renderer::ProgressReport>
		progressTransfers(renderer::ProgressBudget) noexcept;
	[[nodiscard]] Status drainTransfers() noexcept;
	[[nodiscard]] Status destroyDrained() noexcept;
};
static_assert(renderer::RendererDomainOwnerConcept<DomainFixture, storage::ActiveStorageSystem>);
struct ThrowingDomainConstruction : DomainFixture {
	ThrowingDomainConstruction() noexcept(false);
};
static_assert(
	renderer::RendererDomainOwnerConcept<ThrowingDomainConstruction, storage::ActiveStorageSystem>);
struct DomainCopyConstruction : DomainFixture {
	DomainCopyConstruction() noexcept;
	~DomainCopyConstruction() noexcept;
	DomainCopyConstruction(const DomainCopyConstruction&) noexcept;
	DomainCopyConstruction& operator=(const DomainCopyConstruction&) = delete;
	DomainCopyConstruction(DomainCopyConstruction&&) = delete;
	DomainCopyConstruction& operator=(DomainCopyConstruction&&) = delete;
};
static_assert(
	!renderer::RendererDomainOwnerConcept<DomainCopyConstruction, storage::ActiveStorageSystem>);
struct DomainMoveConstruction : DomainFixture {
	DomainMoveConstruction() noexcept;
	~DomainMoveConstruction() noexcept;
	DomainMoveConstruction(const DomainMoveConstruction&) = delete;
	DomainMoveConstruction& operator=(const DomainMoveConstruction&) = delete;
	DomainMoveConstruction(DomainMoveConstruction&&) noexcept;
	DomainMoveConstruction& operator=(DomainMoveConstruction&&) = delete;
};
static_assert(
	!renderer::RendererDomainOwnerConcept<DomainMoveConstruction, storage::ActiveStorageSystem>);
struct DomainCopyAssignment : DomainFixture {
	DomainCopyAssignment() noexcept;
	~DomainCopyAssignment() noexcept;
	DomainCopyAssignment(const DomainCopyAssignment&) = delete;
	DomainCopyAssignment& operator=(const DomainCopyAssignment&) noexcept;
	DomainCopyAssignment(DomainCopyAssignment&&) = delete;
	DomainCopyAssignment& operator=(DomainCopyAssignment&&) = delete;
};
static_assert(
	!renderer::RendererDomainOwnerConcept<DomainCopyAssignment, storage::ActiveStorageSystem>);
struct DomainMoveAssignment : DomainFixture {
	DomainMoveAssignment() noexcept;
	~DomainMoveAssignment() noexcept;
	DomainMoveAssignment(const DomainMoveAssignment&) = delete;
	DomainMoveAssignment& operator=(const DomainMoveAssignment&) = delete;
	DomainMoveAssignment(DomainMoveAssignment&&) = delete;
	DomainMoveAssignment& operator=(DomainMoveAssignment&&) noexcept;
};
static_assert(
	!renderer::RendererDomainOwnerConcept<DomainMoveAssignment, storage::ActiveStorageSystem>);
struct DomainThrowingDestruction : DomainFixture {
	DomainThrowingDestruction() noexcept;
	~DomainThrowingDestruction() noexcept(false);
	DomainThrowingDestruction(const DomainThrowingDestruction&) = delete;
	DomainThrowingDestruction& operator=(const DomainThrowingDestruction&) = delete;
	DomainThrowingDestruction(DomainThrowingDestruction&&) = delete;
	DomainThrowingDestruction& operator=(DomainThrowingDestruction&&) = delete;
};
static_assert(
	!renderer::RendererDomainOwnerConcept<DomainThrowingDestruction, storage::ActiveStorageSystem>);
struct DomainMissingDefault : DomainFixture {
	DomainMissingDefault() = delete;
	~DomainMissingDefault() noexcept;
	DomainMissingDefault(const DomainMissingDefault&) = delete;
	DomainMissingDefault& operator=(const DomainMissingDefault&) = delete;
	DomainMissingDefault(DomainMissingDefault&&) = delete;
	DomainMissingDefault& operator=(DomainMissingDefault&&) = delete;
};
static_assert(
	!renderer::RendererDomainOwnerConcept<DomainMissingDefault, storage::ActiveStorageSystem>);
struct WindowCopyConstruction : StableWindow {
	WindowCopyConstruction() noexcept;
	~WindowCopyConstruction() noexcept;
	WindowCopyConstruction(const WindowCopyConstruction&) noexcept;
	WindowCopyConstruction& operator=(const WindowCopyConstruction&) = delete;
	WindowCopyConstruction(WindowCopyConstruction&&) = delete;
	WindowCopyConstruction& operator=(WindowCopyConstruction&&) = delete;
};
static_assert(!renderer::RendererWindowRuntimeConcept<WindowFixture<WindowCopyConstruction>>);
struct WindowMoveConstruction : StableWindow {
	WindowMoveConstruction() noexcept;
	~WindowMoveConstruction() noexcept;
	WindowMoveConstruction(const WindowMoveConstruction&) = delete;
	WindowMoveConstruction& operator=(const WindowMoveConstruction&) = delete;
	WindowMoveConstruction(WindowMoveConstruction&&) noexcept;
	WindowMoveConstruction& operator=(WindowMoveConstruction&&) = delete;
};
static_assert(!renderer::RendererWindowRuntimeConcept<WindowFixture<WindowMoveConstruction>>);
struct WindowCopyAssignment : StableWindow {
	WindowCopyAssignment() noexcept;
	~WindowCopyAssignment() noexcept;
	WindowCopyAssignment(const WindowCopyAssignment&) = delete;
	WindowCopyAssignment& operator=(const WindowCopyAssignment&) noexcept;
	WindowCopyAssignment(WindowCopyAssignment&&) = delete;
	WindowCopyAssignment& operator=(WindowCopyAssignment&&) = delete;
};
static_assert(!renderer::RendererWindowRuntimeConcept<WindowFixture<WindowCopyAssignment>>);
struct WindowMoveAssignment : StableWindow {
	WindowMoveAssignment() noexcept;
	~WindowMoveAssignment() noexcept;
	WindowMoveAssignment(const WindowMoveAssignment&) = delete;
	WindowMoveAssignment& operator=(const WindowMoveAssignment&) = delete;
	WindowMoveAssignment(WindowMoveAssignment&&) = delete;
	WindowMoveAssignment& operator=(WindowMoveAssignment&&) noexcept;
};
static_assert(!renderer::RendererWindowRuntimeConcept<WindowFixture<WindowMoveAssignment>>);
struct WindowThrowingDestruction : StableWindow {
	WindowThrowingDestruction() noexcept;
	~WindowThrowingDestruction() noexcept(false);
	WindowThrowingDestruction(const WindowThrowingDestruction&) = delete;
	WindowThrowingDestruction& operator=(const WindowThrowingDestruction&) = delete;
	WindowThrowingDestruction(WindowThrowingDestruction&&) = delete;
	WindowThrowingDestruction& operator=(WindowThrowingDestruction&&) = delete;
};
static_assert(!renderer::RendererWindowRuntimeConcept<WindowFixture<WindowThrowingDestruction>>);
struct WindowMissingDefault : StableWindow {
	WindowMissingDefault() = delete;
	~WindowMissingDefault() noexcept;
	WindowMissingDefault(const WindowMissingDefault&) = delete;
	WindowMissingDefault& operator=(const WindowMissingDefault&) = delete;
	WindowMissingDefault(WindowMissingDefault&&) = delete;
	WindowMissingDefault& operator=(WindowMissingDefault&&) = delete;
};
static_assert(!renderer::RendererWindowRuntimeConcept<WindowFixture<WindowMissingDefault>>);

#if FLOW_UI_DEV_MODE
#define FLOWUI_H04_WINDOW_NEGATIVE(Name, ...) \
	struct Name : WindowFixture<> {           \
		__VA_ARGS__;                          \
	};                                        \
	static_assert(!renderer::RendererWindowRuntimeConcept<Name>)
FLOWUI_H04_WINDOW_NEGATIVE(MissingPresentationMode,
						   void presentationMode(const WindowState&) const = delete);
FLOWUI_H04_WINDOW_NEGATIVE(WrongPresentationMode,
						   bool presentationMode(const WindowState&) const noexcept);
FLOWUI_H04_WINDOW_NEGATIVE(ThrowingPresentationMode,
						   PresentMode presentationMode(const WindowState&) const);
FLOWUI_H04_WINDOW_NEGATIVE(MutablePresentationMode,
						   PresentMode presentationMode(const WindowState&) noexcept);
FLOWUI_H04_WINDOW_NEGATIVE(ShortDrainOnly, Status drainWindow(WindowState&, WindowId) noexcept);
FLOWUI_H04_WINDOW_NEGATIVE(WrongConfiguredDrain,
						   bool drainWindow(WindowState&, WindowId,
											devSystems::DevGpuTiming* = nullptr) noexcept);
FLOWUI_H04_WINDOW_NEGATIVE(ThrowingConfiguredDrain,
						   Status drainWindow(WindowState&, WindowId,
											  devSystems::DevGpuTiming* = nullptr));
FLOWUI_H04_WINDOW_NEGATIVE(WrongDrainPointer,
						   Status drainWindow(WindowState&, WindowId,
											  std::nullptr_t = nullptr) noexcept);
FLOWUI_H04_WINDOW_NEGATIVE(ShortReconfigurationOnly,
						   Result<bool> requestTargetConfiguration(
							   WindowState&, WindowId, const WindowConfig&, const RendererConfig&,
							   PixelExtent, storage::SubmissionSerial) noexcept);
FLOWUI_H04_WINDOW_NEGATIVE(
	WrongConfiguredReconfiguration,
	Status requestTargetConfiguration(WindowState&, WindowId, const WindowConfig&,
									  const RendererConfig&, PixelExtent, storage::SubmissionSerial,
									  devSystems::DevGpuTiming* = nullptr) noexcept);
FLOWUI_H04_WINDOW_NEGATIVE(ThrowingConfiguredReconfiguration,
						   Result<bool> requestTargetConfiguration(
							   WindowState&, WindowId, const WindowConfig&, const RendererConfig&,
							   PixelExtent, storage::SubmissionSerial,
							   devSystems::DevGpuTiming* = nullptr));
FLOWUI_H04_WINDOW_NEGATIVE(WrongReconfigurationPointer,
						   Result<bool> requestTargetConfiguration(
							   WindowState&, WindowId, const WindowConfig&, const RendererConfig&,
							   PixelExtent, storage::SubmissionSerial,
							   std::nullptr_t = nullptr) noexcept);
#undef FLOWUI_H04_WINDOW_NEGATIVE
#endif

struct PreparedOwner {
	storage::FrameEpoch epoch = 0;
	PreparedOwner() noexcept = default;
	~PreparedOwner() noexcept = default;
	PreparedOwner(PreparedOwner&&) noexcept = default;
	PreparedOwner& operator=(PreparedOwner&&) noexcept = default;
	PreparedOwner(const PreparedOwner&) = delete;
	PreparedOwner& operator=(const PreparedOwner&) = delete;
	[[nodiscard]] const storage::FrameReadLease& readLease() const noexcept;
};
struct OutputOwner {
	OutputOwner() noexcept = default;
	~OutputOwner() noexcept = default;
	OutputOwner(OutputOwner&&) noexcept = default;
	OutputOwner& operator=(OutputOwner&&) noexcept = default;
	OutputOwner(const OutputOwner&) = delete;
	OutputOwner& operator=(const OutputOwner&) = delete;
};
/** Declared special members keep field negatives independent of the owner-trait negatives. */
template <typename Output, typename Receipt = storage::SubmissionToken,
		  typename OwnedOutput = Output>
struct AcceptedValue {
	OwnedOutput output;
	Receipt receipt;
	AcceptedValue() noexcept;
	~AcceptedValue() noexcept;
	AcceptedValue(AcceptedValue&&) noexcept;
	AcceptedValue& operator=(AcceptedValue&&) noexcept;
	AcceptedValue(const AcceptedValue&) = delete;
	AcceptedValue& operator=(const AcceptedValue&) = delete;
};

template <typename Prepared = PreparedOwner, typename Output = OutputOwner,
		  typename Accepted = AcceptedValue<Output>>
struct WorkFixture : WindowFixture<> {
	using PreparedFrame = Prepared;
	using PresentableOutput = Output;
	using AcceptedSubmission = Accepted;
	using WindowFixture<>::progress;
	[[nodiscard]] Result<AcceptedSubmission> submit(WindowState&, PreparedFrame&&,
													uint32_t) noexcept;
	[[nodiscard]] Result<renderer::PresentationResult> present(WindowState&,
															   PresentableOutput&&) noexcept;
	[[nodiscard]] Result<renderer::ProgressReport>
	collectWorkReports(renderer::ProgressBudget, renderer::RuntimeEventSink&) noexcept;
	[[nodiscard]] Result<renderer::ProgressReport> progress(renderer::ProgressBudget,
															renderer::RuntimeEventSink&) noexcept;
	[[nodiscard]] Result<PreparedFrame> prepareJobs(WindowState&, ViewPortManager&,
													const storage::FrameToken&) noexcept;
	[[nodiscard]] Result<renderer::FrameRecordingResult>
	recordJobs(WindowState&, const PreparedFrame&, ViewPortManager&) noexcept;
	[[nodiscard]] Result<storage::SubmissionToken> submitJobs(WindowState&,
															  PreparedFrame&&) noexcept;
	[[nodiscard]] Status cancelPrepared(PreparedFrame&&) noexcept;
	[[nodiscard]] Status cancelFrame(WindowState&, const storage::FrameToken&,
									 ViewPortManager&) noexcept;
	[[nodiscard]] bool frameWorkEscaped(const WindowState&,
										const storage::FrameToken&) const noexcept;
	[[nodiscard]] Result<PreparedFrame> prepare(WindowState&, ViewPortManager&,
												const storage::FrameToken&,
												const render::PacketTarget&, render::RenderInput
#if FLOW_UI_DEV_MODE
												,
												devSystems::DevTimingRecorder*
#endif
												) noexcept;
	[[nodiscard]] Result<renderer::FrameRecordingResult>
	recordFrame(WindowState&, WindowId, uint32_t, const PreparedFrame&, ViewPortManager&
#if FLOW_UI_DEV_MODE
				,
				devSystems::DevMonitoringAndReporting&, devSystems::WindowFrameKey,
				devSystems::AppTickId
#endif
				) noexcept;
};
static_assert(renderer::RendererSubmissionAuthorityConcept<WorkFixture<>>);
static_assert(renderer::RendererServiceWorkConcept<WorkFixture<>>);

#define FLOWUI_H04_WORK_NEGATIVE(Name, ...)                     \
	struct Name : WorkFixture<> {                               \
		__VA_ARGS__;                                            \
	};                                                          \
	static_assert(!renderer::RendererServiceWorkConcept<Name>); \
	static_assert(renderer::RendererSubmissionAuthorityConcept<Name>)
FLOWUI_H04_WORK_NEGATIVE(MissingFrameCancellation,
						 void cancelFrame(WindowState&, const storage::FrameToken&,
										  ViewPortManager&) = delete);
FLOWUI_H04_WORK_NEGATIVE(WrongFrameCancellation,
						 bool cancelFrame(WindowState&, const storage::FrameToken&,
										  ViewPortManager&) noexcept);
FLOWUI_H04_WORK_NEGATIVE(ThrowingFrameCancellation,
						 Status cancelFrame(WindowState&, const storage::FrameToken&,
											ViewPortManager&));
FLOWUI_H04_WORK_NEGATIVE(MutableCancellationToken,
						 Status cancelFrame(WindowState&, storage::FrameToken&,
											ViewPortManager&) noexcept);
#if FLOW_UI_DEV_MODE
#define FLOWUI_H04_RECORD_PARAMETERS                                          \
	WindowState&, WindowId, uint32_t, const PreparedFrame&, ViewPortManager&, \
		devSystems::DevMonitoringAndReporting&, devSystems::WindowFrameKey, devSystems::AppTickId
#else
#define FLOWUI_H04_RECORD_PARAMETERS \
	WindowState&, WindowId, uint32_t, const PreparedFrame&, ViewPortManager&
#endif
FLOWUI_H04_WORK_NEGATIVE(MissingFrameRecording,
						 void recordFrame(FLOWUI_H04_RECORD_PARAMETERS) = delete);
FLOWUI_H04_WORK_NEGATIVE(WrongFrameRecording,
						 Status recordFrame(FLOWUI_H04_RECORD_PARAMETERS) noexcept);
FLOWUI_H04_WORK_NEGATIVE(ThrowingFrameRecording, Result<renderer::FrameRecordingResult> recordFrame(
													 FLOWUI_H04_RECORD_PARAMETERS));
#if FLOW_UI_DEV_MODE
FLOWUI_H04_WORK_NEGATIVE(ShortFrameRecordingOnly,
						 Result<renderer::FrameRecordingResult> recordFrame(
							 WindowState&, WindowId, uint32_t, const PreparedFrame&,
							 ViewPortManager&) noexcept);
FLOWUI_H04_WORK_NEGATIVE(NullOnlyPreparation,
						 Result<PreparedFrame> prepare(WindowState&, ViewPortManager&,
													   const storage::FrameToken&,
													   const render::PacketTarget&,
													   render::RenderInput,
													   std::nullptr_t) noexcept);
#endif
#undef FLOWUI_H04_RECORD_PARAMETERS
#undef FLOWUI_H04_WORK_NEGATIVE
struct PreparedCopyConstruction : PreparedOwner {
	PreparedCopyConstruction() noexcept;
	~PreparedCopyConstruction() noexcept;
	PreparedCopyConstruction(const PreparedCopyConstruction&) noexcept;
	PreparedCopyConstruction& operator=(const PreparedCopyConstruction&) = delete;
	PreparedCopyConstruction(PreparedCopyConstruction&&) noexcept;
	PreparedCopyConstruction& operator=(PreparedCopyConstruction&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<WorkFixture<PreparedCopyConstruction>>);
struct PreparedMoveConstruction : PreparedOwner {
	PreparedMoveConstruction() noexcept;
	~PreparedMoveConstruction() noexcept;
	PreparedMoveConstruction(const PreparedMoveConstruction&) = delete;
	PreparedMoveConstruction& operator=(const PreparedMoveConstruction&) = delete;
	PreparedMoveConstruction(PreparedMoveConstruction&&) = delete;
	PreparedMoveConstruction& operator=(PreparedMoveConstruction&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<WorkFixture<PreparedMoveConstruction>>);
struct PreparedThrowingMoveConstruction : PreparedOwner {
	PreparedThrowingMoveConstruction() noexcept;
	~PreparedThrowingMoveConstruction() noexcept;
	PreparedThrowingMoveConstruction(const PreparedThrowingMoveConstruction&) = delete;
	PreparedThrowingMoveConstruction& operator=(const PreparedThrowingMoveConstruction&) = delete;
	PreparedThrowingMoveConstruction(PreparedThrowingMoveConstruction&&) noexcept(false);
	PreparedThrowingMoveConstruction& operator=(PreparedThrowingMoveConstruction&&) noexcept;
};
static_assert(
	!renderer::RendererSubmissionAuthorityConcept<WorkFixture<PreparedThrowingMoveConstruction>>);
struct PreparedCopyAssignment : PreparedOwner {
	PreparedCopyAssignment() noexcept;
	~PreparedCopyAssignment() noexcept;
	PreparedCopyAssignment(const PreparedCopyAssignment&) = delete;
	PreparedCopyAssignment& operator=(const PreparedCopyAssignment&) noexcept;
	PreparedCopyAssignment(PreparedCopyAssignment&&) noexcept;
	PreparedCopyAssignment& operator=(PreparedCopyAssignment&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<WorkFixture<PreparedCopyAssignment>>);
struct PreparedMoveAssignment : PreparedOwner {
	PreparedMoveAssignment() noexcept;
	~PreparedMoveAssignment() noexcept;
	PreparedMoveAssignment(const PreparedMoveAssignment&) = delete;
	PreparedMoveAssignment& operator=(const PreparedMoveAssignment&) = delete;
	PreparedMoveAssignment(PreparedMoveAssignment&&) noexcept;
	PreparedMoveAssignment& operator=(PreparedMoveAssignment&&) = delete;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<WorkFixture<PreparedMoveAssignment>>);
struct PreparedThrowingMoveAssignment : PreparedOwner {
	PreparedThrowingMoveAssignment() noexcept;
	~PreparedThrowingMoveAssignment() noexcept;
	PreparedThrowingMoveAssignment(const PreparedThrowingMoveAssignment&) = delete;
	PreparedThrowingMoveAssignment& operator=(const PreparedThrowingMoveAssignment&) = delete;
	PreparedThrowingMoveAssignment(PreparedThrowingMoveAssignment&&) noexcept;
	PreparedThrowingMoveAssignment& operator=(PreparedThrowingMoveAssignment&&) noexcept(false);
};
static_assert(
	!renderer::RendererSubmissionAuthorityConcept<WorkFixture<PreparedThrowingMoveAssignment>>);
struct PreparedMissingDefault : PreparedOwner {
	PreparedMissingDefault() = delete;
	~PreparedMissingDefault() noexcept;
	PreparedMissingDefault(const PreparedMissingDefault&) = delete;
	PreparedMissingDefault& operator=(const PreparedMissingDefault&) = delete;
	PreparedMissingDefault(PreparedMissingDefault&&) noexcept;
	PreparedMissingDefault& operator=(PreparedMissingDefault&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<WorkFixture<PreparedMissingDefault>>);
struct PreparedThrowingDefault : PreparedOwner {
	PreparedThrowingDefault() noexcept(false);
	~PreparedThrowingDefault() noexcept;
	PreparedThrowingDefault(const PreparedThrowingDefault&) = delete;
	PreparedThrowingDefault& operator=(const PreparedThrowingDefault&) = delete;
	PreparedThrowingDefault(PreparedThrowingDefault&&) noexcept;
	PreparedThrowingDefault& operator=(PreparedThrowingDefault&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<WorkFixture<PreparedThrowingDefault>>);
struct PreparedThrowingDestruction : PreparedOwner {
	PreparedThrowingDestruction() noexcept;
	~PreparedThrowingDestruction() noexcept(false);
	PreparedThrowingDestruction(const PreparedThrowingDestruction&) = delete;
	PreparedThrowingDestruction& operator=(const PreparedThrowingDestruction&) = delete;
	PreparedThrowingDestruction(PreparedThrowingDestruction&&) noexcept;
	PreparedThrowingDestruction& operator=(PreparedThrowingDestruction&&) noexcept;
};
static_assert(
	!renderer::RendererSubmissionAuthorityConcept<WorkFixture<PreparedThrowingDestruction>>);
struct OutputCopyConstruction : OutputOwner {
	OutputCopyConstruction() noexcept;
	~OutputCopyConstruction() noexcept;
	OutputCopyConstruction(const OutputCopyConstruction&) noexcept;
	OutputCopyConstruction& operator=(const OutputCopyConstruction&) = delete;
	OutputCopyConstruction(OutputCopyConstruction&&) noexcept;
	OutputCopyConstruction& operator=(OutputCopyConstruction&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputCopyConstruction>>);
struct OutputMoveConstruction : OutputOwner {
	OutputMoveConstruction() noexcept;
	~OutputMoveConstruction() noexcept;
	OutputMoveConstruction(const OutputMoveConstruction&) = delete;
	OutputMoveConstruction& operator=(const OutputMoveConstruction&) = delete;
	OutputMoveConstruction(OutputMoveConstruction&&) = delete;
	OutputMoveConstruction& operator=(OutputMoveConstruction&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputMoveConstruction>>);
struct OutputThrowingMoveConstruction : OutputOwner {
	OutputThrowingMoveConstruction() noexcept;
	~OutputThrowingMoveConstruction() noexcept;
	OutputThrowingMoveConstruction(const OutputThrowingMoveConstruction&) = delete;
	OutputThrowingMoveConstruction& operator=(const OutputThrowingMoveConstruction&) = delete;
	OutputThrowingMoveConstruction(OutputThrowingMoveConstruction&&) noexcept(false);
	OutputThrowingMoveConstruction& operator=(OutputThrowingMoveConstruction&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputThrowingMoveConstruction>>);
struct OutputCopyAssignment : OutputOwner {
	OutputCopyAssignment() noexcept;
	~OutputCopyAssignment() noexcept;
	OutputCopyAssignment(const OutputCopyAssignment&) = delete;
	OutputCopyAssignment& operator=(const OutputCopyAssignment&) noexcept;
	OutputCopyAssignment(OutputCopyAssignment&&) noexcept;
	OutputCopyAssignment& operator=(OutputCopyAssignment&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputCopyAssignment>>);
struct OutputMoveAssignment : OutputOwner {
	OutputMoveAssignment() noexcept;
	~OutputMoveAssignment() noexcept;
	OutputMoveAssignment(const OutputMoveAssignment&) = delete;
	OutputMoveAssignment& operator=(const OutputMoveAssignment&) = delete;
	OutputMoveAssignment(OutputMoveAssignment&&) noexcept;
	OutputMoveAssignment& operator=(OutputMoveAssignment&&) = delete;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputMoveAssignment>>);
struct OutputThrowingMoveAssignment : OutputOwner {
	OutputThrowingMoveAssignment() noexcept;
	~OutputThrowingMoveAssignment() noexcept;
	OutputThrowingMoveAssignment(const OutputThrowingMoveAssignment&) = delete;
	OutputThrowingMoveAssignment& operator=(const OutputThrowingMoveAssignment&) = delete;
	OutputThrowingMoveAssignment(OutputThrowingMoveAssignment&&) noexcept;
	OutputThrowingMoveAssignment& operator=(OutputThrowingMoveAssignment&&) noexcept(false);
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputThrowingMoveAssignment>>);
struct OutputMissingDefault : OutputOwner {
	OutputMissingDefault() = delete;
	~OutputMissingDefault() noexcept;
	OutputMissingDefault(const OutputMissingDefault&) = delete;
	OutputMissingDefault& operator=(const OutputMissingDefault&) = delete;
	OutputMissingDefault(OutputMissingDefault&&) noexcept;
	OutputMissingDefault& operator=(OutputMissingDefault&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputMissingDefault>>);
struct OutputThrowingDefault : OutputOwner {
	OutputThrowingDefault() noexcept(false);
	~OutputThrowingDefault() noexcept;
	OutputThrowingDefault(const OutputThrowingDefault&) = delete;
	OutputThrowingDefault& operator=(const OutputThrowingDefault&) = delete;
	OutputThrowingDefault(OutputThrowingDefault&&) noexcept;
	OutputThrowingDefault& operator=(OutputThrowingDefault&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputThrowingDefault>>);
struct OutputThrowingDestruction : OutputOwner {
	OutputThrowingDestruction() noexcept;
	~OutputThrowingDestruction() noexcept(false);
	OutputThrowingDestruction(const OutputThrowingDestruction&) = delete;
	OutputThrowingDestruction& operator=(const OutputThrowingDestruction&) = delete;
	OutputThrowingDestruction(OutputThrowingDestruction&&) noexcept;
	OutputThrowingDestruction& operator=(OutputThrowingDestruction&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputThrowingDestruction>>);
struct AcceptedCopyConstruction : AcceptedValue<OutputOwner> {
	AcceptedCopyConstruction() noexcept;
	~AcceptedCopyConstruction() noexcept;
	AcceptedCopyConstruction(const AcceptedCopyConstruction&) noexcept;
	AcceptedCopyConstruction& operator=(const AcceptedCopyConstruction&) = delete;
	AcceptedCopyConstruction(AcceptedCopyConstruction&&) noexcept;
	AcceptedCopyConstruction& operator=(AcceptedCopyConstruction&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputOwner, AcceptedCopyConstruction>>);
struct AcceptedMoveConstruction : AcceptedValue<OutputOwner> {
	AcceptedMoveConstruction() noexcept;
	~AcceptedMoveConstruction() noexcept;
	AcceptedMoveConstruction(const AcceptedMoveConstruction&) = delete;
	AcceptedMoveConstruction& operator=(const AcceptedMoveConstruction&) = delete;
	AcceptedMoveConstruction(AcceptedMoveConstruction&&) = delete;
	AcceptedMoveConstruction& operator=(AcceptedMoveConstruction&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputOwner, AcceptedMoveConstruction>>);
struct AcceptedThrowingMoveConstruction : AcceptedValue<OutputOwner> {
	AcceptedThrowingMoveConstruction() noexcept;
	~AcceptedThrowingMoveConstruction() noexcept;
	AcceptedThrowingMoveConstruction(const AcceptedThrowingMoveConstruction&) = delete;
	AcceptedThrowingMoveConstruction& operator=(const AcceptedThrowingMoveConstruction&) = delete;
	AcceptedThrowingMoveConstruction(AcceptedThrowingMoveConstruction&&) noexcept(false);
	AcceptedThrowingMoveConstruction& operator=(AcceptedThrowingMoveConstruction&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputOwner, AcceptedThrowingMoveConstruction>>);
struct AcceptedCopyAssignment : AcceptedValue<OutputOwner> {
	AcceptedCopyAssignment() noexcept;
	~AcceptedCopyAssignment() noexcept;
	AcceptedCopyAssignment(const AcceptedCopyAssignment&) = delete;
	AcceptedCopyAssignment& operator=(const AcceptedCopyAssignment&) noexcept;
	AcceptedCopyAssignment(AcceptedCopyAssignment&&) noexcept;
	AcceptedCopyAssignment& operator=(AcceptedCopyAssignment&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputOwner, AcceptedCopyAssignment>>);
struct AcceptedMoveAssignment : AcceptedValue<OutputOwner> {
	AcceptedMoveAssignment() noexcept;
	~AcceptedMoveAssignment() noexcept;
	AcceptedMoveAssignment(const AcceptedMoveAssignment&) = delete;
	AcceptedMoveAssignment& operator=(const AcceptedMoveAssignment&) = delete;
	AcceptedMoveAssignment(AcceptedMoveAssignment&&) noexcept;
	AcceptedMoveAssignment& operator=(AcceptedMoveAssignment&&) = delete;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputOwner, AcceptedMoveAssignment>>);
struct AcceptedThrowingMoveAssignment : AcceptedValue<OutputOwner> {
	AcceptedThrowingMoveAssignment() noexcept;
	~AcceptedThrowingMoveAssignment() noexcept;
	AcceptedThrowingMoveAssignment(const AcceptedThrowingMoveAssignment&) = delete;
	AcceptedThrowingMoveAssignment& operator=(const AcceptedThrowingMoveAssignment&) = delete;
	AcceptedThrowingMoveAssignment(AcceptedThrowingMoveAssignment&&) noexcept;
	AcceptedThrowingMoveAssignment& operator=(AcceptedThrowingMoveAssignment&&) noexcept(false);
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputOwner, AcceptedThrowingMoveAssignment>>);
struct AcceptedMissingDefault : AcceptedValue<OutputOwner> {
	AcceptedMissingDefault() = delete;
	~AcceptedMissingDefault() noexcept;
	AcceptedMissingDefault(const AcceptedMissingDefault&) = delete;
	AcceptedMissingDefault& operator=(const AcceptedMissingDefault&) = delete;
	AcceptedMissingDefault(AcceptedMissingDefault&&) noexcept;
	AcceptedMissingDefault& operator=(AcceptedMissingDefault&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputOwner, AcceptedMissingDefault>>);
struct AcceptedThrowingDefault : AcceptedValue<OutputOwner> {
	AcceptedThrowingDefault() noexcept(false);
	~AcceptedThrowingDefault() noexcept;
	AcceptedThrowingDefault(const AcceptedThrowingDefault&) = delete;
	AcceptedThrowingDefault& operator=(const AcceptedThrowingDefault&) = delete;
	AcceptedThrowingDefault(AcceptedThrowingDefault&&) noexcept;
	AcceptedThrowingDefault& operator=(AcceptedThrowingDefault&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputOwner, AcceptedThrowingDefault>>);
struct AcceptedThrowingDestruction : AcceptedValue<OutputOwner> {
	AcceptedThrowingDestruction() noexcept;
	~AcceptedThrowingDestruction() noexcept(false);
	AcceptedThrowingDestruction(const AcceptedThrowingDestruction&) = delete;
	AcceptedThrowingDestruction& operator=(const AcceptedThrowingDestruction&) = delete;
	AcceptedThrowingDestruction(AcceptedThrowingDestruction&&) noexcept;
	AcceptedThrowingDestruction& operator=(AcceptedThrowingDestruction&&) noexcept;
};
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputOwner, AcceptedThrowingDestruction>>);

struct MissingPreparedEpoch : PreparedOwner {
	void epoch() const;
};
struct WrongPreparedEpoch : PreparedOwner {
	uint32_t epoch = 0;
};
struct StaticPreparedEpoch : PreparedOwner {
	inline static storage::FrameEpoch epoch = 0;
};
static_assert(renderer::RendererSubmissionAuthorityConcept<WorkFixture<StaticPreparedEpoch>>);
static_assert(!renderer::RendererServiceWorkConcept<WorkFixture<StaticPreparedEpoch>>);
struct MissingPreparedLease : PreparedOwner {
	void readLease() const = delete;
};
struct WrongPreparedLease : PreparedOwner {
	storage::FrameReadLease readLease() const noexcept;
};
struct ThrowingPreparedLease : PreparedOwner {
	const storage::FrameReadLease& readLease() const;
};
struct MutablePreparedLease : PreparedOwner {
	const storage::FrameReadLease& readLease() noexcept;
};
static_assert(renderer::RendererSubmissionAuthorityConcept<WorkFixture<MissingPreparedEpoch>>);
static_assert(!renderer::RendererServiceWorkConcept<WorkFixture<MissingPreparedEpoch>>);
static_assert(renderer::RendererSubmissionAuthorityConcept<WorkFixture<WrongPreparedEpoch>>);
static_assert(!renderer::RendererServiceWorkConcept<WorkFixture<WrongPreparedEpoch>>);
static_assert(renderer::RendererSubmissionAuthorityConcept<WorkFixture<MissingPreparedLease>>);
static_assert(!renderer::RendererServiceWorkConcept<WorkFixture<MissingPreparedLease>>);
static_assert(renderer::RendererSubmissionAuthorityConcept<WorkFixture<WrongPreparedLease>>);
static_assert(!renderer::RendererServiceWorkConcept<WorkFixture<WrongPreparedLease>>);
static_assert(renderer::RendererSubmissionAuthorityConcept<WorkFixture<ThrowingPreparedLease>>);
static_assert(!renderer::RendererServiceWorkConcept<WorkFixture<ThrowingPreparedLease>>);
static_assert(renderer::RendererSubmissionAuthorityConcept<WorkFixture<MutablePreparedLease>>);
static_assert(!renderer::RendererServiceWorkConcept<WorkFixture<MutablePreparedLease>>);
struct ReceiptProxy {
	operator storage::SubmissionToken&() noexcept;
	operator const storage::SubmissionToken&() const noexcept;
};
struct MissingAcceptedReceipt : AcceptedValue<OutputOwner> {
	void receipt() const;
};
struct MissingAcceptedOutput : AcceptedValue<OutputOwner> {
	void output() const;
};
static_assert(renderer::RendererOwnedPayloadConcept<MissingAcceptedReceipt>);
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputOwner, MissingAcceptedReceipt>>);
static_assert(renderer::RendererOwnedPayloadConcept<MissingAcceptedOutput>);
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputOwner, MissingAcceptedOutput>>);
static_assert(
	renderer::RendererOwnedPayloadConcept<AcceptedValue<OutputOwner, uint64_t, OutputOwner>>);
static_assert(!renderer::RendererSubmissionAuthorityConcept<WorkFixture<
				  PreparedOwner, OutputOwner, AcceptedValue<OutputOwner, uint64_t, OutputOwner>>>);
static_assert(renderer::RendererOwnedPayloadConcept<
			  AcceptedValue<OutputOwner, const storage::SubmissionToken, OutputOwner>>);
static_assert(
	!renderer::RendererSubmissionAuthorityConcept<
		WorkFixture<PreparedOwner, OutputOwner,
					AcceptedValue<OutputOwner, const storage::SubmissionToken, OutputOwner>>>);
static_assert(renderer::RendererOwnedPayloadConcept<
			  AcceptedValue<OutputOwner, storage::SubmissionToken&, OutputOwner>>);
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputOwner,
						  AcceptedValue<OutputOwner, storage::SubmissionToken&, OutputOwner>>>);
static_assert(
	renderer::RendererOwnedPayloadConcept<AcceptedValue<OutputOwner, ReceiptProxy, OutputOwner>>);
static_assert(
	!renderer::RendererSubmissionAuthorityConcept<WorkFixture<
		PreparedOwner, OutputOwner, AcceptedValue<OutputOwner, ReceiptProxy, OutputOwner>>>);
static_assert(renderer::RendererOwnedPayloadConcept<
			  AcceptedValue<OutputOwner, storage::SubmissionToken, uint64_t>>);
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputOwner,
						  AcceptedValue<OutputOwner, storage::SubmissionToken, uint64_t>>>);
static_assert(renderer::RendererOwnedPayloadConcept<
			  AcceptedValue<OutputOwner, storage::SubmissionToken, const OutputOwner>>);
static_assert(
	!renderer::RendererSubmissionAuthorityConcept<
		WorkFixture<PreparedOwner, OutputOwner,
					AcceptedValue<OutputOwner, storage::SubmissionToken, const OutputOwner>>>);
static_assert(renderer::RendererOwnedPayloadConcept<
			  AcceptedValue<OutputOwner, storage::SubmissionToken, OutputOwner&>>);
static_assert(!renderer::RendererSubmissionAuthorityConcept<
			  WorkFixture<PreparedOwner, OutputOwner,
						  AcceptedValue<OutputOwner, storage::SubmissionToken, OutputOwner&>>>);

/** Potentially throwing window construction is valid; creation remains a checked boundary. */
struct ThrowingWindowConstruction : StableWindow {
	ThrowingWindowConstruction() noexcept(false);
};
static_assert(renderer::RendererWindowRuntimeConcept<WindowFixture<ThrowingWindowConstruction>>);

} // namespace FlowUi::test::h04_service_contract
