// -----------------------------------------------------------------------------
// vector_draw.cpp - Vector beam renderer, ported from AAE (aae_video/vector_draw).
// Butt-capped, coverage-AA'd instanced beams + round joins + procedural shots,
// drawn straight into the bound framebuffer under an explicit uProj.
// Copyright (C) 2025-2026 Tim Cottrill - GNU GPL v3 or later.
// -----------------------------------------------------------------------------
#include "vector_draw.h"
#include "sys_gl.h"
#include "shader_util.h"
#include "sys_log.h"
#include <vector>
#include <algorithm>
#include <cstdint>
#include <cstddef>
#include <unordered_map>

using namespace aae::math;

BeamSettings beam_cfg;

// End-cap radius as a multiple of the half-width for true line terminations.
static const float g_endcap = 1.0f;

static std::vector<BeamLine> g_lines;
static std::vector<BeamJoin> g_joins;
static std::vector<BeamShot> g_shots;
static std::vector<BeamShot> g_texShots;   // textured shots (AAE draw_textured_shots)
static GLuint g_shotTex = 0;

static GLuint vaoLine = 0, vboLine = 0;
static GLuint vaoJoin = 0, vboJoin = 0;
static GLuint vaoShot = 0, vboShot = 0;
static GLuint progLine = 0, progJoin = 0, progShot = 0, progShotTex = 0;

// A join belongs at any vertex where two or more visible segment endpoints
// coincide; a vertex touched once is a line end and gets a round cap.
struct VertAccum { int count; rgb_t color; float half; vec2 pos; };
static std::unordered_map<int64_t, VertAccum> g_verts;

template<typename T> static inline T clip(T v, T lo, T hi) { return std::min(std::max(v, lo), hi); }

static rgb_t modulate_color(rgb_t col, int intensity, int gain)
{
    if ((col & 0x00FFFFFF) == 0) return 0;
    int r = (col >> 0) & 0xFF, g = (col >> 8) & 0xFF, b = (col >> 16) & 0xFF;
    r = clip((r & intensity) + gain, 0, 255);
    g = clip((g & intensity) + gain, 0, 255);
    b = clip((b & intensity) + gain, 0, 255);
    return (0xFFu << 24) | ((rgb_t)b << 16) | ((rgb_t)g << 8) | (rgb_t)r;
}

static inline int beam_brightness(rgb_t c) {
    int r = c & 0xFF, g = (c >> 8) & 0xFF, b = (c >> 16) & 0xFF;
    return (r > g) ? (r > b ? r : b) : (g > b ? g : b);
}

static inline int64_t beam_vkey(float x, float y) {
    int64_t qx = (int64_t)(x * 10.0f + 0.5f);
    int64_t qy = (int64_t)(y * 10.0f + 0.5f);
    return (qx << 32) ^ (qy & 0xffffffffLL);
}

static inline void beam_record_vert(int64_t k, vec2 p, rgb_t c, float half) {
    VertAccum& v = g_verts[k];
    if (v.count == 0) { v.pos = p; v.color = c; v.half = half; }
    else {
        if (beam_brightness(c) > beam_brightness(v.color)) v.color = c;
        if (half > v.half) v.half = half;
    }
    v.count++;
}

// ----------------------------- shaders --------------------------------------
static const char* vsLine = R"GLSL(
#version 330 core
layout(location=0) in vec2  inP0;
layout(location=1) in vec2  inP1;
layout(location=2) in float inHalf;
layout(location=3) in vec4  inColor;
uniform mat4  uProj;
uniform float uAA;
uniform float uPad;   // area coverage: room for the pixel filter (0 when off)
out vec2  vLocal;
out float vLen;
out float vHalf;
out vec4  vColor;
const vec2 kQuad[4] = vec2[](vec2(0,-1), vec2(1,-1), vec2(0,1), vec2(1,1));
void main() {
    vec2  d   = inP1 - inP0;
    float len = length(d);
    vec2  dir = (len > 0.0001) ? d/len : vec2(1.0,0.0);
    vec2  nrm = vec2(-dir.y, dir.x);
    vec2  q   = kQuad[gl_VertexID];
    float m   = uAA + uPad;
    float along = q.x * (len + 2.0*m) - m;
    float perp  = q.y * (inHalf + m);
    vec2  pos   = inP0 + dir*along + nrm*perp;
    gl_Position = uProj * vec4(pos, 0.0, 1.0);
    vLocal = vec2(along, perp);
    vLen = len; vHalf = inHalf; vColor = inColor;
}
)GLSL";

