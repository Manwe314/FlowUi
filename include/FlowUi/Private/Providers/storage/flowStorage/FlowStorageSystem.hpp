#pragma once

#include <memory>
#include <optional>

#include "FlowUi/Private/Contracts/application/StepResult.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererNativeGroupTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererResourceAllocationConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererStorageTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTeardownTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTransferTypes.hpp"
#include "FlowUi/Private/Contracts/storage/StorageContractMetadata.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"

#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererTypesSelection.hpp"

namespace FlowUi::detail::storage {

/** Default concrete storage implementation for the selected renderer family. */
class FlowStorageSystem final {
public:
	static constexpr uint32_t contractRevision = storageContractRevision;
	static constexpr bool mayDeferTerminalQuiescence = (FLOWUI_CONFIG_PROVIDER_STORAGE_POLICY & 1u) != 0;
	static constexpr uint32_t interfaceVersionValue = currentStorageInterfaceVersion;
	static constexpr uint64_t supportedCapabilities = flowStorageSupportedCapabilities;
	static constexpr uint32_t CurrentInterfaceVersion = interfaceVersionValue;

	/** Affine authority over one prepared, durably reserved non-window transfer job. */
	class PreparedUpload final {
	public:
		PreparedUpload() noexcept = default;
		~PreparedUpload() noexcept;
		PreparedUpload(PreparedUpload&& other) noexcept;
		PreparedUpload& operator=(PreparedUpload&& other) noexcept;
		PreparedUpload(const PreparedUpload&) = delete;
		PreparedUpload& operator=(const PreparedUpload&) = delete;
		[[nodiscard]] explicit operator bool() const noexcept { return owner_ != nullptr; }
		[[nodiscard]] SubmissionToken submission() const noexcept { return submission_; }
		[[nodiscard]] renderer::ActiveGraphicsTypes::TransferPayload* payload() const noexcept {
			return payload_;
		}

	private:
		friend class FlowStorageSystem;
		void disarm() noexcept {
			owner_ = nullptr;
			payload_ = nullptr;
			submission_ = {};
			admission_ = nullptr;
		}
		FlowStorageSystem* owner_ = nullptr;
		renderer::ActiveGraphicsTypes::TransferPayload* payload_ = nullptr;
		SubmissionToken submission_{};
		SubmissionAdmissionState* admission_ = nullptr;
	};

	/** Affine accounting authority for registered independent work, without a presentation frame.
	 */
	class PreparedJob final {
	public:
		PreparedJob() noexcept = default;
		~PreparedJob() noexcept;
		PreparedJob(PreparedJob&& other) noexcept;
		PreparedJob& operator=(PreparedJob&& other) noexcept;
		PreparedJob(const PreparedJob&) = delete;
		PreparedJob& operator=(const PreparedJob&) = delete;
		[[nodiscard]] SubmissionToken submission() const noexcept { return submission_; }
		[[nodiscard]] explicit operator bool() const noexcept { return owner_ != nullptr; }

	private:
		friend class FlowStorageSystem;
		void disarm() noexcept {
			owner_ = nullptr;
			submission_ = {};
			admission_ = nullptr;
		}
		FlowStorageSystem* owner_ = nullptr;
		SubmissionToken submission_{};
		SubmissionAdmissionState* admission_ = nullptr;
	};
	/** Reserve all accounting and resource interests for one real ownerless graphics job. */
	[[nodiscard]] Result<PreparedJob> reserveJob(std::span<const ResourceUse> resources,
												 WindowId resourceOwner = InvalidWindowId) noexcept;
	[[nodiscard]] Status commitJob(PreparedJob&& job, SubmissionToken receipt) noexcept;
	[[nodiscard]] Status abortJob(PreparedJob&& job) noexcept;
	void quarantineJob(PreparedJob&& job) noexcept;
	/** Borrow native operations; the operations and graphics roots must outlive storage. */
	explicit FlowStorageSystem(renderer::ActiveResourceOps& resourceOps);
	~FlowStorageSystem() noexcept;

	FlowStorageSystem(const FlowStorageSystem&) = delete;
	FlowStorageSystem& operator=(const FlowStorageSystem&) = delete;
	FlowStorageSystem(FlowStorageSystem&&) = delete;
	FlowStorageSystem& operator=(FlowStorageSystem&&) = delete;

