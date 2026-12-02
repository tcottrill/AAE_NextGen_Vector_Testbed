#version 450

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 fragColor;

layout(push_constant) uniform PC
{
    mat4 uProj;
    vec4 uParams; // z=edgeSoftness
} pc;

void main()
{
    float uEdgeSoftness = pc.uParams.z;

    float dist = length(vUV - vec2(0.5));
    float edgeStart = 0.5;
    float edgeEnd   = 0.5 - uEdgeSoftness;
    float alpha = smoothstep(edgeStart, edgeEnd, dist);

    fragColor = vec4(vColor.rgb, vColor.a * alpha);
}
