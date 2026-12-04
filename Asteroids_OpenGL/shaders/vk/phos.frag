#version 450
// crt_post.cpp PHOS_FS_SRC. GL writes both state images in one pass (two
// colour outputs); here the same maths runs twice, uOutSlow picking which
// image this draw writes, so both renderers keep identical afterglow.
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(set = 0, binding = 1) uniform sampler2D uPrev;      // fast
layout(set = 0, binding = 2) uniform sampler2D uPrevSlow;  // slow
layout(push_constant) uniform PC {
    vec2  uLogDecay;   // -dt / tau: x = fast, y = slow tail
    float uBoost;
    float uThresh;
    float uCurve;
    float uOutSlow;    // 0 = write the fast image, 1 = the slow one
    float uDim;        // share of its light an ordinary (weight 0) stroke leaves as glow
    float uByHue;      // 1 = colour tube: whiteness from the colour, not the level
} pc;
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
    if (pc.uByHue > 0.5) e = mx > 0.0 ? e / mx : 0.0;
    float wNew = pow(smoothstep(pc.uThresh, 1.0, e), pc.uCurve);
    // Shots are the brightest thing the beam draws: the game frame's alpha
    // marks them (only shots write it), and the whole dot, soft edge
    // included, takes the top of the white curve whatever the threshold.
    wNew = max(wNew, smoothstep(0.0, 0.03, src.a));
    vec3 dep = s * mix(pc.uDim, 1.0, wNew);
    float lit = max3(dep);
    vec4 pf = texelFetch(uPrev, p, 0);
    vec3 ps = texelFetch(uPrevSlow, p, 0).rgb;

    float stretch = exp2(pc.uBoost * pf.a);
    vec3 df = pf.rgb * exp(pc.uLogDecay.x / stretch);
    vec3 ds = ps     * exp(pc.uLogDecay.y / stretch);
    float dfm = max3(df);

    float w = (lit > 0.0 && lit >= dfm) ? wNew : pf.a;
    if (max(dfm, max3(ds)) < 1e-3 && lit <= 0.0) w = 0.0;
    if (pc.uOutSlow > 0.5)
        outColor = vec4(max(dep, ds), 1.0);
    else
        outColor = vec4(max(dep, df), w);
}