	/** Check that storage borrows this exact selected graphics operations owner. */
	[[nodiscard]] bool
	usesResourceOps(const renderer::ActiveResourceOps& operations) const noexcept;
	/** Observe the graphics domain borrowed by all registered native payloads. */
	/** Unique storage registry identity, distinct from the associated graphics device domain. */
	[[nodiscard]] uint64_t storageDomainIdentity() const noexcept;
	[[nodiscard]] bool matchesNativeGroupDomain(ResourceUse resource) const noexcept;
	/** Observe a retained or retiring registration without borrowing its native payload. */
	[[nodiscard]] bool nativeGroupRegistrationAlive(ResourceUse resource) const noexcept;
	/** Resolve the exact native registration ownership scope before cross-window native access. */
	[[nodiscard]] Result<WindowId> nativeGroupWindow(ResourceUse resource) const noexcept;
	[[nodiscard]] uint64_t graphicsDomainIdentity() const noexcept;
	[[nodiscard]] uint64_t graphicsDeviceEpoch() const noexcept;
	void initialize(const StorageConfig& config);
	/** Close CPU admission and join publishers, yielding on callback-driven hosts. */
	[[nodiscard]] StepResult<mayDeferTerminalQuiescence> quiesceForTerminalRelease() noexcept;
	/** Observe whether the terminal CPU barrier completed with all borrowers returned. */
	[[nodiscard]] bool terminalReleaseQuiescent() const noexcept;
	/** Observe completed payload disposal before the renderer may release its storage borrow. */
	[[nodiscard]] bool terminalDisposalComplete() const noexcept;
	/** Observe live external admission/write borrowers that prevent terminal disposal. */
	[[nodiscard]] uint32_t terminalCpuBorrowerCount() const noexcept;
	/** Install live terminal authorization before releasing manager/controller owner references. */
	[[nodiscard]] Status
	beginTerminalDisposal(const renderer::TerminalDisposalAccess& access) noexcept;
	/** Dispose native payloads only under this registry's live selected-provider certification. */
	[[nodiscard]] Status shutdown(const renderer::TerminalDisposalAccess& access) noexcept;
	/** Dispose an empty/already disposed registry; unresolved native ownership is fatal. */
	void shutdown() noexcept;
	/* Effective startup hint, resolved before storage initialization. */
	[[nodiscard]] uint64_t
	initial_memory_capacity(FlowUi::detail::InitialCapacityTarget target) const noexcept;
	[[nodiscard]] uint32_t interfaceVersion() const noexcept;
	[[nodiscard]] uint64_t capabilities() const noexcept;

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	[[nodiscard]] const ::FlowUi::detail::MemoryDemandControl*
	memory_demand_control() const noexcept;
#endif
	void registerWindow(WindowId id, const WindowStorageDesc& desc);
	void unregisterWindow(WindowId id, SubmissionSerial lastUse);
	[[nodiscard]] FrameToken beginFrame(WindowId id, const FrameStorageDesc& desc);
	/** Begin a bounded offscreen accounting lease independent of this owner's presentation frame.
	 */
	[[nodiscard]] FrameToken beginJob(WindowId owner, const FrameStorageDesc& desc);
	[[nodiscard]] FrameReadLease sealFrame(const FrameToken& frame);
	/** Freeze an actual offscreen job; presentation-frame tokens are rejected. */
	[[nodiscard]] FrameReadLease sealJob(const FrameToken& job);
	void cancelFrame(const FrameToken& frame) noexcept;

	[[nodiscard]] MemoryBlock allocatePersistent(size_t bytes, size_t alignment,
												 MemoryClass memoryClass, StringId debugName);
	[[nodiscard]] MemoryBlock allocatePersistent(size_t bytes, size_t alignment,
												 const AllocationTag& tag);
	void releasePersistent(MemoryBlock block) noexcept;
	[[nodiscard]] ArenaView frameArena(const FrameToken& frame, MemoryClass memoryClass);
	[[nodiscard]] ArenaView workerArena(const FrameToken& frame, uint32_t workerIndex);
	[[nodiscard]] BufferWriteView beginBufferWrite(const FrameToken& frame, BufferHandle buffer,
												   uint64_t destinationOffset, uint64_t bytes,
												   BufferWriteMode mode = BufferWriteMode::Default);
	void commitBufferWrite(const FrameToken& frame, const BufferWriteView& write,
						   uint64_t bytesWritten);
	void writeBuffer(const FrameToken& frame, BufferHandle buffer, uint64_t destinationOffset,
					 std::span<const std::byte> bytes);

