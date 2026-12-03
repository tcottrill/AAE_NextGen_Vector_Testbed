#version 450
#extension GL_GOOGLE_include_directive : require
#include "beam_common.glsl"
// vector_draw.cpp fsShotTex (AAE texColorFrag with the radial edge fade).
layout(location=0) in vec2 vUV;
layout(location=1) in vec4 vColor;
layout(location=0) out vec4 frag;
layout(set = 0, binding = 0) uniform sampler2D uTex;
void main() {
    vec4 c = texture(uTex, vUV) * vColor;
    float d = length(vUV - vec2(0.5)) * 2.0;
    float fade = 1.0 - smoothstep(pc.uFadeInner, pc.uFadeOuter, d);
    frag = vec4(c.rgb * fade, c.a);
}