static const char* fsLine = R"GLSL(
#version 330 core
in vec2  vLocal;
in float vLen;
in float vHalf;
in vec4  vColor;
uniform float uAA;
uniform float uAreaCov;
out vec4 frag;
// Area coverage (also in fsJoin and shaders/vk/beam_common.glsl): the edge
// ramp R(x) = clamp(x/aa + 0.5, 0, 1) averaged over a pixel footprint w,
// from R's antiderivative aa * rampInt(x/aa + 0.5).
float rampInt(float t) { float c = clamp(t, 0.0, 1.0); return 0.5*c*c + max(t - 1.0, 0.0); }
float boxRamp(float x, float w, float aa) {
    float h = 0.5*w;
    return aa * (rampInt((x + h)/aa + 0.5) - rampInt((x - h)/aa + 0.5)) / w;
}
void main() {
    // Pixel footprint along the line's normal and its length (canvas units).
    // Taken before any discard so the derivatives are defined.
    float wy = max(length(vec2(dFdx(vLocal.y), dFdy(vLocal.y))), 1e-4);
    float wx = max(length(vec2(dFdx(vLocal.x), dFdy(vLocal.x))), 1e-4);
    float covPerp, covEnd0, covEnd1;
    if (uAreaCov > 0.5) {
        covPerp = clamp(boxRamp(vHalf + vLocal.y, wy, uAA) + boxRamp(vHalf - vLocal.y, wy, uAA) - 1.0, 0.0, 1.0);
        covEnd0 = boxRamp(vLocal.x, wx, uAA);
        covEnd1 = boxRamp(vLen - vLocal.x, wx, uAA);
    } else {
        covPerp = clamp((vHalf - abs(vLocal.y))/uAA + 0.5, 0.0, 1.0);
        covEnd0 = clamp((vLocal.x)/uAA + 0.5, 0.0, 1.0);
        covEnd1 = clamp((vLen - vLocal.x)/uAA + 0.5, 0.0, 1.0);
    }
    float cov = covPerp * covEnd0 * covEnd1;
    if (cov <= 0.0) discard;
    frag = vec4(vColor.rgb, vColor.a * cov);
}
)GLSL";

static const char* vsJoin = R"GLSL(
#version 330 core
layout(location=0) in vec2  inCenter;
layout(location=1) in float inHalf;
layout(location=2) in vec4  inColor;
uniform mat4  uProj;
uniform float uAA;
uniform float uPad;   // area coverage: room for the pixel filter (0 when off)
out vec2  vLocal;
out float vRad;
out vec4  vColor;
const vec2 kQuad[4] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(-1,1), vec2(1,1));
void main() {
    float r = inHalf;
    vec2 q = kQuad[gl_VertexID];
    vec2 ext = q * (r + uAA + uPad);
    gl_Position = uProj * vec4(inCenter + ext, 0.0, 1.0);
    vLocal = ext; vRad = r; vColor = inColor;
}
)GLSL";

