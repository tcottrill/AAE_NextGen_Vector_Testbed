#pragma once

#ifndef __VERTEX_HELP__
#define __VERTEX_HELP__

// -----------------------------------------------------------------------------
// Game Engine Alpha - Generic Module
// Generic component or utility file for the Game Engine Alpha project. This
// file may contain helpers, shared utilities, or subsystems that integrate
// seamlessly with the engine's rendering, audio, and gameplay frameworks.
//
// Integration:
//   This library is part of the **Game Engine Alpha** project and is tightly
//   integrated with its texture management, logging, and math utility systems.
//
// Usage:
//   Include this module where needed. It is designed to work as a building block
//   for engine subsystems such as rendering, input, audio, or game logic.
//
// License:
//   This program is free software: you can redistribute it and/or modify
//   it under the terms of the GNU General Public License as published by
//   the Free Software Foundation, either version 3 of the License, or
//   (at your option) any later version.
//
//   This program is distributed in the hope that it will be useful,
//   but WITHOUT ANY WARRANTY; without even the implied warranty of
//   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
//   GNU General Public License for more details.
//
//   You should have received a copy of the GNU General Public License
//   along with this program. If not, see <https://www.gnu.org/licenses/>.
//
// -----------------------------------------------------------------------------


#include "colordefs.h"
#include "MathUtils.h"

// -----------------------------------------------------------------------------
// Helper Vertex Structures
// -----------------------------------------------------------------------------
// Static quad vertex (used for instancing)
struct QuadVertex {
	float x, y;
	QuadVertex() = default;
	QuadVertex(float x, float y) : x(x), y(y) {}
};

// One instance = one sprite
struct SpriteInstance {
    // Visual
    rgb_t color = MAKE_RGBA(255, 255, 255, 255); // opaque white
    float angle = 0.0f;                          // degrees
    float scale = 1.0f;                          // 1 = no scale

    // Positioning
    float centerX = 0.0f;                          // screen-space center
    float centerY = 0.0f;
    aae::math::vec2  offset = { 0.0f, 0.0f };                // pivot offset in pixels (screen-space)
    aae::math::vec2  size = { 0.0f, 0.0f };                // width, height in pixels (0 = use sprite source)

    // UVs (unit quad by default)
    aae::math::vec2  uvTL = { 0.0f, 0.0f };                // top-left in [0,1]
    aae::math::vec2  uvBR = { 1.0f, 1.0f };                // bottom-right in [0,1]

    // Layering
    float zIndex = 1.0f;                          // draw order; higher = later
    float layer = 0.0f;                          // array layer / atlas slice

    // Per-sprite halo controls (emissive mask)
    float fxHaloIntensity = 0.0f;                          // 0 = off
    float fxHaloRadiusPx = 6.0f;                          // kept for post pass tuning
    rgb_t fxHaloRGBA = MAKE_RGBA(0, 0, 0, 0);         // tint stored with instance

    SpriteInstance() = default;
};

struct TexVertex {
	float x{ 0.0f }, y{ 0.0f }, z{ 0.0f };
	float tx{ 0.0f }, ty{ 0.0f };
	rgb_t color{};

	TexVertex() = default;

	TexVertex(float x, float y, float z, float tx, float ty, rgb_t color)
		: x(x), y(y), z(z), tx(tx), ty(ty), color(color) {
	}
};

struct STCoords {
	float s{ 0.0f }, t{ 0.0f };
	float w{ 0.0f }, h{ 0.0f };

	STCoords() = default;
	STCoords(float s, float t, float w, float h)
		: s(s), t(t), w(w), h(h) {
	}
};

#endif