#version 450
#extension GL_GOOGLE_include_directive : require
#include "beam_common.glsl"
// vector_draw.cpp vsJoin.
layout(location=0) in vec2  inCenter;
layout(location=1) in float inHalf;
layout(location=2) in vec4  inColor;
layout(location=0) out vec2  vLocal;
layout(location=1) out float vRad;
layout(location=2) out vec4  vColor;
const vec2 kQuad[4] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(-1,1), vec2(1,1));
void main() {
    // Thin-line correction, as the lines: at least 1 px across, dimmed by
    // the same ratio (on the narrower axis of an anisotropic projection).
    float pxPerUnit = min(pc.uPxPerUnit.x, pc.uPxPerUnit.y);
    float r = inHalf;
    float dim = 1.0;
    if (pxPerUnit > 0.0 && 2.0 * inHalf * pxPerUnit < 1.0) {
        dim = 2.0 * inHalf * pxPerUnit;
        r   = 0.5 / pxPerUnit;
    }
    vec2 q = kQuad[gl_VertexIndex];
    vec2 ext = q * (r + pc.uAA);
    gl_Position = pc.uProj * vec4(inCenter + ext, 0.0, 1.0);
    vLocal = ext; vRad = r; vColor = vec4(inColor.rgb, inColor.a * dim);
}
