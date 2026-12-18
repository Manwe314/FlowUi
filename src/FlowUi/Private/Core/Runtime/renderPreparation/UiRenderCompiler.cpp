#include "FlowUi/Private/Core/Runtime/renderPreparation/UiRenderCompiler.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/UserInterface/inputFields/InputFieldRenderOverrides.hpp"
#include "FlowUi/Private/Core/Service/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Private/Core/UserInterface/text/TextLayoutService.hpp"
#include "FlowUi/Public/Core/Service/graphics/TextureRef.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Exception.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string_view>

namespace FlowUi::detail::render {
namespace {
struct GlyphQuad {
	float x = 0.0f;
	float y = 0.0f;
	float width = 0.0f;
	float height = 0.0f;
	float u0 = 0.0f;
	float v0 = 0.0f;
	float u1 = 1.0f;
	float v1 = 1.0f;
	int byteStartOffset = 0;
	int byteEndOffset = 0;
};

[[nodiscard]] bool finiteRect(const RenderRect& rectangle) noexcept;

[[nodiscard]] static RenderRect intersectRectangles(const RenderRect& first,
													const RenderRect& second) noexcept {
	const float x0 = std::max(first.x, second.x);
	const float y0 = std::max(first.y, second.y);
	const float x1 = std::min(first.x + first.width, second.x + second.width);
	const float y1 = std::min(first.y + first.height, second.y + second.height);
	return RenderRect{
		x0,
		y0,
		std::max(0.0f, x1 - x0),
		std::max(0.0f, y1 - y0),
	};
}

[[nodiscard]] static bool rectanglesEqual(const RenderRect& first,
										  const RenderRect& second) noexcept {
	return first.x == second.x && first.y == second.y && first.width == second.width &&
		   first.height == second.height;
}

[[nodiscard]] static RenderRect scaleBoundingBox(const Clay_BoundingBox& box, float scaleX,
												 float scaleY) noexcept {
	return RenderRect{
		box.x * scaleX,
		box.y * scaleY,
		box.width * scaleX,
		box.height * scaleY,
	};
}

[[nodiscard]] static float uniformScale(float scaleX, float scaleY) noexcept {
	return std::min(scaleX, scaleY);
}

[[nodiscard]] static uint32_t packRgba8(const Clay_Color& color) {
	const auto pack = [](float value) -> uint32_t {
		if (!std::isfinite(value)) {
			throw FlowUiException(
				makeError(ErrorCode::RenderCommandInvalid, ErrorSite::RendererConvertCommands));
		}
		const float clamped = std::clamp(value, 0.0f, 255.0f);
		return static_cast<uint32_t>(clamped + 0.5f);
	};
	return pack(color.r) | (pack(color.g) << 8u) | (pack(color.b) << 16u) | (pack(color.a) << 24u);
}

[[nodiscard]] static bool byteRangesIntersect(size_t firstStart, size_t firstEnd,
											  size_t secondStart, size_t secondEnd) noexcept {
	return firstStart < secondEnd && firstEnd > secondStart;
}

[[nodiscard]] static const FlowUi::TextureRef&
resolveTextureReference(const Clay_RenderCommand& command) noexcept {
	static const FlowUi::TextureRef kDefaultTextureRef{};
	const auto* textureRef =
		reinterpret_cast<const FlowUi::TextureRef*>(command.renderData.image.imageData);
	return textureRef ? *textureRef : kDefaultTextureRef;
}

[[nodiscard]] static bool hasValidSourceDimensions(const FlowUi::TextureRef& textureRef) noexcept {
	return textureRef.sourceWidth > 0 && textureRef.sourceHeight > 0;
}
} // namespace

TexturedImagePlacement
resolveTexturedImagePlacement(const RenderRect& bounds, const TextureRef& textureRef) noexcept {
	TexturedImagePlacement placement{};
	placement.drawBounds = bounds;
	placement.uv0x = textureRef.uv0x;
	placement.uv0y = textureRef.uv0y;
	placement.uv1x = textureRef.uv1x;
	placement.uv1y = textureRef.uv1y;

	if (bounds.width <= 0.0f || bounds.height <= 0.0f) {
		return placement;
	}
	if (!hasValidSourceDimensions(textureRef) ||
		textureRef.fitMode == FlowUi::TextureFitMode::Stretch) {
		return placement;
	}

	const float sourceWidth = static_cast<float>(textureRef.sourceWidth);
	const float sourceHeight = static_cast<float>(textureRef.sourceHeight);
	const float sourceAspect = sourceWidth / sourceHeight;
	const float boundsAspect = bounds.width / bounds.height;

	switch (textureRef.fitMode) {
	case FlowUi::TextureFitMode::Contain: {
		const float scale = std::min(bounds.width / sourceWidth, bounds.height / sourceHeight);
		const float drawWidth = sourceWidth * scale;
		const float drawHeight = sourceHeight * scale;
		placement.drawBounds.x = bounds.x + (bounds.width - drawWidth) * 0.5f;
		placement.drawBounds.y = bounds.y + (bounds.height - drawHeight) * 0.5f;
		placement.drawBounds.width = drawWidth;
		placement.drawBounds.height = drawHeight;
		break;
	}
	case FlowUi::TextureFitMode::Cover: {
		const float uvRangeX = placement.uv1x - placement.uv0x;
		const float uvRangeY = placement.uv1y - placement.uv0y;

		if (sourceAspect > boundsAspect) {
			const float visibleSourceWidth = sourceHeight * boundsAspect;
			const float cropRatio =
				std::clamp((sourceWidth - visibleSourceWidth) / (2.0f * sourceWidth), 0.0f, 0.5f);
			placement.uv0x += uvRangeX * cropRatio;
			placement.uv1x -= uvRangeX * cropRatio;
		} else if (sourceAspect < boundsAspect) {
			const float visibleSourceHeight = sourceWidth / boundsAspect;
			const float cropRatio = std::clamp(
				(sourceHeight - visibleSourceHeight) / (2.0f * sourceHeight), 0.0f, 0.5f);
			placement.uv0y += uvRangeY * cropRatio;
			placement.uv1y -= uvRangeY * cropRatio;
		}
		break;
	}
	case FlowUi::TextureFitMode::None: {
		placement.drawBounds.width = sourceWidth;
		placement.drawBounds.height = sourceHeight;
		placement.drawBounds.x = bounds.x + (bounds.width - sourceWidth) * 0.5f;
		placement.drawBounds.y = bounds.y + (bounds.height - sourceHeight) * 0.5f;
		break;
	}
	case FlowUi::TextureFitMode::Stretch:
	default:
		break;
	}

	return placement;
}

namespace {

struct PrimitiveWriter {
	CheckedPacketBuilder& builder;
	const RenderRect& currentClip;

