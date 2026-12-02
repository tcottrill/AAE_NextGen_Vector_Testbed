#version 450

layout(location = 0) in float vOffset;
layout(location = 1) in vec4  vColor;

layout(location = 0) out vec4 fragColor;

layout(push_constant) uniform PC
{
    mat4 uProj;
    vec4 uParams; // x=lineWidth, y=edgeSmooth, z=edgeSoftness, w=unused
} pc;

void main()
{
    float uLineWidth  = pc.uParams.x;
    float uEdgeSmooth = pc.uParams.y;

    float edgeStart = uLineWidth * 0.5;
    float edgeEnd   = edgeStart - uEdgeSmooth;

    float dist = abs(vOffset * 0.5 * uLineWidth);
    float alpha = smoothstep(edgeStart, edgeEnd, dist);

    fragColor = vec4(vColor.rgb, vColor.a * alpha);
}