static const char* fsJoin = R"GLSL(
#version 330 core
in vec2  vLocal;
in float vRad;
in vec4  vColor;
uniform float uAA;
uniform float uPremult;
uniform float uAreaCov;
out vec4 frag;
// Area coverage: see fsLine.
float rampInt(float t) { float c = clamp(t, 0.0, 1.0); return 0.5*c*c + max(t - 1.0, 0.0); }
float boxRamp(float x, float w, float aa) {
    float h = 0.5*w;
    return aa * (rampInt((x + h)/aa + 0.5) - rampInt((x - h)/aa + 0.5)) / w;
}
void main() {
    float d = length(vLocal);
    float wr = max(length(vec2(dFdx(d), dFdy(d))), 1e-4);   // pixel footprint along the radius
    float cov = (uAreaCov > 0.5)
        ? boxRamp(vRad - d, wr, uAA)
        : clamp((vRad - d)/uAA + 0.5, 0.0, 1.0);
    if (cov <= 0.0) discard;
    if (uPremult > 0.5)
        frag = vec4(vColor.rgb * cov, cov);
    else
        frag = vec4(vColor.rgb, vColor.a * cov);
}
)GLSL";

static const char* vsShot = R"GLSL(
#version 330 core
layout(location=0) in vec2  inCenter;
layout(location=1) in float inSize;
layout(location=2) in vec4  inColor;
uniform mat4 uProj;
out vec2 vUV;
out vec4 vColor;
const vec2 kQuad[4] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(-1,1), vec2(1,1));
void main() {
    vec2 q = kQuad[gl_VertexID];
    gl_Position = uProj * vec4(inCenter + q*inSize, 0.0, 1.0);
    vUV = q*0.5 + 0.5;
    vColor = inColor;
}
)GLSL";

static const char* fsShot = R"GLSL(
#version 330 core
in vec2 vUV;
in vec4 vColor;
out vec4 frag;
uniform float uCorePower;
uniform float uBloomPower;
uniform float uBloomIntensity;
uniform float uOverdrive;
void main() {
    float d = distance(vUV, vec2(0.5));
    float g = clamp(1.0 - d*2.0, 0.0, 1.0);
    float profile = pow(g, uCorePower) + pow(g, uBloomPower) * uBloomIntensity;
    float z = vColor.a;
    frag = vec4(vColor.rgb * uOverdrive * profile, profile * z);
}
)GLSL";

// AAE texColorFrag: texture x vertex colour, radial fade so the square quad
// edge disappears on the additive halo.
static const char* fsShotTex = R"GLSL(
#version 330 core
in vec2 vUV;
in vec4 vColor;
out vec4 frag;
uniform sampler2D uTex;
uniform float uFadeInner;
uniform float uFadeOuter;
void main() {
    vec4 c = texture(uTex, vUV) * vColor;
    float d = length(vUV - vec2(0.5)) * 2.0;
    float fade = 1.0 - smoothstep(uFadeInner, uFadeOuter, d);
    frag = vec4(c.rgb * fade, c.a);
}
)GLSL";

static GLuint linkProg(const char* vs, const char* fs, const char* label) {
    return LinkShaderProgram(CompileShader(GL_VERTEX_SHADER, vs, label),
                             CompileShader(GL_FRAGMENT_SHADER, fs, label));
}

