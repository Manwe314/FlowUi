#pragma once

#include "FlowUi/Private/Contracts/application/StepResult.hpp"
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>

#include "FlowUi/Private/Contracts/renderer/RendererNativeGroupTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererStorageTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTeardownTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTransferTypes.hpp"
#include "FlowUi/Private/Contracts/storage/StorageContractMetadata.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"

#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererTypesSelection.hpp"

namespace FlowUi::detail::storage {

/** Complete private storage contract for the selected renderer family.
 * Finish frame-local CPU publication before yielding. On a callback-driven owner, terminal
 * quiescence closes admission and returns Pending until any outstanding publishers finish.
 * Retry without blocking and retain the storage roots until release is authorized.
 */
template <typename Storage>
concept StorageSystemConcept =
	std::is_constructible_v<Storage, renderer::ActiveResourceOps&> &&
	std::is_nothrow_destructible_v<Storage> &&
	!std::is_copy_constructible_v<typename Storage::PreparedUpload> &&
	std::is_nothrow_move_constructible_v<typename Storage::PreparedUpload> &&
	!std::is_copy_constructible_v<typename Storage::PreparedJob> &&
	std::is_nothrow_move_constructible_v<typename Storage::PreparedJob> &&
	requires(
		Storage& storage, const Storage& observed, const StorageConfig& config,
		const renderer::ActiveResourceOps& operations,
		FlowUi::detail::InitialCapacityTarget capacityTarget, WindowId window,
		const WindowStorageDesc& windowDesc, const FrameStorageDesc& frameDesc,
		const FrameToken& frame, const FrameReadLease& lease, SubmissionSerial serial, size_t bytes,
		size_t alignment, uint64_t offset, uint64_t byteCount, uint32_t count,
		MemoryClass memoryClass, StringId debugName, const AllocationTag& tag, MemoryBlock block,
		BufferHandle buffer, ImageHandle image, ImageViewHandle imageView, SamplerHandle sampler,
		TextureHandle texture, BlobHandle blob, BufferWriteMode writeMode,
		const BufferWriteView& write, std::string_view text, ResourceKey key, ResourceKind kind,
		ManagerRecordHandle managerHandle, const ManagerRecordDesc& managerDesc,
		PersistentRecordHandle persistentHandle, const PersistentRecordDesc& persistentDesc,
		std::span<const std::byte> byteSpan, const BufferDesc& bufferDesc,
		const ImageDesc& imageDesc, const ImageViewDesc& imageViewDesc,
		const SamplerDesc& samplerDesc, const TextureViewDesc& textureDesc, bool* inserted,
		std::span<const TextureHandle> textures,
		std::span<const DescriptorWriteRecord> descriptorWrites,
		std::span<const ResourceUse> resources, const UploadRequest& uploadRequest,
		renderer::TransferExecutor executor, UploadTicket uploadTicket, SubmissionToken submission,
		CompletionProof& completionProof, SubmissionReservation& reservation,
		const RetirementRequest& retirement, const RendererBindingDesc& bindingDesc,
		RendererBindingHandle descriptors, const NativeObjectGroupDesc& nativeGroupDesc,
		RendererObjectHandle nativeGroup, const void* groupTypeIdentity,
		const renderer::TerminalDisposalAccess& disposalAccess) {
		// Must be usable as a constant expression, not just a runtime value.
		typename std::integral_constant<uint32_t, Storage::contractRevision>;
		typename std::integral_constant<uint32_t, Storage::interfaceVersionValue>;
		typename std::integral_constant<uint64_t, Storage::supportedCapabilities>;
		requires std::same_as<decltype(Storage::contractRevision), const uint32_t>;
		requires std::same_as<decltype(Storage::interfaceVersionValue), const uint32_t>;
		requires std::same_as<decltype(Storage::supportedCapabilities), const uint64_t>;
		requires std::same_as<decltype(Storage::mayDeferTerminalQuiescence), const bool>;
		typename std::bool_constant<Storage::mayDeferTerminalQuiescence>;
		requires(Storage::contractRevision == storageContractRevision);
		requires(Storage::interfaceVersionValue == currentStorageInterfaceVersion);
		requires((Storage::supportedCapabilities & requiredStorageCapabilities) ==
				 requiredStorageCapabilities);

		{ observed.usesResourceOps(operations) } noexcept -> std::same_as<bool>;
		{ observed.storageDomainIdentity() } noexcept -> std::same_as<uint64_t>;
		{ observed.graphicsDomainIdentity() } noexcept -> std::same_as<uint64_t>;
		{ observed.graphicsDeviceEpoch() } noexcept -> std::same_as<uint64_t>;
		{
			storage.adoptNativeGroupErased(nativeGroupDesc)
		} noexcept -> std::same_as<Result<RendererObjectHandle>>;
		{
			observed.nativeGroupErased(nativeGroup, groupTypeIdentity)
		} noexcept -> std::same_as<const void*>;
		{
			storage.retainNativeGroupRegistration(nativeGroup, groupTypeIdentity)
		} noexcept -> std::same_as<Status>;
		{ storage.releaseNativeGroupRegistration(nativeGroup) } -> std::same_as<void>;
		{ storage.releaseNativeGroupRegistration(nativeGroup, serial) } -> std::same_as<void>;
		{ storage.initialize(config) } -> std::same_as<void>;
		{ storage.shutdown() } noexcept -> std::same_as<void>;
		{
			storage.quiesceForTerminalRelease()
		} noexcept -> std::same_as<StepResult<Storage::mayDeferTerminalQuiescence>>;
		{ observed.terminalReleaseQuiescent() } noexcept -> std::same_as<bool>;
		{ observed.terminalDisposalComplete() } noexcept -> std::same_as<bool>;
		{ observed.terminalCpuBorrowerCount() } noexcept -> std::same_as<uint32_t>;
		{ storage.beginTerminalDisposal(disposalAccess) } noexcept -> std::same_as<Status>;
		{ storage.shutdown(disposalAccess) } noexcept -> std::same_as<Status>;
		{ observed.interfaceVersion() } noexcept -> std::same_as<uint32_t>;
		{ observed.capabilities() } noexcept -> std::same_as<uint64_t>;
		{ observed.initial_memory_capacity(capacityTarget) } noexcept -> std::same_as<uint64_t>;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
		{
			observed.memory_demand_control()
		} noexcept -> std::same_as<const FlowUi::detail::MemoryDemandControl*>;
#endif
		{ storage.registerWindow(window, windowDesc) } -> std::same_as<void>;
		{ storage.unregisterWindow(window, serial) } -> std::same_as<void>;
		{ storage.beginJob(window, frameDesc) } -> std::same_as<FrameToken>;
		{ storage.sealJob(frame) } -> std::same_as<FrameReadLease>;
		{ storage.beginFrame(window, frameDesc) } -> std::same_as<FrameToken>;
		{ storage.sealFrame(frame) } -> std::same_as<FrameReadLease>;
		{ storage.cancelFrame(frame) } noexcept -> std::same_as<void>;

		{
			storage.allocatePersistent(bytes, alignment, memoryClass, debugName)
		} -> std::same_as<MemoryBlock>;
		{ storage.allocatePersistent(bytes, alignment, tag) } -> std::same_as<MemoryBlock>;
		{ storage.releasePersistent(block) } noexcept -> std::same_as<void>;
		{ storage.frameArena(frame, memoryClass) } -> std::same_as<ArenaView>;
		{ storage.workerArena(frame, count) } -> std::same_as<ArenaView>;
		{
			storage.beginBufferWrite(frame, buffer, offset, byteCount, writeMode)
		} -> std::same_as<BufferWriteView>;
		{
			storage.beginBufferWrite(frame, buffer, offset, byteCount)
		} -> std::same_as<BufferWriteView>;
		{ storage.commitBufferWrite(frame, write, byteCount) } -> std::same_as<void>;
		{ storage.writeBuffer(frame, buffer, offset, byteSpan) } -> std::same_as<void>;

		{ storage.intern(text) } -> std::same_as<StringId>;
		{ observed.string(debugName) } noexcept -> std::same_as<std::string_view>;
		{ storage.markDiagnosticOnce(key, count) } -> std::same_as<bool>;
		{ storage.clearDiagnosticMark(key, count) } -> std::same_as<void>;
		{ storage.createManagerRecord(managerDesc) } -> std::same_as<ManagerRecordHandle>;
		{ observed.findManagerRecord(key, kind) } noexcept -> std::same_as<ManagerRecordHandle>;
		{ storage.managerRecordData(managerHandle, kind) } noexcept -> std::same_as<void*>;
		{ observed.managerRecordData(managerHandle, kind) } noexcept -> std::same_as<const void*>;
		{ storage.removeManagerRecord(key, kind) } -> std::same_as<bool>;
		{ storage.releaseWindowManagerRecords(window) } noexcept -> std::same_as<void>;
		{ storage.createPersistentRecord(persistentDesc) } -> std::same_as<PersistentRecordHandle>;
		{
			storage.persistentRecord(persistentHandle, kind)
		} noexcept -> std::same_as<PersistentRecordView>;
		{
			observed.persistentRecord(persistentHandle, kind)
		} noexcept -> std::same_as<ConstPersistentRecordView>;
		{ storage.removePersistentRecord(persistentHandle, kind) } noexcept -> std::same_as<bool>;
		{ storage.releaseWindowPersistentRecords(window) } noexcept -> std::same_as<void>;
		{ storage.noteManagerMutation(window) } -> std::same_as<void>;
		{ observed.managerFrameView(frame) } noexcept -> std::same_as<ManagerFrameView>;
		{ observed.managerSharedRevision() } noexcept -> std::same_as<uint64_t>;
		{ observed.managerWindowRevision(window) } noexcept -> std::same_as<uint64_t>;
		{ storage.setRecordFailureCountdown(count) } noexcept -> std::same_as<void>;
		{ storage.createBlob(byteSpan, debugName) } -> std::same_as<BlobHandle>;
		{ observed.readBlob(blob) } noexcept -> std::same_as<std::span<const std::byte>>;
		{ storage.releaseBlob(blob, serial) } -> std::same_as<void>;
		{ storage.releaseBlob(blob) } -> std::same_as<void>;

		{ storage.createBuffer(bufferDesc) } -> std::same_as<BufferHandle>;
		{ storage.createImage(imageDesc) } -> std::same_as<ImageHandle>;
		{ storage.createImageView(image, imageViewDesc) } -> std::same_as<ImageViewHandle>;
		{ storage.acquireSampler(samplerDesc) } -> std::same_as<SamplerHandle>;
		{ storage.releaseBuffer(buffer, serial) } -> std::same_as<void>;
		{ storage.releaseBuffer(buffer) } -> std::same_as<void>;
		{ storage.releaseImage(image, serial) } -> std::same_as<void>;
		{ storage.releaseImage(image) } -> std::same_as<void>;
		{ storage.releaseImageView(imageView, serial) } -> std::same_as<void>;
		{ storage.releaseImageView(imageView) } -> std::same_as<void>;
		{ storage.releaseSampler(sampler, serial) } -> std::same_as<void>;
		{ storage.releaseSampler(sampler) } -> std::same_as<void>;

		{ storage.publishTexture(key, textureDesc, inserted) } -> std::same_as<TextureHandle>;
		{ storage.publishTexture(key, textureDesc) } -> std::same_as<TextureHandle>;
		{ storage.createAnonymousTexture(textureDesc) } -> std::same_as<TextureHandle>;
		{ storage.snapshotTexture(texture) } noexcept -> std::same_as<Result<TextureHandle>>;
		{ storage.releaseAnonymousTexture(texture, serial) } -> std::same_as<void>;
		{ storage.releaseAnonymousTexture(texture) } -> std::same_as<void>;
		{ storage.replaceTexture(key, textureDesc) } -> std::same_as<TextureHandle>;
		{ storage.removeTexture(key, serial) } -> std::same_as<bool>;
		{ storage.removeTexture(key) } -> std::same_as<bool>;
		{ observed.findTexture(key) } noexcept -> std::same_as<TextureHandle>;
		{ observed.textureMetadata(texture) } noexcept -> std::same_as<TextureMetadata>;
		{ observed.textureRetirementComplete(texture) } noexcept -> std::same_as<bool>;
		{ storage.setFallbackTexture(texture) } -> std::same_as<void>;
#if FLOWUI_CONFIG_DEV_MODE
		{ observed.devTextureMetadata(texture) } noexcept -> std::same_as<DevTextureMetadata>;
		{ storage.retainTextureForDevInspection(texture) } noexcept -> std::same_as<bool>;
		{ storage.releaseTextureFromDevInspection(texture) } -> std::same_as<void>;
#endif
		{
			storage.prepareTextureBindings(frame, textures)
		} -> std::same_as<PreparedTextureBindings>;
		{
			storage.prepareTextureBindings(frame, textures, descriptors)
		} -> std::same_as<PreparedTextureBindings>;
		{ storage.acknowledgeTextureBindings(frame, descriptorWrites) } -> std::same_as<void>;
		{
			storage.acknowledgeTextureBindings(frame, descriptorWrites, descriptors)
		} -> std::same_as<void>;
		{ storage.resetTextureBindings(window, count) } -> std::same_as<void>;
		{ storage.resolveTexture(frame, texture) } -> std::same_as<ResolvedTextureBinding>;
		{ storage.trackUse(frame, buffer) } -> std::same_as<void>;
		{ storage.trackUse(frame, image) } -> std::same_as<void>;
		{ storage.trackUses(frame, resources) } -> std::same_as<void>;
		{ storage.invalidateWindowBindings(window, texture) } -> std::same_as<void>;
		{ observed.readView(lease) } -> std::same_as<StorageReadView>;
		{ observed.windowBindingView(lease) } -> std::same_as<WindowBindingView>;
		{ observed.windowSnapshot(window) } -> std::same_as<WindowStorageSnapshot>;

		{ storage.enqueueUpload(uploadRequest) } -> std::same_as<UploadTicket>;
		{ observed.uploadState(uploadTicket) } noexcept -> std::same_as<ResourceState>;

		{
			storage.prepareUpload()
		} noexcept -> std::same_as<Result<std::optional<typename Storage::PreparedUpload>>>;
		{
			storage.commitUpload(std::declval<typename Storage::PreparedUpload &&>(), submission)
		} noexcept -> std::same_as<Status>;
		{
			storage.abortUpload(std::declval<typename Storage::PreparedUpload &&>())
		} noexcept -> std::same_as<Status>;
		{
			storage.quarantineUpload(std::declval<typename Storage::PreparedUpload &&>())
		} noexcept -> std::same_as<void>;
		{
			observed.nativeGroupWindow(std::declval<ResourceUse>())
		} noexcept -> std::same_as<Result<WindowId>>;
		{ observed.queuedUploadCount() } noexcept -> std::same_as<uint64_t>;
		{ observed.hasPendingUploads() } noexcept -> std::same_as<bool>;
		{ storage.stopSubmissionAdmission() } noexcept -> std::same_as<void>;
		{
			storage.reserveJob(resources, window)
		} noexcept -> std::same_as<Result<typename Storage::PreparedJob>>;
		{
			storage.commitJob(std::declval<typename Storage::PreparedJob &&>(), submission)
		} noexcept -> std::same_as<Status>;
		{
			storage.abortJob(std::declval<typename Storage::PreparedJob &&>())
		} noexcept -> std::same_as<Status>;
		{
			storage.quarantineJob(std::declval<typename Storage::PreparedJob &&>())
		} noexcept -> std::same_as<void>;
		{
			observed.nativeTextureSource(texture)
		} noexcept -> std::same_as<Result<NativeTextureSource>>;
		{
			storage.pinTextureForReadback(texture, std::declval<uint32_t*>())
		} noexcept -> std::same_as<Result<TextureHandle>>;
		{ storage.releaseReadbackPin(texture) } noexcept -> std::same_as<void>;
		{ observed.imageReadbackPinned(image) } noexcept -> std::same_as<bool>;
		{ observed.imageSnapshotPinned(image) } noexcept -> std::same_as<bool>;
		{
			std::declval<const typename Storage::PreparedUpload&>().submission()
		} noexcept -> std::same_as<SubmissionToken>;
		{
			std::declval<const typename Storage::PreparedUpload&>().payload()
		} noexcept -> std::same_as<renderer::ActiveGraphicsTypes::TransferPayload*>;
		{
			std::declval<const typename Storage::PreparedJob&>().submission()
		} noexcept -> std::same_as<SubmissionToken>;
		{
			storage.commitImageAccess(
				image, std::declval<renderer::ActiveGraphicsTypes::ImageAccessState>())
		} noexcept -> std::same_as<void>;
		{
			storage.reserveSubmission(lease)
		} noexcept -> std::same_as<Result<SubmissionReservation>>;
		{
			storage.commitSubmission(std::move(reservation), submission)
		} noexcept -> std::same_as<Status>;
		{ storage.abortSubmission(std::move(reservation)) } noexcept -> std::same_as<Status>;
		{ storage.quarantineSubmission(std::move(reservation)) } noexcept -> std::same_as<void>;
		{ storage.noteSubmission(lease) } -> std::same_as<SubmissionToken>;
		{ storage.noteCompleted(std::move(completionProof)) } -> std::same_as<void>;
		{ observed.completedSerial() } noexcept -> std::same_as<SubmissionSerial>;
		{ storage.retire(retirement) } -> std::same_as<void>;
		{ storage.collect() } -> std::same_as<void>;
		{ storage.trim(byteCount) } -> std::same_as<void>;
		{ observed.stats() } -> std::same_as<StorageStats>;
		{ observed.resourceStats(kind) } -> std::same_as<ResourceStats>;
		{ observed.validateHandle(kind, count, count) } noexcept -> std::same_as<bool>;
		{ storage.setBudget(byteCount, byteCount) } -> std::same_as<void>;

		{ storage.createRendererBinding(bindingDesc) } -> std::same_as<RendererBindingHandle>;
		{ storage.releaseRendererBinding(descriptors, serial) } -> std::same_as<void>;
		{ storage.releaseRendererBinding(descriptors) } -> std::same_as<void>;
		{ observed.nativeBuffer(buffer) } noexcept -> std::same_as<NativeBufferView>;
		{ observed.nativeImage(image) } noexcept -> std::same_as<NativeImageView>;
		{ observed.nativeImageView(imageView) } noexcept -> std::same_as<NativeImageViewInfo>;
		{ observed.nativeSampler(sampler) } noexcept -> std::same_as<NativeSamplerInfo>;
	}
#if FLOWUI_CONFIG_DEV_MODE
	&&
	requires(const Storage& observed, const StorageMemorySnapshotRequest& request,
			 StorageMemorySnapshot& destination) {
		{ observed.appendMemorySnapshot(request, destination) } -> std::same_as<void>;
	}
#endif
;

/** Query build-fixed provider support without constructing storage. */
template <StorageSystemConcept Storage>
[[nodiscard]] constexpr bool storageSupportsCapability(StorageCapability capability) noexcept {
	return supportsStorageCapabilities(Storage::supportedCapabilities, capability);
}

} // namespace FlowUi::detail::storage
