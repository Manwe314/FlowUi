#pragma once
#include "FlowUi/Private/Contracts/renderer/RendererReadbackTypes.hpp"
#include <concepts>
namespace FlowUi::detail::renderer {
/** All selected services expose lifecycle actions; nonvisual packages reject requests explicitly.
 */
template <typename Renderer>
concept RendererReadbackConcept =
	requires(Renderer& renderer, const ReadbackRequest& request, ReadbackTicket ticket) {
		{ renderer.requestReadback(request) } noexcept -> std::same_as<Result<ReadbackTicket>>;
		{ renderer.pollReadback(ticket) } noexcept -> std::same_as<Result<ReadbackPoll>>;
		{ renderer.cancelReadback(ticket) } noexcept -> std::same_as<Status>;
		{ renderer.releaseReadback(ticket) } noexcept -> std::same_as<Status>;
	};
} // namespace FlowUi::detail::renderer
