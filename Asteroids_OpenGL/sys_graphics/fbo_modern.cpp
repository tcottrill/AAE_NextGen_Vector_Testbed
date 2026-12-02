#include "fbo_modern.h"
#include "sys_log.h"

// -----------------------------------------------------------------------------
// multifbo::CheckFBOStatus
// Call while the desired FBO is bound to verify completeness.
// Returns GL_FRAMEBUFFER_COMPLETE on success and logs status otherwise.
// -----------------------------------------------------------------------------
int multifbo::CheckFBOStatus()
{
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    switch (status) {
    case GL_FRAMEBUFFER_COMPLETE:                 LOG_INFO("Framebuffer complete."); break;
    case GL_FRAMEBUFFER_UNDEFINED:                LOG_INFO("Framebuffer undefined."); break;
    case GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT:    LOG_INFO("Framebuffer incomplete attachment."); break;
    case GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT: LOG_INFO("Framebuffer missing attachment."); break;
    case GL_FRAMEBUFFER_INCOMPLETE_DRAW_BUFFER:   LOG_INFO("Framebuffer incomplete draw buffer."); break;
    case GL_FRAMEBUFFER_INCOMPLETE_READ_BUFFER:   LOG_INFO("Framebuffer incomplete read buffer."); break;
    case GL_FRAMEBUFFER_UNSUPPORTED:              LOG_INFO("Framebuffer unsupported."); break;
    case GL_FRAMEBUFFER_INCOMPLETE_MULTISAMPLE:   LOG_INFO("Framebuffer incomplete multisample."); break;
    case GL_FRAMEBUFFER_INCOMPLETE_LAYER_TARGETS: LOG_INFO("Framebuffer incomplete layer targets."); break;
    default:                                      LOG_INFO("Framebuffer unknown error: 0x%X", status); break;
    }
    return (int)status;
}

