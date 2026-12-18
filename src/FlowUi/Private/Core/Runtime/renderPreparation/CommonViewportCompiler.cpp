#include "FlowUi/Private/Core/Runtime/renderPreparation/CommonViewportCompiler.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/Service/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Private/Core/Runtime/renderPreparation/UiRenderCompiler.hpp"
#include "FlowUi/Private/Core/UserInterface/text/TextLayoutService.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>

namespace FlowUi {
namespace {
[[nodiscard]] FlowUiError viewportConfigurationError() noexcept {
	return makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure);
}
[[nodiscard]] Status unavailable() noexcept {
	return unexpectedError(viewportConfigurationError());
}
template <typename Value>
[[nodiscard]] Result<Value> latch(Result<Value> result, Status* failure) noexcept {
	if (!result && failure && *failure)
		*failure = unexpectedError(result.error());
	return result;
}
[[nodiscard]] bool fitsFloat(double value) noexcept {
	return std::isfinite(value) && std::abs(value) <= std::numeric_limits<float>::max();
}
[[nodiscard]] bool validRectangle(ViewportRect bounds) noexcept {
	return fitsFloat(bounds.x) && fitsFloat(bounds.y) && fitsFloat(bounds.width) &&
		   fitsFloat(bounds.height) && bounds.width >= 0 && bounds.height >= 0 &&
		   fitsFloat(static_cast<double>(bounds.x) + bounds.width) &&
		   fitsFloat(static_cast<double>(bounds.y) + bounds.height);
}
[[nodiscard]] double verticalScale(const ViewportCameraSnapshot& camera) noexcept {
	return camera.worldYAxis == ViewportWorldYAxis::Up ? -camera.scaleY : camera.scaleY;
}
[[nodiscard]] Result<Point2D> pointResult(double horizontal, double vertical) noexcept {
	if (!fitsFloat(horizontal) || !fitsFloat(vertical))
		return unexpectedError(viewportConfigurationError());
	return Point2D{static_cast<float>(horizontal), static_cast<float>(vertical)};
}
} // namespace

Result<Point2D> ViewportCameraSnapshot::worldToSurface(Point2D point) const noexcept {
	return pointResult((static_cast<double>(point.x) - requested.center.x) * scaleX +
						   static_cast<double>(pixelExtent.width) / 2,
					   (static_cast<double>(point.y) - requested.center.y) * verticalScale(*this) +
						   static_cast<double>(pixelExtent.height) / 2);
}

Result<ViewportRect> ViewportCameraSnapshot::worldToSurface(ViewportRect bounds) const noexcept {
	if (!validRectangle(bounds))
		return unexpectedError(viewportConfigurationError());
	const double scale = verticalScale(*this);
	const double worldTop = scale < 0 ? static_cast<double>(bounds.y) + bounds.height : bounds.y;
	const double left = (static_cast<double>(bounds.x) - requested.center.x) * scaleX +
						static_cast<double>(pixelExtent.width) / 2;
	const double top = (worldTop - requested.center.y) * scale +
					   static_cast<double>(pixelExtent.height) / 2;
	const double width = bounds.width * scaleX;
	const double height = bounds.height * scaleY;
	if (!fitsFloat(left) || !fitsFloat(top) || !fitsFloat(width) || !fitsFloat(height) ||
		!fitsFloat(left + width) || !fitsFloat(top + height) ||
		(bounds.width > 0 && static_cast<float>(width) == 0) ||
		(bounds.height > 0 && static_cast<float>(height) == 0))
		return unexpectedError(viewportConfigurationError());
	return ViewportRect{static_cast<float>(left), static_cast<float>(top), static_cast<float>(width),
						static_cast<float>(height)};
}

Result<Point2D> ViewportCameraSnapshot::surfaceToWorld(Point2D point) const noexcept {
	return pointResult((point.x - static_cast<double>(pixelExtent.width) / 2) / scaleX +
						   requested.center.x,
					   (point.y - static_cast<double>(pixelExtent.height) / 2) / verticalScale(*this) +
						   requested.center.y);
}

ViewportRect intersection(ViewportRect first, ViewportRect second) noexcept {
	const double left = std::max(first.x, second.x);
	const double top = std::max(first.y, second.y);
	const double right = std::min(static_cast<double>(first.x) + first.width,
								  static_cast<double>(second.x) + second.width);
	const double bottom = std::min(static_cast<double>(first.y) + first.height,
								   static_cast<double>(second.y) + second.height);
	return {static_cast<float>(left), static_cast<float>(top),
			static_cast<float>(std::max(0.0, right - left)),
			static_cast<float>(std::max(0.0, bottom - top))};
}

bool intersects(ViewportRect first, ViewportRect second) noexcept {
	const auto overlap = intersection(first, second);
	return overlap.width > 0 && overlap.height > 0;
}

Result<ViewportImageUse> ViewportResourceAccess::useImage(ResourceKey key) noexcept {
	if (!image_)
		return latch(Result<ViewportImageUse>{unexpectedError(unavailable().error())}, failure_);
	return latch(image_(state_, key, {}, false), failure_);
}
Result<ViewportImageUse> ViewportResourceAccess::useTexture(const TextureRef& reference) noexcept {
	if (!texture_)
		return latch(Result<ViewportImageUse>{unexpectedError(unavailable().error())}, failure_);
	return latch(texture_(state_, reference), failure_);
}
Result<ViewportImageUse> ViewportResourceAccess::useViewport(ViewportImageSource source) noexcept {
	if (!viewport_)
		return latch(Result<ViewportImageUse>{unexpectedError(unavailable().error())}, failure_);
	return latch(viewport_(state_, source), failure_);
}
Result<ViewportImageUse> ViewportResourceAccess::useIcon(ResourceKey key,
														 PixelExtent extent) noexcept {
	if (!image_ || !extent.drawable())
		return latch(Result<ViewportImageUse>{unexpectedError(unavailable().error())}, failure_);
	return latch(image_(state_, key, extent, true), failure_);
}
Result<ViewportFontUse> ViewportResourceAccess::useFont(FontId face) noexcept {
	if (!font_)
		return latch(Result<ViewportFontUse>{unexpectedError(unavailable().error())}, failure_);
	return latch(font_(state_, face), failure_);
}
Result<ViewportGlyphUse>
ViewportResourceAccess::useGlyphRun(const PositionedGlyphRun& run) noexcept {
	if (!glyphs_)
		return latch(Result<ViewportGlyphUse>{unexpectedError(unavailable().error())}, failure_);
	return latch(glyphs_(state_, run), failure_);
}
Result<ViewportGlyphSample> ViewportResourceAccess::useGlyph(ManagedGlyphReference glyph) noexcept {
	if (!glyphSample_)
		return latch(Result<ViewportGlyphSample>{unexpectedError(viewportConfigurationError())},
					 failure_);
	return latch(glyphSample_(glyphSampleState_, glyph), failure_);
}

