#version 450
// artwork.cpp kFs / screen_quad_gl4: texture x tint (tint 1 for the plain blit).
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 frag;
layout(set = 0, binding = 0) uniform sampler2D uTex;
layout(push_constant) uniform PC { vec4 uTint; } pc;
void main() { frag = texture(uTex, vUV) * pc.uTint; }
