// -----------------------------------------------------------------------------
// vector_draw.h - Vector beam renderer, ported from AAE (aae_video/vector_draw).
// Butt-capped, coverage-AA'd instanced beams + round joins/end-caps +
// procedural shot dots. No glow / blur / post passes on this pass.
// Copyright (C) 2025-2026 Tim Cottrill - GNU GPL v3 or later.
// -----------------------------------------------------------------------------
#pragma once
#ifndef VECTOR_DRAW_H
#define VECTOR_DRAW_H

#include "colordefs.h"     // rgb_t
#include "MathUtils.h"     // aae::math::vec2 / mat4
#include <vector>

// Beam look settings (AAE's config.linewidth / gain / line_smoothing /
// corner_strength / fire_point_size). Loaded from game.ini by emu_init.
struct BeamSettings {
    float linewidth       = 2.0f;   // full beam width, logical units
    int   gain            = 1;      // added to every colour channel
    float line_smoothing  = 1.0f;   // AA feather, logical units
    float corner_strength = 0.85f;  // join disc radius vs. half-width
    float fire_point_size = 12.0f;  // shot sprite half-size
};
extern BeamSettings beam_cfg;

// Per-segment beam (butt-capped, coverage-AA rectangle).
struct BeamLine {
    aae::math::vec2 p0;
    aae::math::vec2 p1;
    float           half;   // half-width, logical units
    rgb_t           color;  // packed RGBA (r in low byte)
};

// Round join disc at a shared vertex, or end-cap at a single-segment vertex.
struct BeamJoin {
    aae::math::vec2 center;
    float           half;
    rgb_t           color;
};

// Procedural shot/fire point.
struct BeamShot {
    aae::math::vec2 pos;
    float           size;
    rgb_t           color;
};

void beam_init();
void beam_shutdown();

// intensity 0..255 masks the colour (AAE modulate_color), then gain is added.
void beam_add_line(float sx, float sy, float ex, float ey, int intensity, rgb_t col);
void beam_add_shot(float ex, float ey, int intensity, rgb_t col);

// Shot style: 0 = procedural beam sprite; a texture = AAE's textured shots
// (shot.png x colour, additive, radial edge fade). Takes effect for shots
// added after the call. Under Vulkan any non-zero value selects the textured
// list; the Vulkan renderer draws it with its own copy of the shot texture.
void beam_set_shot_texture(unsigned int tex);

void beam_clear();
// additive = false: black-and-white monitor (sorted alpha-over, as AAE B/W).
void beam_draw_all(const aae::math::mat4& proj, bool additive = false);

// Shared by both renderers: builds this frame's joins and end caps from the
// lines and, for alpha-over (additive = false), sorts lines and joins darkest
// first. beam_draw_all (OpenGL) calls it; the Vulkan renderer calls it and
// then reads the lists below. Returns false when there is nothing to draw.
bool beam_prepare(bool additive);
const std::vector<BeamLine>& beam_lines();
const std::vector<BeamJoin>& beam_joins();
const std::vector<BeamShot>& beam_shots();       // procedural shots
const std::vector<BeamShot>& beam_tex_shots();   // textured shots (shot texture set)
// The beam look settings, in the units the shaders take.
float beam_aa();                                  // line_smoothing, floored at 0.0001

// Area-coverage line edges (Settings > Area-Coverage Line Edges, game.ini
// [main] line_area_coverage). On: each pixel takes the beam's edge ramp
// averaged over the pixel's whole area, so a line gives the same light
// wherever it falls on the pixel grid. Off: the ramp is sampled at the pixel
// centre only, exactly as before. The shaders get it as uAreaCov (1 or 0).
void  beam_set_area_coverage(bool on);
bool  beam_get_area_coverage();
// How far the beam quads must grow (beam canvas units) so the area filter has
// room at the edge: one frame pixel, given the canvas units per frame pixel.
// 0 when area coverage is off, so the quads stay as before.
float beam_area_pad(float unitsPerPxX, float unitsPerPxY);

#endif // VECTOR_DRAW_H