Status ViewportPrimitiveBuffer::append(const ViewportPrimitive& primitive) noexcept {
	return append(std::span{&primitive, size_t{1}});
}

Status ViewportPrimitiveBuffer::append(std::span<const ViewportPrimitive> primitives) noexcept {
	if (!failure_)
		return unavailable();
	if (!*failure_)
		return *failure_;
	if (primitives.empty())
		return {};
	if (primitives.size() > storage_.size() - size_)
		return latch(Status{unexpectedError(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportPrepare))}, failure_);
	std::copy(primitives.begin(), primitives.end(), storage_.begin() + size_);
	size_ += primitives.size();
	return {};
}

Status ViewportPrimitiveBuffer::solid(const ViewportSolid& primitive) noexcept {
	return append(ViewportPrimitive{primitive});
}

Status ViewportPrimitiveBuffer::image(const ViewportTexturedSolid& primitive) noexcept {
	return append(ViewportPrimitive{primitive});
}

Status ViewportPrimitiveBuffer::glyph(const ViewportGlyph& primitive) noexcept {
	return append(ViewportPrimitive{primitive});
}

Result<std::span<const ViewportPrimitive>> ViewportPrimitiveBuffer::finish() const noexcept {
	if (failure_ && !*failure_)
		return unexpectedError(failure_->error());
	return std::span<const ViewportPrimitive>(storage_).first(size_);
}

Result<ViewportTextMetrics> ViewportTextLayout::append(ViewportPrimitiveBuffer& buffer,
													const ViewportTextRequest& request) noexcept {
	if (failure_ && !*failure_)
		return unexpectedError(failure_->error());
	if (!append_)
		return latch(Result<ViewportTextMetrics>{unexpectedError(viewportConfigurationError())},
					 failure_);
	return latch(append_(state_, buffer, request), failure_);
}

ViewportRect ViewportContext::surfaceBounds() const noexcept {
	return {0, 0, static_cast<float>(camera_.pixelExtent.width),
			static_cast<float>(camera_.pixelExtent.height)};
}

Result<Point2D> ViewportContext::worldToSurface(Point2D point) noexcept {
	return latch(camera_.worldToSurface(point), &failure_);
}

Result<ViewportRect> ViewportContext::worldToSurface(ViewportRect bounds) noexcept {
	return latch(camera_.worldToSurface(bounds), &failure_);
}

Result<Point2D> ViewportContext::surfaceToWorld(Point2D point) noexcept {
	return latch(camera_.surfaceToWorld(point), &failure_);
}

Result<std::span<const ViewportPrimitive>>
ViewportContext::copyPrimitives(std::span<const ViewportPrimitive> primitives) noexcept {
	if (const auto appended = buffer_.append(primitives); !appended)
		return unexpectedError(appended.error());
	return buffer_.finish();
}

Status CommonViewportContext::draw(std::span<const ViewportCommand> commands) noexcept {
	if (!failure_)
		return failure_;
	const auto result = draw_ ? draw_(state_, commands) : unavailable();
	if (!result)
		failure_ = unexpectedError(result.error());
	return result;
}
Result<ViewportInputPosition> mapViewportInput(const ViewportMetrics& metrics, Point2D position,
											   LogicalExtent2D imageElementExtent,
											   TextureFitMode fit,
											   Point2D uiToPixelScale) noexcept {
	const auto invalid = []() noexcept {
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	};
	if (!metrics.pixelExtent.drawable() || !std::isfinite(position.x) ||
		!std::isfinite(position.y) || !std::isfinite(metrics.logicalExtent.width) ||
		!std::isfinite(metrics.logicalExtent.height) || metrics.logicalExtent.width < 0 ||
		metrics.logicalExtent.height < 0 ||
		((metrics.logicalExtent.width == 0) != (metrics.logicalExtent.height == 0)) ||
		!std::isfinite(imageElementExtent.width) || !std::isfinite(imageElementExtent.height) ||
		imageElementExtent.width <= 0 || imageElementExtent.height <= 0 ||
		!std::isfinite(uiToPixelScale.x) || !std::isfinite(uiToPixelScale.y) ||
		uiToPixelScale.x <= 0 || uiToPixelScale.y <= 0 ||
		static_cast<uint8_t>(fit) > static_cast<uint8_t>(TextureFitMode::None))
		return invalid();
	const double width = static_cast<double>(imageElementExtent.width) * uiToPixelScale.x;
	const double height = static_cast<double>(imageElementExtent.height) * uiToPixelScale.y;
	const double pixelX = static_cast<double>(position.x) * uiToPixelScale.x;
	const double pixelY = static_cast<double>(position.y) * uiToPixelScale.y;
	double drawWidth = width, drawHeight = height;
	if (fit == TextureFitMode::Contain || fit == TextureFitMode::Cover) {
		const double horizontal = width / metrics.pixelExtent.width,
					 vertical = height / metrics.pixelExtent.height;
		const double scale = fit == TextureFitMode::Contain ? std::min(horizontal, vertical)
															: std::max(horizontal, vertical);
		drawWidth = metrics.pixelExtent.width * scale;
		drawHeight = metrics.pixelExtent.height * scale;
	} else if (fit == TextureFitMode::None) {
		drawWidth = metrics.pixelExtent.width;
		drawHeight = metrics.pixelExtent.height;
	}
	const double normalizedX = (pixelX - (width - drawWidth) / 2) / drawWidth;
	const double normalizedY = (pixelY - (height - drawHeight) / 2) / drawHeight;
	const double logicalWidth =
		metrics.logicalExtent.width > 0 ? metrics.logicalExtent.width : metrics.pixelExtent.width;
	const double logicalHeight = metrics.logicalExtent.height > 0 ? metrics.logicalExtent.height
																  : metrics.pixelExtent.height;
	const double logicalX = normalizedX * logicalWidth, logicalY = normalizedY * logicalHeight;
	const auto& camera = metrics.view.worldToLogical;
	const double determinant =
		static_cast<double>(camera.xx) * camera.yy - static_cast<double>(camera.xy) * camera.yx;
	if (!std::isfinite(determinant) || determinant == 0)
		return invalid();
	const double translatedX = logicalX - camera.tx, translatedY = logicalY - camera.ty;
	const double worldX = (camera.yy * translatedX - camera.xy * translatedY) / determinant;
	const double worldY = (-camera.yx * translatedX + camera.xx * translatedY) / determinant;
	for (const auto value :
		 {logicalX, logicalY, worldX, worldY, normalizedX * metrics.pixelExtent.width,
		  normalizedY * metrics.pixelExtent.height})
		if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max())
			return invalid();
	return ViewportInputPosition{
		.world = {static_cast<float>(worldX), static_cast<float>(worldY)},
		.logical = {static_cast<float>(logicalX), static_cast<float>(logicalY)},
		.pixels = {static_cast<float>(normalizedX * metrics.pixelExtent.width),
				   static_cast<float>(normalizedY * metrics.pixelExtent.height)},
		.inside = pixelX >= 0 && pixelY >= 0 && pixelX < width && pixelY < height &&
				  normalizedX >= 0 && normalizedY >= 0 && normalizedX < 1 && normalizedY < 1};
}
} // namespace FlowUi

