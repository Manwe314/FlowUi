#include "../../StorageTests/RecordingProvider/RecordingStorageSystem.hpp"
#include "FlowUi/Private/Core/providerSelection/renderer/RendererServiceSelection.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererServiceWorkConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTeardownAuthority.hpp"
#include "H04ServiceContractTests.hpp"
#include "H04ViewportContractTests.hpp"

#include <cstdio>
#include <limits>
#include <type_traits>

namespace {
namespace renderer = FlowUi::detail::renderer;
namespace storage = FlowUi::detail::storage;
using Service = renderer::ActiveRendererService;

static_assert(renderer::rendererServiceContractRevision == 6u);
static_assert(storage::storageContractRevision == 6u);
static_assert(storage::currentStorageInterfaceVersion == 12u);
static_assert(!std::is_copy_constructible_v<renderer::TerminalReleasePermit>);
static_assert(!std::is_copy_assignable_v<renderer::TerminalReleasePermit>);
static_assert(std::is_nothrow_move_constructible_v<renderer::TerminalReleasePermit>);
static_assert(std::is_nothrow_move_assignable_v<renderer::TerminalReleasePermit>);
static_assert(std::is_nothrow_destructible_v<renderer::TerminalReleasePermit>);
static_assert(
	!std::is_constructible_v<renderer::TerminalReleasePermit, renderer::TerminalReleaseState&,
							 renderer::TerminalReleaseBinding>);
static_assert(!std::is_constructible_v<storage::CompletionProof, renderer::TerminalReleasePermit>);
static_assert(
	!std::is_constructible_v<renderer::TerminalDisposalAccess, renderer::TerminalReleaseState&>);
static_assert(renderer::RendererDomainOwnerConcept<Service, storage::ActiveStorageSystem>);

/** Declaration-only mock supplies the unaffected part of the domain contract. */
struct DomainContractFixture {
	DomainContractFixture() = default;
	DomainContractFixture(const DomainContractFixture&) = delete;
	DomainContractFixture& operator=(const DomainContractFixture&) = delete;
	DomainContractFixture(DomainContractFixture&&) = delete;
	DomainContractFixture& operator=(DomainContractFixture&&) = delete;
	using Manifest = Service::Manifest;
	using GraphicsTypes = Service::GraphicsTypes;
	using ResourceOps = Service::ResourceOps;
	static constexpr uint32_t contractRevision = renderer::rendererServiceContractRevision;
	[[nodiscard]] FlowUi::Status configureOptions(const Manifest::Options&) noexcept;
	[[nodiscard]] renderer::RendererRuntimeSnapshot runtimeSnapshot() const noexcept;
	[[nodiscard]] ResourceOps& resourceOps() noexcept;
	[[nodiscard]] FlowUi::Status attachStorage(storage::ActiveStorageSystem&) noexcept;
	void detachStorage() noexcept;
	void beginShutdown() noexcept;
	[[nodiscard]] FlowUi::Result<renderer::TerminalReleasePermit> prepareTerminalRelease() noexcept;
	[[nodiscard]] FlowUi::Status beginTerminalDisposal(renderer::TerminalReleasePermit&&) noexcept;
	[[nodiscard]] renderer::TerminalReleaseSnapshot terminalReleaseSnapshot() const noexcept;
	[[nodiscard]] FlowUi::Result<renderer::TerminalDisposalAccess>
	terminalDisposalAccess() const noexcept;
	[[nodiscard]] FlowUi::Status releaseTerminalChildren() noexcept;
	[[nodiscard]] FlowUi::Result<renderer::ProgressReport>
		progressTransfers(renderer::ProgressBudget) noexcept;
	[[nodiscard]] FlowUi::Status drainTransfers() noexcept;
	[[nodiscard]] FlowUi::Status destroyDrained() noexcept;
};
static_assert(
	renderer::RendererDomainOwnerConcept<DomainContractFixture, storage::ActiveStorageSystem>);

struct MissingPreparation : DomainContractFixture {
	void prepareTerminalRelease() = delete;
};
struct WrongPreparationResult : DomainContractFixture {
	[[nodiscard]] int prepareTerminalRelease() noexcept;
};
struct ThrowingPreparation : DomainContractFixture {
	[[nodiscard]] FlowUi::Result<renderer::TerminalReleasePermit> prepareTerminalRelease();
};
struct MissingConsumption : DomainContractFixture {
	void beginTerminalDisposal(renderer::TerminalReleasePermit&&) = delete;
};
struct CopyingConsumption : DomainContractFixture {
	[[nodiscard]] FlowUi::Status beginTerminalDisposal(renderer::TerminalReleasePermit) noexcept;
};
struct MissingScopedAccess : DomainContractFixture {
	void terminalDisposalAccess() const = delete;
};
struct WrongSnapshot : DomainContractFixture {
	[[nodiscard]] bool terminalReleaseSnapshot() const noexcept;
};
struct MissingChildRelease : DomainContractFixture {
	void releaseTerminalChildren() = delete;
};
struct OldServiceRevision : DomainContractFixture {
	static constexpr uint32_t contractRevision = 3u;
};

static_assert(
	!renderer::RendererDomainOwnerConcept<MissingPreparation, storage::ActiveStorageSystem>);
static_assert(
	!renderer::RendererDomainOwnerConcept<WrongPreparationResult, storage::ActiveStorageSystem>);
static_assert(
	!renderer::RendererDomainOwnerConcept<ThrowingPreparation, storage::ActiveStorageSystem>);
static_assert(
	!renderer::RendererDomainOwnerConcept<MissingConsumption, storage::ActiveStorageSystem>);
// By-value move consumption is also affine, and the requires-expression accepts it intentionally.
static_assert(
	renderer::RendererDomainOwnerConcept<CopyingConsumption, storage::ActiveStorageSystem>);
static_assert(
	!renderer::RendererDomainOwnerConcept<MissingScopedAccess, storage::ActiveStorageSystem>);
static_assert(!renderer::RendererDomainOwnerConcept<WrongSnapshot, storage::ActiveStorageSystem>);
static_assert(
	!renderer::RendererDomainOwnerConcept<MissingChildRelease, storage::ActiveStorageSystem>);
static_assert(
	!renderer::RendererDomainOwnerConcept<OldServiceRevision, storage::ActiveStorageSystem>);

/** Each new terminal operation must reject an altered result and a throwing signature. */
#define FLOWUI_DOMAIN_NEGATIVE(Name, Declaration) \
	struct Name : DomainContractFixture {         \
		Declaration;                              \
	};                                            \
	static_assert(!renderer::RendererDomainOwnerConcept<Name, storage::ActiveStorageSystem>)
FLOWUI_DOMAIN_NEGATIVE(WrongConsumption, [[nodiscard]] bool beginTerminalDisposal(
											 renderer::TerminalReleasePermit&&) noexcept);
FLOWUI_DOMAIN_NEGATIVE(ThrowingConsumption, [[nodiscard]] FlowUi::Status beginTerminalDisposal(
												renderer::TerminalReleasePermit&&));
FLOWUI_DOMAIN_NEGATIVE(MissingSnapshot, void terminalReleaseSnapshot() const = delete);
FLOWUI_DOMAIN_NEGATIVE(ThrowingSnapshot,
					   [[nodiscard]] renderer::TerminalReleaseSnapshot terminalReleaseSnapshot()
						   const);
FLOWUI_DOMAIN_NEGATIVE(WrongScopedAccess,
					   [[nodiscard]] renderer::TerminalDisposalAccess terminalDisposalAccess()
						   const noexcept);
FLOWUI_DOMAIN_NEGATIVE(
	ThrowingScopedAccess,
	[[nodiscard]] FlowUi::Result<renderer::TerminalDisposalAccess> terminalDisposalAccess() const);
FLOWUI_DOMAIN_NEGATIVE(WrongChildRelease, [[nodiscard]] bool releaseTerminalChildren() noexcept);
FLOWUI_DOMAIN_NEGATIVE(ThrowingChildRelease,
					   [[nodiscard]] FlowUi::Status releaseTerminalChildren());
#undef FLOWUI_DOMAIN_NEGATIVE

/** Declaration-only mock keeps negatives independent of whether the selected owner is final. */
struct WindowContractFixture {
	using Manifest = Service::Manifest;
	using WindowState = Service::WindowState;
	[[nodiscard]] FlowUi::Status createWindow(WindowState&, FlowUi::WindowId,
											  const FlowUi::WindowConfig&,
											  const FlowUi::RendererConfig&,
											  const FlowUi::UiConfig&,
											  const FlowUi::ResourceConfig&, FlowUi::PixelExtent,
											  uint64_t, uint32_t, bool) noexcept;
	[[nodiscard]] FlowUi::Status drainWindow(WindowState&, FlowUi::WindowId
#if FLOW_UI_DEV_MODE
											 ,
											 FlowUi::devSystems::DevGpuTiming* = nullptr
#endif
											 ) noexcept;
	[[nodiscard]] FlowUi::Status collectRetiredTargets(WindowState&, FlowUi::WindowId) noexcept;
	[[nodiscard]] FlowUi::Status releaseWindow(WindowState&, FlowUi::WindowId,
											   storage::SubmissionSerial) noexcept;
	[[nodiscard]] FlowUi::Status releaseWindowReferences(WindowState&, FlowUi::WindowId,
														 storage::SubmissionSerial) noexcept;
	[[nodiscard]] FlowUi::Result<bool>
	requestTargetConfiguration(WindowState&, FlowUi::WindowId, const FlowUi::WindowConfig&,
							   const FlowUi::RendererConfig&, FlowUi::PixelExtent,
							   storage::SubmissionSerial
#if FLOW_UI_DEV_MODE
							   ,
							   FlowUi::devSystems::DevGpuTiming* = nullptr
#endif
							   ) noexcept;
#if FLOW_UI_DEV_MODE
	[[nodiscard]] FlowUi::PresentMode presentationMode(const WindowState&) const noexcept;
#endif
	[[nodiscard]] FlowUi::PixelExtent targetExtent(const WindowState&) const noexcept;
	[[nodiscard]] renderer::RendererTargetSnapshot
	targetSnapshot(const WindowState&) const noexcept;
	[[nodiscard]] bool drawable(const WindowState&) const noexcept;
	[[nodiscard]] uint32_t frameSlot(const WindowState&) const noexcept;
	[[nodiscard]] FlowUi::Status beginFrame(WindowState&) noexcept;
	[[nodiscard]] FlowUi::Status advanceFrame(WindowState&) noexcept;
	[[nodiscard]] FlowUi::Result<renderer::FrameAcquisition>
	acquireFrame(WindowState&, FlowUi::WindowId) noexcept;
	[[nodiscard]] FlowUi::Result<renderer::ProgressReport>
	progress(WindowState&, renderer::ProgressBudget) noexcept;
};
static_assert(renderer::RendererWindowRuntimeConcept<WindowContractFixture>);

#define FLOWUI_WINDOW_NEGATIVE(Name, Declaration) \
	struct Name : WindowContractFixture {         \
		Declaration;                              \
	};                                            \
	static_assert(!renderer::RendererWindowRuntimeConcept<Name>)
FLOWUI_WINDOW_NEGATIVE(MissingWindowReferenceRelease,
					   void releaseWindowReferences(WindowState&, FlowUi::WindowId,
													storage::SubmissionSerial) = delete);
FLOWUI_WINDOW_NEGATIVE(WrongWindowReferenceRelease,
					   [[nodiscard]] bool releaseWindowReferences(
						   WindowState&, FlowUi::WindowId, storage::SubmissionSerial) noexcept);
FLOWUI_WINDOW_NEGATIVE(ThrowingWindowReferenceRelease,
					   [[nodiscard]] FlowUi::Status releaseWindowReferences(
						   WindowState&, FlowUi::WindowId, storage::SubmissionSerial));
#undef FLOWUI_WINDOW_NEGATIVE

struct WorkContractFixture : WindowContractFixture {
	using PreparedFrame = Service::PreparedFrame;
	using PresentableOutput = Service::PresentableOutput;
	using AcceptedSubmission = Service::AcceptedSubmission;
	using WindowContractFixture::progress;
	[[nodiscard]] FlowUi::Result<AcceptedSubmission> submit(WindowState&, PreparedFrame&&,
															uint32_t) noexcept;
	[[nodiscard]] FlowUi::Result<renderer::PresentationResult>
	present(WindowState&, PresentableOutput&&) noexcept;
	[[nodiscard]] FlowUi::Result<renderer::ProgressReport>
	collectWorkReports(renderer::ProgressBudget, renderer::RuntimeEventSink&) noexcept;
	[[nodiscard]] FlowUi::Result<renderer::ProgressReport>
	progress(renderer::ProgressBudget, renderer::RuntimeEventSink&) noexcept;
	[[nodiscard]] FlowUi::Result<PreparedFrame> prepareJobs(WindowState&, FlowUi::ViewPortManager&,
															const storage::FrameToken&) noexcept;
	[[nodiscard]] FlowUi::Result<renderer::FrameRecordingResult>
	recordJobs(WindowState&, const PreparedFrame&, FlowUi::ViewPortManager&) noexcept;
	[[nodiscard]] FlowUi::Result<storage::SubmissionToken> submitJobs(WindowState&,
																	  PreparedFrame&&) noexcept;
	[[nodiscard]] FlowUi::Status cancelPrepared(PreparedFrame&&) noexcept;
	[[nodiscard]] FlowUi::Status cancelFrame(WindowState&, const storage::FrameToken&,
											 FlowUi::ViewPortManager&) noexcept;
	[[nodiscard]] FlowUi::Result<renderer::FrameRecordingResult>
	recordFrame(WindowState&, FlowUi::WindowId, uint32_t, const PreparedFrame&,
				FlowUi::ViewPortManager&
#if FLOW_UI_DEV_MODE
				,
				FlowUi::devSystems::DevMonitoringAndReporting&, FlowUi::devSystems::WindowFrameKey,
				FlowUi::devSystems::AppTickId
#endif
				) noexcept;
	[[nodiscard]] bool frameWorkEscaped(const WindowState&,
										const storage::FrameToken&) const noexcept;
	[[nodiscard]] FlowUi::Result<PreparedFrame> prepare(WindowState&, FlowUi::ViewPortManager&,
														const storage::FrameToken&,
														const FlowUi::detail::render::PacketTarget&,
														FlowUi::detail::render::RenderInput
#if FLOW_UI_DEV_MODE
														,
														FlowUi::devSystems::DevTimingRecorder*
#endif
														) noexcept;
};
static_assert(renderer::RendererServiceWorkConcept<WorkContractFixture>);

#define FLOWUI_WORK_NEGATIVE(Name, Declaration) \
	struct Name : WorkContractFixture {         \
		Declaration;                            \
	};                                          \
	static_assert(!renderer::RendererServiceWorkConcept<Name>)
FLOWUI_WORK_NEGATIVE(MissingEscapedWorkQuery,
					 void frameWorkEscaped(const WindowState&, const storage::FrameToken&)
						 const = delete);
FLOWUI_WORK_NEGATIVE(WrongEscapedWorkQuery,
					 [[nodiscard]] uint32_t frameWorkEscaped(const WindowState&,
															 const storage::FrameToken&)
						 const noexcept);
FLOWUI_WORK_NEGATIVE(ThrowingEscapedWorkQuery,
					 [[nodiscard]] bool frameWorkEscaped(const WindowState&,
														 const storage::FrameToken&) const);
#undef FLOWUI_WORK_NEGATIVE

/** Use the existing complete forwarding provider to isolate one missing storage operation. */
struct StorageContractFixture : FlowUi::test::RecordingStorageSystem {
	using RecordingStorageSystem::RecordingStorageSystem;
};
struct MissingStorageQuiescence : StorageContractFixture {
	using StorageContractFixture::StorageContractFixture;
	void quiesceForTerminalRelease() = delete;
};
struct MissingScopedShutdown : StorageContractFixture {
	using StorageContractFixture::shutdown;
	using StorageContractFixture::StorageContractFixture;
	void shutdown(const renderer::TerminalDisposalAccess&) = delete;
};
struct MissingStorageDisposalEntry : StorageContractFixture {
	using StorageContractFixture::StorageContractFixture;
	void beginTerminalDisposal(const renderer::TerminalDisposalAccess&) = delete;
};
struct ThrowingStorageQuiescence : StorageContractFixture {
	using StorageContractFixture::StorageContractFixture;
	[[nodiscard]] FlowUi::Status quiesceForTerminalRelease();
};
struct WrongStorageQuiescenceQuery : StorageContractFixture {
	using StorageContractFixture::StorageContractFixture;
	[[nodiscard]] uint32_t terminalReleaseQuiescent() const noexcept;
};
struct MissingCpuBorrowerQuery : StorageContractFixture {
	using StorageContractFixture::StorageContractFixture;
	void terminalCpuBorrowerCount() const = delete;
};
struct MissingStorageDisposalCompletion : StorageContractFixture {
	using StorageContractFixture::StorageContractFixture;
	void terminalDisposalComplete() const = delete;
};
struct OldStorageLifecycleRevision : StorageContractFixture {
	using StorageContractFixture::StorageContractFixture;
	static constexpr uint32_t contractRevision = 3u;
};
struct OldStorageInterface : StorageContractFixture {
	using StorageContractFixture::StorageContractFixture;
	static constexpr uint32_t interfaceVersionValue = 10u;
};
static_assert(storage::StorageSystemConcept<StorageContractFixture>);
static_assert(!storage::StorageSystemConcept<MissingStorageQuiescence>);
static_assert(!storage::StorageSystemConcept<MissingScopedShutdown>);
static_assert(!storage::StorageSystemConcept<MissingStorageDisposalEntry>);
static_assert(!storage::StorageSystemConcept<ThrowingStorageQuiescence>);
static_assert(!storage::StorageSystemConcept<WrongStorageQuiescenceQuery>);
static_assert(!storage::StorageSystemConcept<MissingCpuBorrowerQuery>);
static_assert(!storage::StorageSystemConcept<MissingStorageDisposalCompletion>);
static_assert(!storage::StorageSystemConcept<OldStorageLifecycleRevision>);
static_assert(!storage::StorageSystemConcept<OldStorageInterface>);

#define FLOWUI_STORAGE_NEGATIVE(Name, Declaration) \
	struct Name : StorageContractFixture {         \
		Declaration;                               \
	};                                             \
	static_assert(!storage::StorageSystemConcept<Name>)
FLOWUI_STORAGE_NEGATIVE(WrongStorageQuiescence,
						[[nodiscard]] bool quiesceForTerminalRelease() noexcept);
FLOWUI_STORAGE_NEGATIVE(
	ThrowingStorageDisposalEntry,
	[[nodiscard]] FlowUi::Status beginTerminalDisposal(const renderer::TerminalDisposalAccess&));
FLOWUI_STORAGE_NEGATIVE(
	WrongStorageDisposalEntry,
	[[nodiscard]] bool beginTerminalDisposal(const renderer::TerminalDisposalAccess&) noexcept);
FLOWUI_STORAGE_NEGATIVE(ThrowingScopedShutdown, [[nodiscard]] FlowUi::Status shutdown(
													const renderer::TerminalDisposalAccess&));
FLOWUI_STORAGE_NEGATIVE(WrongScopedShutdown, [[nodiscard]] bool shutdown(
												 const renderer::TerminalDisposalAccess&) noexcept);
FLOWUI_STORAGE_NEGATIVE(ThrowingStorageQuiescenceQuery,
						[[nodiscard]] bool terminalReleaseQuiescent() const);
FLOWUI_STORAGE_NEGATIVE(ThrowingStorageBorrowerQuery,
						[[nodiscard]] uint32_t terminalCpuBorrowerCount() const);
FLOWUI_STORAGE_NEGATIVE(WrongStorageBorrowerQuery,
						[[nodiscard]] bool terminalCpuBorrowerCount() const noexcept);
FLOWUI_STORAGE_NEGATIVE(ThrowingStorageCompleteQuery,
						[[nodiscard]] bool terminalDisposalComplete() const);
FLOWUI_STORAGE_NEGATIVE(WrongStorageCompleteQuery,
						[[nodiscard]] uint32_t terminalDisposalComplete() const noexcept);
#undef FLOWUI_STORAGE_NEGATIVE

/** This fixture owns no native work; it tests authority bindings rather than fake GPU proof. */
[[nodiscard]] bool authorityBindingChecks() noexcept {
	renderer::TerminalReleaseState state;
	renderer::TerminalReleaseBinding binding{.provider = &state,
											 .graphicsDomainIdentity = 11,
											 .deviceEpoch = 3,
											 .storageIdentity = 17,
											 .storageAttachmentGeneration = 2,
											 .attemptIdentity = 1,
											 .ownedWindowRevision = 1};
	auto prepared = renderer::TerminalReleaseAuthority::prepare(
		state, binding, renderer::TerminalDisposition::NoNativeWork,
		renderer::RetirementAssurance::NotApplicable);
	if (!prepared)
		return false;
	auto permit = std::move(*prepared);
	for (uint32_t variant = 0; variant < 7; ++variant) {
		auto foreign = binding;
		switch (variant) {
		case 0:
			foreign.provider = &permit;
			break;
		case 1:
			++foreign.graphicsDomainIdentity;
			break;
		case 2:
			++foreign.deviceEpoch;
			break;
		case 3:
			++foreign.storageIdentity;
			break;
		case 4:
			++foreign.storageAttachmentGeneration;
			break;
		case 5:
			++foreign.attemptIdentity;
			break;
		case 6:
			++foreign.ownedWindowRevision;
			break;
		}
		if (renderer::TerminalReleaseAuthority::beginDisposal(state, std::move(permit), foreign) ||
			!permit)
			return false;
	}
	if (!renderer::TerminalReleaseAuthority::beginPreparation(state))
		return false;
	++binding.attemptIdentity;
	auto next = renderer::TerminalReleaseAuthority::prepare(
		state, binding, renderer::TerminalDisposition::NoNativeWork,
		renderer::RetirementAssurance::NotApplicable);
	if (!next ||
		renderer::TerminalReleaseAuthority::beginDisposal(state, std::move(permit), binding))
		return false;
	auto moved = std::move(*next);
	if (*next ||
		!renderer::TerminalReleaseAuthority::beginDisposal(state, std::move(moved), binding) ||
		moved)
		return false;
	if (renderer::TerminalReleaseAuthority::beginDisposal(state, std::move(moved), binding))
		return false;
	auto access = renderer::TerminalReleaseAuthority::access(state);
	if (!access || !access->validateFor(17, 11, 3) || access->validateFor(18, 11, 3) ||
		access->validateFor(17, 12, 3) || access->validateFor(17, 11, 4))
		return false;
	if (!renderer::TerminalReleaseAuthority::advanceOwnedWindowRevision(state, 2) || !*access ||
		!access->validateFor(17, 11, 3) ||
		renderer::TerminalReleaseAuthority::advanceOwnedWindowRevision(state, 1))
		return false;
	renderer::TerminalReleaseAuthority::finish(state);
	return !*access && !access->validateFor(17, 11, 3) &&
		   !renderer::TerminalReleaseAuthority::beginPreparation(state);
}

/** An exhausted trusted no-work fixture cannot wrap its binding into fresh authority. */
[[nodiscard]] bool authorityRejectsAttemptWraparound() noexcept {
	renderer::TerminalReleaseState state;
	renderer::TerminalReleaseBinding binding{
		.provider = &state, .attemptIdentity = std::numeric_limits<uint64_t>::max()};
	auto last = renderer::TerminalReleaseAuthority::prepare(
		state, binding, renderer::TerminalDisposition::NoNativeWork,
		renderer::RetirementAssurance::NotApplicable);
	if (!last || !renderer::TerminalReleaseAuthority::beginPreparation(state))
		return false;
	for (const uint64_t rejectedAttempt :
		 {uint64_t{0}, uint64_t{1}, std::numeric_limits<uint64_t>::max() - 1u,
		  std::numeric_limits<uint64_t>::max()}) {
		auto rejected = binding;
		rejected.attemptIdentity = rejectedAttempt;
		if (renderer::TerminalReleaseAuthority::prepare(
				state, rejected, renderer::TerminalDisposition::NoNativeWork,
				renderer::RetirementAssurance::NotApplicable) ||
			renderer::TerminalReleaseAuthority::beginDisposal(state, std::move(*last), rejected) ||
			renderer::TerminalReleaseAuthority::access(state) ||
			state.binding().attemptIdentity != std::numeric_limits<uint64_t>::max())
			return false;
	}
	return true;
}
} // namespace

int main() {
	renderer::TerminalReleasePermit emptyPermit;
	renderer::TerminalDisposalAccess emptyAccess;
	if (emptyPermit || emptyAccess)
		return 1;
	if (!authorityBindingChecks())
		return 2;
	if (!authorityRejectsAttemptWraparound())
		return 3;
	std::puts("H03PASS C01.lifecycle-authority-traits");
	std::puts("H03PASS C02.required-lifecycle-concepts");
	std::puts("H03PASS C03.provider-domain-bindings");
	std::puts("H03PASS C04.storage-registry-attachment-bindings");
	std::puts("H03PASS C05.epoch-attempt-move-consumption-bindings");
	std::puts("H03PASS C06.certified-monotonic-removal");
	return 0;
}
