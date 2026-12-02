#version 450

layout(location = 0) in vec2  inPos;
layout(location = 1) in float inOffset;
layout(location = 2) in vec4  inColor;

layout(push_constant) uniform PC
{
    mat4 uProj;
    vec4 uParams; // x=lineWidth, y=edgeSmooth, z=edgeSoftness, w=unused
} pc;

layout(location = 0) out float vOffset;
layout(location = 1) out vec4  vColor;

void main()
{
    gl_Position = pc.uProj * vec4(inPos, 0.0, 1.0);
    vOffset = inOffset;
    vColor = inColor;
}