// ----------------------------- lifecycle ------------------------------------
void beam_init()
{
    if (progLine) return;

    progLine = linkProg(vsLine, fsLine, "beam_line");
    progJoin = linkProg(vsJoin, fsJoin, "beam_join");
    progShot = linkProg(vsShot, fsShot, "beam_shot");
    progShotTex = linkProg(vsShot, fsShotTex, "beam_shot_tex");

    glGenVertexArrays(1, &vaoLine);
    glGenBuffers(1, &vboLine);
    glBindVertexArray(vaoLine);
    glBindBuffer(GL_ARRAY_BUFFER, vboLine);
    glVertexAttribPointer(0, 2, GL_FLOAT,         GL_FALSE, sizeof(BeamLine), (void*)offsetof(BeamLine, p0));    glEnableVertexAttribArray(0); glVertexAttribDivisor(0, 1);
    glVertexAttribPointer(1, 2, GL_FLOAT,         GL_FALSE, sizeof(BeamLine), (void*)offsetof(BeamLine, p1));    glEnableVertexAttribArray(1); glVertexAttribDivisor(1, 1);
    glVertexAttribPointer(2, 1, GL_FLOAT,         GL_FALSE, sizeof(BeamLine), (void*)offsetof(BeamLine, half));  glEnableVertexAttribArray(2); glVertexAttribDivisor(2, 1);
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE,  sizeof(BeamLine), (void*)offsetof(BeamLine, color)); glEnableVertexAttribArray(3); glVertexAttribDivisor(3, 1);

    glGenVertexArrays(1, &vaoJoin);
    glGenBuffers(1, &vboJoin);
    glBindVertexArray(vaoJoin);
    glBindBuffer(GL_ARRAY_BUFFER, vboJoin);
    glVertexAttribPointer(0, 2, GL_FLOAT,         GL_FALSE, sizeof(BeamJoin), (void*)offsetof(BeamJoin, center)); glEnableVertexAttribArray(0); glVertexAttribDivisor(0, 1);
    glVertexAttribPointer(1, 1, GL_FLOAT,         GL_FALSE, sizeof(BeamJoin), (void*)offsetof(BeamJoin, half));   glEnableVertexAttribArray(1); glVertexAttribDivisor(1, 1);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE,  sizeof(BeamJoin), (void*)offsetof(BeamJoin, color));  glEnableVertexAttribArray(2); glVertexAttribDivisor(2, 1);

    glGenVertexArrays(1, &vaoShot);
    glGenBuffers(1, &vboShot);
    glBindVertexArray(vaoShot);
    glBindBuffer(GL_ARRAY_BUFFER, vboShot);
    glVertexAttribPointer(0, 2, GL_FLOAT,         GL_FALSE, sizeof(BeamShot), (void*)offsetof(BeamShot, pos));   glEnableVertexAttribArray(0); glVertexAttribDivisor(0, 1);
    glVertexAttribPointer(1, 1, GL_FLOAT,         GL_FALSE, sizeof(BeamShot), (void*)offsetof(BeamShot, size));  glEnableVertexAttribArray(1); glVertexAttribDivisor(1, 1);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE,  sizeof(BeamShot), (void*)offsetof(BeamShot, color)); glEnableVertexAttribArray(2); glVertexAttribDivisor(2, 1);

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void beam_shutdown()
{
    if (!progLine) return;
    GLuint vaos[] = { vaoLine, vaoJoin, vaoShot };
    GLuint vbos[] = { vboLine, vboJoin, vboShot };
    glDeleteVertexArrays(3, vaos);
    glDeleteBuffers(3, vbos);
    glDeleteProgram(progLine);
    glDeleteProgram(progJoin);
    glDeleteProgram(progShot);
    if (progShotTex) glDeleteProgram(progShotTex);
    vaoLine = vaoJoin = vaoShot = vboLine = vboJoin = vboShot = 0;
    progLine = progJoin = progShot = progShotTex = 0;
    g_shotTex = 0;
}

// ----------------------------- producer -------------------------------------
void beam_add_line(float sx, float sy, float ex, float ey, int intensity, rgb_t col)
{
    rgb_t c = modulate_color(col, intensity, beam_cfg.gain);
    if ((c & 0x00FFFFFFu) == 0) return;   // pen-up move: nothing drawn

    vec2 p0(sx, sy), p1(ex, ey);
    float half = beam_cfg.linewidth * 0.5f;
    g_lines.push_back({ p0, p1, half, c });

    int64_t k0 = beam_vkey(sx, sy), k1 = beam_vkey(ex, ey);
    beam_record_vert(k0, p0, c, half);
    if (k1 != k0)
        beam_record_vert(k1, p1, c, half);
}

void beam_set_shot_texture(unsigned int tex)
{
    g_shotTex = tex;
}

