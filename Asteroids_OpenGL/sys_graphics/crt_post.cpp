// CRT monitor post pass. Shaders and passes ported from PetGPT 2.7
// (petemu/petsrc/pet_gl.cpp); beam-spot tap spacing from AAE's monoMonitorFrag.
// See crt_post.h for the pipeline.

#include "crt_post.h"
#include "sys_log.h"
#include "iniFile.h"
#include "vector_draw.h"   // beam_cfg (Vector lines knobs)
#include "picture_size.h"  // 1024 x 768 reference units, bloom reduce chain

#include <cmath>
#include <algorithm>
#include <string>

// ---- Shaders -----------------------------------------------------------------

// Full-screen quad, no V flip: every pass reads and writes GL-oriented textures.
static const char* VS_SRC = R"(
#version 330 core
layout(location=0) in vec2 aPos;
layout(location=1) in vec2 aUV;
out vec2 vUV;
void main() {
    vUV = aUV;
    gl_Position = vec4(aPos, 0.0, 1.0);
})";

// Monitor pass. PetGPT's CRT_FS_SRC without the phosphor tint or the raster
// scanline ripple (this is a vector picture); the beam spot
// uses AAE's sigma-scaled tap spacing (fixed 1 px taps cannot sample a
// Gaussian narrower than a pixel: small sigmas turn into a faint 1 px replica).
static const char* CRT_FS_SRC = R"(
#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uTex;
uniform vec2  uSrcSize;    // source frame size in px (1024 x 768)
uniform float uBlurH;      // horizontal spot sigma, source px
uniform float uBlurV;      // vertical spot sigma, source px
uniform float uHalation;   // glow strength 0..1
uniform float uHalRadius;  // glow radius, source px
uniform float uContrast;   // video gain (>=1); overdrive fattens strokes via saturation
uniform float uBright;     // black-level lift 0..0.25
uniform sampler2D uPhos;     // phosphor fast component (RGB), unit 1
uniform sampler2D uPhosSlow; // phosphor slow tail (RGB), unit 3
uniform float uPersist;    // 0 = persistence off; uPhos is then never sampled
uniform float uTail;       // share of the afterglow from the slow component
uniform sampler2D uBloom;  // blurred emitted picture (RGB), unit 2
uniform float uBloomAmt;   // 0 = bloom off; uBloom is then never sampled
uniform float uMask;       // slot mask strength 0..1 (0 = off)
uniform float uMaskPitch;  // one RGB triad, output px
uniform float uMaskOrgX;   // picture corner, output px (gl_FragCoord space)
uniform float uMaskOrgY;
uniform float uMaskMax;    // linear-light ceiling (1 = SDR white)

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
    vec2 px = 1.0 / uSrcSize;

    // 1) Gaussian beam spot, 7 x 3 taps spaced ~sigma apart (min 0.35 px).
    float sh = max(uBlurH, 0.02);
    float sv = max(uBlurV, 0.02);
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
            if (uPersist > 0.0) {
                accF += w * texture(uPhos, tc).rgb;
                accS += w * texture(uPhosSlow, tc).rgb;
            }
            wsum += w;
        }
    }
    vec3 col = acc / wsum;
    if (uPersist > 0.0) {
        // The afterglow keeps the colour that lit it (overlay gel, colour games).
        vec3 g = mix(accF, accS, uTail) / wsum;
        col = max(col, mix(col, g, uPersist));
    }

    // 1b) Beam overdrive, clamped like a saturating phosphor.
    col = min(col * uContrast, vec3(1.0));

    // 1c) Slot mask (colour tubes), in linear light. The mask passes about 22%
    //     of each colour, so the beam is driven harder by the same factor to
    //     keep the average brightness; what exceeds the ceiling burns the
    //     lozenge towards white, as an overdriven phosphor does. Halation and
    //     bloom are added after this: that light spreads in the faceplate
    //     glass, in front of the mask, and shows no stripes.
    if (uMask > 0.0) {
        vec3  m    = slotMask(gl_FragCoord.xy - vec2(uMaskOrgX, uMaskOrgY), uMaskPitch);
        vec3  lin  = pow(col, vec3(2.2));
        // Strength is perceptual: the dark stripes fall to (1 - strength) on screen.
        float flr  = pow(1.0 - uMask, 2.2);
        float gain = 1.0 / mix(0.22, 1.0, flr);
        vec3  lit  = lin * mix(vec3(flr), vec3(1.0), m) * gain;
        vec3  over = max(lit - uMaskMax, 0.0);
        lit = min(lit + dot(over, vec3(1.0 / 3.0)) * 0.2, vec3(uMaskMax));
        col = pow(lit, vec3(1.0 / 2.2));
    }

    // 2) Halation from the source's mip pyramid, screen blend.
    if (uHalation > 0.0) {
        float lod = log2(max(uHalRadius, 1.0));
        vec2  o   = px * uHalRadius * 0.5;
        vec3 glow = textureLod(uTex, vUV + vec2(-o.x, -o.y), lod).rgb
                  + textureLod(uTex, vUV + vec2( o.x, -o.y), lod).rgb
                  + textureLod(uTex, vUV + vec2(-o.x,  o.y), lod).rgb
                  + textureLod(uTex, vUV + vec2( o.x,  o.y), lod).rgb;
        glow *= 0.25;
        col = 1.0 - (1.0 - col) * (1.0 - glow * uHalation);
    }

    // 2b) Bloom: wide haze from the dual-filter pyramid (live + afterglow).
    if (uBloomAmt > 0.0)
        col = min(col + texture(uBloom, vUV).rgb * uBloomAmt, vec3(1.0));

    // 3) Black-level lift.
    col += uBright;
    fragColor = vec4(col, 1.0);
}
)";

