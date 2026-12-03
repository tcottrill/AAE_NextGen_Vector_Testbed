#version 450
// Full-viewport quad, the GL passes' 6-vertex quad: (-1,-1) has UV (0,0).
// Offscreen passes use the GL viewports unchanged, so image row 0 holds what
// GL's row 0 holds and the UVs mean the same thing in both renderers.
layout(location = 0) out vec2 vUV;
const vec2 kPos[6] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(1,1), vec2(-1,-1), vec2(1,1), vec2(-1,1));
void main() {
    vec2 p = kPos[gl_VertexIndex];
    vUV = p * 0.5 + 0.5;
    gl_Position = vec4(p, 0.0, 1.0);
}