namespace FlowUi::detail::renderer {
namespace {
[[nodiscard]] Status invalidCommands() noexcept {
	return unexpectedError(
		makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
}
[[nodiscard]] bool finite(ViewportRect rectangle) noexcept {
	return std::isfinite(rectangle.x) && std::isfinite(rectangle.y) &&
		   std::isfinite(rectangle.width) && std::isfinite(rectangle.height) &&
		   rectangle.width >= 0 && rectangle.height >= 0 &&
		   std::isfinite(rectangle.x + rectangle.width) &&
		   std::isfinite(rectangle.y + rectangle.height);
}
[[nodiscard]] bool finite(ViewportTransform value) noexcept {
	return std::isfinite(value.xx) && std::isfinite(value.xy) && std::isfinite(value.yx) &&
		   std::isfinite(value.yy) && std::isfinite(value.tx) && std::isfinite(value.ty);
}
[[nodiscard]] bool supportedRenderingTransform(ViewportTransform value) noexcept {
	return finite(value) && value.xy == 0 && value.yx == 0 && value.xx >= 0 && value.yy >= 0;
}
[[nodiscard]] ViewportTransform compose(ViewportTransform outer, ViewportTransform inner) noexcept {
	return {.xx = outer.xx * inner.xx + outer.xy * inner.yx,
			.xy = outer.xx * inner.xy + outer.xy * inner.yy,
			.yx = outer.yx * inner.xx + outer.yy * inner.yx,
			.yy = outer.yx * inner.xy + outer.yy * inner.yy,
			.tx = outer.xx * inner.tx + outer.xy * inner.ty + outer.tx,
			.ty = outer.yx * inner.tx + outer.yy * inner.ty + outer.ty};
}
} // namespace

Status validateViewportCamera(ViewportCamera camera, ViewportWorldYAxis worldYAxis) noexcept {
	if (!std::isfinite(camera.center.x) || !std::isfinite(camera.center.y) ||
		!std::isfinite(camera.viewExtent.width) || camera.viewExtent.width < 0 ||
		!std::isfinite(camera.viewExtent.height) || camera.viewExtent.height < 0 ||
		!std::isfinite(camera.zoom) || camera.zoom <= 0 ||
		(worldYAxis != ViewportWorldYAxis::Down && worldYAxis != ViewportWorldYAxis::Up) ||
		(camera.aspect != ViewportCameraAspect::Stretch && camera.aspect != ViewportCameraAspect::Expand) ||
		(camera.aspect == ViewportCameraAspect::Expand &&
		 (camera.viewExtent.width == 0 || camera.viewExtent.height == 0)))
		return invalidCommands();
	return {};
}

Result<ViewportCameraSnapshot>
resolveViewportCamera(ViewportCamera camera, ViewportWorldYAxis worldYAxis, PixelExtent extent,
					  uint64_t configurationRevision) noexcept {
	if (const auto valid = validateViewportCamera(camera, worldYAxis); !valid)
		return unexpectedError(valid.error());
	if (!extent.drawable())
		return unexpectedError(viewportConfigurationError());
	const double requestedWidth = camera.viewExtent.width == 0
		? static_cast<double>(extent.width) : static_cast<double>(camera.viewExtent.width);
	const double requestedHeight = camera.viewExtent.height == 0
		? static_cast<double>(extent.height) : static_cast<double>(camera.viewExtent.height);
	double horizontal = extent.width / requestedWidth;
	double vertical = extent.height / requestedHeight;
	if (camera.aspect == ViewportCameraAspect::Expand)
		horizontal = vertical = std::min(horizontal, vertical);
	horizontal *= camera.zoom;
	vertical *= camera.zoom;
	const double width = extent.width / horizontal;
	const double height = extent.height / vertical;
	const double left = camera.center.x - width / 2;
	const double top = camera.center.y - height / 2;
	const double right = camera.center.x + width / 2;
	const double bottom = camera.center.y + height / 2;
	if (!fitsFloat(horizontal) || !fitsFloat(vertical) || !fitsFloat(width) || !fitsFloat(height) ||
		static_cast<float>(horizontal) <= 0 || static_cast<float>(vertical) <= 0 ||
		static_cast<float>(width) <= 0 || static_cast<float>(height) <= 0 ||
		!fitsFloat(left) || !fitsFloat(top) || !fitsFloat(right) || !fitsFloat(bottom) ||
		static_cast<float>(left) >= static_cast<float>(right) ||
		static_cast<float>(top) >= static_cast<float>(bottom))
		return unexpectedError(viewportConfigurationError());
	return ViewportCameraSnapshot{
		.scaleX = horizontal,
		.scaleY = vertical,
		.configurationRevision = configurationRevision,
		.requested = camera,
		.visibleBounds = {static_cast<float>(left), static_cast<float>(top), static_cast<float>(width),
						  static_cast<float>(height)},
		.pixelExtent = extent,
		.worldYAxis = worldYAxis};
}

CommonViewportContext CommonViewportAccess::create(
	const ViewportMetrics& metrics, CommonViewportResolvers resolvers, void* drawState,
	Status (*draw)(void*, std::span<const ViewportCommand>) noexcept) noexcept {
	CommonViewportContext context{};
	context.metrics_ = metrics;
	context.state_ = drawState;
	context.draw_ = draw;
	context.resources_.state_ = resolvers.state;
	context.resources_.image_ = resolvers.image;
	context.resources_.texture_ = resolvers.texture;
	context.resources_.viewport_ = resolvers.viewport;
	context.resources_.font_ = resolvers.font;
	context.resources_.glyphs_ = resolvers.glyphs;
	return context;
}
CommonViewportCompiler::CommonViewportCompiler(size_t maximumPrimitives, size_t maximumResources)
	: maximumPrimitives_(maximumPrimitives), maximumResources_(maximumResources) {}
ViewportTransform CommonViewportCompiler::transform() const noexcept {
	return transforms_[transformDepth_ - 1];
}
render::RenderRect CommonViewportCompiler::map(ViewportRect rectangle) const noexcept {
	const auto mapping = transform();
	return {mapping.xx * rectangle.x + mapping.tx, mapping.yy * rectangle.y + mapping.ty,
			mapping.xx * rectangle.width, mapping.yy * rectangle.height};
}
Result<uint32_t> CommonViewportCompiler::resource(const ViewportImageUse& use) noexcept {
	if (use.attempt_ != attempt_ || !use.texture_.handle || !builder_)
		return unexpectedError(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportConfigure));
	const auto appended = builder_->internResource({.texture = use.texture_.handle});
	if (appended)
		resourceCount_ = builder_->resourceCount();
	return appended;
}
Result<uint32_t> CommonViewportCompiler::glyphAtlas() noexcept {
	if (atlasResourceIndex_ != render::noPacketResource)
		return atlasResourceIndex_;
	const auto atlas = builder_->internResource(
		{.texture = resolvers_.atlasTexture,
		 .logicalLayerCount = resolvers_.atlasLayerCount,
		 .role = render::PacketResourceRole::GlyphDistanceFieldAtlas});
	if (!atlas)
		return unexpectedError(atlas.error());
	atlasResourceIndex_ = *atlas;
	resourceCount_ = builder_->resourceCount();
	return atlasResourceIndex_;
}
Result<ViewportGlyphSample>
CommonViewportCompiler::sampleGlyph(ManagedGlyphReference glyph) noexcept {
	if (!resolvers_.glyph || !builder_)
		return unexpectedError(viewportConfigurationError());
	const auto resolved = resolvers_.glyph(resolvers_.state, PositionedGlyph{.glyph = glyph},
											 0xffffffffu);
	if (!resolved)
		return unexpectedError(resolved.error());
	if (const auto atlas = glyphAtlas(); !atlas)
		return unexpectedError(atlas.error());
	ViewportGlyphSample sample;
	sample.uv_ = {resolved->uv.left, resolved->uv.top, resolved->uv.right, resolved->uv.bottom};
	sample.atlasLayer_ = resolved->atlasLayer;
	sample.distanceRange_ = resolved->distanceRange;
	sample.attempt_ = attempt_;
	return sample;
}
Status CommonViewportCompiler::emit(render::RenderPrimitive primitive) noexcept {
	return emit(primitive, clips_[clipDepth_ - 1]);
}
Status CommonViewportCompiler::emit(render::RenderPrimitive primitive, render::RenderRect clip) noexcept {
	if (!builder_)
		return invalidCommands();
	const auto emitted = builder_->append(primitive, clip);
	if (emitted)
		++primitiveCount_;
	return emitted;
}
Status CommonViewportCompiler::emitQuad(render::RenderPrimitive primitive,
										ViewportRect bounds) noexcept {
	primitive.bounds = map(bounds);
	return emit(primitive);
}
Status CommonViewportCompiler::emitRectangle(const ViewportRectangle& rectangle) noexcept {
	if (!finite(rectangle.bounds))
		return invalidCommands();
	for (const auto radius : rectangle.cornerRadii)
		if (!std::isfinite(radius) || radius < 0)
			return invalidCommands();
	for (const auto width : rectangle.borderWidths)
		if (!std::isfinite(width) || width < 0)
			return invalidCommands();
	const auto mapping = transform();
	const bool rounded = std::any_of(rectangle.cornerRadii.begin(), rectangle.cornerRadii.end(),
									 [](float radius) noexcept { return radius != 0; });
	if (rounded && mapping.xx != mapping.yy)
		return invalidCommands();
	render::RenderPrimitive primitive{.bounds = map(rectangle.bounds),
									  .cornerRadii = rectangle.cornerRadii,
									  .borderWidths = rectangle.borderWidths,
									  .colorRgba8 = rectangle.colorRgba8,
									  .kind = render::PrimitiveKind::Shape,
									  .border = rectangle.border};
	for (auto& radius : primitive.cornerRadii)
		radius *= mapping.xx;
	primitive.borderWidths[0] *= mapping.xx;
	primitive.borderWidths[1] *= mapping.yy;
	primitive.borderWidths[2] *= mapping.xx;
	primitive.borderWidths[3] *= mapping.yy;
	return emit(primitive);
}
Status CommonViewportCompiler::append(std::span<const ViewportCommand> commands) noexcept {
	for (const auto& command : commands) {
		const auto status = std::visit(
			[this](const auto& value) noexcept -> Status {
				using Command = std::decay_t<decltype(value)>;
				if constexpr (std::same_as<Command, ViewportRectangle>) {
					return emitRectangle(value);
				} else if constexpr (std::same_as<Command, ViewportImage>) {
					if (!finite(value.bounds))
						return invalidCommands();
					if (value.sampling != ViewportSampling::LinearClamp &&
						value.sampling != ViewportSampling::NearestClamp)
						return invalidCommands();
					const auto imageIndex = resource(value.image);
					if (!imageIndex)
						return unexpectedError(imageIndex.error());
					return emitQuad(
						render::RenderPrimitive{
							.uv = {value.image.texture_.uv0x, value.image.texture_.uv0y,
								   value.image.texture_.uv1x, value.image.texture_.uv1y},
							.colorRgba8 = value.tintRgba8,
							.resourceIndex = *imageIndex,
							.kind = render::PrimitiveKind::Image,
							.tintEnabled = true,
							.samplingFilter = value.sampling == ViewportSampling::NearestClamp
												  ? render::SamplingFilter::NearestClamp
												  : render::SamplingFilter::LinearClamp},
						value.bounds);
				} else if constexpr (std::same_as<Command, ViewportGlyphUse>) {
					if (value.attempt_ != attempt_ || !resolvers_.glyph)
						return invalidCommands();
					if (!value.run_.glyphs.empty()) {
						const auto atlas = glyphAtlas();
						if (!atlas)
							return unexpectedError(atlas.error());
					}
					for (const auto& glyph : value.run_.glyphs) {
						if (!finite(glyph.bounds))
							return invalidCommands();
						auto resolved =
							resolvers_.glyph(resolvers_.state, glyph, value.run_.colorRgba8);
						if (!resolved)
							return unexpectedError(resolved.error());
						resolved->resourceIndex = atlasResourceIndex_;
						const auto emitted = emitQuad(*resolved, glyph.bounds);
						if (!emitted)
							return emitted;
					}
					return {};
				} else if constexpr (std::same_as<Command, ViewportPushTransform>) {
					if (transformDepth_ == transforms_.size() ||
						!supportedRenderingTransform(value.transform))
						return invalidCommands();
					const auto composed = compose(transform(), value.transform);
					if (!finite(composed))
						return invalidCommands();
					transforms_[transformDepth_++] = composed;
					return {};
				} else if constexpr (std::same_as<Command, ViewportPopTransform>) {
					if (transformDepth_ <= 1)
						return invalidCommands();
					--transformDepth_;
					return {};
				} else if constexpr (std::same_as<Command, ViewportPushClip>) {
					if (clipDepth_ == clips_.size() || !finite(value.bounds))
						return invalidCommands();
					const auto mapped = map(value.bounds), previous = clips_[clipDepth_ - 1];
					if (!finite(ViewportRect{mapped.x, mapped.y, mapped.width, mapped.height}))
						return invalidCommands();
					const float left = std::max(mapped.x, previous.x),
								top = std::max(mapped.y, previous.y);
					clips_[clipDepth_++] = {left, top,
											std::max(0.0f, std::min(mapped.x + mapped.width,
																	previous.x + previous.width) -
															   left),
											std::max(0.0f, std::min(mapped.y + mapped.height,
																	previous.y + previous.height) -
															   top)};
					return {};
				} else if constexpr (std::same_as<Command, ViewportPopClip>) {
					if (clipDepth_ <= 1)
						return invalidCommands();
					--clipDepth_;
					return {};
				}
			},
			command);
		if (!status)
			return status;
	}
	return {};
}
namespace {
[[nodiscard]] render::RenderRect packetRectangle(ViewportRect bounds) noexcept {
	return {bounds.x, bounds.y, bounds.width, bounds.height};
}

[[nodiscard]] bool hasArea(ViewportRect bounds) noexcept {
	return bounds.width > 0 && bounds.height > 0;
}

[[nodiscard]] Result<std::array<float, 4>> resolveRadii(
	ViewportCorners corners, ViewportRect bounds, ViewportSpace space,
	const ViewportCameraSnapshot& camera) noexcept {
	const std::array radii{corners.topLeft, corners.topRight, corners.bottomRight, corners.bottomLeft};
	bool rounded = false;
	for (const auto radius : radii) {
		if (!std::isfinite(radius) || radius < 0)
			return unexpectedError(viewportConfigurationError());
		rounded |= radius > 0;
	}
	if (!rounded)
		return radii;
	if (space == ViewportSpace::World && camera.scaleX != camera.scaleY)
		return unexpectedError(viewportConfigurationError());
	const double geometryScale = space == ViewportSpace::World ? camera.scaleX : 1;
	double normalization = 1;
	const auto intersectLimit = [&](double available, float firstRadius, float secondRadius) noexcept {
		const double sum = (static_cast<double>(firstRadius) + secondRadius) * geometryScale;
		if (sum > 0)
			normalization = std::min(normalization, available / sum);
	};
	intersectLimit(bounds.width, radii[0], radii[1]);
	intersectLimit(bounds.width, radii[2], radii[3]);
	intersectLimit(bounds.height, radii[0], radii[3]);
	intersectLimit(bounds.height, radii[1], radii[2]);
	const double effectiveScale = normalization * geometryScale;
	return std::array{static_cast<float>(radii[0] * effectiveScale),
					  static_cast<float>(radii[1] * effectiveScale),
					  static_cast<float>(radii[2] * effectiveScale),
					  static_cast<float>(radii[3] * effectiveScale)};
}
} // namespace

Status CommonViewportCompiler::append(std::span<const ViewportPrimitive> primitives,
									  const ViewportCameraSnapshot& camera) noexcept {
	if (primitives.size() > maximumPrimitives_ - leafCount_)
		return unexpectedError(makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportPrepare));
	const ViewportRect surface{0, 0, static_cast<float>(camera.pixelExtent.width),
							   static_cast<float>(camera.pixelExtent.height)};
	for (const auto& primitive : primitives) {
		const auto result = std::visit([&](const auto& value) noexcept -> Status {
			using Primitive = std::remove_cvref_t<decltype(value)>;
			const auto& placement = value.placement;
			if (!validRectangle(placement.bounds) ||
				(placement.space != ViewportSpace::World && placement.space != ViewportSpace::SurfacePixels) ||
				(placement.surfaceClip && !validRectangle(*placement.surfaceClip)))
				return invalidCommands();
			const auto resolvedBounds = placement.space == ViewportSpace::World
				? camera.worldToSurface(placement.bounds) : Result<ViewportRect>{placement.bounds};
			if (!resolvedBounds)
				return unexpectedError(resolvedBounds.error());
			const auto bounds = *resolvedBounds;
			const auto clip = placement.surfaceClip ? intersection(surface, *placement.surfaceClip) : surface;
			const bool drawable = hasArea(bounds) && hasArea(clip);
			if constexpr (std::same_as<Primitive, ViewportGlyph>) {
				const auto& sample = value.glyph;
				if (sample.attempt_ != attempt_ || atlasResourceIndex_ == render::noPacketResource)
					return unexpectedError(makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
				if (!drawable)
					return {};
				return emit({.bounds = packetRectangle(bounds),
							 .uv = {sample.uv_[0], sample.uv_[1], sample.uv_[2], sample.uv_[3]},
							 .colorRgba8 = value.colorRgba8,
							 .resourceIndex = atlasResourceIndex_,
							 .atlasLayer = sample.atlasLayer_,
							 .distanceRange = sample.distanceRange_,
							 .kind = render::PrimitiveKind::Glyph}, packetRectangle(clip));
			} else {
				const auto radii = resolveRadii(value.cornerRadii, bounds, placement.space, camera);
				if (!radii)
					return unexpectedError(radii.error());
				if constexpr (std::same_as<Primitive, ViewportSolid>) {
					const std::array widths{value.borderWidths.left, value.borderWidths.top,
											value.borderWidths.right, value.borderWidths.bottom};
					std::array<float, 4> scaledWidths{};
					bool hasBorder = false;
					for (size_t edge = 0; edge < widths.size(); ++edge) {
						if (!std::isfinite(widths[edge]) || widths[edge] < 0)
							return invalidCommands();
						const bool horizontal = edge == 0 || edge == 2;
						const double scale = placement.space == ViewportSpace::World
							? (horizontal ? camera.scaleX : camera.scaleY) : 1;
						const double maximum = horizontal ? bounds.width : bounds.height;
						scaledWidths[edge] = static_cast<float>(std::min(widths[edge] * scale, maximum));
						hasBorder |= scaledWidths[edge] > 0;
					}
					if (!drawable)
						return {};
					render::RenderPrimitive solid{.bounds = packetRectangle(bounds),
						.cornerRadii = *radii, .colorRgba8 = value.fillRgba8, .explicitCoverage = true};
					if ((value.fillRgba8 >> 24u) != 0) {
						if (const auto filled = emit(solid, packetRectangle(clip)); !filled)
							return filled;
					}
					if (hasBorder && (value.borderRgba8 >> 24u) != 0) {
						solid.borderWidths = scaledWidths;
						solid.colorRgba8 = value.borderRgba8;
						solid.border = true;
						return emit(solid, packetRectangle(clip));
					}
					return {};
				} else {
					if (static_cast<uint8_t>(value.fit) > static_cast<uint8_t>(TextureFitMode::None) ||
						(value.sampling != ViewportSampling::LinearClamp &&
						 value.sampling != ViewportSampling::NearestClamp))
						return invalidCommands();
					const auto index = resource(value.image);
					if (!index)
						return unexpectedError(index.error());
					auto texture = value.image.texture_;
					texture.fitMode = value.fit;
					if (value.fit != TextureFitMode::Stretch &&
						(texture.sourceWidth <= 0 || texture.sourceHeight <= 0))
						return invalidCommands();
					const auto fittedImage = render::resolveTexturedImagePlacement(packetRectangle(bounds), texture);
					const ViewportRect fitted{fittedImage.drawBounds.x, fittedImage.drawBounds.y,
											  fittedImage.drawBounds.width, fittedImage.drawBounds.height};
					if (!validRectangle(fitted) || !std::isfinite(fittedImage.uv0x) ||
						!std::isfinite(fittedImage.uv0y) || !std::isfinite(fittedImage.uv1x) ||
						!std::isfinite(fittedImage.uv1y))
						return invalidCommands();
					const auto imageClip = intersection(clip, bounds);
					if (!drawable || !hasArea(imageClip) || !hasArea(fitted))
						return {};
					return emit({.bounds = fittedImage.drawBounds,
								 .cornerRadii = *radii,
								 .uv = {fittedImage.uv0x, fittedImage.uv0y, fittedImage.uv1x, fittedImage.uv1y},
								 .imageMaskBounds = packetRectangle(bounds),
								 .colorRgba8 = value.tintRgba8,
								 .resourceIndex = *index,
								 .kind = render::PrimitiveKind::Image,
								 .tintEnabled = true,
								 .samplingFilter = value.sampling == ViewportSampling::NearestClamp
									 ? render::SamplingFilter::NearestClamp : render::SamplingFilter::LinearClamp,
								 .explicitCoverage = true}, packetRectangle(imageClip));
				}
			}
		}, primitive);
		if (!result)
			return result;
		++leafCount_;
	}
	return {};
}

Result<ViewportTextMetrics> CommonViewportCompiler::appendText(
	ViewportContext& context, ViewportPrimitiveBuffer& buffer,
	const ViewportTextRequest& request) noexcept try {
	if (&buffer != &context.buffer_ || !resolvers_.textLayout || !resolvers_.fontView ||
		!std::isfinite(request.fontSize) || request.fontSize <= 0 ||
		!std::isfinite(request.letterSpacing) || request.letterSpacing < 0 ||
		!std::isfinite(request.baseline.x) || !std::isfinite(request.baseline.y) ||
		(request.space != ViewportSpace::World && request.space != ViewportSpace::SurfacePixels) ||
		(request.surfaceClip && !validRectangle(*request.surfaceClip)))
		return unexpectedError(viewportConfigurationError());
	const auto* font = resolvers_.fontView->font(request.font);
	if (!font)
		return unexpectedError(makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::TextLayoutCompute));
	const auto& layout = resolvers_.textLayout->layout({
		.text = request.text,
		.fontView = resolvers_.fontView,
		.fontId = request.font,
		.pointsToPixelsScale = request.fontSize,
		.fontSize = 1,
		.letterSpacing = request.letterSpacing,
		.includeGlyphGeometry = true});
	if (!layout.success)
		return unexpectedError(makeError(ErrorCode::AssetPayloadInvalid, ErrorSite::TextLayoutCompute));
	if (layout.glyphs.size() > buffer.capacity() - buffer.size())
		return unexpectedError(makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportPrepare));
	const double firstBaseline = layout.lines.empty() ? 0 : layout.lines.front().baselineY;
	const bool up = request.space == ViewportSpace::World &&
		context.camera_.worldYAxis == ViewportWorldYAxis::Up;
	ViewportTextMetrics metrics{.inkBounds = {request.baseline.x, request.baseline.y, 0, 0},
								.advance = layout.measuredAdvance, .lineHeight = layout.lineHeight};
	size_t layoutLine = 0;
	double lineTop = 0;
	for (const auto& glyph : layout.glyphs) {
		// Provider glyph positions are relative to each hard line, including after blank lines.
		while (layoutLine < glyph.lineIndex)
			lineTop += layout.lines[layoutLine++].lineHeight;
		const double horizontal = static_cast<double>(request.baseline.x) + glyph.x;
		const double verticalOffset = lineTop + glyph.y - firstBaseline;
		const double vertical = static_cast<double>(request.baseline.y) +
			(up ? -verticalOffset - glyph.height : verticalOffset);
		if (!fitsFloat(horizontal) || !fitsFloat(vertical))
			return unexpectedError(viewportConfigurationError());
		const ViewportRect bounds{static_cast<float>(horizontal), static_cast<float>(vertical),
								  glyph.width, glyph.height};
		if (!validRectangle(bounds))
			return unexpectedError(viewportConfigurationError());
		const auto sample = context.resources().useGlyph({.metricsRevision = font->metricsRevision,
			.faceGeneration = font->faceGeneration, .catalogueIndex = glyph.glyphIndex, .face = font->id});
		if (!sample)
			return unexpectedError(sample.error());
		const auto appended = buffer.glyph({.placement = {.bounds = bounds,
			.surfaceClip = request.surfaceClip, .space = request.space}, .glyph = *sample,
			.colorRgba8 = request.colorRgba8});
		if (!appended)
			return unexpectedError(appended.error());
		if (!hasArea(bounds))
			continue;
		if (!hasArea(metrics.inkBounds)) {
			metrics.inkBounds = bounds;
			continue;
		}
		const auto& current = metrics.inkBounds;
		const float left = std::min(current.x, bounds.x);
		const float top = std::min(current.y, bounds.y);
		const double right = std::max(static_cast<double>(current.x) + current.width,
									  static_cast<double>(bounds.x) + bounds.width);
		const double bottom = std::max(static_cast<double>(current.y) + current.height,
									   static_cast<double>(bounds.y) + bounds.height);
		if (!fitsFloat(right - left) || !fitsFloat(bottom - top))
			return unexpectedError(viewportConfigurationError());
		metrics.inkBounds = {left, top, static_cast<float>(right - left), static_cast<float>(bottom - top)};
	}
	return metrics;
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::TextLayoutCompute));
}

