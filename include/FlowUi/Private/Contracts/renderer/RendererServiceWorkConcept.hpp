#pragma once

#include "FlowUi/Private/Contracts/renderer/RenderPacket.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererResourceAllocationConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererRuntimeTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererWorkReports.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"

#include <concepts>
#include <type_traits>
#include <utility>

#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/timing/DevTimingTypes.hpp"
#endif

namespace FlowUi::devSystems {
class DevMonitoringAndReporting;
class DevTimingRecorder;
} // namespace FlowUi::devSystems

namespace FlowUi {
class ViewPortManager;
}

namespace FlowUi::detail::renderer {

/** Accounted native submission and consumable presentation authority on one service. */
template <typename Renderer>
concept RendererSubmissionAuthorityConcept =
	RendererOwnedPayloadConcept<typename Renderer::PreparedFrame> &&
	RendererOwnedPayloadConcept<typename Renderer::PresentableOutput> &&
	RendererOwnedPayloadConcept<typename Renderer::AcceptedSubmission> &&
	requires(Renderer& renderer, typename Renderer::WindowState& window,
			 typename Renderer::PreparedFrame&& prepared,
			 typename Renderer::PresentableOutput&& output, std::uint32_t imageIndex,
			 ProgressBudget budget, RuntimeEventSink& sink,
			 typename Renderer::AcceptedSubmission& accepted,
			 const typename Renderer::AcceptedSubmission& observedAccepted) {
		requires std::same_as<decltype(accepted.receipt), storage::SubmissionToken>;
		requires std::same_as<decltype(accepted.output), typename Renderer::PresentableOutput>;
		{ (accepted.receipt) } -> std::same_as<storage::SubmissionToken&>;
		{ (observedAccepted.receipt) } -> std::same_as<const storage::SubmissionToken&>;
		{ (accepted.output) } -> std::same_as<typename Renderer::PresentableOutput&>;
		{ (observedAccepted.output) } -> std::same_as<const typename Renderer::PresentableOutput&>;
		{
			renderer.submit(window, std::move(prepared), imageIndex)
		} noexcept -> std::same_as<Result<typename Renderer::AcceptedSubmission>>;
		{
			renderer.present(window, std::move(output))
		} noexcept -> std::same_as<Result<PresentationResult>>;
		{ renderer.progress(window, budget) } noexcept -> std::same_as<Result<ProgressReport>>;
		{
			renderer.collectWorkReports(budget, sink)
		} noexcept -> std::same_as<Result<ProgressReport>>;
		{ renderer.progress(budget, sink) } noexcept -> std::same_as<Result<ProgressReport>>;
	};

/** Semantic packet admission, encoding, and accounted submission on the owning facade. */
template <typename Renderer>
concept RendererServiceWorkConcept =
	RendererSubmissionAuthorityConcept<Renderer> &&
	requires(Renderer& renderer, typename Renderer::WindowState& window, ViewPortManager& viewports,
			 const storage::FrameToken& frame, const render::PacketTarget& expectedTarget,
			 render::RenderInput input, const typename Renderer::PreparedFrame& prepared,
			 typename Renderer::PreparedFrame&& owned, WindowId windowId, uint32_t imageIndex
#if FLOWUI_CONFIG_DEV_MODE
			 ,
			 devSystems::DevMonitoringAndReporting& monitoring,
			 devSystems::WindowFrameKey timingFrame, devSystems::AppTickId tick,
			 devSystems::DevTimingRecorder* timingRecorder
#endif
	) {
		requires std::same_as<decltype(prepared.epoch), storage::FrameEpoch>;
		requires std::is_member_object_pointer_v<decltype(&Renderer::PreparedFrame::epoch)>;
		{ renderer.cancelFrame(window, frame, viewports) } noexcept -> std::same_as<Status>;
		{
			renderer.recordFrame(window, windowId, imageIndex, prepared, viewports
#if FLOWUI_CONFIG_DEV_MODE
								 ,
								 monitoring, timingFrame, tick
#endif
			)
		} noexcept -> std::same_as<Result<FrameRecordingResult>>;
		{
			renderer.prepareJobs(window, viewports, frame)
		} noexcept -> std::same_as<Result<typename Renderer::PreparedFrame>>;
		{
			renderer.recordJobs(window, prepared, viewports)
		} noexcept -> std::same_as<Result<FrameRecordingResult>>;
		{
			renderer.submitJobs(window, std::move(owned))
		} noexcept -> std::same_as<Result<storage::SubmissionToken>>;
		{ renderer.cancelPrepared(std::move(owned)) } noexcept -> std::same_as<Status>;
		{ prepared.readLease() } noexcept -> std::same_as<const storage::FrameReadLease&>;
		{ std::as_const(renderer).frameWorkEscaped(window, frame) } noexcept -> std::same_as<bool>;
		{
			renderer.prepare(window, viewports, frame, expectedTarget, input
#if FLOWUI_CONFIG_DEV_MODE
							 ,
							 timingRecorder
#endif
			)
		} noexcept -> std::same_as<Result<typename Renderer::PreparedFrame>>;
	};

} // namespace FlowUi::detail::renderer
