#include "devSystems/devInterface/Inspect/Workbench/DevPreviewViewPortRendering.hpp"
#if FLOW_UI_DEV_MODE
#include "FlowUi/Private/Core/renderPreparation/CommonViewportCompiler.hpp"
#include "FlowUi/Private/Contracts/renderer/RetainedRenderPacket.hpp"
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"
#include "devSystems/devInterface/Inspect/Workbench/DevInspectWorkbench.hpp"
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
[[nodiscard]] Status appendGrid(CommonViewportContext& context,
								const interface_elements::DevPreviewState& state, float width,
								float height) noexcept {
	const float zoom = std::max(state.camera.zoomScale, 1.0e-6f);
	float step = 10.0f;
	if (step * zoom < 6.0f)
		step = 50.0f;
	if (step * zoom < 6.0f)
		step = 200.0f;
	const float majorStep = step > 50.0f ? step * 4.0f : 50.0f;
	for (uint32_t dimension = 0; dimension < 2; ++dimension) {
		const float extent = dimension == 0 ? width : height;
		const float pan = dimension == 0 ? state.camera.panX : state.camera.panY;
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
			const ViewportCommand command = ViewportRectangle{
				.bounds = {dimension == 0 ? position : 0.0f, dimension == 1 ? position : 0.0f,
						   dimension == 0 ? thickness : width, dimension == 1 ? thickness : height},
				.colorRgba8 = (axis	   ? 0xFFD88832u
							   : major ? 0xA0554D3Fu
									   : 0x703B3426u)};
			const auto status = context.draw(std::span(&command, 1));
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
	DevUiReplaySource retained{};
};
DevPreviewViewPortRenderer::DevPreviewViewPortRenderer() : impl_(std::make_unique<Impl>()) {}
DevPreviewViewPortRenderer::~DevPreviewViewPortRenderer() = default;

Result<bool> ensureDevPreviewViewport(ViewPortManager& viewports, std::string_view key) noexcept {
	const auto existing = viewports.contains(FlowUi::ResourceKey::fromName(key));
	if (!existing)
		return unexpectedError(existing.error());
	if (*existing)
		return false;
	return viewports.create(FlowUi::ResourceKey::fromName(key),
							ViewPortCreateInfo{.clearColor = {0, 0, 0, 1}});
}

Status DevPreviewViewPortRenderer::prepare(CommonViewportContext& context,
										   interface_elements::DevPreviewState& state,
										   const DevUiReplaySource& replay) noexcept try {
	if (replay && replay.requestKey == state.lastSelectedNodeKey)
		impl_->retained = replay;
	if (impl_->retained.requestKey != state.lastSelectedNodeKey)
		impl_->retained = {};
	const auto& metrics = context.metrics();
	const float width = static_cast<float>(metrics.pixelExtent.width);
	const float height = static_cast<float>(metrics.pixelExtent.height);
	state.canvasWidth = width;
	state.canvasHeight = height;
	const auto grid = appendGrid(context, state, width, height);
	if (!grid)
		return grid;
	if (!impl_->retained)
		return {};
	const auto& source = impl_->retained.publication->packet;
	impl_->primitives.assign(source.primitives.begin(), source.primitives.end());
	impl_->ranges.assign(source.clipIntervals.begin(), source.clipIntervals.end());
	const float zoom = std::max(state.camera.zoomScale, 1.0e-6f);
	const auto mapPosition = [&](Point2D position) noexcept -> Point2D {
		return {(position.x - impl_->retained.sourceRootBounds.x - state.camera.panX) * zoom +
					width * 0.5f,
				(position.y - impl_->retained.sourceRootBounds.y - state.camera.panY) * zoom +
					height * 0.5f};
	};
	for (auto& primitive : impl_->primitives) {
		const Point2D position = mapPosition({primitive.bounds.x, primitive.bounds.y});
		primitive.bounds = {position.x, position.y, primitive.bounds.width * zoom,
							primitive.bounds.height * zoom};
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
			const auto position = mapPosition({clip.x, clip.y});
			range.clip = intersectRects(
				{position.x, position.y, clip.width * zoom, clip.height * zoom}, viewportBounds);
		}
	}
	auto packet = source;
	packet.primitives = impl_->primitives;
	packet.clipIntervals = impl_->ranges;
	packet.targetExtent = metrics.pixelExtent;
	return ::FlowUi::detail::renderer::CommonViewportAccess::appendFrozenPacket(context, packet);
} catch (...) {
	return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::ViewportRecord));
}
} // namespace FlowUi::devSystems
#endif