Status CommonViewportCompiler::invokeTyped(CommonViewportInvocation callback,
	const ViewportCameraSnapshot& camera, ViewportContextInput input) noexcept {
	ViewportContext context;
	context.camera_ = camera;
	context.input_ = input;
	context.state_ = this;
	context.buffer_.storage_ = leafScratch_;
	context.buffer_.failure_ = &context.failure_;
	context.resources_.state_ = resolvers_.state;
	context.resources_.image_ = resolvers_.image;
	context.resources_.texture_ = resolvers_.texture;
	context.resources_.viewport_ = resolvers_.viewport;
	context.resources_.font_ = resolvers_.font;
	context.resources_.glyphSampleState_ = this;
	context.resources_.glyphSample_ = [](void* state, ManagedGlyphReference glyph) noexcept {
		return static_cast<CommonViewportCompiler*>(state)->sampleGlyph(glyph);
	};
	context.resources_.failure_ = &context.failure_;
	if (resolvers_.textLayout && resolvers_.fontView) {
		context.textLayout_.state_ = &context;
		context.textLayout_.failure_ = &context.failure_;
		context.textLayout_.append_ = [](void* state, ViewportPrimitiveBuffer& buffer,
										const ViewportTextRequest& request) noexcept {
			auto& viewport = *static_cast<ViewportContext*>(state);
			return static_cast<CommonViewportCompiler*>(viewport.state_)->appendText(viewport, buffer, request);
		};
	}
	struct SinkState {
		ViewportContext& context;
		bool consumed = false;
	} sinkState{context};
	const ViewportPrimitiveSink sink{&sinkState,
		[](void* state, std::span<const ViewportPrimitive> primitives) noexcept -> Status {
			auto& sink = *static_cast<SinkState*>(state);
			auto& viewport = sink.context;
			if (!viewport.failure_)
				return viewport.failure_;
			auto& compiler = *static_cast<CommonViewportCompiler*>(viewport.state_);
			if (sink.consumed || (compiler.importedFrozen_ && !primitives.empty()))
				return latch(invalidCommands(), &viewport.failure_);
			sink.consumed = true;
			return latch(compiler.append(primitives, viewport.camera_), &viewport.failure_);
		}};
	const auto result = callback.invoke(callback.state, context, sink);
	if (!result)
		return result;
	if (!context.failure_)
		return context.failure_;
	return sinkState.consumed ? Status{} : invalidCommands();
}

