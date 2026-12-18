#include "FlowUi/Private/Providers/renderer/webgl/WebGlCanvas.hpp"

#include "FlowUi/Private/Contracts/renderer/RendererStorageTypes.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Providers/renderer/webgl/WebGlGraphicsTypes.hpp"

#include <GLES3/gl3.h>
#include <cstdio>
#include <emscripten/html5_webgl.h>

namespace FlowUi::detail::webgl {
namespace {

// One strip per primitive. Clip the strip itself, preserving the original local coordinates.
constexpr char packetVertex[] = R"glsl(#version 300 es
precision highp float;
layout(location=0) in vec4 bounds;
layout(location=1) in vec4 clip;
layout(location=2) in vec4 uv;
layout(location=3) in vec4 radii;
layout(location=4) in vec4 borderOrMask;
layout(location=5) in vec4 material;
layout(location=6) in vec4 color;

uniform vec3 extent;
uniform float coverageScale;
out vec2 local;
flat out vec2 halfExtent;
flat out vec4 cornerRadii;
flat out vec4 edges;
flat out vec4 coordinates;
flat out vec4 paint;
flat out vec4 tint;

void main() {
    vec2 corner = vec2(gl_VertexID & 1, gl_VertexID >> 1);
    float pad = material.x != 1.0 && coverageScale > 0.0 ? max(1.0, coverageScale) : 0.0;
    vec2 position = bounds.xy + corner * bounds.zw + (2.0 * corner - 1.0) * pad;
    position = clamp(position, floor(clip.xy), ceil(clip.xy + clip.zw));
    vec2 normalized = 2.0 * position / extent.xy - 1.0;
    gl_Position = vec4(normalized.x, normalized.y * extent.z, 0.0, 1.0);
    halfExtent = bounds.zw * 0.5;
    local = position - bounds.xy - halfExtent;
    cornerRadii = radii;
    edges = borderOrMask;
    if (material.x == 2.0) {
        edges.zw *= 0.5;
        edges.xy += edges.zw - bounds.xy - halfExtent;
    }
    coordinates = uv;
    paint = material;
    vec3 srgb = color.rgb;
    vec3 linear = mix(pow((srgb + 0.055) / 1.055, vec3(2.4)), srgb / 12.92,
                      lessThanEqual(srgb, vec3(0.04045)));
    tint = vec4(linear * color.a, color.a);
}
)glsl";

constexpr char packetFragment[] = R"glsl(#version 300 es
precision highp float;
precision highp int;
uniform highp sampler2DArray atlas;
uniform float coverageScale;
in vec2 local;
flat in vec2 halfExtent;
flat in vec4 cornerRadii;
flat in vec4 edges;
flat in vec4 coordinates;
flat in vec4 paint;
flat in vec4 tint;
out vec4 fragment;

float boxDistance(vec2 offset) {
    return length(max(offset, vec2(0.0))) + min(max(offset.x, offset.y), 0.0);
}

float roundedDistance(vec2 point, vec2 size, vec4 radii, bool explicitCoverage) {
    if (!explicitCoverage) {
        float radius = point.x < 0.0 ? (point.y < 0.0 ? radii.x : radii.w)
                                     : (point.y < 0.0 ? radii.y : radii.z);
        radius = clamp(radius, 0.0, min(size.x, size.y));
        return boxDistance(abs(point) - size + radius) - radius;
    }
    vec2 adjacent = max(vec2(radii.x + radii.y, radii.x + radii.w),
                        vec2(radii.w + radii.z, radii.y + radii.z));
    vec2 limit = (2.0 * size) / max(adjacent, vec2(1e-8));
    radii *= min(1.0, min(limit.x, limit.y));
    float result = boxDistance(abs(point) - size);
    for (int corner = 0; corner < 4; ++corner) {
        vec2 signXY = vec2(corner == 1 || corner == 2 ? 1.0 : -1.0, corner >= 2 ? 1.0 : -1.0);
        vec2 offset = point * signXY - size + radii[corner];
        if (min(offset.x, offset.y) > 0.0 && radii[corner] > 0.0)
            result = max(result, length(offset) - radii[corner]);
    }
    return result;
}

float coverage(float distanceToEdge) {
    if (coverageScale <= 0.0)
        return step(distanceToEdge, 0.0);
    return clamp(0.5 - distanceToEdge / max(fwidth(distanceToEdge) * coverageScale, 1e-4), 0.0, 1.0);
}

void main() {
    int kind = int(paint.x);
    int flags = int(paint.y);
    bool explicitCoverage = (flags & 2) != 0;
    vec2 fraction = clamp(local / (2.0 * halfExtent) + 0.5, 0.0, 1.0);
    vec2 uv = mix(coordinates.xy, coordinates.zw, fraction);
    if (kind == 1) {
        vec3 msdf = texture(atlas, vec3(uv, paint.z)).rgb;
        float median = max(min(msdf.r, msdf.g), min(max(msdf.r, msdf.g), msdf.b));
        vec2 unitRange = vec2(max(paint.w, 1.0)) / vec2(textureSize(atlas, 0).xy);
        vec2 screenSize = 1.0 / max(fwidth(uv), vec2(1e-6));
        float range = max(0.5 * dot(unitRange, screenSize), 1.0);
        fragment = tint * clamp(range * (median - 0.5) + 0.5, 0.0, 1.0);
        return;
    }
    if (kind == 2) {
        vec4 sampleColor;
        if ((flags & 4) != 0) {
            ivec2 size = textureSize(atlas, 0).xy;
            ivec2 texel = clamp(ivec2(floor(uv * vec2(size))), ivec2(0), size - 1);
            sampleColor = texelFetch(atlas, ivec3(texel, int(paint.z)), 0);
        } else {
            sampleColor = texture(atlas, vec3(uv, paint.z));
        }
        if ((flags & 1) != 0)
            sampleColor *= tint;
        float distanceToMask = explicitCoverage
            ? max(boxDistance(abs(local) - halfExtent),
                  roundedDistance(local - edges.xy, edges.zw, cornerRadii, true))
            : roundedDistance(local, halfExtent, cornerRadii, false);
        fragment = sampleColor * coverage(distanceToMask);
        return;
    }
    float alpha = coverage(roundedDistance(local, halfExtent, cornerRadii, explicitCoverage));
    if ((flags & 1) != 0) {
        vec4 border = min(edges, halfExtent.xyxy * (explicitCoverage ? 2.0 : 1.0));
        vec2 inner = halfExtent - (border.xy + border.zw) * 0.5;
        if (min(inner.x, inner.y) > 0.0) {
            vec2 center = (border.xy - border.zw) * 0.5;
            vec4 inset = max(border.xzzx, border.yyww);
            vec4 radii = max(cornerRadii - inset, vec4(0.0));
            alpha = max(alpha - coverage(roundedDistance(local - center, inner, radii, explicitCoverage)), 0.0);
        }
    }
    fragment = tint * alpha;
}
)glsl";