	void push(const RenderPrimitive& primitive) {
		const auto appended = builder.append(primitive, currentClip);
		if (!appended)
			throw FlowUiException(appended.error());
	}
};

struct ResourceWriter {
	CheckedPacketBuilder& builder;
	[[nodiscard]] uint32_t intern(PacketResource resource) {
		const auto index = builder.internResource(resource);
		if (!index)
			throw FlowUiException(index.error());
		return *index;
	}
};

[[nodiscard]] static size_t checkedSizeAdd(size_t currentSize, size_t additionalSize) {
	if (additionalSize > std::numeric_limits<size_t>::max() - currentSize) {
		throw FlowUi::FlowUiException(FlowUi::makeError(
			FlowUi::ErrorCode::ArithmeticOverflow, FlowUi::ErrorSite::RendererConvertCommands));
	}
	return currentSize + additionalSize;
}

[[nodiscard]] static UiPacketCapacity
computeCapacity(const Clay_RenderCommandArray& commands,
				const FlowUi::detail::InputFieldFrameOverrides& overrides) {
	if (commands.capacity < 0 || commands.length < 0 || commands.length > commands.capacity ||
		(commands.length > 0 && commands.internalArray == nullptr)) {
		throw FlowUi::FlowUiException(FlowUi::makeError(
			FlowUi::ErrorCode::RenderCommandInvalid, FlowUi::ErrorSite::RendererConvertCommands));
	}

	UiPacketCapacity result{};
	result.primitives = overrides.rects.size();
	result.clipIntervals = overrides.rects.size();
	result.scissorDepth = checkedSizeAdd(static_cast<size_t>(commands.length), 1u);
	for (int32_t i = 0; i < commands.length; ++i) {
		const Clay_RenderCommand& command = commands.internalArray[i];
		size_t commandInstances = 0;
		switch (command.commandType) {
		case CLAY_RENDER_COMMAND_TYPE_RECTANGLE:
		case CLAY_RENDER_COMMAND_TYPE_BORDER:
		case CLAY_RENDER_COMMAND_TYPE_IMAGE:
			commandInstances = 1u;
			break;
		case CLAY_RENDER_COMMAND_TYPE_TEXT:
			if (command.renderData.text.stringContents.length < 0 ||
				(command.renderData.text.stringContents.length > 0 &&
				 !command.renderData.text.stringContents.chars)) {
				throw FlowUiException(
					makeError(ErrorCode::RenderCommandInvalid, ErrorSite::RendererConvertCommands));
			}
			commandInstances =
				static_cast<size_t>(std::max(1, command.renderData.text.stringContents.length));
			break;
		default:
			break;
		}
		if (command.commandType == CLAY_RENDER_COMMAND_TYPE_IMAGE ||
			command.commandType == CLAY_RENDER_COMMAND_TYPE_TEXT)
			result.resources = checkedSizeAdd(result.resources, 1u);
		result.primitives = checkedSizeAdd(result.primitives, commandInstances);
		if (commandInstances > 0)
			result.clipIntervals = checkedSizeAdd(result.clipIntervals, 1u);
	}
	if (result.primitives > std::numeric_limits<uint32_t>::max() ||
		result.clipIntervals > std::numeric_limits<uint32_t>::max() ||
		result.resources > std::numeric_limits<uint32_t>::max() ||
		result.primitives > std::numeric_limits<size_t>::max() / sizeof(RenderPrimitive) ||
		result.clipIntervals > std::numeric_limits<size_t>::max() / sizeof(ClipInterval) ||
		result.resources > std::numeric_limits<size_t>::max() / sizeof(PacketResource) ||
		result.scissorDepth > std::numeric_limits<size_t>::max() / sizeof(RenderRect)) {
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
							  FlowUi::ErrorSite::RendererConvertCommands));
	}
	const auto buckets = packetResourceBucketCount(result.resources);
	if (!buckets)
		throw FlowUiException(buckets.error());
	result.canonicalBuckets = *buckets;
	return result;
}

[[noreturn]] void rejectInvalidPrimitive() {
	throw FlowUiException(
		makeError(ErrorCode::RenderCommandInvalid, ErrorSite::RendererConvertCommands));
}

void requireValidRoundedRectangle(const RenderPrimitive& primitive) {
	if (!finiteRect(primitive.bounds))
		rejectInvalidPrimitive();
	for (float radius : primitive.cornerRadii)
		if (!std::isfinite(radius) || radius < 0.0f)
			rejectInvalidPrimitive();
}

void requireValidUv(const UvRect& coordinates) {
	if (!std::isfinite(coordinates.left) || !std::isfinite(coordinates.top) ||
		!std::isfinite(coordinates.right) || !std::isfinite(coordinates.bottom))
		rejectInvalidPrimitive();
}

static void emitSolidRectangle(const Clay_RenderCommand& command, float uiToFramebufferScaleX,
							   float uiToFramebufferScaleY, PrimitiveWriter& instances) {
	const RenderRect bounds =
		scaleBoundingBox(command.boundingBox, uiToFramebufferScaleX, uiToFramebufferScaleY);
	const float radiusScale = uniformScale(uiToFramebufferScaleX, uiToFramebufferScaleY);
	RenderPrimitive primitive{};
	primitive.kind = PrimitiveKind::Shape;
	primitive.bounds.x = bounds.x;
	primitive.bounds.y = bounds.y;
	primitive.bounds.width = bounds.width;
	primitive.bounds.height = bounds.height;
	primitive.colorRgba8 = packRgba8(command.renderData.rectangle.backgroundColor);
	primitive.cornerRadii[0] = command.renderData.rectangle.cornerRadius.topLeft * radiusScale;
	primitive.cornerRadii[1] = command.renderData.rectangle.cornerRadius.topRight * radiusScale;
	primitive.cornerRadii[2] = command.renderData.rectangle.cornerRadius.bottomRight * radiusScale;
	primitive.cornerRadii[3] = command.renderData.rectangle.cornerRadius.bottomLeft * radiusScale;
	primitive.border = false;
	requireValidRoundedRectangle(primitive);
	instances.push(primitive);
}

