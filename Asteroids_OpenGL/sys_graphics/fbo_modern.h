#pragma once
// ============================================================================
// fbo_modern.h
// Modern FBO wrapper supporting non-MSAA and MSAA paths, with optional MRT.
// Provides Begin/End render pass helpers, texture binding for post passes,
// and explicit MSAA resolve into non-MSAA textures (including MRT).
//
// All comments intentionally avoid Unicode characters.
// ============================================================================

#include <cstdint>
#include "framework.h" 
#include "sys_gl.h"

// ----------------------------------------------------------------------------
// fboFilter
// Requested sampling filter for color textures.
// The constructor maps these to GL min/mag filters and may enable mipmaps.
//   Nearest   : GL_NEAREST for min/mag
//   Linear    : GL_LINEAR  for min/mag
//   Trilinear : GL_LINEAR_MIPMAP_LINEAR for min, GL_LINEAR for mag
// ----------------------------------------------------------------------------
enum class fboFilter {
    Nearest = 0,
    Linear = 1,
    Trilinear = 2
};

// ----------------------------------------------------------------------------
// multifbo
// A simple framebuffer wrapper that can be created as either:
//   - Non-MSAA: color textures (one or two) plus depth texture.
//   - MSAA    : color/depth renderbuffers, with a companion resolve FBO that
//               holds non-MSAA 2D textures for sampling in post passes.
//
// Key features:
//   - Begin()/End() manage draw buffers and allow binding a next FBO on End().
//   - BindTexture() binds color/depth or resolved textures (for MSAA).
//   - ResolveToTexture() resolves MSAA color attachments into 2D textures and
//     supports true MRT with per-target read buffers.
//   - Deferred mipmap generation: if Trilinear is requested, mips are only
//     generated when content actually changes, not on every bind.
// ----------------------------------------------------------------------------
class multifbo
{
public:
    // Constructor
    multifbo(int width, int height, int num_buffers, int num_samples, fboFilter filter);
    // Destructor
    ~multifbo();

    // Render pass control
    void Begin();
    void End(GLuint nextFBO = 0);
    void BindFBOOnly();

    // Sampling and resolve
    void BindTexture(short index, short textureUnit = 0);
    void ResolveToTexture();

    // Lifetime and queries
    void   Resize(int newWidth, int newHeight);
    GLuint GetTexture(int index) const;         // non-MSAA: -1 depth, 0 color0, 1 color1
    GLuint GetResolvedTexture(int index) const; // MSAA: 0 color0, 1 color1
    GLuint GetFBO() const { return frameBufID; }
    int    CheckFBOStatus();

private:
    // Dimensions
    GLsizei iWidth = 0;
    GLsizei iHeight = 0;

    // Requested configuration
    int numSamples = 0;  // 0 = non-MSAA, >0 = MSAA sample count
    int numBuffers = 0;  // 1 or 2

    // Effective GL filter modes derived from fboFilter
    // iMinFilter may be GL_LINEAR_MIPMAP_LINEAR for Trilinear requests.
    GLint iMinFilter = GL_NEAREST;
    GLint iMagFilter = GL_NEAREST;

    // Primary FBO used for rendering
    GLuint frameBufID = 0;

    // Non-MSAA attachments (textures) when numSamples == 0
    GLuint colorTexID0 = 0;
    GLuint colorTexID1 = 0;
    GLuint depthTexID = 0;

    // MSAA attachments (renderbuffers) when numSamples > 0
    // colorBufID0 is attachment 0, colorBufID1 (optional) is attachment 1.
    GLuint colorBufID = 0;  // attachment 0
    GLuint colorBufID1 = 0;  // attachment 1 (optional)
    GLuint depthBufID = 0;

    // Resolve FBO and textures when numSamples > 0
    GLuint resolveFBO = 0;
    GLuint resolveTexID0 = 0;
    GLuint resolveTexID1 = 0;

    // Deferred mipmap flags
    bool mipmapDirty0 = false;
    bool mipmapDirty1 = false;
};
