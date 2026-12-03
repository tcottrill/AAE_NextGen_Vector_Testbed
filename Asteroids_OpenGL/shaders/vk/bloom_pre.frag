#version 450
// crt_post.cpp BLOOM_PRE_FS_SRC.
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 fragColor;
layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(set = 0, binding = 1) uniform sampler2D uPhos;
layout(set = 0, binding = 2) uniform sampler2D uPhosSlow;
layout(push_constant) uniform PC { float uPersist; float uTail; } pc;
void main(){
    vec3 e = textureLod(uSrc, vUV, 0.0).rgb;
    if (pc.uPersist > 0.0) {
        vec3 g = mix(textureLod(uPhos, vUV, 0.0).rgb, textureLod(uPhosSlow, vUV, 0.0).rgb, pc.uTail);
        e = max(e, mix(e, g, pc.uPersist));
    }
    fragColor = vec4(e, 1.0);
}