static void emitSolidRectangleOverride(const FlowUi::detail::InputFieldRectOverride& rectOverride,
									   float uiToFramebufferScaleX, float uiToFramebufferScaleY,
									   PrimitiveWriter& instances) {
	Clay_RenderCommand command{};
	command.commandType = CLAY_RENDER_COMMAND_TYPE_RECTANGLE;
	command.boundingBox = rectOverride.boundingBox;
	command.renderData.rectangle.backgroundColor = rectOverride.color;
	command.renderData.rectangle.cornerRadius = Clay_CornerRadius{};
	emitSolidRectangle(command, uiToFramebufferScaleX, uiToFramebufferScaleY, instances);
}

static void emitSolidBorder(const Clay_RenderCommand& command, float uiToFramebufferScaleX,
							float uiToFramebufferScaleY, PrimitiveWriter& instances) {
	const RenderRect bounds =
		scaleBoundingBox(command.boundingBox, uiToFramebufferScaleX, uiToFramebufferScaleY);
	const float radiusScale = uniformScale(uiToFramebufferScaleX, uiToFramebufferScaleY);
	RenderPrimitive primitive{};
	primitive.kind = PrimitiveKind::Shape;
	primitive.bounds.x = bounds.x;
	primitive.bounds.y = bounds.y;
	primitive.bounds.width = bounds.width;
	primitive.bounds.height = bounds.height;
	primitive.colorRgba8 = packRgba8(command.renderData.border.color);
	primitive.cornerRadii[0] = command.renderData.border.cornerRadius.topLeft * radiusScale;
	primitive.cornerRadii[1] = command.renderData.border.cornerRadius.topRight * radiusScale;
	primitive.cornerRadii[2] = command.renderData.border.cornerRadius.bottomRight * radiusScale;
	primitive.cornerRadii[3] = command.renderData.border.cornerRadius.bottomLeft * radiusScale;
	primitive.borderWidths[0] =
		static_cast<float>(command.renderData.border.width.left) * uiToFramebufferScaleX;
	primitive.borderWidths[1] =
		static_cast<float>(command.renderData.border.width.top) * uiToFramebufferScaleY;
	primitive.borderWidths[2] =
		static_cast<float>(command.renderData.border.width.right) * uiToFramebufferScaleX;
	primitive.borderWidths[3] =
		static_cast<float>(command.renderData.border.width.bottom) * uiToFramebufferScaleY;
	primitive.border = true;
	requireValidRoundedRectangle(primitive);
	for (float borderWidth : primitive.borderWidths)
		if (!std::isfinite(borderWidth) || borderWidth < 0.0f)
			rejectInvalidPrimitive();
	instances.push(primitive);
}

static void emitTextGlyphs(const Clay_RenderCommand& command,
						   const FlowUi::detail::manager_storage::FontFrameView* fontView,
						   FlowUi::detail::text::TextLayoutService& textLayoutService,
						   float pointsToPixelsScale, float uiToFramebufferScaleX,
						   float uiToFramebufferScaleY,
						   const FlowUi::detail::InputFieldTextColorOverride* textColorOverride,
						   uint8_t tabWidth, uint32_t& atlasResourceIndex,
						   ResourceWriter& packetResources, PrimitiveWriter& instances,
						   uint32_t& textGlyphCount) {
	const Clay_BoundingBox& bounds = command.boundingBox;
	const Clay_TextRenderData& textData = command.renderData.text;
	if (textData.stringContents.length < 0 ||
		(textData.stringContents.length > 0 && !textData.stringContents.chars)) {
		throw FlowUiException(
			makeError(ErrorCode::RenderCommandInvalid, ErrorSite::RendererConvertCommands));
	}

	if (textData.stringContents.length == 0)
		return;
	const uint32_t defaultColor = packRgba8(textData.textColor);
	const bool hasTextColorOverride = textColorOverride && !textColorOverride->ranges.empty();
	const uint32_t overrideColor = hasTextColorOverride ? packRgba8(textColorOverride->color) : 0u;
	size_t overrideCursor = 0u;
	const auto emitGlyph = [&](const GlyphQuad& glyph, uint32_t atlasLayer, float distanceRangePx) {
		uint32_t glyphColor = defaultColor;
		if (hasTextColorOverride) {
			const size_t glyphStart = static_cast<size_t>(std::max(0, glyph.byteStartOffset));
			const size_t glyphEnd =
				static_cast<size_t>(std::max(glyph.byteStartOffset, glyph.byteEndOffset));
			while (overrideCursor < textColorOverride->ranges.size() &&
				   textColorOverride->ranges[overrideCursor].endByteOffset <= glyphStart) {
				++overrideCursor;
			}
			for (size_t rangeIndex = overrideCursor; rangeIndex < textColorOverride->ranges.size();
				 ++rangeIndex) {
				const FlowUi::detail::InputFieldTextColorRangeOverride& range =
					textColorOverride->ranges[rangeIndex];
				if (range.startByteOffset >= glyphEnd)
					break;
				if (byteRangesIntersect(glyphStart, glyphEnd, range.startByteOffset,
										range.endByteOffset)) {
					glyphColor = overrideColor;
					break;
				}
			}
		}

		RenderPrimitive primitive{};
		primitive.kind = PrimitiveKind::Glyph;
		if (atlasResourceIndex == noPacketResource) {
			if (!fontView)
				rejectInvalidPrimitive();
			atlasResourceIndex = packetResources.intern(
				{.texture = fontView->atlasTexture,
				 .logicalLayerCount = std::max(fontView->atlas.layersUsed, 1u),
				 .role = PacketResourceRole::GlyphDistanceFieldAtlas});
		}
		primitive.resourceIndex = atlasResourceIndex;
		primitive.bounds.x = glyph.x * uiToFramebufferScaleX;
		primitive.bounds.y = glyph.y * uiToFramebufferScaleY;
		primitive.bounds.width = glyph.width * uiToFramebufferScaleX;
		primitive.bounds.height = glyph.height * uiToFramebufferScaleY;
		primitive.uv.left = glyph.u0;
		primitive.uv.top = glyph.v0;
		primitive.uv.right = glyph.u1;
		primitive.uv.bottom = glyph.v1;
		primitive.colorRgba8 = glyphColor;
		primitive.atlasLayer = atlasLayer;
		primitive.distanceRange = distanceRangePx;
		if (!finiteRect(primitive.bounds))
			rejectInvalidPrimitive();
		requireValidUv(primitive.uv);
		instances.push(primitive);
		++textGlyphCount;
	};

	const FlowUi::detail::text::TextLayoutResult& layoutResult =
		textLayoutService.layout(FlowUi::detail::text::TextLayoutRequest{
			.text = textData.stringContents.chars
						? std::string_view(
							  textData.stringContents.chars,
							  static_cast<size_t>(std::max(0, textData.stringContents.length)))
						: std::string_view{},
			.fontView = fontView,
			.fontId = static_cast<FlowUi::FontId>(textData.fontId),
			.pointsToPixelsScale = pointsToPixelsScale,
			.fontSize = textData.fontSize,
			.letterSpacing = static_cast<float>(textData.letterSpacing),
			.tabWidth = tabWidth,
			.includeGlyphGeometry = true,
		});
	if (layoutResult.success) {
		if (!layoutResult.glyphs.empty() &&
			(!std::isfinite(layoutResult.distanceRangePx) || layoutResult.distanceRangePx <= 0.0f ||
			 layoutResult.atlasLayer >= (fontView ? std::max(fontView->atlas.layersUsed, 1u) : 1u)))
			rejectInvalidPrimitive();
		for (const FlowUi::detail::text::TextLayoutGlyph& glyph : layoutResult.glyphs) {
			emitGlyph(
				GlyphQuad{
					bounds.x + glyph.x,
					bounds.y + glyph.y,
					glyph.width,
					glyph.height,
					glyph.u0,
					glyph.v0,
					glyph.u1,
					glyph.v1,
					static_cast<int>(
						std::min<size_t>(glyph.clusterStartByte,
										 static_cast<size_t>(std::numeric_limits<int>::max()))),
					static_cast<int>(
						std::min<size_t>(glyph.clusterEndByte,
										 static_cast<size_t>(std::numeric_limits<int>::max()))),
				},
				layoutResult.atlasLayer, layoutResult.distanceRangePx);
		}
	} else {
		emitGlyph(
			GlyphQuad{
				bounds.x,
				bounds.y,
				bounds.width,
				bounds.height,
				0.0f,
				0.0f,
				1.0f,
				1.0f,
				0,
				std::max(0, textData.stringContents.length),
			},
			0u, 2.0f);
	}
}