Result<render::FinalizedRenderPacket>
CommonViewportCompiler::prepare(OwnedCommonViewportCallback& callback,
								const ViewportMetrics& metrics, CommonViewportResolvers resolvers,
								uint64_t domainIdentity, WindowId window, uint64_t frameEpoch,
								uint64_t publicationRevision) noexcept {
	return prepareImpl(&callback, {}, metrics, resolvers, nullptr, {}, domainIdentity, window,
					   frameEpoch, publicationRevision);
}

Result<render::FinalizedRenderPacket>
CommonViewportCompiler::prepare(CommonViewportInvocation callback, const ViewportMetrics& metrics,
	CommonViewportResolvers resolvers, const ViewportCameraSnapshot& camera, ViewportContextInput input,
	uint64_t domainIdentity, WindowId window, uint64_t frameEpoch, uint64_t publicationRevision) noexcept {
	return prepareImpl(nullptr, callback, metrics, resolvers, &camera, input, domainIdentity, window,
					   frameEpoch, publicationRevision);
}

Result<render::FinalizedRenderPacket> CommonViewportCompiler::prepareImpl(
	OwnedCommonViewportCallback* legacy, CommonViewportInvocation callback,
	const ViewportMetrics& metrics, CommonViewportResolvers resolvers,
	const ViewportCameraSnapshot* camera, ViewportContextInput input, uint64_t domainIdentity,
	WindowId window, uint64_t frameEpoch, uint64_t publicationRevision) noexcept {
	builder_ = nullptr;
	primitiveCount_ = clipIntervalCount_ = resourceCount_ = leafCount_ = 0;
	importedFrozen_ = false;
	resourceStats_ = {};
	atlasResourceIndex_ = render::noPacketResource;
	const size_t maximumShapesPerLeaf = camera ? 2 : 1;
	if (maximumPrimitives_ > UINT32_MAX / maximumShapesPerLeaf || maximumResources_ > UINT32_MAX)
		return unexpectedError(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportPrepare));
	const auto bucketCount = render::packetResourceBucketCount(maximumResources_);
	if (!bucketCount)
		return unexpectedError(bucketCount.error());
	try {
		primitives_.resize(maximumPrimitives_ * maximumShapesPerLeaf);
		clipIntervals_.resize(primitives_.size());
		if (camera)
			leafScratch_.resize(maximumPrimitives_);
		resources_.resize(maximumResources_);
		resourceRemapping_.resize(maximumResources_);
		canonicalIndices_.resize(*bucketCount);
		sourceValidationIndices_.resize(*bucketCount);
	} catch (...) {
		return unexpectedError(currentExceptionError(ErrorSite::ViewportPrepare));
	}
	if (!metrics.pixelExtent.drawable() ||
		(camera && (!callback.invoke || camera->pixelExtent != metrics.pixelExtent)) ||
		(!camera && (!supportedRenderingTransform(metrics.view.worldToLogical) ||
		!std::isfinite(metrics.logicalExtent.width) ||
		!std::isfinite(metrics.logicalExtent.height) || metrics.logicalExtent.width < 0 ||
		metrics.logicalExtent.height < 0 ||
		((metrics.logicalExtent.width == 0) != (metrics.logicalExtent.height == 0)))))
		return unexpectedError(invalidCommands().error());
	static std::atomic<uint64_t> nextAttempt{1};
	uint64_t candidate = nextAttempt.load(std::memory_order_relaxed);
	while (
		candidate != 0 && candidate != std::numeric_limits<uint64_t>::max() &&
		!nextAttempt.compare_exchange_weak(candidate, candidate + 1, std::memory_order_relaxed)) {}
	if (candidate == 0 || candidate == std::numeric_limits<uint64_t>::max())
		return unexpectedError(
			makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
	const render::PacketTarget target{.domainIdentity = domainIdentity,
									  .window = window,
									  .frameEpoch = frameEpoch,
									  .publicationRevision = publicationRevision,
									  .extent = metrics.pixelExtent};
	render::CheckedPacketResources resourceContext(target, resources_, canonicalIndices_);
	render::CheckedPacketBuilder builder(resourceContext, primitives_, clipIntervals_);
	builder_ = &builder;
	bool finalizedCandidate = false;
	struct BuilderReset {
		render::CheckedPacketBuilder*& active;
		size_t& primitiveCount;
		size_t& resourceCount;
		const bool& finalized;
		render::PacketResourceStats& stats;
		const render::CheckedPacketResources& resourceContext;
		~BuilderReset() noexcept {
			active = nullptr;
			stats = resourceContext.stats();
			if (!finalized) {
				primitiveCount = 0;
				resourceCount = 0;
			}
		}
	} builderReset{builder_,		   primitiveCount_, resourceCount_,
				   finalizedCandidate, resourceStats_,	resourceContext};
	metrics_ = metrics;
	resolvers_ = resolvers;
	attempt_ = candidate;
	domainIdentity_ = domainIdentity;
	const auto logicalWidth = metrics.logicalExtent.width > 0
								  ? metrics.logicalExtent.width
								  : static_cast<float>(metrics.pixelExtent.width);
	const auto logicalHeight = metrics.logicalExtent.height > 0
								   ? metrics.logicalExtent.height
								   : static_cast<float>(metrics.pixelExtent.height);
	if (!std::isfinite(logicalWidth) || !std::isfinite(logicalHeight))
		return unexpectedError(invalidCommands().error());
	metrics_.logicalExtent = {logicalWidth, logicalHeight};
	const ViewportTransform logicalToPixel{
		.xx = static_cast<float>(metrics.pixelExtent.width) / logicalWidth,
		.yy = static_cast<float>(metrics.pixelExtent.height) / logicalHeight};
	transforms_[0] = compose(logicalToPixel, metrics.view.worldToLogical);
	transformDepth_ = 1;
	clips_[0] = {0, 0, static_cast<float>(metrics.pixelExtent.width),
				 static_cast<float>(metrics.pixelExtent.height)};
	clipDepth_ = 1;
	if (camera) {
		if (const auto produced = invokeTyped(callback, *camera, input); !produced)
			return unexpectedError(produced.error());
	} else {
		auto context = CommonViewportAccess::create(
			metrics_, resolvers, this,
			[](void* state, std::span<const ViewportCommand> commands) noexcept {
				return static_cast<CommonViewportCompiler*>(state)->append(commands);
			});
		context.resources_.failure_ = &context.failure_;
		if (legacy && *legacy) {
			const auto produced = (*legacy)(context);
			if (!produced)
				return unexpectedError(produced.error());
		}
		if (!context.status())
			return unexpectedError(context.status().error());
	}
	if (transformDepth_ != 1 || clipDepth_ != 1)
		return unexpectedError(invalidCommands().error());
	if (const auto sealed = resourceContext.seal(); !sealed)
		return unexpectedError(sealed.error());
	auto finalized = builder_->finish();
	builder_ = nullptr;
	if (!finalized)
		return unexpectedError(finalized.error());
	clipIntervalCount_ = finalized->view().clipIntervals.size();
	resourceCount_ = finalized->view().resources.size();
	finalizedCandidate = true;
	return finalized;
}
} // namespace FlowUi::detail::renderer

