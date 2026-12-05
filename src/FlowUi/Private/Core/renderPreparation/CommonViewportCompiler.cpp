#include "FlowUi/Private/Core/renderPreparation/CommonViewportCompiler.hpp"
#include "FlowUi/Private/Core/errorManagement/ApiBoundary.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>

namespace FlowUi {
namespace {
[[nodiscard]] Status unavailable() noexcept {
	return unexpectedError(
		makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportConfigure));
}
template <typename Value>
[[nodiscard]] Result<Value> latch(Result<Value> result, Status* failure) noexcept {
	if (!result && failure && *failure)
		*failure = unexpectedError(result.error());
	return result;
}
} // namespace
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
Status CommonViewportCompiler::emit(render::RenderPrimitive primitive) noexcept {
	if (!builder_)
		return invalidCommands();
	const auto emitted = builder_->append(primitive, clips_[clipDepth_ - 1]);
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
					if (!value.run_.glyphs.empty() &&
						atlasResourceIndex_ == render::noPacketResource) {
						const auto atlas = builder_->internResource(
							{.texture = resolvers_.atlasTexture,
							 .logicalLayerCount = resolvers_.atlasLayerCount,
							 .role = render::PacketResourceRole::GlyphDistanceFieldAtlas});
						if (!atlas)
							return unexpectedError(atlas.error());
						atlasResourceIndex_ = *atlas;
						resourceCount_ = builder_->resourceCount();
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
Result<render::FinalizedRenderPacket>
CommonViewportCompiler::prepare(OwnedCommonViewportCallback& callback,
								const ViewportMetrics& metrics, CommonViewportResolvers resolvers,
								uint64_t domainIdentity, WindowId window, uint64_t frameEpoch,
								uint64_t publicationRevision) noexcept {
	builder_ = nullptr;
	primitiveCount_ = clipIntervalCount_ = resourceCount_ = 0;
	resourceStats_ = {};
	atlasResourceIndex_ = render::noPacketResource;
	if (maximumPrimitives_ > UINT32_MAX || maximumResources_ > UINT32_MAX)
		return unexpectedError(
			makeError(ErrorCode::StorageCapacityExceeded, ErrorSite::ViewportPrepare));
	const auto bucketCount = render::packetResourceBucketCount(maximumResources_);
	if (!bucketCount)
		return unexpectedError(bucketCount.error());
	try {
		primitives_.resize(maximumPrimitives_);
		clipIntervals_.resize(maximumPrimitives_);
		resources_.resize(maximumResources_);
		resourceRemapping_.resize(maximumResources_);
		canonicalIndices_.resize(*bucketCount);
		sourceValidationIndices_.resize(*bucketCount);
	} catch (...) {
		return unexpectedError(currentExceptionError(ErrorSite::ViewportPrepare));
	}
	if (!metrics.pixelExtent.drawable() ||
		!supportedRenderingTransform(metrics.view.worldToLogical) ||
		!std::isfinite(metrics.logicalExtent.width) ||
		!std::isfinite(metrics.logicalExtent.height) || metrics.logicalExtent.width < 0 ||
		metrics.logicalExtent.height < 0 ||
		((metrics.logicalExtent.width == 0) != (metrics.logicalExtent.height == 0)))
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
	auto context = CommonViewportAccess::create(
		metrics_, resolvers, this,
		[](void* state, std::span<const ViewportCommand> commands) noexcept {
			return static_cast<CommonViewportCompiler*>(state)->append(commands);
		});
	context.resources_.failure_ = &context.failure_;
	if (callback) {
		const auto produced = callback(context);
		if (!produced)
			return unexpectedError(produced.error());
	}
	if (!context.status())
		return unexpectedError(context.status().error());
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
		packet.primitives.size() > maximumPrimitives_ - primitiveCount_)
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
