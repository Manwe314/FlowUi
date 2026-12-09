#version 450

layout(location = 0) in vec3 position;
layout(location = 1) in vec2 texcoord;
layout(location = 0) out vec2 albedoUv;
layout(location = 1) out vec3 modelPosition;

layout(push_constant) uniform Draw {
    mat4 clipFromModel;
    vec4 tint;
} draw;

void main() {
    gl_Position = draw.clipFromModel * vec4(position, 1.0);
    albedoUv = texcoord;
    modelPosition = position;
}