	[[nodiscard]] StringId intern(std::string_view value);
	[[nodiscard]] std::string_view string(StringId id) const noexcept;
	bool markDiagnosticOnce(ResourceKey key, uint32_t diagnosticCode);
	void clearDiagnosticMark(ResourceKey key, uint32_t diagnosticCode);
	[[nodiscard]] ManagerRecordHandle createManagerRecord(const ManagerRecordDesc& desc);
	[[nodiscard]] ManagerRecordHandle findManagerRecord(ResourceKey key,
														ResourceKind kind) const noexcept;
	[[nodiscard]] void* managerRecordData(ManagerRecordHandle handle, ResourceKind kind) noexcept;
	[[nodiscard]] const void* managerRecordData(ManagerRecordHandle handle,
												ResourceKind kind) const noexcept;
	bool removeManagerRecord(ResourceKey key, ResourceKind kind);
	void releaseWindowManagerRecords(WindowId window) noexcept;
	[[nodiscard]] PersistentRecordHandle createPersistentRecord(const PersistentRecordDesc& desc);
	[[nodiscard]] PersistentRecordView persistentRecord(PersistentRecordHandle handle,
														ResourceKind kind) noexcept;
	[[nodiscard]] ConstPersistentRecordView persistentRecord(PersistentRecordHandle handle,
															 ResourceKind kind) const noexcept;
	bool removePersistentRecord(PersistentRecordHandle handle, ResourceKind kind) noexcept;
	void releaseWindowPersistentRecords(WindowId window) noexcept;
	void noteManagerMutation(WindowId window);
	[[nodiscard]] ManagerFrameView managerFrameView(const FrameToken& frame) const noexcept;
	[[nodiscard]] uint64_t managerSharedRevision() const noexcept;
	[[nodiscard]] uint64_t managerWindowRevision(WindowId window) const noexcept;
	void setRecordFailureCountdown(uint32_t checkpoints) noexcept;
	/** Compatibility alias for deterministic record failure injection. */
	void setManagerFailureCountdown(uint32_t checkpoints) noexcept {
		setRecordFailureCountdown(checkpoints);
	}
	[[nodiscard]] BlobHandle createBlob(std::span<const std::byte> bytes, StringId debugName);
	[[nodiscard]] std::span<const std::byte> readBlob(BlobHandle handle) const noexcept;
	void releaseBlob(BlobHandle handle, SubmissionSerial lastUse = 0);

	[[nodiscard]] BufferHandle createBuffer(const BufferDesc& desc);
	[[nodiscard]] ImageHandle createImage(const ImageDesc& desc);
	[[nodiscard]] ImageViewHandle createImageView(ImageHandle image, const ImageViewDesc& desc);
	[[nodiscard]] SamplerHandle acquireSampler(const SamplerDesc& desc);
	void releaseBuffer(BufferHandle buffer, SubmissionSerial lastUse = 0);
	void releaseImage(ImageHandle image, SubmissionSerial lastUse = 0);
	void releaseImageView(ImageViewHandle view, SubmissionSerial lastUse = 0);
	void releaseSampler(SamplerHandle sampler, SubmissionSerial lastUse = 0);

	[[nodiscard]] TextureHandle publishTexture(ResourceKey key, const TextureViewDesc& desc,
											   bool* inserted = nullptr);
	[[nodiscard]] TextureHandle createAnonymousTexture(const TextureViewDesc& desc);
	/** Retain the exact current logical publication independently of future source replacement. */
	[[nodiscard]] Result<TextureHandle> snapshotTexture(TextureHandle texture) noexcept;
	void releaseAnonymousTexture(TextureHandle texture, SubmissionSerial lastUse = 0);
	[[nodiscard]] TextureHandle replaceTexture(ResourceKey key, const TextureViewDesc& desc);
	bool removeTexture(ResourceKey key, SubmissionSerial lastUse = 0);
	[[nodiscard]] TextureHandle findTexture(ResourceKey key) const noexcept;
	[[nodiscard]] TextureMetadata textureMetadata(TextureHandle texture) const noexcept;
	[[nodiscard]] bool textureRetirementComplete(TextureHandle texture) const noexcept;
	void setFallbackTexture(TextureHandle texture);
#if FLOWUI_CONFIG_DEV_MODE
	[[nodiscard]] DevTextureMetadata devTextureMetadata(TextureHandle texture) const noexcept;
	[[nodiscard]] bool retainTextureForDevInspection(TextureHandle texture) noexcept;
	void releaseTextureFromDevInspection(TextureHandle texture);
#endif