// Phosphor update: F,S_new = max(deposit, F,S_old * decay), one texel per source px.
// A carries the texel's white weight from when it was last lit: the beam
// energy (mean of R,G,B, so white at full intensity is 1 and a single gun is
// 0.33) above a threshold. The weight does two things. It sets how much of the
// stroke's light is left as glow (uDim at weight 0, all of it at weight 1), so
// only white and very bright strokes leave a clear trail, as on the real tube
// where a weak glow drops below sight almost at once. And it stretches both
// decay times by 2^(boost * weight); each step of boost doubles them.
static const char* PHOS_FS_SRC = R"(
#version 330 core
layout(location = 0) out vec4 outFast;   // fast component RGB, A = white weight
layout(location = 1) out vec4 outSlow;   // slow tail RGB
uniform sampler2D uSrc;      // unit 0
uniform sampler2D uPrev;     // unit 1, fast
uniform sampler2D uPrevSlow; // unit 2, slow
uniform vec2  uLogDecay;   // -dt / tau: x = fast, y = slow tail
uniform float uBoost;      // doublings of decay time at full white
uniform float uThresh;     // white level where the boost starts
uniform float uCurve;      // shape of the ramp from threshold to full white
uniform float uDim;        // share of its light an ordinary (weight 0) stroke leaves as glow
uniform float uByHue;      // 1 = colour tube: whiteness from the colour, not the level
float max3(vec3 v) { return max(v.r, max(v.g, v.b)); }
void main(){
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 src = texelFetch(uSrc, p, 0);
    vec3 s = src.rgb;
    // Whiteness. On a colour tube it is how many guns are on (white 1, a
    // two-gun colour 0.67, a single gun 0.33), taken from the colour alone so
    // the soft edge of a line and a thin line that never reaches full level
    // count the same as its core. On a black-and-white tube it is the level.
    // Its weight above the threshold sets both how much glow the stroke leaves
    // and how long that glow lasts.
    float mx = max3(s);
    float e  = (s.r + s.g + s.b) / 3.0;
    if (uByHue > 0.5) e = mx > 0.0 ? e / mx : 0.0;
    float wNew = pow(smoothstep(uThresh, 1.0, e), uCurve);
    // Shots are the brightest thing the beam draws: the game frame's alpha
    // marks them (only shots write it), and the whole dot, soft edge
    // included, takes the top of the white curve whatever the threshold.
    wNew = max(wNew, smoothstep(0.0, 0.03, src.a));
    vec3 dep = s * mix(uDim, 1.0, wNew);
    float lit = max3(dep);
    vec4 pf = texelFetch(uPrev, p, 0);
    vec3 ps = texelFetch(uPrevSlow, p, 0).rgb;

    float stretch = exp2(uBoost * pf.a);
    vec3 df = pf.rgb * exp(uLogDecay.x / stretch);
    vec3 ds = ps     * exp(uLogDecay.y / stretch);
    float dfm = max3(df);

    // The texel takes the new weight when this frame's beam is at least as
    // bright as what is left of the old glow; otherwise the old glow keeps its own.
    float w = (lit > 0.0 && lit >= dfm) ? wNew : pf.a;
    if (max(dfm, max3(ds)) < 1e-3 && lit <= 0.0) w = 0.0;
    outFast = vec4(max(dep, df), w);
    outSlow = vec4(max(dep, ds), 1.0);
}
)";

// Bloom prefilter: the brightness the tube is emitting (live + afterglow).
static const char* BLOOM_PRE_FS_SRC = R"(
#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uSrc;    // unit 0
uniform sampler2D uPhos;     // unit 1, fast; only read when uPersist > 0
uniform sampler2D uPhosSlow; // unit 2, slow
uniform float uPersist;
uniform float uTail;
void main(){
    vec3 e = textureLod(uSrc, vUV, 0.0).rgb;
    if (uPersist > 0.0) {
        vec3 g = mix(textureLod(uPhos, vUV, 0.0).rgb, textureLod(uPhosSlow, vUV, 0.0).rgb, uTail);
        e = max(e, mix(e, g, uPersist));
    }
    fragColor = vec4(e, 1.0);
}
)";

static const char* BLOOM_DOWN_FS_SRC = R"(
#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uSrc;
uniform vec2 uHalfPixel;   // 0.5/dstSize * spread
void main(){
    vec3 sum = texture(uSrc, vUV).rgb * 4.0;
    sum += texture(uSrc, vUV + uHalfPixel).rgb;
    sum += texture(uSrc, vUV - uHalfPixel).rgb;
    sum += texture(uSrc, vUV + vec2(uHalfPixel.x, -uHalfPixel.y)).rgb;
    sum += texture(uSrc, vUV - vec2(uHalfPixel.x, -uHalfPixel.y)).rgb;
    fragColor = vec4(sum * (1.0 / 8.0), 1.0);
}
)";

// Bloom reduce: a frame larger than the 1024 x 768 reference is brought down to
// bloom level 0 by steps of at most 2:1, four bilinear taps a quarter of a
// destination texel out (exactly a 2 x 2 box at 2:1).
static const char* BLOOM_REDUCE_FS_SRC = R"(
#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uSrc;
uniform vec2 uQuarter;     // 0.25 / dstSize
void main(){
    vec3 sum = texture(uSrc, vUV + vec2(-uQuarter.x, -uQuarter.y)).rgb;
    sum += texture(uSrc, vUV + vec2( uQuarter.x, -uQuarter.y)).rgb;
    sum += texture(uSrc, vUV + vec2(-uQuarter.x,  uQuarter.y)).rgb;
    sum += texture(uSrc, vUV + vec2( uQuarter.x,  uQuarter.y)).rgb;
    fragColor = vec4(sum * 0.25, 1.0);
}
)";

