// -----------------------------------------------------------------------------
// artwork.h - Cabinet artwork for the vector games, after AAE's layers:
//   backdrop (art_tex[0]) behind the picture, at half brightness, with the
//   picture added on top; overlay (art_tex[1], VECTOR_USES_OVERLAY1) multiplied
//   into the picture (2 x gel x beam); the shot sprite (GAME_TEX 0) for the
//   textured Asteroids shots.
// Switches are stored in game.ini [main]: artwork, overlay, shots_textured.
// Copyright (C) 2025-2026 Tim Cottrill - GNU GPL v3 or later.
// -----------------------------------------------------------------------------
#pragma once
#ifndef ARTWORK_H
#define ARTWORK_H

#include "sys_gl.h"

// vulkan = true: no GL objects; art_load_game decodes the layers and hands
// them to the Vulkan renderer (vkr_art_set_layer), which draws them. The
// switches and the *_active queries work the same in both modes.
bool art_init(bool vulkan = false);
void art_shutdown();

// Load the running game's artwork (game is GAME_ASTEROID etc.). Missing files
// are logged and that layer is skipped.
void art_load_game(int game);

// Settings switches (read from the ini by art_init, saved when changed).
bool art_get_backdrop_enabled();
void art_set_backdrop_enabled(bool on);
bool art_get_overlay_enabled();
void art_set_overlay_enabled(bool on);
bool art_get_shots_textured();
void art_set_shots_textured(bool on);

// Layers that are both switched on and loaded for this game.
bool art_backdrop_active();
bool art_overlay_active();
GLuint art_shot_texture();   // 0 when textured shots are off or shot.png is missing (1 under Vulkan when on)

// Draw the backdrop into the viewport (x, y, w, h) of the bound framebuffer,
// replacing what is there (half brightness, as AAE).
void art_draw_backdrop(int x, int y, int w, int h);
// Multiply the overlay gel into the bound framebuffer's viewport.
void art_draw_overlay(int x, int y, int w, int h);
// Add texture tex into the viewport (used for the plain blit over a backdrop).
void art_draw_additive(GLuint tex, int x, int y, int w, int h);

#endif // ARTWORK_H