// Blend in linear space on an sRGB attachment. The default browser framebuffer expects sRGB bytes.
constexpr char presentVertex[] = R"glsl(#version 300 es
void main() {
    vec2 corner = vec2(gl_VertexID & 1, gl_VertexID >> 1);
    gl_Position = vec4(2.0 * corner - 1.0, 0.0, 1.0);
}
)glsl";

constexpr char presentFragment[] = R"glsl(#version 300 es
precision highp float;
uniform highp sampler2D surface;
out vec4 fragment;
void main() {
    vec3 linear = texelFetch(surface, ivec2(gl_FragCoord.xy), 0).rgb;
    vec3 srgb = mix(1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055, 12.92 * linear,
                    lessThanEqual(linear, vec3(0.0031308)));
    fragment = vec4(srgb, 1.0);
}
)glsl";

[[nodiscard]] GLuint compileProgram(const char* vertex, const char* fragment) noexcept {
	const GLuint program = glCreateProgram();
	if (!program)
		return 0;
	std::array<char, 2048> log{};
	for (const GLenum stage : {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER}) {
		const GLuint shader = glCreateShader(stage);
		if (!shader) {
			glDeleteProgram(program);
			return 0;
		}
		const auto* source = stage == GL_VERTEX_SHADER ? vertex : fragment;
		glShaderSource(shader, 1, &source, nullptr);
		glCompileShader(shader);
		GLint compiled = 0;
		glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
		if (!compiled) {
			glGetShaderInfoLog(shader, log.size(), nullptr, log.data());
			std::fprintf(stderr, "FlowUi WebGL shader compilation failed: %s\n", log.data());
			glDeleteShader(shader);
			glDeleteProgram(program);
			return 0;
		}
		glAttachShader(program, shader);
		glDeleteShader(shader);
	}
	glLinkProgram(program);
	GLint linked = 0;
	glGetProgramiv(program, GL_LINK_STATUS, &linked);
	if (!linked) {
		glGetProgramInfoLog(program, log.size(), nullptr, log.data());
		std::fprintf(stderr, "FlowUi WebGL program link failed: %s\n", log.data());
		glDeleteProgram(program);
		return 0;
	}
	return program;
}