	/** Prepare native writes and reserve their exact child pins/retirement quota before apply. */
	[[nodiscard]] PreparedTextureBindings
	prepareTextureBindings(const FrameToken& frame, std::span<const TextureHandle> textures);
	/** Prepare the exact native binding sink without replacing another encoder's bundle. */
	[[nodiscard]] PreparedTextureBindings
	prepareTextureBindings(const FrameToken& frame, std::span<const TextureHandle> textures,
						   RendererBindingHandle targetBundle);
	/** Confirm exact applied native writes without allocation by transferring prepared child pins.
	 * Repeated confirmations are idempotent; unapplied entries remain dirty and owned by the
	 * attempt.
	 */
	void acknowledgeTextureBindings(const FrameToken& frame,
									std::span<const DescriptorWriteRecord> appliedBindings);
	/** Invalidate CPU acknowledgements after slot completion; native dependency holds persist
	 * until the entries are overwritten or their descriptor bundle is retired.
	 */
	void acknowledgeTextureBindings(const FrameToken& frame,
									std::span<const DescriptorWriteRecord> appliedBindings,
									RendererBindingHandle targetBundle);
	void resetTextureBindings(WindowId id, uint32_t frameSlot);
	[[nodiscard]] ResolvedTextureBinding resolveTexture(const FrameToken& frame,
														TextureHandle texture);
	void trackUse(const FrameToken& frame, BufferHandle buffer);
	void trackUse(const FrameToken& frame, ImageHandle image);
	void trackUses(const FrameToken& frame, std::span<const ResourceUse> resources);
	void invalidateWindowBindings(WindowId id, TextureHandle texture);
	[[nodiscard]] StorageReadView readView(const FrameReadLease& lease) const;
	[[nodiscard]] WindowBindingView windowBindingView(const FrameReadLease& lease) const;
	[[nodiscard]] WindowStorageSnapshot windowSnapshot(WindowId id) const;

	[[nodiscard]] UploadTicket enqueueUpload(const UploadRequest& request);
	[[nodiscard]] ResourceState uploadState(UploadTicket ticket) const noexcept;
	/** Prepare and reserve one queued non-window transfer; an empty optional means no queued work.
	 */
	[[nodiscard]] Result<std::optional<PreparedUpload>> prepareUpload() noexcept;
	/** Commit native acceptance without allocation; readiness still requires exact completion
	 * proof. */
	[[nodiscard]] Status commitUpload(PreparedUpload&& prepared, SubmissionToken receipt) noexcept;
	/** Resolve only proven unsubmitted transfer work and its reservation hole. */
	[[nodiscard]] Status abortUpload(PreparedUpload&& prepared) noexcept;
	/** Keep uncertain transfer resources until terminal graphics-domain teardown. */
	void quarantineUpload(PreparedUpload&& prepared) noexcept;
	[[nodiscard]] uint64_t queuedUploadCount() const noexcept;
	[[nodiscard]] bool hasPendingUploads() const noexcept;
	/** Stop native admission after authoritative domain loss while retaining all outstanding
	 * interests. */
	void stopSubmissionAdmission() noexcept;
	/** Bind the selected renderer submission authority before admitting transfers. */
	void setTransferExecutor(renderer::TransferExecutor executor) noexcept;
	void flushUploads();
	/** Reserve all submission bookkeeping before work can escape to the device. */
	[[nodiscard]] Result<SubmissionReservation>
	reserveSubmission(const FrameReadLease& lease) noexcept;
	/** Commit accepted work without allocation, waiting, or application callbacks. */
	[[nodiscard]] Status commitSubmission(SubmissionReservation&& reservation,
										  SubmissionToken receipt) noexcept;
	/** Resolve a reservation only after the caller has established that no work escaped. */
	[[nodiscard]] Status abortSubmission(SubmissionReservation&& reservation) noexcept;
	/** Stop admission and retain all interests when native acceptance is uncertain. */
	void quarantineSubmission(SubmissionReservation&& reservation) noexcept;
	[[nodiscard]] SubmissionToken noteSubmission(const FrameReadLease& lease);
	/** Consume exact native completion evidence; an acceptance receipt cannot complete work. */
	void noteCompleted(CompletionProof proof);
	[[nodiscard]] SubmissionSerial completedSerial() const noexcept;

