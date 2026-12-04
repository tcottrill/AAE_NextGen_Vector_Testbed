#version 450
#extension GL_GOOGLE_include_directive : require
#include "beam_common.glsl"
// vector_draw.cpp fsLine.
layout(location=0) in vec2  vLocal;
layout(location=1) in float vLen;
layout(location=2) in float vHalf;
layout(location=3) in vec4  vColor;
layout(location=0) out vec4 frag;
void main() {
    // Pixel footprint along the line's normal and its length (canvas units).
    // Taken before any discard so the derivatives are defined.
    float wy = max(length(vec2(dFdx(vLocal.y), dFdy(vLocal.y))), 1e-4);
    float wx = max(length(vec2(dFdx(vLocal.x), dFdy(vLocal.x))), 1e-4);
    float covPerp, covEnd0, covEnd1;
    if (pc.uAreaCov > 0.5) {
        covPerp = clamp(boxRamp(vHalf + vLocal.y, wy, pc.uAA) + boxRamp(vHalf - vLocal.y, wy, pc.uAA) - 1.0, 0.0, 1.0);
        covEnd0 = boxRamp(vLocal.x, wx, pc.uAA);
        covEnd1 = boxRamp(vLen - vLocal.x, wx, pc.uAA);
    } else {
        covPerp = clamp((vHalf - abs(vLocal.y))/pc.uAA + 0.5, 0.0, 1.0);
        covEnd0 = clamp((vLocal.x)/pc.uAA + 0.5, 0.0, 1.0);
        covEnd1 = clamp((vLen - vLocal.x)/pc.uAA + 0.5, 0.0, 1.0);
    }
    float cov = covPerp * covEnd0 * covEnd1;
    if (cov <= 0.0) discard;
    frag = vec4(vColor.rgb, vColor.a * cov);
}