void configureTexture(GLenum target, GLint filter) noexcept {
	glTexParameteri(target, GL_TEXTURE_MIN_FILTER, filter);
	glTexParameteri(target, GL_TEXTURE_MAG_FILTER, filter);
	glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

[[nodiscard]] Status checkGraphics(ErrorSite site) noexcept {
	const auto error = glGetError();
	if (error == GL_NO_ERROR)
		return {};
	return unexpectedError(makeError(error == GL_OUT_OF_MEMORY
										 ? ErrorCode::RendererCapacityExceeded
										 : ErrorCode::RendererNativeResourceInvalid,
									 site, 0, 0, error));
}

[[nodiscard]] Status bindImage(const Backing& image) noexcept {
	const auto& description = image.imageDesc;
	if (description.depth != 1 ||
		(description.format != PixelFormat::Rgba8Unorm &&
		 description.format != PixelFormat::Rgba8Srgb) ||
		std::uint64_t{description.width} * description.height * description.layers * 4 >
			image.bytes.size())
		return unexpectedError(makeError(ErrorCode::RendererNativeResourceInvalid,
										 ErrorSite::RendererPublishDescriptors, image.identity));

	const bool fresh = image.texture == 0;
	if (fresh)
		glGenTextures(1, &image.texture);
	glBindTexture(GL_TEXTURE_2D_ARRAY, image.texture);
	if (fresh) {
		configureTexture(GL_TEXTURE_2D_ARRAY, GL_LINEAR);
		const auto format =
			description.format == PixelFormat::Rgba8Srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8;
		glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, format, description.width, description.height,
					   description.layers);
	}
	if (fresh || image.uploadedRevision != image.transferRevision) {
		glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, 0, description.width, description.height,
						description.layers, GL_RGBA, GL_UNSIGNED_BYTE, image.bytes.data());
		if (const auto uploaded = checkGraphics(ErrorSite::RendererPublishDescriptors); !uploaded) {
			glDeleteTextures(1, &image.texture);
			image.texture = 0;
			return uploaded;
		}
		image.uploadedRevision = image.transferRevision;
	}
	return {};
}

} // namespace

WebGlCanvas::~WebGlCanvas() noexcept {
	if (!context_)
		return;
	if (emscripten_webgl_make_context_current(context_) == EMSCRIPTEN_RESULT_SUCCESS) {
		glUseProgram(0);
		if (packetProgram_)
			glDeleteProgram(packetProgram_);
		if (presentProgram_)
			glDeleteProgram(presentProgram_);
		glDeleteFramebuffers(1, &framebuffer_);
		glDeleteTextures(1, &surface_);
		glDeleteTextures(1, &solidTexture_);
		glDeleteVertexArrays(1, &vertexArray_);
		glDeleteBuffers(1, &vertexBuffer_);
		emscripten_webgl_make_context_current(0);
	}
	emscripten_webgl_destroy_context(context_);
}

