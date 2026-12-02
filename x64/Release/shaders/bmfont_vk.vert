#version 450

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec4 inColor;

layout(set = 0, binding = 0) uniform UBO
{
    mat4 uProj;
} ubo;

// Push constants: (pivotX, pivotY, cosA, sinA)
layout(push_constant) uniform Push
{
    vec4 uRot;
} pushc;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vColor;

void main()
{
    vUV = inUV;
    vColor = inColor;

    vec2 pivot = pushc.uRot.xy;
    float cosA = pushc.uRot.z;
    float sinA = pushc.uRot.w;

    vec2 p = inPos.xy - pivot;
    vec2 r;
    r.x = p.x * cosA - p.y * sinA;
    r.y = p.x * sinA + p.y * cosA;
    r += pivot;

    gl_Position = ubo.uProj * vec4(r.x, r.y, inPos.z, 1.0);
}