static const char* BLOOM_UP_FS_SRC = R"(
#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uSrc;    // the lower (smaller) level, unit 0
uniform sampler2D uAdd;    // same-size down level re-injected, unit 1
uniform vec2  uHalfPixel;  // 0.5/srcSize * spread
uniform float uAddWeight;
uniform float uGain;       // output gain (final pass only; 1 elsewhere)
uniform float uMax;        // output ceiling (1.0 on the final pass, as AAE's RGB8 glow buffer)
void main(){
    vec3 sum = texture(uSrc, vUV + vec2(-uHalfPixel.x * 2.0, 0.0)).rgb;
    sum += texture(uSrc, vUV + vec2(-uHalfPixel.x,  uHalfPixel.y)).rgb * 2.0;
    sum += texture(uSrc, vUV + vec2(0.0,  uHalfPixel.y * 2.0)).rgb;
    sum += texture(uSrc, vUV + vec2( uHalfPixel.x,  uHalfPixel.y)).rgb * 2.0;
    sum += texture(uSrc, vUV + vec2( uHalfPixel.x * 2.0, 0.0)).rgb;
    sum += texture(uSrc, vUV + vec2( uHalfPixel.x, -uHalfPixel.y)).rgb * 2.0;
    sum += texture(uSrc, vUV + vec2(0.0, -uHalfPixel.y * 2.0)).rgb;
    sum += texture(uSrc, vUV + vec2(-uHalfPixel.x, -uHalfPixel.y)).rgb * 2.0;
    vec3 v = sum * (1.0 / 12.0) + texture(uAdd, vUV).rgb * uAddWeight;
    fragColor = vec4(min(v * uGain, vec3(uMax)), 1.0);
}
)";

// ---- Knobs ---------------------------------------------------------------------

// Every setting is stored per game in [crt_<game>]. [crt] holds the values
// saved before that, read only as the starting point for a game with none.
static const char* kSection = "crt";

// PetGPT's table (names, steps, ranges); defaults retuned for a white vector
// picture on a 1024 x 768 frame (fast P4-like decay, a little bloom).
static const struct { const char* key; const char* label; float step, lo, hi, def; } k_knobs[CRT_KNOB_COUNT] = {
    { "blur_h",          "Horizontal blur",  0.05f, 0.0f,   2.5f,     0.60f },
    { "blur_v",          "Vertical blur",    0.05f, 0.0f,   2.5f,     0.60f },
    { "halation",        "Halation",         0.02f, 0.0f,   1.0f,     0.15f },
    { "halation_radius", "Halation radius",  0.5f,  1.0f,   16.0f,    6.00f },
    { "contrast",        "Contrast",         0.05f, 1.0f,   3.0f,     1.20f },
    { "brightness",      "Brightness",       0.01f, 0.0f,   0.25f,    0.00f },
    { "persistence",     "Persistence",      0.02f, 0.0f,   1.0f,     0.60f },
    { "persist_ms",      "Decay time (ms)",  5.0f,  5.0f,   5000.0f,  60.0f },
    { "persist_tail",    "Tail amount",      0.02f, 0.0f,   1.0f,     0.20f },
    { "persist_tail_ms", "Tail decay (ms)",  10.0f, 20.0f,  20000.0f, 400.0f },
    // Extra decay time for the whitest, brightest objects: boost is in doublings
    // (1 = 2x, 2 = 4x, 3 = 8x) at full white, from the threshold up; the curve
    // pushes it toward the top (1 = even ramp, higher = only the whitest).
    { "white_boost",     "White level boost", 0.25f, 0.0f,  6.0f,     2.00f },
    { "white_threshold", "White threshold",   0.01f, 0.0f,  0.99f,    0.60f },
    { "white_curve",     "White curve",       0.25f, 1.0f,  8.0f,     3.00f },
    // How much glow a stroke below the white threshold leaves, as a share of
    // what a full white one leaves: 1 = every stroke trails alike, 0 = only
    // strokes above the threshold trail at all.
    { "trail_dim",       "Dim stroke trails", 0.02f, 0.0f,  1.0f,     0.00f },
    { "bloom",           "Bloom",            0.02f, 0.0f,   2.0f,     0.35f },
    { "bloom_spread",    "Bloom spread",     0.05f, 0.5f,   4.0f,     1.00f },
    { "bloom_tail",      "Bloom tail",       0.05f, 0.0f,   1.5f,     0.60f },
    { "bloom_core",      "Bloom core",       0.05f, 0.0f,   2.0f,     0.00f },
    // As AAE's glow2_gain: multiplies the finished pyramid, which is then
    // clamped at 1.0, so a high gain blows the core out and lifts the tail.
    { "bloom_gain",      "Bloom gain",       0.25f, 1.0f,   20.0f,    1.00f },
    // Vulkan HDR output only (Settings > HDR Output, Windows HDR on). Paper
    // white is the brightness of picture value 1.0 (a normal line); the beam
    // peak is where brighter values (overdriven dots) start to roll off. Both
    // are capped at the display's reported maximum.
    { "hdr_paper_white", "Paper white (nits)", 10.0f, 80.0f, 480.0f,  150.0f },
    { "hdr_beam_peak",   "Beam peak (nits)",   50.0f, 200.0f, 4000.0f, 1000.0f },
    // Beam geometry (vector_draw beam_cfg), both renderers. Line width is the
    // full beam width in 1024-wide canvas units; endpoint size is the round
    // disc at each corner as a multiple of the half-width (below 1 the
    // corners are sharper, above 1 they bulge).
    { "line_width",      "Line width",         0.1f,  0.5f,  8.0f,    2.00f },
    { "endpoint_size",   "Endpoint size",      0.05f, 0.0f,  2.0f,    0.85f },
    // Slot mask of a colour vector tube (Wells-Gardner 6100, Amplifone);
    // ignored for black-and-white games, whose tubes have no mask. Pitch is
    // the number of RGB triads across the picture: a 19 inch tube has about
    // 480. A triad is never drawn narrower than 3 output pixels.
    { "mask_strength",   "Mask strength",      0.02f, 0.0f,  1.0f,    0.70f },
    { "mask_pitch",      "Mask pitch (triads)", 10.0f, 200.0f, 960.0f, 480.0f },
};

