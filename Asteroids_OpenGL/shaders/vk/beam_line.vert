#version 450
#extension GL_GOOGLE_include_directive : require
#include "beam_common.glsl"
// vector_draw.cpp vsLine.
layout(location=0) in vec2  inP0;
layout(location=1) in vec2  inP1;
layout(location=2) in float inHalf;
layout(location=3) in vec4  inColor;
layout(location=0) out vec2  vLocal;
layout(location=1) out float vLen;
layout(location=2) out float vHalf;
layout(location=3) out vec4  vColor;
const vec2 kQuad[4] = vec2[](vec2(0,-1), vec2(1,-1), vec2(0,1), vec2(1,1));
void main() {
    vec2  d   = inP1 - inP0;
    float len = length(d);
    vec2  dir = (len > 0.0001) ? d/len : vec2(1.0,0.0);
    vec2  nrm = vec2(-dir.y, dir.x);
    vec2  q   = kQuad[gl_VertexIndex];
    float m   = pc.uAA + pc.uPad;
    float along = q.x * (len + 2.0*m) - m;
    float perp  = q.y * (inHalf + m);
    vec2  pos   = inP0 + dir*along + nrm*perp;
    gl_Position = pc.uProj * vec4(pos, 0.0, 1.0);
    vLocal = vec2(along, perp);
    vLen = len; vHalf = inHalf; vColor = inColor;
}