	void retire(const RetirementRequest& request);
	void collect();
	void trim(uint64_t targetBytes);

	[[nodiscard]] StorageStats stats() const;
	[[nodiscard]] ResourceStats resourceStats(ResourceKind kind) const;
#if FLOWUI_CONFIG_DEV_MODE
	void appendMemorySnapshot(const StorageMemorySnapshotRequest& request,
							  StorageMemorySnapshot& destination) const;
#endif
	[[nodiscard]] bool validateHandle(ResourceKind kind, uint32_t index,
									  uint32_t generation) const noexcept;
	void setBudget(uint64_t cpuBytes, uint64_t gpuBytes);
	/** Register a semantic binding sink retaining its selected native group and exact child
	 * bindings. */
	[[nodiscard]] RendererBindingHandle createRendererBinding(const RendererBindingDesc& desc);
	void releaseRendererBinding(RendererBindingHandle binding, SubmissionSerial lastUse = 0);

	[[nodiscard]] NativeBufferView nativeBuffer(BufferHandle buffer) const noexcept;
	[[nodiscard]] NativeImageView nativeImage(ImageHandle image) const noexcept;
	[[nodiscard]] NativeImageViewInfo nativeImageView(ImageViewHandle view) const noexcept;
	[[nodiscard]] NativeSamplerInfo nativeSampler(SamplerHandle sampler) const noexcept;
	/** Observe exact selected image access; the caller retains the frozen texture registration. */
	[[nodiscard]] Result<NativeTextureSource>
	nativeTextureSource(TextureHandle texture) const noexcept;
	/** Freeze backing and exclude new physical writes until the observation has been admitted. */
	[[nodiscard]] Result<TextureHandle>
	pinTextureForReadback(TextureHandle source, uint32_t* sourceRevision = nullptr) noexcept;
	/** Release an observation exclusion and its snapshot creator reference exactly once. */
	void releaseReadbackPin(TextureHandle snapshot) noexcept;
	[[nodiscard]] bool imageReadbackPinned(ImageHandle image) const noexcept;
	/** Whether an immutable retained publication still owns this exact backing version. */
	[[nodiscard]] bool imageSnapshotPinned(ImageHandle image) const noexcept;
	/** Commit accepted selected access state without changing logical readiness. */
	void commitImageAccess(ImageHandle image,
						   renderer::ActiveGraphicsTypes::ImageAccessState access) noexcept;