static float s_knob[CRT_KNOB_COUNT];
static bool  s_enabled = true;
static std::string s_gameSection = "crt_asteroid";   // per-game afterglow/bloom knobs
static std::string s_gameName = "Asteroids";
static unsigned s_afterglowEpoch = 0;
// The public CrtKnob order must match k_knobs.
static bool s_colorTube = false;   // the running game has a colour (masked) tube
static_assert(CRT_K_MASK_PITCH == CRT_KNOB_COUNT - 1,"CrtKnob out of step with k_knobs");


enum { K_BLUR_H, K_BLUR_V, K_HAL, K_HAL_R, K_CONTRAST, K_BRIGHT,
       K_PERSIST, K_PERSIST_MS, K_TAIL, K_TAIL_MS, K_WBOOST, K_WTHRESH, K_WCURVE, K_TRAIL_DIM, K_BLOOM, K_BSPREAD, K_BTAIL, K_BCORE, K_BGAIN, K_HDR_PAPER, K_HDR_PEAK, K_LINE_WIDTH, K_ENDPOINT, K_MASK, K_MASK_PITCH };

static float clamp_knob(int i, float v)
{
    if (!(v >= k_knobs[i].lo)) v = k_knobs[i].lo;   // also catches NaN
    if (v > k_knobs[i].hi) v = k_knobs[i].hi;
    return v;
}

// ---- GL state ------------------------------------------------------------------

static GLuint s_vao = 0, s_vbo = 0;
static GLuint s_crtProg = 0, s_phosProg = 0, s_preProg = 0, s_downProg = 0, s_upProg = 0, s_redProg = 0;
static GLint uCrtSrcSize, uCrtBlurH, uCrtBlurV, uCrtHal, uCrtHalR, uCrtContrast,
             uCrtBright, uCrtPersist, uCrtTail, uCrtBloomAmt,
             uCrtMask, uCrtMaskPitch, uCrtMaskOrgX, uCrtMaskOrgY, uCrtMaskMax;
static GLint uPhosDecay, uPhosBoost, uPhosThresh, uPhosCurve, uPhosDim, uPhosByHue, uPrePersist, uPreTail, uDownHalf, uUpHalf, uUpWeight, uUpGain, uUpMax, uRedQuarter;

static GLuint s_phosTex[2] = { 0, 0 };    // fast RGB + white weight, ping-pong
static GLuint s_phosSlow[2] = { 0, 0 };   // slow tail RGB, ping-pong with s_phosTex
static GLuint s_phosFbo = 0;
static int    s_phosCur = 0, s_phosW = 0, s_phosH = 0;
static bool   s_phosFailed = false;

static GLuint s_bloomDown[4] = { 0, 0, 0, 0 };
static GLuint s_bloomUp[3] = { 0, 0, 0 };
static GLuint s_bloomRed[PIC_BLOOM_MAX_REDUCE] = {};   // frame -> level 0 steps (larger frames only)
static int    s_bloomRW[PIC_BLOOM_MAX_REDUCE], s_bloomRH[PIC_BLOOM_MAX_REDUCE];
static int    s_bloomRN = 0;
static GLuint s_bloomFbo = 0;
static int    s_bloomLW[4], s_bloomLH[4];
static int    s_bloomSrcW = 0, s_bloomSrcH = 0;
static bool   s_bloomFailed = false;

static GLuint compile(GLenum type, const char* src)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096]; GLsizei n = 0;
        glGetShaderInfoLog(s, sizeof(log), &n, log);
        LOG_ERROR("CRT shader compile error: %.*s", n, log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static GLuint build(const char* fsSrc)
{
    GLuint vs = compile(GL_VERTEX_SHADER, VS_SRC);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fsSrc);
    GLuint p = 0;
    if (vs && fs) {
        p = glCreateProgram();
        glAttachShader(p, vs);
        glAttachShader(p, fs);
        glLinkProgram(p);
        GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[4096]; GLsizei n = 0;
            glGetProgramInfoLog(p, sizeof(log), &n, log);
            LOG_ERROR("CRT program link error: %.*s", n, log);
            glDeleteProgram(p);
            p = 0;
        }
    }
    if (vs) glDeleteShader(vs);
    if (fs) glDeleteShader(fs);
    return p;
}

static void destroy_phosphor()
{
    if (s_phosTex[0] || s_phosTex[1]) glDeleteTextures(2, s_phosTex);
    if (s_phosSlow[0] || s_phosSlow[1]) glDeleteTextures(2, s_phosSlow);
    s_phosTex[0] = s_phosTex[1] = 0;
    s_phosSlow[0] = s_phosSlow[1] = 0;
    if (s_phosFbo) glDeleteFramebuffers(1, &s_phosFbo);
    s_phosFbo = 0;
    s_phosW = s_phosH = 0;
}