// -----------------------------------------------------------------------------
// Constructor
// Creates non-MSAA or MSAA FBO with up to two color outputs.
// In MSAA mode, also creates a resolve FBO with 2D textures for sampling.
// -----------------------------------------------------------------------------
multifbo::multifbo(int width, int height, int num_buffers, int num_samples, fboFilter filter)
{
    // Dimensions
    iWidth = (width > 0) ? width : 1;
    iHeight = (height > 0) ? height : 1;

    // Clamp color target count to [1..2]
    numBuffers = (num_buffers < 1) ? 1 : ((num_buffers > 2) ? 2 : num_buffers);

    // Filter selection
    switch (filter) {
    case fboFilter::Nearest:   iMinFilter = GL_NEAREST;               iMagFilter = GL_NEAREST; break;
    case fboFilter::Linear:    iMinFilter = GL_LINEAR;                iMagFilter = GL_LINEAR;  break;
    case fboFilter::Trilinear: iMinFilter = GL_LINEAR_MIPMAP_LINEAR;  iMagFilter = GL_LINEAR;  break;
    default:                   iMinFilter = GL_LINEAR;                iMagFilter = GL_LINEAR;  break;
    }

    // MSAA sample count clamp
    numSamples = (num_samples < 0) ? 0 : num_samples;
    if (numSamples > 0) {
        GLint maxSamples = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
        if (maxSamples <= 0) {
            LOG_INFO("GL_MAX_SAMPLES reported 0; disabling MSAA.");
            numSamples = 0;
        }
        else if (numSamples > maxSamples) {
            LOG_INFO("Requested MSAA samples %d exceeds max supported %d. Clamping.", numSamples, maxSamples);
            numSamples = maxSamples;
        }
    }

    if (numSamples > 0) {
        // -----------------------------
        // MSAA path: use renderbuffers
        // -----------------------------

        // Create MSAA color renderbuffer for attachment 0
        glGenRenderbuffers(1, &colorBufID);
        glBindRenderbuffer(GL_RENDERBUFFER, colorBufID);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, numSamples, GL_RGBA8, iWidth, iHeight);

        // Optional MSAA color renderbuffer for attachment 1 (MRT)
        if (numBuffers > 1) {
            glGenRenderbuffers(1, &colorBufID1);
            glBindRenderbuffer(GL_RENDERBUFFER, colorBufID1);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, numSamples, GL_RGBA8, iWidth, iHeight);
        }

        // Create MSAA depth renderbuffer
        glGenRenderbuffers(1, &depthBufID);
        glBindRenderbuffer(GL_RENDERBUFFER, depthBufID);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, numSamples, GL_DEPTH_COMPONENT24, iWidth, iHeight);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);

        // Build the MSAA draw framebuffer and attach RBOs
        glGenFramebuffers(1, &frameBufID);
        glBindFramebuffer(GL_FRAMEBUFFER, frameBufID);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, colorBufID);
        if (numBuffers > 1 && colorBufID1 != 0) {
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_RENDERBUFFER, colorBufID1);
            const GLenum bufs2[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
            glDrawBuffers(2, bufs2);
        }
        else {
            const GLenum bufs1[1] = { GL_COLOR_ATTACHMENT0 };
            glDrawBuffers(1, bufs1);
        }
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthBufID);

        // Check MSAA FBO while bound
        CheckFBOStatus();

        // Create resolve textures for each color target
        glGenTextures(1, &resolveTexID0);
        glBindTexture(GL_TEXTURE_2D, resolveTexID0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, iMinFilter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, iMagFilter);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, iWidth, iHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

        if (numBuffers > 1) {
            glGenTextures(1, &resolveTexID1);
            glBindTexture(GL_TEXTURE_2D, resolveTexID1);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, iMinFilter);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, iMagFilter);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, iWidth, iHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        glBindTexture(GL_TEXTURE_2D, 0);

        // Build resolve FBO and attach resolve textures
        glGenFramebuffers(1, &resolveFBO);
        glBindFramebuffer(GL_FRAMEBUFFER, resolveFBO);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, resolveTexID0, 0);
        if (numBuffers > 1 && resolveTexID1 != 0) {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, resolveTexID1, 0);
            const GLenum dbufs2[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
            glDrawBuffers(2, dbufs2);
        }
        else {
            const GLenum dbufs1[1] = { GL_COLOR_ATTACHMENT0 };
            glDrawBuffers(1, dbufs1);
        }

        // Check resolve FBO while bound
        CheckFBOStatus();

        // Unbind
        glBindFramebuffer(GL_FRAMEBUFFER, 0);

        // Set mipmap-dirty if trilinear, so first bind can build mips lazily
        if (iMinFilter == GL_LINEAR_MIPMAP_LINEAR) {
            mipmapDirty0 = true;
            mipmapDirty1 = (numBuffers > 1);
        }
    }
    else {
        // -----------------------------
        // Non-MSAA path: use textures
        // -----------------------------

        // Color 0
        glGenTextures(1, &colorTexID0);
        glBindTexture(GL_TEXTURE_2D, colorTexID0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, iMinFilter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, iMagFilter);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, iWidth, iHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        if (iMinFilter == GL_LINEAR_MIPMAP_LINEAR) glGenerateMipmap(GL_TEXTURE_2D);

        // Color 1 (optional)
        if (numBuffers > 1) {
            glGenTextures(1, &colorTexID1);
            glBindTexture(GL_TEXTURE_2D, colorTexID1);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, iMinFilter);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, iMagFilter);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, iWidth, iHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            if (iMinFilter == GL_LINEAR_MIPMAP_LINEAR) glGenerateMipmap(GL_TEXTURE_2D);
        }
        glBindTexture(GL_TEXTURE_2D, 0);

        // Depth
        glGenTextures(1, &depthTexID);
        glBindTexture(GL_TEXTURE_2D, depthTexID);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, iWidth, iHeight, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
        glBindTexture(GL_TEXTURE_2D, 0);

        // Build draw FBO
        glGenFramebuffers(1, &frameBufID);
        glBindFramebuffer(GL_FRAMEBUFFER, frameBufID);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTexID0, 0);
        if (numBuffers > 1) {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, colorTexID1, 0);
            const GLenum bufs2[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
            glDrawBuffers(2, bufs2);
        }
        else {
            const GLenum bufs1[1] = { GL_COLOR_ATTACHMENT0 };
            glDrawBuffers(1, bufs1);
        }
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depthTexID, 0);

        // Check while bound
        CheckFBOStatus();
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
}