void beam_add_shot(float ex, float ey, int intensity, rgb_t col)
{
    if (g_shotTex) {
        // AAE cache_tex_color: masked colour plus gain, intensity as alpha.
        rgb_t c = modulate_color(col, intensity, beam_cfg.gain);
        if ((c & 0x00FFFFFFu) == 0) return;
        const int a = clip(intensity, 0, 255);
        c = (c & 0x00FFFFFFu) | ((rgb_t)a << 24);
        g_texShots.push_back({ vec2(ex, ey), beam_cfg.fire_point_size, c });
        return;
    }

    // Unit hue in rgb, linear intensity in alpha (see AAE beam_add_shot).
    int r = col & 0xFF, g = (col >> 8) & 0xFF, b = (col >> 16) & 0xFF;
    int mx = (r > g) ? (r > b ? r : b) : (g > b ? g : b);
    int z = clip(intensity, 0, 255);
    if (mx <= 0 || z <= 0) return;
    r = (r * 255) / mx; g = (g * 255) / mx; b = (b * 255) / mx;
    rgb_t c = ((rgb_t)z << 24) | ((rgb_t)b << 16) | ((rgb_t)g << 8) | (rgb_t)r;
    g_shots.push_back({ vec2(ex, ey), beam_cfg.fire_point_size, c });
}

void beam_clear()
{
    g_lines.clear();
    g_joins.clear();
    g_shots.clear();
    g_texShots.clear();
    g_verts.clear();
}

// ----------------------------- draw -----------------------------------------
float beam_aa()
{
    return (beam_cfg.line_smoothing > 0.0001f) ? beam_cfg.line_smoothing : 0.0001f;
}

static bool g_areaCoverage = true;
void beam_set_area_coverage(bool on) { g_areaCoverage = on; }
bool beam_get_area_coverage() { return g_areaCoverage; }

float beam_area_pad(float unitsPerPxX, float unitsPerPxY)
{
    if (!g_areaCoverage) return 0.0f;
    return (std::max)(fabsf(unitsPerPxX), fabsf(unitsPerPxY));
}

const std::vector<BeamLine>& beam_lines() { return g_lines; }
const std::vector<BeamJoin>& beam_joins() { return g_joins; }
const std::vector<BeamShot>& beam_shots() { return g_shots; }
const std::vector<BeamShot>& beam_tex_shots() { return g_texShots; }

bool beam_prepare(bool additive)
{
    g_joins.clear();
    for (const auto& kv : g_verts) {
        const VertAccum& v = kv.second;
        float r = v.half * ((v.count >= 2) ? beam_cfg.corner_strength : g_endcap);
        if (r > 0.01f)
            g_joins.push_back({ v.pos, r, v.color });
    }

    if (g_lines.empty() && g_joins.empty() && g_shots.empty() && g_texShots.empty()) return false;

    if (!additive) {
        // Black-and-white: darkest first so brighter beams win under alpha-over.
        std::sort(g_lines.begin(), g_lines.end(),
            [](const BeamLine& a, const BeamLine& b) { return (uint32_t)a.color < (uint32_t)b.color; });
        std::sort(g_joins.begin(), g_joins.end(),
            [](const BeamJoin& a, const BeamJoin& b) { return (uint32_t)a.color < (uint32_t)b.color; });
    }
    return true;
}