static void emitTexturedImage(const Clay_RenderCommand& command, uint64_t domainIdentity,
							  float uiToFramebufferScaleX, float uiToFramebufferScaleY,
							  ResourceWriter& packetResources, PrimitiveWriter& instances) {
	const RenderRect bounds =
		scaleBoundingBox(command.boundingBox, uiToFramebufferScaleX, uiToFramebufferScaleY);
	const float radiusScale = uniformScale(uiToFramebufferScaleX, uiToFramebufferScaleY);
	const FlowUi::TextureRef& textureRef = resolveTextureReference(command);
	if (textureRef.storageDomainIdentity != 0 && textureRef.storageDomainIdentity != domainIdentity)
		throw FlowUiException(
			makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::RendererConvertCommands));
	if (static_cast<uint8_t>(textureRef.fitMode) > static_cast<uint8_t>(TextureFitMode::None)) {
		throw FlowUiException(
			makeError(ErrorCode::RenderCommandInvalid, ErrorSite::RendererConvertCommands));
	}
	if (!textureRef.handle && textureRef.skipIfUnavailable) {
		return;
	}
	const TexturedImagePlacement placement = resolveTexturedImagePlacement(bounds, textureRef);
	if (placement.drawBounds.width <= 0.0f || placement.drawBounds.height <= 0.0f) {
		return;
	}

	RenderPrimitive primitive{};
	primitive.kind = PrimitiveKind::Image;
	primitive.bounds.x = placement.drawBounds.x;
	primitive.bounds.y = placement.drawBounds.y;
	primitive.bounds.width = placement.drawBounds.width;
	primitive.bounds.height = placement.drawBounds.height;
	primitive.uv.left = placement.uv0x;
	primitive.uv.top = placement.uv0y;
	primitive.uv.right = placement.uv1x;
	primitive.uv.bottom = placement.uv1y;
	primitive.colorRgba8 = packRgba8(command.renderData.image.backgroundColor);
	if ((textureRef.handle.index == 0u) != (textureRef.handle.generation == 0u))
		rejectInvalidPrimitive();
	primitive.resourceIndex = packetResources.intern(PacketResource{.texture = textureRef.handle});
	primitive.tintEnabled = textureRef.tintEnabled;
	primitive.cornerRadii[0] = command.renderData.image.cornerRadius.topLeft * radiusScale;
	primitive.cornerRadii[1] = command.renderData.image.cornerRadius.topRight * radiusScale;
	primitive.cornerRadii[2] = command.renderData.image.cornerRadius.bottomRight * radiusScale;
	primitive.cornerRadii[3] = command.renderData.image.cornerRadius.bottomLeft * radiusScale;
	requireValidRoundedRectangle(primitive);
	requireValidUv(primitive.uv);
	instances.push(primitive);
}

struct PacketBuildResult {
	uint32_t textGlyphCount = 0;
	uint32_t imageCommandCount = 0;
};