static void destroy_bloom()
{
    if (s_bloomDown[0]) glDeleteTextures(4, s_bloomDown);
    if (s_bloomUp[0]) glDeleteTextures(3, s_bloomUp);
    for (int i = 0; i < 4; ++i) s_bloomDown[i] = 0;
    for (int i = 0; i < 3; ++i) s_bloomUp[i] = 0;
    if (s_bloomRN > 0) glDeleteTextures(s_bloomRN, s_bloomRed);
    for (GLuint& t : s_bloomRed) t = 0;
    s_bloomRN = 0;
    if (s_bloomFbo) glDeleteFramebuffers(1, &s_bloomFbo);
    s_bloomFbo = 0;
    s_bloomSrcW = s_bloomSrcH = 0;
}

// (Re)create both phosphor state textures at w x h, cleared to 0.
static bool ensure_phosphor(int w, int h)
{
    if (s_phosFailed) return false;
    if (s_phosTex[0] && s_phosW == w && s_phosH == h) return true;

    destroy_phosphor();
    glGenTextures(2, s_phosTex);
    glGenTextures(2, s_phosSlow);
    glGenFramebuffers(1, &s_phosFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s_phosFbo);
    glClearColor(0.f, 0.f, 0.f, 0.f);
    bool ok = s_phosTex[0] && s_phosTex[1] && s_phosSlow[0] && s_phosSlow[1] && s_phosFbo;
    for (int i = 0; ok && i < 4; ++i) {
        const GLuint t = i < 2 ? s_phosTex[i] : s_phosSlow[i - 2];
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, w, h, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) ok = false;
        else { glViewport(0, 0, w, h); glClear(GL_COLOR_BUFFER_BIT); }
    }
    // Both state textures are written in one pass (fast to 0, slow to 1).
    if (ok) {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_phosTex[1], 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, s_phosSlow[1], 0);
        const GLenum bufs[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
        glDrawBuffers(2, bufs);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) ok = false;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glClearColor(0.f, 0.f, 0.f, 1.f);

    if (!ok) {
        LOG_ERROR("CRT: phosphor state (RGBA16F %dx%d) unavailable; persistence disabled", w, h);
        destroy_phosphor();
        s_phosFailed = true;
        return false;
    }
    s_phosW = w; s_phosH = h; s_phosCur = 0;
    return true;
}

static void update_phosphor(GLuint srcTex, double dt)
{
    const int dst = 1 - s_phosCur;
    const double tauF = (std::max)(s_knob[K_PERSIST_MS] * 0.001, 1e-3);
    const double tauS = (std::max)(s_knob[K_TAIL_MS] * 0.001, 1e-3);
    glBindFramebuffer(GL_FRAMEBUFFER, s_phosFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_phosTex[dst], 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, s_phosSlow[dst], 0);
    glViewport(0, 0, s_phosW, s_phosH);

    glUseProgram(s_phosProg);
    glUniform2f(uPhosDecay, (float)(-dt / tauF), (float)(-dt / tauS));
    glUniform1f(uPhosBoost, s_knob[K_WBOOST]);
    glUniform1f(uPhosThresh, s_knob[K_WTHRESH]);
    glUniform1f(uPhosCurve, s_knob[K_WCURVE]);
    glUniform1f(uPhosDim, s_knob[K_TRAIL_DIM]);
    glUniform1f(uPhosByHue, s_colorTube ? 1.0f : 0.0f);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, s_phosSlow[s_phosCur]);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s_phosTex[s_phosCur]);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, srcTex);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    s_phosCur = dst;
}

// Pyramid for a w x h source. Level 0 is always half the 1024 x 768 reference
// frame, each next level half again, so the bloom keeps its spread relative to
// the picture at any frame size; a larger frame is first brought down to level
// 0 by the reduce chain (picture_size.h). With the 1024 x 768 frame there is
// no reduce step and level 0 is half the source, as before.
static bool ensure_bloom(int w, int h)
{
    if (s_bloomFailed) return false;
    if (s_bloomDown[0] && s_bloomSrcW == w && s_bloomSrcH == h) return true;

    destroy_bloom();
    int lw = PIC_REF_W, lh = PIC_REF_H;
    for (int i = 0; i < 4; ++i) {
        lw = (std::max)((lw + 1) / 2, 1);
        lh = (std::max)((lh + 1) / 2, 1);
        s_bloomLW[i] = lw; s_bloomLH[i] = lh;
    }
    const int nRed = s_redProg ? pic_bloom_reduce_sizes(w, h, s_bloomRW, s_bloomRH) : 0;
    glGenTextures(4, s_bloomDown);
    glGenTextures(3, s_bloomUp);
    if (nRed > 0) glGenTextures(nRed, s_bloomRed);
    s_bloomRN = nRed;
    glGenFramebuffers(1, &s_bloomFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s_bloomFbo);
    bool ok = s_bloomFbo != 0;
    for (int i = 0; ok && i < 7 + nRed; ++i) {
        const GLuint t = i < 4 ? s_bloomDown[i] : (i < 7 ? s_bloomUp[i - 4] : s_bloomRed[i - 7]);
        const int lv = i < 4 ? i : i - 4;
        const int tw = i < 7 ? s_bloomLW[lv] : s_bloomRW[i - 7];
        const int th = i < 7 ? s_bloomLH[lv] : s_bloomRH[i - 7];
        if (!t) { ok = false; break; }
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, tw, th, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) ok = false;
    }
    glBindTexture(GL_TEXTURE_2D, 0);

    if (!ok) {
        LOG_ERROR("CRT: bloom pyramid (RGBA16F, %dx%d source) unavailable; bloom disabled", w, h);
        destroy_bloom();
        s_bloomFailed = true;
        return false;
    }
    s_bloomSrcW = w; s_bloomSrcH = h;
    return true;
}

