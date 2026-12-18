#pragma once

#include "FlowUi/Private/Contracts/application/StepResult.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererReadbackConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererRuntimeTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTeardownTypes.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/RendererConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/ResourceConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/UiConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/WindowConfig.hpp"

#include <concepts>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace FlowUi::devSystems {
class DevGpuTiming;
}

namespace FlowUi::detail::renderer {

/** Root ownership and storage attachment contract, independent of a graphics SDK. */
template <typename Renderer, typename Storage>
concept RendererDomainOwnerConcept =
	std::is_default_constructible_v<Renderer> && std::is_nothrow_destructible_v<Renderer> &&
	!std::is_copy_constructible_v<Renderer> && !std::is_copy_assignable_v<Renderer> &&
	!std::is_move_constructible_v<Renderer> && !std::is_move_assignable_v<Renderer> &&
	requires(Renderer& renderer, const Renderer& observed, Storage& storageSystem) {
		typename Renderer::Manifest;
		typename Renderer::GraphicsTypes;
		typename Renderer::ResourceOps;
		typename Renderer::Manifest::Options;
		{
			renderer.configureOptions(std::declval<const typename Renderer::Manifest::Options&>())
		} noexcept -> std::same_as<Status>;
		requires std::same_as<decltype(Renderer::contractRevision), const std::uint32_t>;
		requires Renderer::contractRevision == rendererServiceContractRevision;
		{ observed.runtimeSnapshot() } noexcept -> std::same_as<RendererRuntimeSnapshot>;
		{ renderer.resourceOps() } noexcept -> std::same_as<typename Renderer::ResourceOps&>;
		{ renderer.attachStorage(storageSystem) } noexcept -> std::same_as<Status>;
		{ renderer.detachStorage() } noexcept -> std::same_as<void>;
		{ renderer.beginShutdown() } noexcept -> std::same_as<void>;
		{
			renderer.prepareTerminalRelease()
		} noexcept -> std::same_as<ReleaseResult<Renderer::Manifest::mayDeferTerminalRelease>>;
		{
			renderer.beginTerminalDisposal(std::declval<TerminalReleasePermit&&>())
		} noexcept -> std::same_as<Status>;
		{ observed.terminalReleaseSnapshot() } noexcept -> std::same_as<TerminalReleaseSnapshot>;
		{
			observed.terminalDisposalAccess()
		} noexcept -> std::same_as<Result<TerminalDisposalAccess>>;
		{ renderer.releaseTerminalChildren() } noexcept -> std::same_as<Status>;
		{
			renderer.progressTransfers(std::declval<ProgressBudget>())
		} noexcept -> std::same_as<Result<ProgressReport>>;
		requires(Renderer::Manifest::usesStartupUploadTickets || requires {
			{ renderer.drainTransfers() } noexcept -> std::same_as<Status>;
		});
		requires(
			Renderer::Manifest::initializationModel == RendererInitializationModel::Immediate ||
			requires {
				{
					renderer.pollInitialization()
				} noexcept -> std::same_as<Result<DomainInitializationState>>;
				{
					renderer.cancelInitialization()
				} noexcept
					-> std::same_as<StepResult<Renderer::Manifest::mayDeferInitializationCancel>>;
			});
		{ renderer.destroyDrained() } noexcept -> std::same_as<Status>;
	};

/** Complete window lifecycle and presentation progress surface, expressed in neutral inputs.
 * Callback-driven operations must never wait for a future turn or GPU signal. Use startup upload
 * tickets whenever draining transfers would wait. Order initialization uploads before first use.
 * A pending admission leaves frame-local ownership unopened. A ready admission can be abandoned
 * until that ownership begins. Closing windows advance through drainWindow retries without draws.
 *
 * requestTargetConfiguration accepts the latest request and publishes its requestedExtent.
 * True means ready now. False retains a pending or suspended request. Progress and observation
 * suffice until a newer request supersedes it, even when the new size repeats an earlier one.
 */
template <typename Renderer>
concept RendererWindowRuntimeConcept =
	std::is_default_constructible_v<typename Renderer::WindowState> &&
	std::is_nothrow_destructible_v<typename Renderer::WindowState> &&
	!std::is_copy_constructible_v<typename Renderer::WindowState> &&
	!std::is_copy_assignable_v<typename Renderer::WindowState> &&
	!std::is_move_constructible_v<typename Renderer::WindowState> &&
	!std::is_move_assignable_v<typename Renderer::WindowState> &&
	!std::is_copy_constructible_v<FrameAcquisition> &&
	std::is_nothrow_move_constructible_v<FrameAcquisition> &&
	requires(Renderer& renderer, const Renderer& observed, typename Renderer::WindowState& window,
			 const typename Renderer::WindowState& observedWindow, WindowId windowId,
			 const WindowConfig& nativeConfig, const RendererConfig& rendererConfig,
			 const UiConfig& uiConfig, const ResourceConfig& resources, PixelExtent extent,
			 std::uint64_t instanceBytes, std::uint32_t descriptorCapacity, bool allowGrowth,
			 storage::SubmissionSerial lastUse, ProgressBudget budget) {
		{
			renderer.createWindow(window, windowId, nativeConfig, rendererConfig, uiConfig,
								  resources, extent, instanceBytes, descriptorCapacity, allowGrowth)
		} noexcept -> std::same_as<StepResult<Renderer::Manifest::mayDeferWindowCreation>>;
		requires(!(Renderer::Manifest::mayDeferWindowAttach ||
				   Renderer::Manifest::mayDeferWindowCreation ||
				   Renderer::Manifest::mayDeferViewportInitialization) ||
				 requires {
					 {
						 renderer.cancelWindowInitialization(window, windowId)
					 } noexcept
						 -> std::same_as<StepResult<Renderer::Manifest::mayDeferWindowCancel>>;
				 });
		{
			renderer.drainWindow(window, windowId)
		} noexcept -> std::same_as<StepResult<Renderer::Manifest::mayDeferWindowDrain>>;
		{ renderer.collectRetiredTargets(window, windowId) } noexcept -> std::same_as<Status>;
		{ renderer.releaseWindow(window, windowId, lastUse) } noexcept -> std::same_as<Status>;
		{
			renderer.releaseWindowReferences(window, windowId, lastUse)
		} noexcept -> std::same_as<Status>;
		{
			renderer.requestTargetConfiguration(window, windowId, nativeConfig, rendererConfig,
												extent, lastUse)
		} noexcept -> std::same_as<Result<bool>>;
		{ observed.targetExtent(observedWindow) } noexcept -> std::same_as<PixelExtent>;
		{
			observed.targetSnapshot(observedWindow)
		} noexcept -> std::same_as<RendererTargetSnapshot>;
		{ observed.drawable(observedWindow) } noexcept -> std::same_as<bool>;
		{ observed.frameSlot(observedWindow) } noexcept -> std::same_as<std::uint32_t>;
		{
			renderer.beginFrame(window)
		} noexcept -> std::same_as<StepResult<Renderer::Manifest::mayDeferFrameStart>>;
		{ renderer.advanceFrame(window) } noexcept -> std::same_as<Status>;
		{
			renderer.acquireFrame(window, windowId)
		} noexcept -> std::same_as<Result<FrameAcquisition>>;
		{ renderer.progress(window, budget) } noexcept -> std::same_as<Result<ProgressReport>>;
#if FLOWUI_CONFIG_DEV_MODE
		{
			renderer.drainWindow(window, windowId, std::declval<devSystems::DevGpuTiming*>())
		} noexcept -> std::same_as<StepResult<Renderer::Manifest::mayDeferWindowDrain>>;
		{
			renderer.requestTargetConfiguration(window, windowId, nativeConfig, rendererConfig,
												extent, lastUse,
												std::declval<devSystems::DevGpuTiming*>())
		} noexcept -> std::same_as<Result<bool>>;
		{ observed.presentationMode(observedWindow) } noexcept -> std::same_as<PresentMode>;
#endif
	};

/** Runtime responsibilities are implemented on the same selected domain owner. */
template <typename Renderer, typename Storage>
concept RendererServiceRuntimeConcept =
	RendererDomainOwnerConcept<Renderer, Storage> && RendererWindowRuntimeConcept<Renderer> &&
	RendererReadbackConcept<Renderer>;

} // namespace FlowUi::detail::renderer
