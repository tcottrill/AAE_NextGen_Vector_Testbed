#version 450
// crt_post.cpp BLOOM_DOWN_FS_SRC.
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 fragColor;
layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(push_constant) uniform PC { vec2 uHalfPixel; } pc;
void main(){
    vec3 sum = texture(uSrc, vUV).rgb * 4.0;
    sum += texture(uSrc, vUV + pc.uHalfPixel).rgb;
    sum += texture(uSrc, vUV - pc.uHalfPixel).rgb;
    sum += texture(uSrc, vUV + vec2(pc.uHalfPixel.x, -pc.uHalfPixel.y)).rgb;
    sum += texture(uSrc, vUV - vec2(pc.uHalfPixel.x, -pc.uHalfPixel.y)).rgb;
    fragColor = vec4(sum * (1.0 / 8.0), 1.0);
}
