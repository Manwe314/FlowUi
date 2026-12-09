#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_GOOGLE_include_directive : require
#include "flowui_ui_coverage.glsl"

layout(push_constant) uniform UiPushConstants {
	float viewportW;
	float viewportH;
	uint instanceBaseIndex;
	float primitive_coverage_width_scale;
} pushData;

layout(location = 0) in vec2 vLocal;
layout(location = 1) in vec2 vHalf;
layout(location = 2) in vec4 vColor;
layout(location = 3) in vec4 vRadius;
layout(location = 4) flat in uint vSolidMode;
layout(location = 5) flat in vec4 vUvBounds;
layout(location = 6) flat in uint vTexIndex;
layout(location = 7) flat in vec4 vDestinationMask;

layout(set = 1, binding = 1) uniform sampler2D uiTextureSamplers[256];

layout(location = 0) out vec4 outColor;

vec4 normalizedRadii(vec2 halfExtent, vec4 radii) {
	float rmax = min(halfExtent.x, halfExtent.y);
	vec4 r = clamp(radii, 0.0, rmax);

	vec2 extent = halfExtent * 2.0;
	float kxTop = (r.x + r.y) > 0.0 ? min(1.0, extent.x / (r.x + r.y)) : 1.0;
	float kxBottom = (r.w + r.z) > 0.0 ? min(1.0, extent.x / (r.w + r.z)) : 1.0;
	float kyLeft = (r.x + r.w) > 0.0 ? min(1.0, extent.y / (r.x + r.w)) : 1.0;
	float kyRight = (r.y + r.z) > 0.0 ? min(1.0, extent.y / (r.y + r.z)) : 1.0;

	float k = min(min(kxTop, kxBottom), min(kyLeft, kyRight));
	return r * k;
}

float cornerRadiusForPoint(vec2 localPoint, vec4 radii) {
	if (localPoint.x < 0.0) {
		return (localPoint.y < 0.0) ? radii.x : radii.w;
	}
	return (localPoint.y < 0.0) ? radii.y : radii.z;
}

float roundedRectSdf(vec2 localPoint, vec2 halfExtent, vec4 radii) {
	vec4 normalized = normalizedRadii(halfExtent, radii);
	float cornerRadius = cornerRadiusForPoint(localPoint, normalized);
	vec2 boxHalf = halfExtent - vec2(cornerRadius);
	vec2 q = abs(localPoint) - boxHalf;
	return length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - cornerRadius;
}

float aaCoverage(float signedDistance) {
	float aa = max(fwidth(signedDistance) * pushData.primitive_coverage_width_scale, 1e-4);
	if (pushData.primitive_coverage_width_scale <= 0.0) {
		return signedDistance <= 0.0 ? 1.0 : 0.0;
	}
	return clamp(0.5 - signedDistance / aa, 0.0, 1.0);
}

// Color publications already contain premultiplied linear samples before filtering.
vec4 sampleMaterial(uint index, vec2 coordinates) {
    if ((vSolidMode & 24u) == 0u)
        return texture(uiTextureSamplers[nonuniformEXT(index)], coordinates);
    ivec2 dimensions = textureSize(uiTextureSamplers[nonuniformEXT(index)], 0);
    ivec2 maximum = dimensions - ivec2(1);
    if ((vSolidMode & 8u) != 0u) {
        ivec2 texel = clamp(ivec2(floor(clamp(coordinates, vec2(0), vec2(1)) * vec2(dimensions))), ivec2(0), maximum);
        return texelFetch(uiTextureSamplers[nonuniformEXT(index)], texel, 0);
    }
    vec2 position = clamp(coordinates, vec2(0), vec2(1)) * vec2(dimensions) - vec2(0.5);
    ivec2 first = ivec2(floor(position));
    vec2 fraction = fract(position);
    vec4 topLeft = texelFetch(uiTextureSamplers[nonuniformEXT(index)], clamp(first, ivec2(0), maximum), 0);
    vec4 topRight = texelFetch(uiTextureSamplers[nonuniformEXT(index)], clamp(first + ivec2(1, 0), ivec2(0), maximum), 0);
    vec4 bottomLeft = texelFetch(uiTextureSamplers[nonuniformEXT(index)], clamp(first + ivec2(0, 1), ivec2(0), maximum), 0);
    vec4 bottomRight = texelFetch(uiTextureSamplers[nonuniformEXT(index)], clamp(first + ivec2(1), ivec2(0), maximum), 0);
    return mix(mix(topLeft, topRight, fraction.x), mix(bottomLeft, bottomRight, fraction.x), fraction.y);
}

void main() {
	uint texIndex = min(vTexIndex, 255u);
	vec2 image_position = clamp(vLocal / (2.0 * vHalf) + vec2(0.5), vec2(0.0), vec2(1.0));
	vec2 texture_coordinates = mix(vUvBounds.xy, vUvBounds.zw, image_position);
	vec4 sampled = sampleMaterial(texIndex, texture_coordinates);

	bool tintEnabled = (vSolidMode & 0x1u) != 0u;
	if (tintEnabled) {
		sampled *= vColor;
	}

	float outerDistance = (vSolidMode & 32u) != 0u
		? max(flowUiBoxDistance(vLocal, vHalf),
			  flowUiExplicitRoundedDistance(vLocal - vDestinationMask.xy, vDestinationMask.zw, vRadius))
		: roundedRectSdf(vLocal, vHalf, vRadius);
	float coverage = aaCoverage(outerDistance);
	float alpha = sampled.a * coverage;

	outColor = vec4(sampled.rgb * coverage, alpha);
}
