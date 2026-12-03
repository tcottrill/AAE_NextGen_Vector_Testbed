#version 450
#extension GL_GOOGLE_include_directive : require
#include "beam_common.glsl"
// vector_draw.cpp vsShot (procedural and textured shots).
layout(location=0) in vec2  inCenter;
layout(location=1) in float inSize;
layout(location=2) in vec4  inColor;
layout(location=0) out vec2 vUV;
layout(location=1) out vec4 vColor;
const vec2 kQuad[4] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(-1,1), vec2(1,1));
void main() {
    vec2 q = kQuad[gl_VertexIndex];
    gl_Position = pc.uProj * vec4(inCenter + q*inSize, 0.0, 1.0);
    vUV = q*0.5 + 0.5;
    vColor = inColor;
}
