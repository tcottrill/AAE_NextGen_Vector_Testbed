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
    float uMask;       // slot mask strength 0..1 (0 = off)
    float uMaskPitch;  // one RGB triad, output px
    float uMaskOrgX;   // picture corner, output px (gl_FragCoord space)
    float uMaskOrgY;
    float uMaskMax;    // linear-light ceiling (1 = SDR white)
} pc;

// Slot-mask phosphor coverage of this output pixel, one value per colour
// (0 = behind the mask, 1 = fully lit phosphor). p is in output pixels from the
// picture's corner, pitch is one RGB triad in output pixels. Measured from
// close-ups of a Wells-Gardner 6100: three vertical stripes per triad with
// black guard bands between them, each stripe cut into rounded lozenges about
// as tall as the triad is wide with a hairline gap, and every other triad
// shifted down by half a lozenge. 3 x 3 samples per pixel keep the hairline
// gaps and the 1 px stripes of a 3 px triad from aliasing.
vec3 slotMask(vec2 p, float pitch){
    vec2  hs = vec2(0.13, 0.44) * pitch;   // lit half-size: 78% of a stripe, 88% of the period
    float r  = hs.x * 0.8;                 // corner radius: nearly round ends
    vec3  m  = vec3(0.0);
    for (int i = -1; i <= 1; ++i) {
        for (int j = -1; j <= 1; ++j) {
            vec2  q   = p + vec2(float(i), float(j)) / 3.0;
            float u   = q.x / pitch;
            float tri = floor(u);
            float s   = fract(u) * 3.0;
            float sub = floor(s);
            vec2  l   = vec2((fract(s) - 0.5) * pitch / 3.0,
                             (fract(q.y / pitch + 0.5 * mod(tri, 2.0)) - 0.5) * pitch);
            vec2  d2  = abs(l) - hs + r;
            float d   = length(max(d2, 0.0)) + min(max(d2.x, d2.y), 0.0) - r;
            float c   = clamp(0.5 - d * 3.0, 0.0, 1.0);
            m += c * vec3(equal(vec3(sub), vec3(0.0, 1.0, 2.0)));
        }
    }
    return m / 9.0;
}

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

    // 1c) Slot mask (colour tubes), in linear light. The mask passes about 22%
    //     of each colour, so the beam is driven harder by the same factor to
    //     keep the average brightness; what exceeds the ceiling burns the
    //     lozenge towards white, as an overdriven phosphor does. Halation and
    //     bloom are added after this: that light spreads in the faceplate
    //     glass, in front of the mask, and shows no stripes.
    if (pc.uMask > 0.0) {
        vec3  m    = slotMask(gl_FragCoord.xy - vec2(pc.uMaskOrgX, pc.uMaskOrgY), pc.uMaskPitch);
        vec3  lin  = pow(col, vec3(2.2));
        // Strength is perceptual: the dark stripes fall to (1 - strength) on screen.
        float flr  = pow(1.0 - pc.uMask, 2.2);
        float gain = 1.0 / mix(0.22, 1.0, flr);
        vec3  lit  = lin * mix(vec3(flr), vec3(1.0), m) * gain;
        vec3  over = max(lit - pc.uMaskMax, 0.0);
        lit = min(lit + dot(over, vec3(1.0 / 3.0)) * 0.2, vec3(pc.uMaskMax));
        col = pow(lit, vec3(1.0 / 2.2));
    }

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
