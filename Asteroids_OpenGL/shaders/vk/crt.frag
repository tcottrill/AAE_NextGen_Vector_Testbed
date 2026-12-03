#version 450
// crt_post.cpp CRT_FS_SRC: beam spot, afterglow, overdrive, halation, bloom, lift.
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 fragColor;
layout(set = 0, binding = 0) uniform sampler2D uTex;       // game frame, mipmapped
layout(set = 0, binding = 1) uniform sampler2D uPhos;      // phosphor fast (RGB)
layout(set = 0, binding = 2) uniform sampler2D uBloom;     // bloom pyramid top
layout(set = 0, binding = 3) uniform sampler2D uPhosSlow;  // phosphor slow tail (RGB)
layout(push_constant) uniform PC {
    vec2  uSrcSize;
    float uBlurH;
    float uBlurV;
    float uHalation;
    float uHalRadius;
    float uContrast;
    float uBright;
    float uPersist;
    float uTail;
    float uBloomAmt;
} pc;

void main(){
    vec2 px = 1.0 / pc.uSrcSize;

    // 1) Gaussian beam spot, 7 x 3 taps spaced ~sigma apart (min 0.35 px).
    float sh = max(pc.uBlurH, 0.02);
    float sv = max(pc.uBlurV, 0.02);
    float dx = max(sh, 0.35);
    float dy = max(sv, 0.35);
    vec3  acc  = vec3(0.0);
    vec3  accF = vec3(0.0);
    vec3  accS = vec3(0.0);
    float wsum = 0.0;
    for (int i = -3; i <= 3; ++i) {
        float ox = float(i) * dx;
        float wx = exp(-0.5 * ox * ox / (sh*sh));
        for (int j = -1; j <= 1; ++j) {
            float oy = float(j) * dy;
            float w  = wx * exp(-0.5 * oy * oy / (sv*sv));
            vec2 tc  = vUV + vec2(ox, oy) * px;
            acc  += w * texture(uTex, tc).rgb;
            if (pc.uPersist > 0.0) {
                accF += w * texture(uPhos, tc).rgb;
                accS += w * texture(uPhosSlow, tc).rgb;
            }
            wsum += w;
        }
    }
    vec3 col = acc / wsum;
    if (pc.uPersist > 0.0) {
        vec3 g = mix(accF, accS, pc.uTail) / wsum;
        col = max(col, mix(col, g, pc.uPersist));
    }

    // 1b) Beam overdrive, clamped like a saturating phosphor.
    col = min(col * pc.uContrast, vec3(1.0));

    // 2) Halation from the source's mip pyramid, screen blend.
    if (pc.uHalation > 0.0) {
        float lod = log2(max(pc.uHalRadius, 1.0));
        vec2  o   = px * pc.uHalRadius * 0.5;
        vec3 glow = textureLod(uTex, vUV + vec2(-o.x, -o.y), lod).rgb
                  + textureLod(uTex, vUV + vec2( o.x, -o.y), lod).rgb
                  + textureLod(uTex, vUV + vec2(-o.x,  o.y), lod).rgb
                  + textureLod(uTex, vUV + vec2( o.x,  o.y), lod).rgb;
        glow *= 0.25;
        col = 1.0 - (1.0 - col) * (1.0 - glow * pc.uHalation);
    }

    // 2b) Bloom: wide haze from the dual-filter pyramid (live + afterglow).
    if (pc.uBloomAmt > 0.0)
        col = min(col + texture(uBloom, vUV).rgb * pc.uBloomAmt, vec3(1.0));

    // 3) Black-level lift.
    col += pc.uBright;
    fragColor = vec4(col, 1.0);
}