namespace FlowUi::detail::renderer {
Status CommonViewportAccess::appendFrozenPacket(ViewportContext& context,
												const render::RenderPacket& packet) noexcept {
	if (!context.failure_)
		return context.failure_;
	if (!context.state_)
		return latch(invalidCommands(), &context.failure_);
	auto& compiler = *static_cast<CommonViewportCompiler*>(context.state_);
	if (!compiler.importedFrozen_) {
		const auto prefix = context.buffer_.finish();
		if (!prefix)
			return latch(Status{unexpectedError(prefix.error())}, &context.failure_);
		const auto appended = compiler.append(*prefix, context.camera_);
		if (!appended)
			return latch(appended, &context.failure_);
		compiler.importedFrozen_ = true;
		context.buffer_.storage_ = {};
		context.buffer_.size_ = 0;
	}
	return latch(compiler.appendFrozenPacket(packet), &context.failure_);
}

Status CommonViewportAccess::appendFrozenPacket(CommonViewportContext& context,
												const render::RenderPacket& packet) noexcept {
	if (!context.failure_)
		return context.failure_;
	if (context.state_ == nullptr)
		return invalidCommands();
	const auto status =
		static_cast<CommonViewportCompiler*>(context.state_)->appendFrozenPacket(packet);
	if (!status)
		context.failure_ = unexpectedError(status.error());
	return status;
}
Status CommonViewportCompiler::appendFrozenPacket(const render::RenderPacket& packet) noexcept {
	if (packet.domainIdentity != domainIdentity_ || transformDepth_ != 1 || !builder_)
		return invalidCommands();
	if (packet.resources.size() > resourceRemapping_.size() ||
		packet.primitives.size() > maximumPrimitives_ ||
		packet.primitives.size() > primitives_.size() - primitiveCount_)
		return unexpectedError(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportPrepare));
	const auto bucketCount = render::packetResourceBucketCount(packet.resources.size());
	if (!bucketCount)
		return unexpectedError(bucketCount.error());
	if (const auto valid = render::validateRenderPacket(
			packet, std::span(sourceValidationIndices_).first(*bucketCount));
		!valid)
		return valid;
	for (size_t resourceIndex = 0; resourceIndex < packet.resources.size(); ++resourceIndex) {
		const auto& source = packet.resources[resourceIndex];
		auto declaration = source;
		if (source.texture) {
			if (!resolvers_.texture)
				return invalidCommands();
			const auto retained = resolvers_.texture(
				resolvers_.state, TextureRef{.handle = source.texture,
											 .storageDomainIdentity = packet.domainIdentity});
			if (!retained)
				return unexpectedError(retained.error());
			declaration.texture = retained->texture().handle;
		}
		const auto mapped = builder_->internResource(declaration);
		if (!mapped)
			return unexpectedError(mapped.error());
		resourceCount_ = builder_->resourceCount();
		resourceRemapping_[resourceIndex] = *mapped;
	}
	const auto enclosing = clips_[clipDepth_ - 1];
	for (const auto& interval : packet.clipIntervals) {
		const float left = std::max(enclosing.x, interval.clip.x);
		const float top = std::max(enclosing.y, interval.clip.y);
		const float right =
			std::min(enclosing.x + enclosing.width, interval.clip.x + interval.clip.width);
		const float bottom =
			std::min(enclosing.y + enclosing.height, interval.clip.y + interval.clip.height);
		const render::RenderRect clip{left, top, std::max(0.0f, right - left),
									  std::max(0.0f, bottom - top)};
		for (size_t primitiveIndex = interval.firstPrimitive;
			 primitiveIndex <
			 static_cast<size_t>(interval.firstPrimitive) + interval.primitiveCount;
			 ++primitiveIndex) {
			auto primitive = packet.primitives[primitiveIndex];
			if (primitive.resourceIndex != render::noPacketResource) {
				if (primitive.resourceIndex >= packet.resources.size())
					return invalidCommands();
				primitive.resourceIndex = resourceRemapping_[primitive.resourceIndex];
			}
			const auto emitted = builder_->append(primitive, clip);
			if (!emitted)
				return emitted;
			++primitiveCount_;
		}
	}
	return {};
}
} // namespace FlowUi::detail::renderer
