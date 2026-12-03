#version 450
// crt_post.cpp BLOOM_UP_FS_SRC.
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 fragColor;
layout(set = 0, binding = 0) uniform sampler2D uSrc;   // the lower (smaller) level
layout(set = 0, binding = 1) uniform sampler2D uAdd;   // same-size down level
layout(push_constant) uniform PC { vec2 uHalfPixel; float uAddWeight; float uGain; float uMax; } pc;
void main(){
    vec2 h = pc.uHalfPixel;
    vec3 sum = texture(uSrc, vUV + vec2(-h.x * 2.0, 0.0)).rgb;
    sum += texture(uSrc, vUV + vec2(-h.x,  h.y)).rgb * 2.0;
    sum += texture(uSrc, vUV + vec2(0.0,  h.y * 2.0)).rgb;
    sum += texture(uSrc, vUV + vec2( h.x,  h.y)).rgb * 2.0;
    sum += texture(uSrc, vUV + vec2( h.x * 2.0, 0.0)).rgb;
    sum += texture(uSrc, vUV + vec2( h.x, -h.y)).rgb * 2.0;
    sum += texture(uSrc, vUV + vec2(0.0, -h.y * 2.0)).rgb;
    sum += texture(uSrc, vUV + vec2(-h.x, -h.y)).rgb * 2.0;
    vec3 v = sum * (1.0 / 12.0) + texture(uAdd, vUV).rgb * pc.uAddWeight;
    fragColor = vec4(min(v * pc.uGain, vec3(pc.uMax)), 1.0);
}
