#pragma once

// ----------------------------------------------------------------------------
// texrect.h
//
// Full, drop-in header for a screen-aligned textured rectangle used to present
// a texture (e.g., your scene color attachment) to the default framebuffer.
// This implementation uses a robust VAO + VBO + EBO path (no client arrays)
// to avoid driver crashes in modern GL contexts.
//
// Public API is unchanged:
//   - Construct with screen size and aspect
//   - UpdateScreenRect(...) to rebuild the pixel-space quad and UVs
//   - Render(scaley) to draw; caller binds the texture to GL_TEXTURE0
//
// Requirements:
//   - sys_log.h for logging
//   - shader_util.h for CompileShader / LinkShaderProgram
//   - gl_basics.h for GL includes and context
// ----------------------------------------------------------------------------

#include "sys_log.h"
#include "shader_util.h"
#include "sys_gl.h"
#include <GL/gl.h>

struct _Point2DA {
    float x, y;   // position in pixels
    float tx, ty; // texture coordinates
};

class Rect2 {
public:
    // Construct a Rect2 for the given screen size and aspect.
    // rotated: 0=normal, 1=rotate right, 2=rotate left, 3=flip UVs.
    Rect2(int screen_width, int screen_height, float aspectRatio = 4.0f / 3.0f, int rotated = 0);
    ~Rect2();

    // Recompute the quad to preserve aspectRatio within the given screen size.
    // rotated: 0=normal, 1=rotate right, 2=rotate left, 3=flip.
    void UpdateScreenRect(int screen_width, int screen_height, float aspectRatio, int rotated);

    // Draw the quad. Caller must bind the texture to unit 0 beforehand.
    // scaley scales the TOP edge only (verts 1 & 2) to anchor at the bottom.
    void Render(float scaley);

    // Corner setters (used by UpdateScreenRect)
    void BottomLeft(float x, float y, float tx, float ty);
    void TopLeft(float x, float y, float tx, float ty);
    void TopRight(float x, float y, float tx, float ty);
    void BottomRight(float x, float y, float tx, float ty);

private:
    void SetVertex(int idx, float x, float y, float tx, float ty);

    // Internal helpers
    void createGLObjects();
    void destroyGLObjects();
    void updateGPUVertexData(float scaley);

    // Quad vertex data in CPU memory.
    _Point2DA verts_[4];

    // GL resources
    GLuint prog_ = 0;
    GLint  pos_loc_ = -1;
    GLint  texcoord_loc_ = -1;
    GLint  sampler_loc_ = -1;  // u_texture
    GLint  mvp_loc_ = -1;      // uMVP

    GLuint vao_ = 0;
    GLuint vbo_ = 0;  // interleaved position/uv for 4 verts
    GLuint ebo_ = 0;  // indices

    // Cached screen size for orthographic matrix
    int sw_ = 0;
    int sh_ = 0;

    // CPU-side packed vertex buffer (interleaved) we upload each Render():
    // layout: [x,y,u,v] * 4
    float cpuInterleaved_[4 * 4] = { 0 };
};