[[nodiscard]] static PacketBuildResult
buildPacket(const Clay_RenderCommandArray& commands,
			const FlowUi::detail::InputFieldFrameOverrides& inputFieldOverrides, PixelExtent extent,
			uint64_t domainIdentity, const FlowUi::detail::manager_storage::FontFrameView* fontView,
			FlowUi::detail::text::TextLayoutService& textLayoutService, float pointsToPixelsScale,
			float uiToFramebufferScaleX, float uiToFramebufferScaleY,
			ResourceWriter& packetResources, CheckedPacketBuilder& builder,
			std::span<RenderRect> scissorStorage) {
	if (scissorStorage.empty()) {
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
							  FlowUi::ErrorSite::RendererConvertCommands));
	}
	size_t scissorDepth = 1u;
	PacketBuildResult result{};

	const RenderRect fullScissor{0.0f, 0.0f, static_cast<float>(extent.width),
								 static_cast<float>(extent.height)};
	scissorStorage[0] = fullScissor;
	RenderRect currentScissor = fullScissor;

	PrimitiveWriter outputPrimitives{builder, currentScissor};
	uint32_t atlasResourceIndex = noPacketResource;

	const std::vector<FlowUi::detail::InputFieldRectOverride>& inputRectOverrides =
		inputFieldOverrides.rects;
	size_t inputRectOverrideCursor = 0u;
	const std::vector<FlowUi::detail::InputFieldTextColorOverride>& inputTextColorOverrides =
		inputFieldOverrides.textColorOverrides;
	size_t inputTextColorOverrideCursor = 0u;
	const std::vector<FlowUi::detail::InputFieldTextLayoutOverride>& inputTextLayoutOverrides =
		inputFieldOverrides.textLayoutOverrides;
	size_t inputTextLayoutOverrideCursor = 0u;
	auto emitInputOverridesBefore = [&](int32_t commandIndex) {
		while (inputRectOverrideCursor < inputRectOverrides.size()) {
			const FlowUi::detail::InputFieldRectOverride& rectOverride =
				inputRectOverrides[inputRectOverrideCursor];
			if (rectOverride.insertBeforeCommandIndex > commandIndex) {
				break;
			}
			emitSolidRectangleOverride(rectOverride, uiToFramebufferScaleX, uiToFramebufferScaleY,
									   outputPrimitives);
			++inputRectOverrideCursor;
		}
	};

	for (int32_t i = 0; i < commands.length; ++i) {
		emitInputOverridesBefore(i);
		while (inputTextColorOverrideCursor < inputTextColorOverrides.size() &&
			   inputTextColorOverrides[inputTextColorOverrideCursor].commandIndex < i) {
			++inputTextColorOverrideCursor;
		}
		const FlowUi::detail::InputFieldTextColorOverride* inputTextColorOverride = nullptr;
		if (inputTextColorOverrideCursor < inputTextColorOverrides.size() &&
			inputTextColorOverrides[inputTextColorOverrideCursor].commandIndex == i) {
			inputTextColorOverride = &inputTextColorOverrides[inputTextColorOverrideCursor];
			++inputTextColorOverrideCursor;
			while (inputTextColorOverrideCursor < inputTextColorOverrides.size() &&
				   inputTextColorOverrides[inputTextColorOverrideCursor].commandIndex == i) {
				++inputTextColorOverrideCursor;
			}
		}
		while (inputTextLayoutOverrideCursor < inputTextLayoutOverrides.size() &&
			   inputTextLayoutOverrides[inputTextLayoutOverrideCursor].commandIndex < i) {
			++inputTextLayoutOverrideCursor;
		}
		uint8_t inputTabWidth = 4;
		if (inputTextLayoutOverrideCursor < inputTextLayoutOverrides.size() &&
			inputTextLayoutOverrides[inputTextLayoutOverrideCursor].commandIndex == i) {
			inputTabWidth = inputTextLayoutOverrides[inputTextLayoutOverrideCursor].tabWidth;
			++inputTextLayoutOverrideCursor;
		}
		const Clay_RenderCommand& command = commands.internalArray[i];

		if (command.commandType == CLAY_RENDER_COMMAND_TYPE_NONE) {
			continue;
		}
		if (command.commandType == CLAY_RENDER_COMMAND_TYPE_SCISSOR_START) {
			const RenderRect clip =
				scaleBoundingBox(command.boundingBox, uiToFramebufferScaleX, uiToFramebufferScaleY);

			if (!finiteRect(clip)) {
				throw FlowUiException(
					makeError(ErrorCode::RenderCommandInvalid, ErrorSite::RendererConvertCommands));
			}
			if (scissorDepth >= scissorStorage.size()) {
				throw FlowUi::FlowUiException(
					FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
									  FlowUi::ErrorSite::RendererConvertCommands));
			}
			scissorStorage[scissorDepth] =
				intersectRectangles(scissorStorage[scissorDepth - 1u], clip);
			currentScissor = scissorStorage[scissorDepth++];
			continue;
		}
		if (command.commandType == CLAY_RENDER_COMMAND_TYPE_SCISSOR_END) {
			if (scissorDepth > 1u)
				--scissorDepth;
			currentScissor = scissorStorage[scissorDepth - 1u];
			continue;
		}
		if (command.commandType == CLAY_RENDER_COMMAND_TYPE_CUSTOM) {
			// Empty CUSTOM markers have no visual side effect. Managed native production
			// remains a separate ordered job.
			continue;
		}
		if (command.commandType != CLAY_RENDER_COMMAND_TYPE_RECTANGLE &&
			command.commandType != CLAY_RENDER_COMMAND_TYPE_BORDER &&
			command.commandType != CLAY_RENDER_COMMAND_TYPE_TEXT &&
			command.commandType != CLAY_RENDER_COMMAND_TYPE_IMAGE) {
			continue;
		}

		switch (command.commandType) {
		case CLAY_RENDER_COMMAND_TYPE_RECTANGLE:
			emitSolidRectangle(command, uiToFramebufferScaleX, uiToFramebufferScaleY,
							   outputPrimitives);
			break;
		case CLAY_RENDER_COMMAND_TYPE_BORDER:
			emitSolidBorder(command, uiToFramebufferScaleX, uiToFramebufferScaleY,
							outputPrimitives);
			break;
		case CLAY_RENDER_COMMAND_TYPE_TEXT:
			emitTextGlyphs(command, fontView, textLayoutService, pointsToPixelsScale,
						   uiToFramebufferScaleX, uiToFramebufferScaleY, inputTextColorOverride,
						   inputTabWidth, atlasResourceIndex, packetResources, outputPrimitives,
						   result.textGlyphCount);
			break;
		case CLAY_RENDER_COMMAND_TYPE_IMAGE:
			emitTexturedImage(command, domainIdentity, uiToFramebufferScaleX, uiToFramebufferScaleY,
							  packetResources, outputPrimitives);
			++result.imageCommandCount;
			break;
		default:
			break;
		}
	}

	emitInputOverridesBefore(commands.length);
	return result;
}

[[nodiscard]] bool finiteRect(const RenderRect& rectangle) noexcept {
	return std::isfinite(rectangle.x) && std::isfinite(rectangle.y) &&
		   std::isfinite(rectangle.width) && std::isfinite(rectangle.height) &&
		   std::isfinite(rectangle.x + rectangle.width) &&
		   std::isfinite(rectangle.y + rectangle.height) && rectangle.width >= 0.0f &&
		   rectangle.height >= 0.0f;
}