static void update_bloom(GLuint srcTex, bool persistOn)
{
    const float spread = s_knob[K_BSPREAD];
    glBindFramebuffer(GL_FRAMEBUFFER, s_bloomFbo);
    auto target = [](GLuint t, int lv) {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
        glViewport(0, 0, s_bloomLW[lv], s_bloomLH[lv]);
    };

    // a) Prefilter into level 0 (2:1 bilinear of level 0 = box filter), or,
    //    for a frame larger than the reference, into the first reduce step.
    if (s_bloomRN > 0) {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_bloomRed[0], 0);
        glViewport(0, 0, s_bloomRW[0], s_bloomRH[0]);
    }
    else target(s_bloomDown[0], 0);
    glUseProgram(s_preProg);
    glUniform1f(uPrePersist, persistOn ? s_knob[K_PERSIST] : 0.0f);
    glUniform1f(uPreTail, s_knob[K_TAIL]);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, persistOn ? s_phosSlow[s_phosCur] : 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, persistOn ? s_phosTex[s_phosCur] : 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, srcTex);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);

    // a2) Reduce chain down to level 0, steps of at most 2:1.
    if (s_bloomRN > 0) {
        glUseProgram(s_redProg);
        for (int r = 1; r <= s_bloomRN; ++r) {
            int dw, dh;
            if (r < s_bloomRN) {
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_bloomRed[r], 0);
                dw = s_bloomRW[r]; dh = s_bloomRH[r];
                glViewport(0, 0, dw, dh);
            }
            else {
                target(s_bloomDown[0], 0);
                dw = s_bloomLW[0]; dh = s_bloomLH[0];
            }
            glUniform2f(uRedQuarter, 0.25f / (float)dw, 0.25f / (float)dh);
            glBindTexture(GL_TEXTURE_2D, s_bloomRed[r - 1]);
            glDrawArrays(GL_TRIANGLES, 0, 6);
        }
    }

    // b) Down chain 0 -> 1 -> 2 -> 3.
    glUseProgram(s_downProg);
    for (int l = 1; l < 4; ++l) {
        target(s_bloomDown[l], l);
        glUniform2f(uDownHalf, 0.5f / (float)s_bloomLW[l] * spread, 0.5f / (float)s_bloomLH[l] * spread);
        glBindTexture(GL_TEXTURE_2D, s_bloomDown[l - 1]);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }

    // c) Up chain 3 -> 2 -> 1 -> 0, re-adding the same-size down level
    //    (tail weight; the prefiltered level 0 gets the core weight).
    glUseProgram(s_upProg);
    for (int l = 2; l >= 0; --l) {
        target(s_bloomUp[l], l);
        glUniform2f(uUpHalf, 0.5f / (float)s_bloomLW[l + 1] * spread, 0.5f / (float)s_bloomLH[l + 1] * spread);
        glUniform1f(uUpWeight, l == 0 ? s_knob[K_BCORE] : s_knob[K_BTAIL]);
        glUniform1f(uUpGain, l == 0 ? s_knob[K_BGAIN] : 1.0f);
        glUniform1f(uUpMax, l == 0 ? 1.0f : 65504.0f);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, s_bloomDown[l]);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, l == 2 ? s_bloomDown[3] : s_bloomUp[l + 1]);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }
}

// ---- Public API ----------------------------------------------------------------

