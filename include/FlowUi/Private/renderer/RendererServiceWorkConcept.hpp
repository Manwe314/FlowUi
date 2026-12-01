#pragma once

#include "FlowUi/Private/renderer/RenderPacket.hpp"
#include "FlowUi/Private/renderer/RendererRuntimeTypes.hpp"
#include "FlowUi/Private/renderer/RendererWorkReports.hpp"
#include "FlowUi/Private/storageSystem/StorageTypes.hpp"

#include <concepts>
#include <type_traits>

namespace FlowUi {
class ViewPortManager;
}

namespace FlowUi::detail::renderer {

/** Accounted native submission and consumable presentation authority on one service. */
template <typename Renderer>
concept RendererSubmissionAuthorityConcept =
	!std::is_copy_constructible_v<typename Renderer::PreparedFrame> &&
	std::is_nothrow_move_constructible_v<typename Renderer::PreparedFrame> &&
	!std::is_copy_constructible_v<typename Renderer::PresentableOutput> &&
	std::is_nothrow_move_constructible_v<typename Renderer::PresentableOutput> &&
	requires(Renderer& renderer, typename Renderer::WindowState& window,
			 typename Renderer::PreparedFrame&& prepared,
			 typename Renderer::PresentableOutput&& output, std::uint32_t imageIndex,
			 ProgressBudget budget, RuntimeEventSink& sink) {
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
			 typename Renderer::PreparedFrame&& owned) {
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
		{
			renderer.prepare(window, viewports, frame, expectedTarget, input
#if FLOW_UI_DEV_MODE
							 ,
							 nullptr
#endif
			)
		} noexcept -> std::same_as<Result<typename Renderer::PreparedFrame>>;
	};

} // namespace FlowUi::detail::renderer