[[nodiscard]] bool validKind(PrimitiveKind kind) noexcept {
	return kind == PrimitiveKind::Shape || kind == PrimitiveKind::Glyph ||
		   kind == PrimitiveKind::Image;
}

[[nodiscard]] Status invalidPacket() noexcept {
	return unexpectedError(
		makeError(ErrorCode::RenderCommandInvalid, ErrorSite::RendererConvertCommands));
}
} // namespace

namespace {
#ifndef NDEBUG
thread_local uint64_t validationScanCount = 0u;
#endif

[[nodiscard]] bool validResource(const PacketResource& resource) noexcept {
	if ((resource.texture.index == 0u) != (resource.texture.generation == 0u) ||
		resource.logicalLayerCount == 0u)
		return false;
	switch (resource.role) {
	case PacketResourceRole::ColorTexture:
		return resource.logicalLayerCount == 1u;
	case PacketResourceRole::GlyphDistanceFieldAtlas:
		return static_cast<bool>(resource.texture);
	}
	return false;
}

[[nodiscard]] bool validPrimitive(const RenderPrimitive& primitive,
								  std::span<const PacketResource> resources) noexcept {
	if (!validKind(primitive.kind) || !finiteRect(primitive.bounds) ||
		(primitive.explicitCoverage &&
		 (primitive.kind == PrimitiveKind::Glyph ||
		  (primitive.kind == PrimitiveKind::Image && !finiteRect(primitive.imageMaskBounds)))) ||
		static_cast<uint8_t>(primitive.samplingFilter) >
			static_cast<uint8_t>(SamplingFilter::NearestClamp) ||
		!std::isfinite(primitive.uv.left) || !std::isfinite(primitive.uv.top) ||
		!std::isfinite(primitive.uv.right) || !std::isfinite(primitive.uv.bottom) ||
		!std::isfinite(primitive.distanceRange) || primitive.distanceRange < 0.0f)
		return false;
	for (float radius : primitive.cornerRadii)
		if (!std::isfinite(radius) || radius < 0.0f)
			return false;
	for (float borderWidth : primitive.borderWidths)
		if (!std::isfinite(borderWidth) || borderWidth < 0.0f)
			return false;
	if (primitive.kind == PrimitiveKind::Shape)
		return primitive.resourceIndex == noPacketResource;
	if (primitive.resourceIndex >= resources.size())
		return false;
	const PacketResource& resource = resources[primitive.resourceIndex];
	if (primitive.kind == PrimitiveKind::Image)
		return resource.role == PacketResourceRole::ColorTexture &&
			   resource.logicalLayerCount == 1u;
	return resource.role == PacketResourceRole::GlyphDistanceFieldAtlas && resource.texture &&
		   primitive.atlasLayer < resource.logicalLayerCount && primitive.distanceRange > 0.0f;
}

[[nodiscard]] bool validTarget(const PacketTarget& target) noexcept {
	return target.domainIdentity != 0u && target.window != InvalidWindowId &&
		   target.frameEpoch != 0u && target.extent.width != 0u && target.extent.height != 0u;
}

[[nodiscard]] FlowUiError packetError(ErrorCode code = ErrorCode::RenderCommandInvalid) noexcept {
	return makeError(code, ErrorSite::RendererConvertCommands);
}
[[nodiscard]] uint64_t hashTextureHandle(TextureHandle texture) noexcept {
	uint64_t mixed = (uint64_t{texture.generation} << 32u) | texture.index;
	mixed ^= mixed >> 30u;
	mixed *= UINT64_C(0xbf58476d1ce4e5b9);
	mixed ^= mixed >> 27u;
	mixed *= UINT64_C(0x94d049bb133111eb);
	return mixed ^ (mixed >> 31u);
}

[[nodiscard]] Result<size_t> findCanonicalSlot(const PacketResource& requested,
											   std::span<const PacketResource> preceding,
											   std::span<const uint32_t> canonicalIndices,
											   PacketResourceStats* stats = nullptr) noexcept {
	if (canonicalIndices.empty())
		return unexpectedError(packetError(ErrorCode::RendererCapacityExceeded));
	size_t bucket = hashTextureHandle(requested.texture) % canonicalIndices.size();
	for (size_t probeCount = 1u; probeCount <= canonicalIndices.size(); ++probeCount) {
		if (stats) {
			++stats->probes;
			stats->maxProbeLength = std::max(stats->maxProbeLength, uint64_t{probeCount});
		}
		const uint32_t firstIndex = canonicalIndices[bucket];
		if (firstIndex == noPacketResource)
			return bucket;
		if (firstIndex >= preceding.size())
			return unexpectedError(packetError());
		const PacketResource& first = preceding[firstIndex];
		if (first.texture == requested.texture) {
			if (first.role != requested.role ||
				first.logicalLayerCount != requested.logicalLayerCount)
				return unexpectedError(packetError());
			return bucket;
		}
		bucket = bucket + 1u == canonicalIndices.size() ? 0u : bucket + 1u;
	}
	return unexpectedError(packetError(ErrorCode::RendererCapacityExceeded));
}
} // namespace

#ifndef NDEBUG
uint64_t renderPacketValidationScanCount() noexcept {
	return validationScanCount;
}
#endif

Status validatePacketTarget(const RenderPacket& packet, const PacketTarget& expected) noexcept {
	if (!validTarget(expected) || packet.revision != renderPacketRevision ||
		packet.domainIdentity != expected.domainIdentity || packet.window != expected.window ||
		packet.frameEpoch != expected.frameEpoch ||
		packet.publicationRevision != expected.publicationRevision ||
		packet.targetExtent != expected.extent)
		return unexpectedError(packetError(ErrorCode::RendererGenerationStale));
	return {};
}

