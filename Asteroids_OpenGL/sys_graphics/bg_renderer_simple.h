#pragma once

// -----------------------------------------------------------------------------
// bg_renderer.h
// Simple shader-based background renderer for 2D games.
// Renders a single texture using a tiny textured-quad program.
//
// Coordinate System Assumption:
//   - You render to an Ortho 2D pixel-defined surface. We author vertex positions
//     in pixel space and convert to clip space in the vertex shader using a
//     uScreen uniform (screen width and height in pixels).
//
// Integration:
//   - Uses TEX from sys_texture to load images.
//   - Uses CompileShader/LinkShaderProgram from shader_util.
//   - Uses LOG_* from sys_log.
//   - Uses getpathM from path_helper to resolve "<exe>/<baseDir>/<file>".
//
// Public API:
//   bool BG_Init(const char* baseDir = "data");
//     Initializes GL resources and remembers a base directory for images.
//   bool BG_Load(const char* filename, int textureFilter = 3 /* FILTER_MIPMAP_LINEAR */);
//     Loads a background texture from baseDir/filename.
//
//   // Draw the loaded texture at native size, centered in the given screen size.
//   void BG_Render(int screenW, int screenH);
//
//   // Draw centered at (centerX, centerY) with explicit rectangle size (width x height).
//   void BG_RenderToCenter(float centerX, float centerY, float width, float height,
//                          int screenW, int screenH);
//
//   // Vec2 convenience overload.
//   void BG_RenderToCenter(const Vec2& center, const Vec2& size,
//                          int screenW, int screenH);
//
//   void BG_Shutdown();
//     Frees all GL and texture resources.
//
// Notes:
//   - Requires an active GL context (GL 3.3+).
//   - Draws to whatever framebuffer is currently bound (default or your FBO).
//   - Sets blend state (SRC_ALPHA, ONE_MINUS_SRC_ALPHA) and disables depth test;
//     caller should restore state if needed after drawing.
//   - No Unicode characters are used in comments.
// -----------------------------------------------------------------------------

#include "glew.h"
#include <string>
#include "MathUtils.h"  // for Vec2
using Vec2 = aae::math::vec2;

class TEX;

bool BG_Init(const char* baseDir = "data");
bool BG_Load(const char* filename, int textureFilter = 3 /* FILTER_MIPMAP_LINEAR */);

// Native-size centered draw in pixel coordinates.
void BG_Render(int screenW, int screenH);

// Explicit placement in pixel coordinates.
void BG_RenderToCenter(float centerX, float centerY, float width, float height,
    int screenW, int screenH);

void BG_RenderToCenter(const Vec2& center, const Vec2& size,
    int screenW, int screenH);

void BG_Shutdown();
