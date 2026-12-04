#version 450
#extension GL_GOOGLE_include_directive : require
#include "beam_common.glsl"
// vector_draw.cpp fsJoin.
layout(location=0) in vec2  vLocal;
layout(location=1) in float vRad;
layout(location=2) in vec4  vColor;
layout(location=0) out vec4 frag;
void main() {
    float d  = length(vLocal);
    float wr = max(length(vec2(dFdx(d), dFdy(d))), 1e-4);   // pixel footprint along the radius
    float cov = (pc.uAreaCov > 0.5)
        ? boxRamp(vRad - d, wr, pc.uAA)
        : clamp((vRad - d)/pc.uAA + 0.5, 0.0, 1.0);
    if (cov <= 0.0) discard;
    if (pc.uPremult > 0.5)
        frag = vec4(vColor.rgb * cov, cov);
    else
        frag = vec4(vColor.rgb, vColor.a * cov);
}