bool crt_init()
{
    crt_set_game("asteroid", "Asteroids");   // the caller sets the real game next

    const float quad[] = {
        -1.f, -1.f, 0.f, 0.f,   1.f, -1.f, 1.f, 0.f,   1.f, 1.f, 1.f, 1.f,
        -1.f, -1.f, 0.f, 0.f,   1.f,  1.f, 1.f, 1.f,  -1.f, 1.f, 0.f, 1.f,
    };
    glGenVertexArrays(1, &s_vao);
    glGenBuffers(1, &s_vbo);
    glBindVertexArray(s_vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    s_crtProg = build(CRT_FS_SRC);
    if (!s_crtProg) {
        LOG_ERROR("CRT: monitor shader unavailable; using the plain blit");
        return false;
    }
    glUseProgram(s_crtProg);
    glUniform1i(glGetUniformLocation(s_crtProg, "uTex"), 0);
    glUniform1i(glGetUniformLocation(s_crtProg, "uPhos"), 1);
    glUniform1i(glGetUniformLocation(s_crtProg, "uBloom"), 2);
    glUniform1i(glGetUniformLocation(s_crtProg, "uPhosSlow"), 3);
    uCrtSrcSize  = glGetUniformLocation(s_crtProg, "uSrcSize");
    uCrtBlurH    = glGetUniformLocation(s_crtProg, "uBlurH");
    uCrtBlurV    = glGetUniformLocation(s_crtProg, "uBlurV");
    uCrtHal      = glGetUniformLocation(s_crtProg, "uHalation");
    uCrtHalR     = glGetUniformLocation(s_crtProg, "uHalRadius");
    uCrtContrast = glGetUniformLocation(s_crtProg, "uContrast");
    uCrtBright   = glGetUniformLocation(s_crtProg, "uBright");
    uCrtPersist  = glGetUniformLocation(s_crtProg, "uPersist");
    uCrtTail     = glGetUniformLocation(s_crtProg, "uTail");
    uCrtBloomAmt = glGetUniformLocation(s_crtProg, "uBloomAmt");
    uCrtMask      = glGetUniformLocation(s_crtProg, "uMask");
    uCrtMaskPitch = glGetUniformLocation(s_crtProg, "uMaskPitch");
    uCrtMaskOrgX  = glGetUniformLocation(s_crtProg, "uMaskOrgX");
    uCrtMaskOrgY  = glGetUniformLocation(s_crtProg, "uMaskOrgY");
    uCrtMaskMax   = glGetUniformLocation(s_crtProg, "uMaskMax");

    // Persistence; a failure only turns persistence off.
    s_phosProg = build(PHOS_FS_SRC);
    if (s_phosProg) {
        glUseProgram(s_phosProg);
        glUniform1i(glGetUniformLocation(s_phosProg, "uSrc"), 0);
        glUniform1i(glGetUniformLocation(s_phosProg, "uPrev"), 1);
        glUniform1i(glGetUniformLocation(s_phosProg, "uPrevSlow"), 2);
        uPhosDecay  = glGetUniformLocation(s_phosProg, "uLogDecay");
        uPhosBoost  = glGetUniformLocation(s_phosProg, "uBoost");
        uPhosThresh = glGetUniformLocation(s_phosProg, "uThresh");
        uPhosCurve  = glGetUniformLocation(s_phosProg, "uCurve");
        uPhosDim    = glGetUniformLocation(s_phosProg, "uDim");
        uPhosByHue  = glGetUniformLocation(s_phosProg, "uByHue");
    }
    else s_phosFailed = true;

    // Bloom; a failure only turns bloom off.
    s_preProg = build(BLOOM_PRE_FS_SRC);
    s_downProg = build(BLOOM_DOWN_FS_SRC);
    s_upProg = build(BLOOM_UP_FS_SRC);
    if (s_preProg && s_downProg && s_upProg) {
        glUseProgram(s_preProg);
        glUniform1i(glGetUniformLocation(s_preProg, "uSrc"), 0);
        glUniform1i(glGetUniformLocation(s_preProg, "uPhos"), 1);
        glUniform1i(glGetUniformLocation(s_preProg, "uPhosSlow"), 2);
        uPrePersist = glGetUniformLocation(s_preProg, "uPersist");
        uPreTail    = glGetUniformLocation(s_preProg, "uTail");
        glUseProgram(s_downProg);
        glUniform1i(glGetUniformLocation(s_downProg, "uSrc"), 0);
        uDownHalf = glGetUniformLocation(s_downProg, "uHalfPixel");
        glUseProgram(s_upProg);
        glUniform1i(glGetUniformLocation(s_upProg, "uSrc"), 0);
        glUniform1i(glGetUniformLocation(s_upProg, "uAdd"), 1);
        uUpHalf   = glGetUniformLocation(s_upProg, "uHalfPixel");
        uUpWeight = glGetUniformLocation(s_upProg, "uAddWeight");
        uUpGain   = glGetUniformLocation(s_upProg, "uGain");
        uUpMax    = glGetUniformLocation(s_upProg, "uMax");
        // Without the reduce pass a large frame is prefiltered straight to level 0.
        s_redProg = build(BLOOM_REDUCE_FS_SRC);
        if (s_redProg) {
            glUseProgram(s_redProg);
            glUniform1i(glGetUniformLocation(s_redProg, "uSrc"), 0);
            uRedQuarter = glGetUniformLocation(s_redProg, "uQuarter");
        }
    }
    else {
        LOG_ERROR("CRT: bloom shaders unavailable; bloom disabled");
        s_bloomFailed = true;
    }
    glUseProgram(0);
    LOG_INFO("CRT post pass ready");
    return true;
}

void crt_shutdown()
{
    destroy_phosphor();
    destroy_bloom();
    GLuint progs[6] = { s_crtProg, s_phosProg, s_preProg, s_downProg, s_upProg, s_redProg };
    for (GLuint p : progs) if (p) glDeleteProgram(p);
    s_crtProg = s_phosProg = s_preProg = s_downProg = s_upProg = s_redProg = 0;
    if (s_vbo) glDeleteBuffers(1, &s_vbo);
    if (s_vao) glDeleteVertexArrays(1, &s_vao);
    s_vbo = s_vao = 0;
}

bool crt_present(GLuint srcTex, int srcW, int srcH, double elapsedSeconds,
                 int x, int y, int w, int h, bool additive)
{
    if (!s_enabled || !s_crtProg || !srcTex || srcW <= 0 || srcH <= 0) {
        // Off: drop the afterglow so it does not flash back when turned on.
        if (s_phosTex[0]) destroy_phosphor();
        if (s_bloomDown[0]) destroy_bloom();
        return false;
    }

    GLint prevFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevFbo);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(s_vao);

    // 1) Phosphor state. elapsed 0 (a redraw) neither advances nor fades it.
    bool persistOn = false;
    if (s_knob[K_PERSIST] > 0.0f && s_phosProg && ensure_phosphor(srcW, srcH)) {
        if (elapsedSeconds > 0.0) update_phosphor(srcTex, elapsedSeconds);
        persistOn = true;
    }
    else if (s_phosTex[0]) destroy_phosphor();

    // 2) Bloom pyramid, after the phosphor step so it sees the current state.
    bool bloomOn = false;
    if (s_knob[K_BLOOM] > 0.0f && ensure_bloom(srcW, srcH)) {
        update_bloom(srcTex, persistOn);
        bloomOn = true;
    }
    else if (s_bloomDown[0]) destroy_bloom();

    // 3) Monitor pass into the caller's framebuffer and viewport.
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    glViewport(x, y, w, h);
    glUseProgram(s_crtProg);
    // Blur and halation radius are in 1024 x 768 reference pixels: scaled to
    // the frame, they cover the same part of the picture at any frame size.
    glUniform2f(uCrtSrcSize, (float)srcW, (float)srcH);
    glUniform1f(uCrtBlurH, s_knob[K_BLUR_H] * pic_ref_scale_x(srcW));
    glUniform1f(uCrtBlurV, s_knob[K_BLUR_V] * pic_ref_scale_y(srcH));
    glUniform1f(uCrtHal, s_knob[K_HAL]);
    glUniform1f(uCrtHalR, s_knob[K_HAL_R] * pic_ref_scale_y(srcH));
    glUniform1f(uCrtContrast, s_knob[K_CONTRAST]);
    glUniform1f(uCrtBright, s_knob[K_BRIGHT]);
    glUniform1f(uCrtPersist, persistOn ? s_knob[K_PERSIST] : 0.0f);
    glUniform1f(uCrtTail, s_knob[K_TAIL]);
    glUniform1f(uCrtBloomAmt, bloomOn ? s_knob[K_BLOOM] : 0.0f);
    // The mask is laid out in window pixels from the picture's corner.
    glUniform1f(uCrtMask, crt_mask_strength());
    glUniform1f(uCrtMaskPitch, crt_mask_pitch_px(w));
    glUniform1f(uCrtMaskOrgX, (float)x);
    glUniform1f(uCrtMaskOrgY, (float)y);
    glUniform1f(uCrtMaskMax, 1.0f);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, bloomOn ? s_bloomUp[0] : 0);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, persistOn ? s_phosSlow[s_phosCur] : 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, persistOn ? s_phosTex[s_phosCur] : 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, srcTex);
    if (additive) { glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE); }
    glDrawArrays(GL_TRIANGLES, 0, 6);
    if (additive) { glDisable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); }

    // Leave units 1 to 3 clean for the rest of the frame.
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    glUseProgram(0);
    return true;
}