Status validateRenderPacket(const RenderPacket& packet,
							std::span<uint32_t> canonicalIndices) noexcept {
#ifndef NDEBUG
	++validationScanCount;
#endif
	if (packet.revision != renderPacketRevision ||
		!validTarget({packet.domainIdentity, packet.window, packet.frameEpoch,
					  packet.publicationRevision, packet.targetExtent}) ||
		packet.primitives.size() > std::numeric_limits<uint32_t>::max() ||
		packet.clipIntervals.size() > std::numeric_limits<uint32_t>::max() ||
		packet.resources.size() > std::numeric_limits<uint32_t>::max())
		return invalidPacket();
	const auto buckets = packetResourceBucketCount(packet.resources.size());
	if (!buckets || canonicalIndices.size() < *buckets)
		return unexpectedError(packetError(ErrorCode::RendererCapacityExceeded));
	canonicalIndices = canonicalIndices.first(*buckets);
	std::fill(canonicalIndices.begin(), canonicalIndices.end(), noPacketResource);
	for (size_t resourceIndex = 0u; resourceIndex < packet.resources.size(); ++resourceIndex) {
		const PacketResource& resource = packet.resources[resourceIndex];
		if (!validResource(resource))
			return invalidPacket();
		const auto found = findCanonicalSlot(resource, packet.resources.first(resourceIndex),
											 canonicalIndices);
		if (!found)
			return unexpectedError(found.error());
		if (canonicalIndices[*found] == noPacketResource)
			canonicalIndices[*found] = static_cast<uint32_t>(resourceIndex);
	}
	size_t nextPrimitive = 0u;
	for (const ClipInterval& interval : packet.clipIntervals) {
		if (!finiteRect(interval.clip) || interval.primitiveCount == 0u ||
			interval.firstPrimitive != nextPrimitive || nextPrimitive > packet.primitives.size() ||
			interval.primitiveCount > packet.primitives.size() - nextPrimitive)
			return invalidPacket();
		for (const RenderPrimitive& primitive :
			 packet.primitives.subspan(nextPrimitive, interval.primitiveCount))
			if (!validPrimitive(primitive, packet.resources))
				return invalidPacket();
		nextPrimitive += interval.primitiveCount;
	}
	return nextPrimitive == packet.primitives.size() ? Status{} : invalidPacket();
}

Result<FinalizedRenderPacket> admitRenderPacket(RenderPacket packet,
												std::span<uint32_t> canonicalIndices) noexcept {
	const auto valid = validateRenderPacket(packet, canonicalIndices);
	if (!valid)
		return unexpectedError(valid.error());
	return FinalizedRenderPacket(packet);
}

Result<size_t> packetResourceBucketCount(size_t capacity) noexcept {
	if (capacity > std::numeric_limits<uint32_t>::max() ||
		capacity > std::numeric_limits<size_t>::max() / (2u * sizeof(uint32_t)))
		return unexpectedError(packetError(ErrorCode::RendererCapacityExceeded));
	return capacity * 2u;
}

CheckedPacketResources::CheckedPacketResources(PacketTarget target,
											   std::span<PacketResource> resources,
											   std::span<uint32_t> canonicalIndices) noexcept
	: resources_(resources), target_(target) {
	const auto buckets = packetResourceBucketCount(resources.size());
	if (!validTarget(target))
		error_ = packetError();
	else if (!buckets || resources.size() > std::numeric_limits<size_t>::max() / sizeof(PacketResource))
		error_ = packetError(ErrorCode::RendererCapacityExceeded);
	if (!error_ && (!buckets || canonicalIndices.size() < *buckets))
		error_ = packetError(ErrorCode::RendererCapacityExceeded);
	if (!error_) {
		canonicalIndices_ = canonicalIndices.first(*buckets);
		stats_.bucketCount = *buckets;
		std::fill(canonicalIndices_.begin(), canonicalIndices_.end(), noPacketResource);
	}
}

Status CheckedPacketResources::status() const noexcept {
	if (error_)
		return unexpectedError(error_);
	return {};
}

Status CheckedPacketResources::seal() noexcept {
	if (error_)
		return unexpectedError(error_);
	sealed_ = true;
	return {};
}

Result<uint32_t> CheckedPacketResources::declare(PacketResource resource, bool reuse) noexcept {
	++stats_.requests;
	if (!error_ && (sealed_ || !validResource(resource)))
		error_ = packetError();
	if (error_)
		return unexpectedError(error_);
	const auto found = findCanonicalSlot(resource, resources(), canonicalIndices_, &stats_);
	if (!found) {
		error_ = found.error();
		return unexpectedError(error_);
	}
	const size_t bucket = *found;
	const uint32_t firstIndex = canonicalIndices_[bucket];
	if (firstIndex != noPacketResource) {
		++stats_.reuseHits;
		if (reuse)
			return firstIndex;
	}
	if (resourceCount_ >= resources_.size()) {
		error_ = packetError(ErrorCode::RendererCapacityExceeded);
		return unexpectedError(error_);
	}
	const auto resourceIndex = static_cast<uint32_t>(resourceCount_);
	resources_[resourceCount_++] = resource;
	if (firstIndex == noPacketResource) {
		++stats_.inserts;
		canonicalIndices_[bucket] = resourceIndex;
	}
	return resourceIndex;
}

Result<uint32_t> CheckedPacketResources::appendResource(PacketResource resource) noexcept {
	return declare(resource, false);
}

Result<uint32_t> CheckedPacketResources::internResource(PacketResource resource) noexcept {
	return declare(resource, true);
}

CheckedPacketBuilder::CheckedPacketBuilder(PacketTarget target,
										   std::span<RenderPrimitive> primitives,
										   std::span<ClipInterval> clipIntervals,
										   std::span<PacketResource> resources,
										   std::span<uint32_t> canonicalIndices) noexcept
	: ownedResources_(std::in_place, target, resources, canonicalIndices), primitives_(primitives),
	  clipIntervals_(clipIntervals), resources_(&*ownedResources_) {
	validateCapacity();
}

CheckedPacketBuilder::CheckedPacketBuilder(CheckedPacketResources& resources,
										   std::span<RenderPrimitive> primitives,
										   std::span<ClipInterval> clipIntervals) noexcept
	: primitives_(primitives), clipIntervals_(clipIntervals), resources_(&resources) {
	validateCapacity();
}

void CheckedPacketBuilder::validateCapacity() noexcept {
	if (const auto valid = resources_->status(); !valid)
		error_ = valid.error();
	else if (primitives_.size() > std::numeric_limits<uint32_t>::max() ||
			 clipIntervals_.size() > std::numeric_limits<uint32_t>::max() ||
			 primitives_.size() > std::numeric_limits<size_t>::max() / sizeof(RenderPrimitive) ||
			 clipIntervals_.size() > std::numeric_limits<size_t>::max() / sizeof(ClipInterval))
		error_ = packetError(ErrorCode::RendererCapacityExceeded);
}