void beam_draw_all(const mat4& proj, bool additive)
{
    if (!progLine) return;
    const float uAA = beam_aa();

    if (!beam_prepare(additive)) return;

    // The frame's alpha is the shot tag the afterglow pass reads (crt_post.cpp
    // PHOS_FS_SRC): lines and joins leave it alone, shots add to it.
    glEnable(GL_BLEND);
    if (!additive) {
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    }
    else {
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
    }

    const float* P = value_ptr(proj);

    // Area coverage: canvas units per frame pixel, from the projection's
    // scale (2 / canvas range) and the viewport.
    GLint vp[4] = { 0, 0, 1, 1 };
    glGetIntegerv(GL_VIEWPORT, vp);
    const float uArea = beam_get_area_coverage() ? 1.0f : 0.0f;
    const float uPad = beam_area_pad(
        (P[0] != 0.0f && vp[2] > 0) ? 2.0f / (P[0] * vp[2]) : 0.0f,
        (P[5] != 0.0f && vp[3] > 0) ? 2.0f / (P[5] * vp[3]) : 0.0f);

    if (!g_lines.empty()) {
        glUseProgram(progLine);
        glUniformMatrix4fv(glGetUniformLocation(progLine, "uProj"), 1, GL_FALSE, P);
        glUniform1f(glGetUniformLocation(progLine, "uAA"), uAA);
        glUniform1f(glGetUniformLocation(progLine, "uPad"), uPad);
        glUniform1f(glGetUniformLocation(progLine, "uAreaCov"), uArea);
        glBindBuffer(GL_ARRAY_BUFFER, vboLine);
        glBufferData(GL_ARRAY_BUFFER, g_lines.size() * sizeof(BeamLine), g_lines.data(), GL_STREAM_DRAW);
        glBindVertexArray(vaoLine);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, (GLsizei)g_lines.size());
    }

    if (!g_joins.empty()) {
        glUseProgram(progJoin);
        glUniformMatrix4fv(glGetUniformLocation(progJoin, "uProj"), 1, GL_FALSE, P);
        glUniform1f(glGetUniformLocation(progJoin, "uAA"), uAA);
        glUniform1f(glGetUniformLocation(progJoin, "uPad"), uPad);
        glUniform1f(glGetUniformLocation(progJoin, "uAreaCov"), uArea);
        glUniform1f(glGetUniformLocation(progJoin, "uPremult"), additive ? 1.0f : 0.0f);
        if (additive) glBlendEquationSeparate(GL_MAX, GL_FUNC_ADD);
        glBindBuffer(GL_ARRAY_BUFFER, vboJoin);
        glBufferData(GL_ARRAY_BUFFER, g_joins.size() * sizeof(BeamJoin), g_joins.data(), GL_STREAM_DRAW);
        glBindVertexArray(vaoJoin);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, (GLsizei)g_joins.size());
        if (additive) glBlendEquation(GL_FUNC_ADD);
    }

    if (!g_shots.empty()) {
        glUseProgram(progShot);
        glUniformMatrix4fv(glGetUniformLocation(progShot, "uProj"), 1, GL_FALSE, P);
        glUniform1f(glGetUniformLocation(progShot, "uCorePower"), 6.0f);
        glUniform1f(glGetUniformLocation(progShot, "uBloomPower"), 2.5f);
        glUniform1f(glGetUniformLocation(progShot, "uBloomIntensity"), 0.3f);
        glUniform1f(glGetUniformLocation(progShot, "uOverdrive"), 1.5f);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ONE);   // additive; alpha = shot tag
        glBindBuffer(GL_ARRAY_BUFFER, vboShot);
        glBufferData(GL_ARRAY_BUFFER, g_shots.size() * sizeof(BeamShot), g_shots.data(), GL_STREAM_DRAW);
        glBindVertexArray(vaoShot);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, (GLsizei)g_shots.size());
    }

    if (!g_texShots.empty() && g_shotTex) {
        glUseProgram(progShotTex);
        glUniformMatrix4fv(glGetUniformLocation(progShotTex, "uProj"), 1, GL_FALSE, P);
        glUniform1i(glGetUniformLocation(progShotTex, "uTex"), 0);
        glUniform1f(glGetUniformLocation(progShotTex, "uFadeInner"), 0.20f);
        glUniform1f(glGetUniformLocation(progShotTex, "uFadeOuter"), 1.00f);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, g_shotTex);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ONE);   // additive; alpha = shot tag
        glBindBuffer(GL_ARRAY_BUFFER, vboShot);
        glBufferData(GL_ARRAY_BUFFER, g_texShots.size() * sizeof(BeamShot), g_texShots.data(), GL_STREAM_DRAW);
        glBindVertexArray(vaoShot);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, (GLsizei)g_texShots.size());
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glUseProgram(0);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}