void crt_set_game(const char* key, const char* displayName, bool colorTube)
{
    s_colorTube = colorTube;
    s_gameSection = std::string("crt_") + key;
    s_gameName = displayName;
    // A game with no saved values starts from the shared [crt] values written
    // before settings went per game, else from the built-in defaults.
    s_enabled = get_config_bool(s_gameSection.c_str(), "enabled", get_config_bool(kSection, "enabled", true));
    for (int i = 0; i < CRT_KNOB_COUNT; ++i) {
        const float shared = get_config_float(kSection, k_knobs[i].key, k_knobs[i].def);
        s_knob[i] = clamp_knob(i, get_config_float(s_gameSection.c_str(), k_knobs[i].key, shared));
    }
    // The other game's afterglow must not carry over.
    if (s_phosTex[0]) destroy_phosphor();
    ++s_afterglowEpoch;
    LOG_INFO("CRT: settings for %s (%s)", s_gameName.c_str(), s_enabled ? "on" : "off");
}

const char* crt_game_name() { return s_gameName.c_str(); }

unsigned crt_afterglow_epoch() { return s_afterglowEpoch; }

bool crt_get_enabled() { return s_enabled; }

void crt_set_enabled(bool on)
{
    s_enabled = on;
    set_config_bool(s_gameSection.c_str(), "enabled", on);
}

const char* crt_knob_label(int idx)
{
    return (idx >= 0 && idx < CRT_KNOB_COUNT) ? k_knobs[idx].label : "";
}

float crt_get_knob(int idx)
{
    return (idx >= 0 && idx < CRT_KNOB_COUNT) ? s_knob[idx] : 0.0f;
}

void crt_set_knob(int idx, float v)
{
    if (idx < 0 || idx >= CRT_KNOB_COUNT) return;
    s_knob[idx] = clamp_knob(idx, v);
    set_config_float(s_gameSection.c_str(), k_knobs[idx].key, s_knob[idx]);
}

void crt_knob_range(int idx, float* lo, float* hi, float* step)
{
    if (idx < 0 || idx >= CRT_KNOB_COUNT) { *lo = *hi = *step = 0.0f; return; }
    *lo = k_knobs[idx].lo; *hi = k_knobs[idx].hi; *step = k_knobs[idx].step;
}

bool crt_knob_available(int idx)
{
    return (idx == K_MASK || idx == K_MASK_PITCH) ? s_colorTube : true;
}

bool crt_color_tube() { return s_colorTube; }

float crt_mask_strength()
{
    return s_colorTube ? s_knob[K_MASK] : 0.0f;
}

float crt_mask_pitch_px(int pictureW)
{
    // Whole pixels: a fractional pitch beats against the pixel grid (moire).
    const float p = std::round((float)pictureW / s_knob[K_MASK_PITCH]);
    return p < 3.0f ? 3.0f : p;
}

void crt_restore_defaults()
{
    for (int i = 0; i < CRT_KNOB_COUNT; ++i) {
        s_knob[i] = k_knobs[i].def;
        set_config_float(s_gameSection.c_str(), k_knobs[i].key, s_knob[i]);
    }
    LOG_INFO("CRT: %s settings restored to defaults", s_gameName.c_str());
}

void crt_apply_beam_knobs()
{
    beam_cfg.linewidth = s_knob[K_LINE_WIDTH];
    beam_cfg.corner_strength = s_knob[K_ENDPOINT];
}
