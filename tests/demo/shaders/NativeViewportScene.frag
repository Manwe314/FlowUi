#version 450

layout(set = 0, binding = 0) uniform sampler2D albedo;
layout(location = 0) in vec2 albedoUv;
layout(location = 1) in vec3 modelPosition;
layout(location = 0) out vec4 outputColor;

layout(push_constant) uniform Draw {
    mat4 clipFromModel;
    vec4 tint;
} draw;

void main() {
    vec3 surface = cross(dFdx(modelPosition), dFdy(modelPosition));
    float light = 0.48 + 0.52 * abs(dot(normalize(surface), normalize(vec3(0.35, 0.7, 0.6))));
    outputColor = vec4(texture(albedo, albedoUv).rgb * draw.tint.rgb * light, 1.0);
}
