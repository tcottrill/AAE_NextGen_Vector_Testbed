#version 450
#extension GL_GOOGLE_include_directive : require
#include "beam_common.glsl"
// vector_draw.cpp fsJoin.
layout(location=0) in vec2  vLocal;
layout(location=1) in float vRad;
layout(location=2) in vec4  vColor;
layout(location=0) out vec4 frag;
void main() {
    float cov = clamp((vRad - length(vLocal))/pc.uAA + 0.5, 0.0, 1.0);
    if (cov <= 0.0) discard;
    // vColor.a is 1 except where the thin-line correction dims the join.
    if (pc.uPremult > 0.5)
        frag = vec4(vColor.rgb * cov * vColor.a, cov * vColor.a);
    else
        frag = vec4(vColor.rgb, vColor.a * cov);
}