// -----------------------------------------------------------------------------
// Destructor
// Releases GL resources for both MSAA and non-MSAA paths.
// -----------------------------------------------------------------------------
multifbo::~multifbo()
{
    if (numSamples > 0) {
        // MSAA resources
        if (frameBufID)   glDeleteFramebuffers(1, &frameBufID);
        if (colorBufID)   glDeleteRenderbuffers(1, &colorBufID);
        if (colorBufID1)  glDeleteRenderbuffers(1, &colorBufID1);
        if (depthBufID)   glDeleteRenderbuffers(1, &depthBufID);
        if (resolveFBO)   glDeleteFramebuffers(1, &resolveFBO);
        if (resolveTexID0) glDeleteTextures(1, &resolveTexID0);
        if (resolveTexID1) glDeleteTextures(1, &resolveTexID1);

        frameBufID = resolveFBO = 0;
        colorBufID = colorBufID1 = depthBufID = 0;
        resolveTexID0 = resolveTexID1 = 0;
    }
    else {
        // Non-MSAA resources
        if (colorTexID0) glDeleteTextures(1, &colorTexID0);
        if (colorTexID1) glDeleteTextures(1, &colorTexID1);
        if (depthTexID)  glDeleteTextures(1, &depthTexID);
        if (frameBufID)  glDeleteFramebuffers(1, &frameBufID);

        colorTexID0 = colorTexID1 = depthTexID = frameBufID = 0;
    }
}

// -----------------------------------------------------------------------------
// multifbo::BindTexture
// Bind one of this FBO's textures to a texture unit. Optionally performs a
// deferred mipmap generation if the texture content changed since last time.
// -----------------------------------------------------------------------------
void multifbo::BindTexture(short index, short textureUnit)
{
    if (textureUnit < 0)  textureUnit = 0;
    if (textureUnit > 31) textureUnit = 31;

    GLuint texID = 0;

    if (numSamples > 0) {
        // MSAA: sample from resolve textures.
        switch (index) {
        case -1: texID = 0; break; // no depth resolve texture available by default
        case 0:  texID = resolveTexID0; break;
        case 1:  texID = resolveTexID1; break;
        default: return; // invalid index
        }
    }
    else {
        // Non-MSAA: bind the actual color/depth textures.
        switch (index) {
        case -1: texID = depthTexID;  break;
        case 0:  texID = colorTexID0; break;
        case 1:  texID = colorTexID1; break;
        default: return;
        }
    }

    glActiveTexture(GL_TEXTURE0 + textureUnit);
    glBindTexture(GL_TEXTURE_2D, texID);

    // Deferred mipmap generation to avoid doing it on every bind.
    if (iMinFilter == GL_LINEAR_MIPMAP_LINEAR && texID != 0) {
        bool needMips = false;
        if (index == 0) needMips = mipmapDirty0;
        else if (index == 1) needMips = mipmapDirty1;

        if (needMips) {
            glGenerateMipmap(GL_TEXTURE_2D);
            if (index == 0) mipmapDirty0 = false;
            if (index == 1) mipmapDirty1 = false;
        }
    }
}

