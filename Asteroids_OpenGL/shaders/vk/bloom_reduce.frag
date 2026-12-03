#version 450
// crt_post.cpp BLOOM_REDUCE_FS_SRC: a frame larger than the 1024 x 768
// reference down to bloom level 0, steps of at most 2:1 (a 2 x 2 box at 2:1).
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 fragColor;
layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(push_constant) uniform PC { vec2 uQuarter; } pc;   // 0.25 / dstSize
void main(){
    vec3 sum = texture(uSrc, vUV + vec2(-pc.uQuarter.x, -pc.uQuarter.y)).rgb;
    sum += texture(uSrc, vUV + vec2( pc.uQuarter.x, -pc.uQuarter.y)).rgb;
    sum += texture(uSrc, vUV + vec2(-pc.uQuarter.x,  pc.uQuarter.y)).rgb;
    sum += texture(uSrc, vUV + vec2( pc.uQuarter.x,  pc.uQuarter.y)).rgb;
    fragColor = vec4(sum * 0.25, 1.0);
}