	/** Adopt an arbitrary move-only native lifetime group and retain every external dependency.
	 * Failure leaves the candidate owned by the caller. Groups are immutable after publication;
	 * dependencies therefore form a directed acyclic graph of earlier registrations.
	 */
	template <typename Group>
		requires renderer::RendererOwnedPayloadConcept<Group>
	[[nodiscard]] Result<NativeObjectGroupHandle<Group>>
	adoptNativeGroup(Group&& candidate, std::span<const ResourceUse> dependencies = {},
					 WindowId window = InvalidWindowId, StringId debugName = 0) noexcept {
		uint64_t candidateDomain = graphicsDomainIdentity();
		uint64_t candidateEpoch = graphicsDeviceEpoch();
		if constexpr (
			requires { candidate.graphicsDomainIdentity(); } ||
			requires { candidate.graphicsDeviceEpoch(); }) {
			static_assert(NativeObjectGroupDomainConcept<Group>,
						  "A native group's declared graphics domain and epoch must be exact "
						  "noexcept uint64_t observers.");
			candidateDomain = candidate.graphicsDomainIdentity();
			candidateEpoch = candidate.graphicsDeviceEpoch();
		}
		NativeGroupAllocationFacts nativeAllocation{};
		if constexpr (requires(const Group& observed) {
						  {
							  observed.nativeAllocationFacts()
						  } noexcept -> std::same_as<NativeGroupAllocationFacts>;
					  })
			nativeAllocation = candidate.nativeAllocationFacts();
		NativeGroupMetadataFacts metadata{};
		if constexpr (requires(const Group& observed) {
						  {
							  observed.metadataMemoryFacts()
						  } noexcept -> std::same_as<NativeGroupMetadataFacts>;
					  })
			metadata = candidate.metadataMemoryFacts();
		const NativeObjectGroupDesc desc{
			.dependencies = dependencies,
			.candidate = &candidate,
			.typeIdentity = &nativeObjectGroupTypeIdentity<Group>,
			.construct =
				+[](void* destination, void* source) noexcept {
					std::construct_at(static_cast<Group*>(destination),
									  std::move(*static_cast<Group*>(source)));
				},
			.destroy =
				+[](void* payload) noexcept { std::destroy_at(static_cast<Group*>(payload)); },
			.bytes = sizeof(Group),
			.alignment = alignof(Group),
			.nativeAllocation = nativeAllocation,
			.metadata = metadata,
			.graphicsDomainIdentity = candidateDomain,
			.deviceEpoch = candidateEpoch,
			.window = window,
			.debugName = debugName};
		auto result = adoptNativeGroupErased(desc);
		if (!result)
			return unexpectedError(result.error());
		return NativeObjectGroupHandle<Group>{*result, storageDomainIdentity(),
											  graphicsDomainIdentity(), graphicsDeviceEpoch()};
	}
	/** Acquire another owned reference only if this exact typed group is still published. */
	template <typename Group>
	[[nodiscard]] Result<NativeObjectGroupHandle<Group>>
	acquireNativeGroup(NativeObjectGroupHandle<Group> handle) noexcept {
		if (!matchesNativeGroupDomain(useOf(handle)))
			return unexpectedError(
				makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ResourceValidateHandle));
		const auto status = retainNativeGroupRegistration(handle.registration,
														  &nativeObjectGroupTypeIdentity<Group>);
		if (!status)
			return unexpectedError(status.error());
		return handle;
	}
	/** Borrow a matching immutable native group while its registration/use lease is retained. */
	template <typename Group>
	[[nodiscard]] const Group* nativeGroup(NativeObjectGroupHandle<Group> handle) const noexcept {
		if (!matchesNativeGroupDomain(useOf(handle)))
			return nullptr;
		return static_cast<const Group*>(
			nativeGroupErased(handle.registration, &nativeObjectGroupTypeIdentity<Group>));
	}
	/** Release an owner's group reference; accepted uses and dependencies delay reclamation. */
	template <typename Group>
	void releaseNativeGroup(NativeObjectGroupHandle<Group> handle, SubmissionSerial lastUse = 0) {
		if (!matchesNativeGroupDomain(useOf(handle)) ||
			!nativeGroupErased(handle.registration, &nativeObjectGroupTypeIdentity<Group>))
			return;
		releaseNativeGroupRegistration(handle.registration, lastUse);
	}
	/** Type-erased implementation boundary used by selected storage implementations. */
	[[nodiscard]] Result<RendererObjectHandle>
	adoptNativeGroupErased(const NativeObjectGroupDesc& desc) noexcept;
	[[nodiscard]] const void* nativeGroupErased(RendererObjectHandle handle,
												const void* typeIdentity) const noexcept;
	[[nodiscard]] Status retainNativeGroupRegistration(RendererObjectHandle handle,
													   const void* typeIdentity) noexcept;
	void releaseNativeGroupRegistration(RendererObjectHandle handle, SubmissionSerial lastUse = 0);

private:
	void shutdownAuthorized() noexcept;
	void acknowledgeTextureBindingsImpl(const FrameToken& frame,
										std::span<const DescriptorWriteRecord> appliedBindings,
										std::optional<RendererBindingHandle> target);
	[[nodiscard]] Status finishUpload(SubmissionToken token, bool completed) noexcept;
	[[nodiscard]] FrameToken beginScopedFrame(WindowId owner, const FrameStorageDesc& desc,
											  FrameScope scope);
	[[nodiscard]] FrameReadLease sealScopedFrame(const FrameToken& frame);
	void commitBufferWriteInternal(
		const FrameToken& frame,
		const BufferWriteView& write,
		uint64_t bytesWritten,
		const std::byte* sourceData);

	[[nodiscard]] Result<TextureHandle> snapshotTextureImpl(TextureHandle texture,
															bool immutable) noexcept;
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

} // namespace FlowUi::detail::storage