Result<uint32_t> CheckedPacketBuilder::appendResource(PacketResource resource) noexcept {
	if (!error_ && finished_)
		error_ = packetError();
	if (error_)
		return unexpectedError(error_);
	return resources_->appendResource(resource);
}

Result<uint32_t> CheckedPacketBuilder::internResource(PacketResource resource) noexcept {
	if (!error_ && finished_)
		error_ = packetError();
	if (error_)
		return unexpectedError(error_);
	return resources_->internResource(resource);
}

Status CheckedPacketBuilder::append(RenderPrimitive primitive, RenderRect clip) noexcept {
	if (const auto valid = resources_->status(); !error_ && !valid)
		error_ = valid.error();
	if (!error_ && (finished_ || resources_->sealed() || !finiteRect(clip) ||
					!validPrimitive(primitive, resources_->resources())))
		error_ = packetError();
	if (error_)
		return unexpectedError(error_);
	const bool needsInterval = clipIntervalCount_ == 0u ||
							   !rectanglesEqual(clipIntervals_[clipIntervalCount_ - 1u].clip, clip);
	if (primitiveCount_ >= primitives_.size() ||
		(needsInterval && clipIntervalCount_ >= clipIntervals_.size())) {
		error_ = packetError(ErrorCode::RendererCapacityExceeded);
		return unexpectedError(error_);
	}
	if (needsInterval)
		clipIntervals_[clipIntervalCount_++] = {clip, static_cast<uint32_t>(primitiveCount_), 0u};
	primitives_[primitiveCount_++] = primitive;
	++clipIntervals_[clipIntervalCount_ - 1u].primitiveCount;
	return {};
}

Result<FinalizedRenderPacket> CheckedPacketBuilder::finish() noexcept {
	if (error_)
		return unexpectedError(error_);
	if (ownedResources_) {
		if (const auto sealed = resources_->seal(); !sealed)
			return unexpectedError(sealed.error());
	}
	if (const auto valid = resources_->status(); !valid)
		return unexpectedError(valid.error());
	if (!resources_->sealed()) {
		error_ = packetError();
		return unexpectedError(error_);
	}
	finished_ = true;
	const auto& target = resources_->target();
	return FinalizedRenderPacket(RenderPacket{
		.primitives = primitives_.first(primitiveCount_),
		.clipIntervals = clipIntervals_.first(clipIntervalCount_),
		.resources = resources_->resources(),
		.domainIdentity = target.domainIdentity,
		.window = target.window,
		.frameEpoch = target.frameEpoch,
		.publicationRevision = target.publicationRevision,
		.targetExtent = target.extent,
	});
}

Result<UiPacketCapacity> measureUiPacketCapacity(const Clay_RenderCommandArray& commands,
												 const InputFieldFrameOverrides& overrides) noexcept
	try {
	return computeCapacity(commands, overrides);
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::RendererConvertCommands));
}

Result<UiPacketEmission>
emitUiPacket(const Clay_RenderCommandArray& commands, const InputFieldFrameOverrides& overrides,
			 const manager_storage::FontFrameView* fontView,
			 text::TextLayoutService& textLayoutService, float pointsToPixelsScale,
			 float uiToFramebufferScaleX, float uiToFramebufferScaleY,
			 std::span<RenderRect> scissorStack, CheckedPacketBuilder& builder) noexcept try {
	const auto& target = builder.target();
	if (target.domainIdentity == 0u || target.window == InvalidWindowId ||
		(fontView && fontView->publicationRevision != target.publicationRevision))
		return unexpectedError(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::RendererConvertCommands));
	if (commands.capacity < 0 || commands.length < 0 || commands.length > commands.capacity ||
		(commands.length > 0 && commands.internalArray == nullptr))
		return unexpectedError(
			makeError(ErrorCode::RenderCommandInvalid, ErrorSite::RendererConvertCommands));
	if (!std::isfinite(pointsToPixelsScale) || pointsToPixelsScale <= 0.0f ||
		!std::isfinite(uiToFramebufferScaleX) || uiToFramebufferScaleX <= 0.0f ||
		!std::isfinite(uiToFramebufferScaleY) || uiToFramebufferScaleY <= 0.0f ||
		target.extent.width == 0u || target.extent.height == 0u || target.frameEpoch == 0u)
		return unexpectedError(
			makeError(ErrorCode::RenderCommandInvalid, ErrorSite::RendererConvertCommands));
	if (scissorStack.empty())
		return unexpectedError(
			makeError(ErrorCode::RendererCapacityExceeded, ErrorSite::RendererConvertCommands));
	ResourceWriter resources{builder};
	const auto built =
		buildPacket(commands, overrides, target.extent, target.domainIdentity, fontView,
					textLayoutService, pointsToPixelsScale, uiToFramebufferScaleX,
					uiToFramebufferScaleY, resources, builder, scissorStack);
	return UiPacketEmission{built.textGlyphCount, built.imageCommandCount};
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::RendererConvertCommands));
}

Result<CompiledUiPacket>
compileUiPacket(const Clay_RenderCommandArray& commands, const InputFieldFrameOverrides& overrides,
				const manager_storage::FontFrameView* fontView,
				text::TextLayoutService& textLayoutService, PixelExtent extent,
				float pointsToPixelsScale, float uiToFramebufferScaleX, float uiToFramebufferScaleY,
				UiPacketStorage storage, uint64_t frameEpoch, uint64_t publicationRevision,
				uint64_t domainIdentity, WindowId window) noexcept {
	CheckedPacketBuilder builder({domainIdentity, window, frameEpoch, publicationRevision, extent},
								 storage.primitives, storage.clipIntervals, storage.resources,
								 storage.canonicalIndices);
	const auto emitted =
		emitUiPacket(commands, overrides, fontView, textLayoutService, pointsToPixelsScale,
					 uiToFramebufferScaleX, uiToFramebufferScaleY, storage.scissorStack, builder);
	if (!emitted)
		return unexpectedError(emitted.error());
	const auto finalized = builder.finish();
	if (!finalized)
		return unexpectedError(finalized.error());
	return CompiledUiPacket{*finalized, emitted->textGlyphCount, emitted->imageCommandCount};
}

} // namespace FlowUi::detail::render
