#version 450
#extension GL_GOOGLE_include_directive : require
#include "beam_common.glsl"
// vector_draw.cpp fsShot.
layout(location=0) in vec2 vUV;
layout(location=1) in vec4 vColor;
layout(location=0) out vec4 frag;
void main() {
    float d = distance(vUV, vec2(0.5));
    float g = clamp(1.0 - d*2.0, 0.0, 1.0);
    float profile = pow(g, pc.uCorePower) + pow(g, pc.uBloomPower) * pc.uBloomIntensity;
    float z = vColor.a;
    frag = vec4(vColor.rgb * pc.uOverdrive * profile, profile * z);
}
