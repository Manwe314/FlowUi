#include "devSystems/devInterface/Inspect/Workbench/DevPreviewViewPortRendering.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "FlowUi/Private/Core/Runtime/renderPreparation/CommonViewportCompiler.hpp"
#include "FlowUi/Private/Contracts/renderer/RetainedRenderPacket.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace FlowUi::devSystems {
namespace {
using ::FlowUi::detail::render::RenderRect;
[[nodiscard]] RenderRect intersectRects(RenderRect first, RenderRect second) noexcept {
	const float left = std::max(first.x, second.x);
	const float top = std::max(first.y, second.y);
	return {left, top,
			std::max(0.0f, std::min(first.x + first.width, second.x + second.width) - left),
			std::max(0.0f, std::min(first.y + first.height, second.y + second.height) - top)};
}
[[nodiscard]] Status appendGrid(ViewportContext& context, float width, float height) noexcept {
	const auto& camera = context.camera().requested;
	const float zoom = camera.zoom;
	float step = 10.0f;
	if (step * zoom < 6.0f)
		step = 50.0f;
	if (step * zoom < 6.0f)
		step = 200.0f;
	const float majorStep = step > 50.0f ? step * 4.0f : 50.0f;
	for (uint32_t dimension = 0; dimension < 2; ++dimension) {
		const float extent = dimension == 0 ? width : height;
		const float pan = dimension == 0 ? camera.center.x : camera.center.y;
		const double first = std::floor((static_cast<double>(pan) - extent * 0.5 / zoom) / step);
		for (uint32_t line = 0; line < 160; ++line) {
			const float world = static_cast<float>((first + line) * step);
			const float position = (world - pan) * zoom + extent * 0.5f;
			if (!std::isfinite(position) || position >= extent)
				break;
			if (position < 0)
				continue;
			const bool axis = std::abs(world) < 0.01f;
			const bool major = std::fmod(std::abs(world), majorStep) < 0.01f;
			const float thickness = axis ? 1.5f : 1.0f;
			const auto status = context.buffer().solid({
				.placement = {.bounds = {dimension == 0 ? position : 0.0f,
											 dimension == 1 ? position : 0.0f,
											 dimension == 0 ? thickness : width,
											 dimension == 1 ? thickness : height},
							  .space = ViewportSpace::SurfacePixels},
				.fillRgba8 = axis ? 0xFFD88832u : major ? 0xA0554D3Fu : 0x703B3426u});
			if (!status)
				return status;
		}
	}
	return {};
}
} // namespace

struct DevPreviewViewPortRenderer::Impl {
	std::vector<::FlowUi::detail::render::RenderPrimitive> primitives{};
	std::vector<::FlowUi::detail::render::ClipInterval> ranges{};
};
DevPreviewViewPortRenderer::DevPreviewViewPortRenderer() : impl_(std::make_unique<Impl>()) {}
DevPreviewViewPortRenderer::~DevPreviewViewPortRenderer() = default;

Result<CommonViewportHandle<DevPreviewViewportPayload>> DevPreviewViewPortRenderer::ensure(
	ViewPortManager& viewports, ResourceKey key,
	const std::shared_ptr<DevPreviewViewPortRenderer>& renderer) noexcept {
	const auto existing = viewports.contains(key);
	if (!existing)
		return unexpectedError(existing.error());
	if (*existing)
		return viewports.getCommon<DevPreviewViewportPayload>(key);
	auto render = [renderer](ViewportContext& context, const DevPreviewViewportPayload& payload) noexcept {
		return renderer->prepare(context, payload);
	};
	return viewports.registerCommon(CommonViewportDefinition<DevPreviewViewportPayload, decltype(render)>{
		.settings = {.clearColor = {0, 0, 0, 1}}, .key = key, .render = std::move(render)});
}

Result<std::span<const ViewportPrimitive>> DevPreviewViewPortRenderer::prepare(
	ViewportContext& context, const DevPreviewViewportPayload& payload) noexcept try {
	const auto extent = context.surfaceExtent();
	const float width = static_cast<float>(extent.width);
	const float height = static_cast<float>(extent.height);
	const auto grid = appendGrid(context, width, height);
	if (!grid)
		return unexpectedError(grid.error());
	if (!payload.replay)
		return context.buffer().finish();
	const auto& source = payload.replay.publication->packet;
	impl_->primitives.assign(source.primitives.begin(), source.primitives.end());
	impl_->ranges.assign(source.clipIntervals.begin(), source.clipIntervals.end());
	const auto& root = payload.replay.sourceRootBounds;
	const float zoom = context.camera().requested.zoom;
	const auto translate = [&](RenderRect rectangle) noexcept -> Result<RenderRect> {
		const auto position = context.worldToSurface(Point2D{rectangle.x - root.x, rectangle.y - root.y});
		if (!position)
			return unexpectedError(position.error());
		return RenderRect{position->x, position->y, rectangle.width * zoom, rectangle.height * zoom};
	};
	for (auto& primitive : impl_->primitives) {
		const auto bounds = translate(primitive.bounds);
		if (!bounds)
			return unexpectedError(bounds.error());
		primitive.bounds = *bounds;
		if (primitive.kind == ::FlowUi::detail::render::PrimitiveKind::Image && primitive.explicitCoverage) {
			const auto mask = translate(primitive.imageMaskBounds);
			if (!mask)
				return unexpectedError(mask.error());
			primitive.imageMaskBounds = *mask;
		}
		for (auto& radius : primitive.cornerRadii)
			radius *= zoom;
		for (auto& border : primitive.borderWidths)
			border *= zoom;
	}
	const RenderRect viewportBounds{0, 0, width, height};
	for (auto& range : impl_->ranges) {
		const auto clip = range.clip;
		if (clip.x == 0 && clip.y == 0 && clip.width >= 65535.0f && clip.height >= 65535.0f) {
			range.clip = viewportBounds;
		} else {
			const auto translated = translate(clip);
			if (!translated)
				return unexpectedError(translated.error());
			range.clip = intersectRects(*translated, viewportBounds);
		}
	}
	auto packet = source;
	packet.primitives = impl_->primitives;
	packet.clipIntervals = impl_->ranges;
	packet.targetExtent = extent;
	const auto imported = ::FlowUi::detail::renderer::CommonViewportAccess::appendFrozenPacket(context, packet);
	if (!imported)
		return unexpectedError(imported.error());
	return std::span<const ViewportPrimitive>{};
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::ViewportRecord));
}
} // namespace FlowUi::devSystems
#endif