// -----------------------------------------------------------------------------
// multifbo::Begin
// Bind the FBO and configure draw buffers based on MSAA and MRT state.
// -----------------------------------------------------------------------------
void multifbo::Begin()
{
    glBindFramebuffer(GL_FRAMEBUFFER, frameBufID);
    glViewport(0, 0, iWidth, iHeight);

    if (numSamples > 0) {
        if (numBuffers > 1 && colorBufID1 != 0) {
            const GLenum bufs2[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
            glDrawBuffers(2, bufs2);
        }
        else {
            const GLenum bufs1[1] = { GL_COLOR_ATTACHMENT0 };
            glDrawBuffers(1, bufs1);
        }
    }
    else {
        if (numBuffers > 1 && colorTexID1 != 0) {
            const GLenum bufs2[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
            glDrawBuffers(2, bufs2);
        }
        else {
            const GLenum bufs1[1] = { GL_COLOR_ATTACHMENT0 };
            glDrawBuffers(1, bufs1);
        }
    }
}

// -----------------------------------------------------------------------------
// multifbo::End
// Finish rendering into this FBO. Optionally bind a caller-specified next FBO.
// -----------------------------------------------------------------------------
void multifbo::End(GLuint nextFBO)
{
    if (numSamples > 0) {
        // MSAA resolve into the non-MSAA resolve textures.
        ResolveToTexture();
    }
    else {
        // Mark mipmaps dirty to avoid regenerating them every bind.
        if (iMinFilter == GL_LINEAR_MIPMAP_LINEAR) {
            if (numBuffers > 0) mipmapDirty0 = true;
            if (numBuffers > 1) mipmapDirty1 = true;
        }
    }

    // Hand control to the requested next FBO (0 = default backbuffer).
    glBindFramebuffer(GL_FRAMEBUFFER, nextFBO);
}

// -----------------------------------------------------------------------------
// multifbo::BindFBOOnly
// Bind the FBO and mirror Begin()'s draw buffer setup.
// -----------------------------------------------------------------------------
void multifbo::BindFBOOnly()
{
    glBindFramebuffer(GL_FRAMEBUFFER, frameBufID);
    glViewport(0, 0, iWidth, iHeight);

    if (numSamples > 0) {
        if (numBuffers > 1 && colorBufID1 != 0) {
            const GLenum bufs2[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
            glDrawBuffers(2, bufs2);
        }
        else {
            const GLenum bufs1[1] = { GL_COLOR_ATTACHMENT0 };
            glDrawBuffers(1, bufs1);
        }
    }
    else {
        if (numBuffers > 1 && colorTexID1 != 0) {
            const GLenum bufs2[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
            glDrawBuffers(2, bufs2);
        }
        else {
            const GLenum bufs1[1] = { GL_COLOR_ATTACHMENT0 };
            glDrawBuffers(1, bufs1);
        }
    }
}

// -----------------------------------------------------------------------------
// multifbo::Resize
// Recreate the FBO and all attachments with the new size.
// Preserves the original filter and buffer counts.
// -----------------------------------------------------------------------------
void multifbo::Resize(int newWidth, int newHeight)
{
    if (newWidth == iWidth && newHeight == iHeight)
        return;

    const int oldWidth = iWidth;
    const int oldHeight = iHeight;

    iWidth = (newWidth > 0) ? newWidth : 1;
    iHeight = (newHeight > 0) ? newHeight : 1;

    // Recreate by destroying and placement-new with the same config
    this->~multifbo();
    new (this) multifbo(iWidth, iHeight, numBuffers, numSamples,
        (iMinFilter == GL_LINEAR_MIPMAP_LINEAR) ? fboFilter::Trilinear :
        (iMinFilter == GL_LINEAR) ? fboFilter::Linear :
        fboFilter::Nearest);

    LOG_INFO("FBO resized from %dx%d to %dx%d", oldWidth, oldHeight, iWidth, iHeight);
}

// -----------------------------------------------------------------------------
// multifbo::ResolveToTexture
// Resolve MSAA color attachments into non-MSAA textures for post sampling.
// Supports true MRT with per-target read buffers.
// -----------------------------------------------------------------------------
void multifbo::ResolveToTexture()
{
    if (numSamples <= 0)
        return;

    // Bind MSAA FBO as READ and the resolve FBO as DRAW.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, frameBufID);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolveFBO);

    const int targets = (numBuffers > 2) ? 2 : ((numBuffers < 0) ? 0 : numBuffers);

    for (int i = 0; i < targets; ++i) {
        const GLenum readAttachment = (i == 0) ? GL_COLOR_ATTACHMENT0
            : GL_COLOR_ATTACHMENT1;
        const GLenum drawAttachment = readAttachment;

        // Verify destination texture exists
        const GLuint dstTex = (i == 0) ? resolveTexID0 : resolveTexID1;
        if (dstTex == 0)
            continue;

        // Point READ to MSAA color i and DRAW to resolve color i.
        glReadBuffer(readAttachment);
        glDrawBuffer(drawAttachment);

        // 1:1 blit, no scaling, color only.
        glBlitFramebuffer(
            0, 0, iWidth, iHeight,
            0, 0, iWidth, iHeight,
            GL_COLOR_BUFFER_BIT,
            GL_NEAREST
        );

        // Mark mipmaps dirty for deferred regeneration.
        if (iMinFilter == GL_LINEAR_MIPMAP_LINEAR) {
            if (i == 0) mipmapDirty0 = true;
            if (i == 1) mipmapDirty1 = true;
        }
    }

    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
}

// -----------------------------------------------------------------------------
// multifbo::GetTexture
// Retrieve a color or depth texture id in non-MSAA mode.
// Returns 0 in MSAA mode (textures live on the resolve FBO).
// -----------------------------------------------------------------------------
GLuint multifbo::GetTexture(int index) const
{
    if (numSamples > 0) return 0; // not available; use GetResolvedTexture
    switch (index) {
    case -1: return depthTexID;
    case  0: return colorTexID0;
    case  1: return colorTexID1;
    default: return 0;
    }
}

// -----------------------------------------------------------------------------
// multifbo::GetResolvedTexture
// Retrieve the resolved non-MSAA texture id for MSAA mode.
// -----------------------------------------------------------------------------
GLuint multifbo::GetResolvedTexture(int index) const
{
    if (numSamples <= 0) return 0;
    switch (index) {
    case 0: return resolveTexID0;
    case 1: return resolveTexID1;
    default: return 0;
    }
}