Status WebGlCanvas::initialize(const char* selector) noexcept try {
	if (context_)
		return unexpectedError(
			makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::RendererInitialize));
	if (!selector || !*selector)
		return unexpectedError(
			makeError(ErrorCode::InvalidWindowConfiguration, ErrorSite::RendererInitialize));
	EmscriptenWebGLContextAttributes attributes;
	emscripten_webgl_init_context_attributes(&attributes);
	attributes.majorVersion = 2;
	attributes.alpha = false;
	attributes.depth = false;
	attributes.stencil = false;
	attributes.antialias = false;
	attributes.preserveDrawingBuffer = true;
	context_ = emscripten_webgl_create_context(selector, &attributes);
	if (!context_ || emscripten_webgl_make_context_current(context_) != EMSCRIPTEN_RESULT_SUCCESS)
		return unexpectedError(
			makeError(ErrorCode::PlatformSurfaceCreationFailed, ErrorSite::RendererInitialize));

	packetProgram_ = compileProgram(packetVertex, packetFragment);
	presentProgram_ = compileProgram(presentVertex, presentFragment);
	if (!packetProgram_ || !presentProgram_)
		return unexpectedError(makeError(ErrorCode::ShaderInvalid, ErrorSite::RendererLoadShader));
	extentUniform_ = glGetUniformLocation(packetProgram_, "extent");
	coverageUniform_ = glGetUniformLocation(packetProgram_, "coverageScale");

	glGenVertexArrays(1, &vertexArray_);
	glBindVertexArray(vertexArray_);
	glGenBuffers(1, &vertexBuffer_);
	glBindBuffer(GL_ARRAY_BUFFER, vertexBuffer_);
	constexpr std::array offsets{offsetof(Instance, bounds),	   offsetof(Instance, clip),
								 offsetof(Instance, uv),		   offsetof(Instance, radii),
								 offsetof(Instance, borderOrMask), offsetof(Instance, material),
								 offsetof(Instance, color)};
	for (GLuint attribute = 0; attribute < offsets.size(); ++attribute) {
		const bool color = offsets[attribute] == offsetof(Instance, color);
		glEnableVertexAttribArray(attribute);
		glVertexAttribPointer(attribute, 4, color ? GL_UNSIGNED_BYTE : GL_FLOAT, color,
							  sizeof(Instance), reinterpret_cast<const void*>(offsets[attribute]));
		glVertexAttribDivisor(attribute, 1);
	}
	instances_.reserve(1024);
	glGenFramebuffers(1, &framebuffer_);
	glGenTextures(1, &surface_);
	glBindTexture(GL_TEXTURE_2D, surface_);
	configureTexture(GL_TEXTURE_2D, GL_NEAREST);
	// A complete array binding is required even for a frame containing only solid primitives.
	glGenTextures(1, &solidTexture_);
	glBindTexture(GL_TEXTURE_2D_ARRAY, solidTexture_);
	configureTexture(GL_TEXTURE_2D_ARRAY, GL_NEAREST);
	glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RGBA8, 1, 1, 1);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	return checkGraphics(ErrorSite::RendererInitialize);
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::RendererInitialize));
}

Status WebGlCanvas::draw(std::span<const render::RenderPacket> layers, PixelExtent extent,
						 std::span<const storage::BindingHotRecord> bindings,
						 float coverageWidthScale, bool analyticCoverage) noexcept {
	const auto rendered =
		renderLayers(layers, extent, bindings, analyticCoverage ? coverageWidthScale : 0.0f,
					 {0, 0, 0, 1}, false);
	if (context_)
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
	if (!rendered)
		return rendered;
	glDisable(GL_BLEND);
	glUseProgram(presentProgram_);
	glBindVertexArray(0);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	return checkGraphics(ErrorSite::RendererDraw);
}

Status WebGlCanvas::drawOffscreen(const render::RenderPacket& packet,
								  std::span<const storage::BindingHotRecord> bindings,
								  const std::array<float, 4>& clearColor,
								  const Backing& destination) noexcept {
	const auto& description = destination.imageDesc;
	const PixelExtent extent{description.width, description.height};
	if (packet.targetExtent != extent || description.format != PixelFormat::Rgba8Srgb ||
		description.layers != 1 || description.depth != 1 ||
		std::uint64_t{extent.width} * extent.height * 4 > destination.bytes.size() ||
		destination.transferRevision == UINT64_MAX)
		return unexpectedError(makeError(ErrorCode::RendererNativeResourceInvalid,
										 ErrorSite::RendererDraw, destination.identity));
	// Flip the projection for WebGL's bottom-up pixel transfer so the first row is the UI top.
	const auto rendered = renderLayers({&packet, 1}, extent, bindings, 1.0f, clearColor, true);
	if (rendered)
		glReadPixels(0, 0, extent.width, extent.height, GL_RGBA, GL_UNSIGNED_BYTE,
					 destination.bytes.data());
	if (context_)
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
	if (!rendered)
		return rendered;
	if (const auto copied = checkGraphics(ErrorSite::RendererDraw); !copied)
		return copied;
	++destination.transferRevision;
	return {};
}

