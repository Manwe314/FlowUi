#include "TypedViewport.hpp"
#include <list>

namespace FlowUi::test {
namespace {

template <typename Callback>
concept RegistersCanvas = requires(ViewPortManager& manager,
	CommonViewportDefinition<InstalledCanvasPayload, Callback> definition) {
	{ manager.registerCommon(std::move(definition)) } noexcept
		-> std::same_as<Result<CommonViewportHandle<InstalledCanvasPayload>>>;
};

using SpanResult = Result<std::span<const ViewportPrimitive>>;
using OwnedResult = Result<std::array<ViewportPrimitive, 1>>;
using LinkedResult = Result<std::list<ViewportPrimitive>>;
using GoodSpan = SpanResult (*)(ViewportContext&, const InstalledCanvasPayload&) noexcept;
using GoodOwner = OwnedResult (*)(ViewportContext&, const InstalledCanvasPayload&) noexcept;
using Throwing = SpanResult (*)(ViewportContext&, const InstalledCanvasPayload&);
using MutablePayload = SpanResult (*)(ViewportContext&, InstalledCanvasPayload&) noexcept;
using WrongResult = Status (*)(ViewportContext&, const InstalledCanvasPayload&) noexcept;
using LinkedOutput = LinkedResult (*)(ViewportContext&, const InstalledCanvasPayload&) noexcept;
static_assert(RegistersCanvas<GoodSpan> && RegistersCanvas<GoodOwner>);
static_assert(!RegistersCanvas<Throwing> && !RegistersCanvas<MutablePayload>);
static_assert(!RegistersCanvas<WrongResult> && !RegistersCanvas<LinkedOutput>);

} // namespace

Status registerInstalledCanvas(ViewPortManager& manager, ViewportImageSource producer,
	const std::array<PositionedGlyph, 2>& placements, uint32_t& preparedCount) noexcept {
	const std::array inputs{producer};
	auto render = [producer, placements, &preparedCount](ViewportContext& context,
		const InstalledCanvasPayload& payload) noexcept -> Result<std::array<ViewportPrimitive, 4>> {
		++preparedCount;
		const auto image = context.resources().useViewport(producer);
		if (!image)
			return unexpectedError(image.error());
		const auto first = context.resources().useGlyph(placements[0].glyph);
		if (!first)
			return unexpectedError(first.error());
		const auto second = context.resources().useGlyph(placements[1].glyph);
		if (!second)
			return unexpectedError(second.error());
		return std::array<ViewportPrimitive, 4>{
			ViewportTexturedSolid{.image = *image,
				.placement = {.bounds = {payload.horizontalOffset, 0, 46, 28}, .space = ViewportSpace::SurfacePixels}},
			ViewportTexturedSolid{.image = *image,
				.placement = {.bounds = {50, 0, 46, 28}, .space = ViewportSpace::SurfacePixels}},
			ViewportGlyph{.placement = {.bounds = placements[0].bounds, .space = ViewportSpace::SurfacePixels},
				.glyph = *first},
			ViewportGlyph{.placement = {.bounds = placements[1].bounds, .space = ViewportSpace::SurfacePixels},
				.glyph = *second}};
	};
	const auto registered = manager.registerCommon(
		CommonViewportDefinition<InstalledCanvasPayload, decltype(render)>{
			.settings = {.inputs = {inputs}}, .key = "installed.canvas", .render = std::move(render)});
	if (!registered)
		return unexpectedError(registered.error());
	return {};
}

} // namespace FlowUi::test