Status WebGlCanvas::renderLayers(std::span<const render::RenderPacket> layers, PixelExtent extent,
								 std::span<const storage::BindingHotRecord> bindings,
								 float coverageScale, const std::array<float, 4>& clearColor,
								 bool topDownReadback) noexcept {
	if (!context_ || emscripten_is_webgl_context_lost(context_))
		return unexpectedError(makeError(ErrorCode::RendererDeviceLost, ErrorSite::RendererDraw));
	if (!extent.drawable())
		return unexpectedError(
			makeError(ErrorCode::RendererTargetOutOfDate, ErrorSite::RendererDraw));

	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
	glBindTexture(GL_TEXTURE_2D, surface_);
	if (surfaceExtent_ != extent) {
		glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, extent.width, extent.height, 0, GL_RGBA,
					 GL_UNSIGNED_BYTE, nullptr);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, surface_, 0);
		if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
			return unexpectedError(makeError(ErrorCode::PlatformSurfaceCreationFailed,
											 ErrorSite::RendererCreateWindowResources));
		surfaceExtent_ = extent;
	}
	glViewport(0, 0, extent.width, extent.height);
	glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
	glClear(GL_COLOR_BUFFER_BIT);
	glEnable(GL_BLEND);
	glUseProgram(packetProgram_);
	glUniform3f(extentUniform_, static_cast<float>(extent.width), static_cast<float>(extent.height),
				topDownReadback ? 1.0f : -1.0f);
	glUniform1f(coverageUniform_, coverageScale);
	glBindVertexArray(vertexArray_);
	glBindBuffer(GL_ARRAY_BUFFER, vertexBuffer_);
	glBindTexture(GL_TEXTURE_2D_ARRAY, solidTexture_);

	instances_.clear();
	const auto flush = [this]() noexcept {
		if (instances_.empty())
			return;
		glBufferData(GL_ARRAY_BUFFER, instances_.size() * sizeof(Instance), instances_.data(),
					 GL_STREAM_DRAW);
		glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(instances_.size()));
		instances_.clear();
	};
	const Backing* activeImage = nullptr;
	for (const auto& layer : layers) {
		for (const auto& interval : layer.clipIntervals) {
			if (interval.clip.width <= 0 || interval.clip.height <= 0)
				continue;
			if (interval.firstPrimitive > layer.primitives.size() ||
				interval.primitiveCount > layer.primitives.size() - interval.firstPrimitive)
				return unexpectedError(
					makeError(ErrorCode::RenderCommandInvalid, ErrorSite::RendererConvertCommands));
			for (const auto& primitive :
				 layer.primitives.subspan(interval.firstPrimitive, interval.primitiveCount)) {
				if (primitive.bounds.width <= 0 || primitive.bounds.height <= 0)
					continue;
				const bool image = primitive.kind == render::PrimitiveKind::Image;
				unsigned flags = (image ? primitive.tintEnabled : primitive.border) ? 1u : 0u;
				if (primitive.explicitCoverage)
					flags |= 2u;
				std::uint32_t arrayLayer = 0;
				if (primitive.kind != render::PrimitiveKind::Shape) {
					if (primitive.resourceIndex >= layer.resources.size())
						return unexpectedError(makeError(ErrorCode::RenderCommandInvalid,
														 ErrorSite::RendererConvertCommands));
					const auto texture = layer.resources[primitive.resourceIndex].texture;
					if (!texture || texture.index >= bindings.size() ||
						bindings[texture.index].textureGeneration != texture.generation)
						return unexpectedError(makeError(ErrorCode::RendererGenerationStale,
														 ErrorSite::RendererPublishDescriptors,
														 texture.index));
					const auto& binding = bindings[texture.index];
					const auto* view = binding.nativeImageView.resource;
					if (!view || !view->parent || view->imageViewDesc.baseMipLevel != 0 ||
						primitive.atlasLayer >= view->imageViewDesc.arrayLayerCount)
						return unexpectedError(makeError(ErrorCode::RendererNativeResourceInvalid,
														 ErrorSite::RendererPublishDescriptors,
														 texture.index));
					arrayLayer = view->imageViewDesc.baseArrayLayer + primitive.atlasLayer;
					const auto* sampler = binding.nativeSampler.resource;
					if (primitive.samplingFilter == render::SamplingFilter::NearestClamp ||
						(primitive.samplingFilter == render::SamplingFilter::ProviderDefault &&
						 sampler && sampler->samplerDesc.magFilter == storage::FilterMode::Nearest))
						flags |= 4u;
					if (activeImage != view->parent) {
						if (activeImage)
							flush();
						activeImage = view->parent;
						if (const auto bound = bindImage(*activeImage); !bound)
							return bound;
					}
				}
				const auto& mask = primitive.imageMaskBounds;
				const auto edges = image ? std::array{mask.x, mask.y, mask.width, mask.height}
										 : primitive.borderWidths;
				instances_.emplace_back(
					Instance{primitive.bounds,
							 interval.clip,
							 primitive.uv,
							 primitive.cornerRadii,
							 edges,
							 {static_cast<float>(primitive.kind), static_cast<float>(flags),
							  static_cast<float>(arrayLayer), primitive.distanceRange},
							 primitive.colorRgba8});
				if (instances_.size() == instances_.capacity())
					flush();
			}
		}
	}
	flush();
	return checkGraphics(ErrorSite::RendererDraw);
}

} // namespace FlowUi::detail::webgl
