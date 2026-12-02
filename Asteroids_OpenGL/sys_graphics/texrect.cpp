// ----------------------------------------------------------------------------
// texrect.cpp
//
// Robust VAO+VBO+EBO implementation for a screen-aligned textured rectangle.
// Builds a pixel-space quad that preserves a target aspect ratio within the
// window, maps it with an orthographic matrix to NDC, and draws with a small
// shader pair (330 core). No client arrays are used.
// ----------------------------------------------------------------------------

#include "texrect.h"

// Build an OpenGL-style orthographic matrix mapping [l..r]x[b..t] pixels -> NDC.
// Column-major layout for glUniformMatrix4fv.
static void BuildOrtho(float l, float r, float b, float t, float* out16 /*column-major*/) {
    const float rl = 1.0f / (r - l);
    const float tb = 1.0f / (t - b);
    out16[0] = 2.0f * rl; out16[4] = 0.0f;       out16[8] = 0.0f;        out16[12] = -(r + l) * rl;
    out16[1] = 0.0f;      out16[5] = 2.0f * tb;  out16[9] = 0.0f;        out16[13] = -(t + b) * tb;
    out16[2] = 0.0f;      out16[6] = 0.0f;       out16[10] = -1.0f;       out16[14] = 0.0f;
    out16[3] = 0.0f;      out16[7] = 0.0f;       out16[11] = 0.0f;        out16[15] = 1.0f;
}

Rect2::Rect2(int screen_width, int screen_height, float aspectRatio, int rotated) {
    // Shader sources (330 core)
    static const char* vs_src = R"(
        #version 330 core
        layout(location=0) in vec2 a_position;
        layout(location=1) in vec2 a_texcoord;
        uniform mat4 uMVP;
        out vec2 v_texcoord;
        void main(){
            gl_Position = uMVP * vec4(a_position, 0.0, 1.0);
            v_texcoord = a_texcoord;
        })";

    static const char* fs_src = R"(
        #version 330 core
        in vec2 v_texcoord;
        layout(location=0) out vec4 outCol;
        uniform sampler2D u_texture; // expects GL_TEXTURE0
        void main(){
            outCol = texture(u_texture, v_texcoord);
        })";

    GLuint vs = CompileShader(GL_VERTEX_SHADER, vs_src, "Rect2 VS");
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fs_src, "Rect2 FS");
    prog_ = LinkShaderProgram(vs, fs);

    pos_loc_ = glGetAttribLocation(prog_, "a_position");
    texcoord_loc_ = glGetAttribLocation(prog_, "a_texcoord");
    sampler_loc_ = glGetUniformLocation(prog_, "u_texture");
    mvp_loc_ = glGetUniformLocation(prog_, "uMVP");

    glUseProgram(prog_);
    if (sampler_loc_ >= 0) glUniform1i(sampler_loc_, 0); // bind sampler to unit 0 once
    glUseProgram(0);

    createGLObjects();

    if (!prog_ || pos_loc_ < 0 || texcoord_loc_ < 0 || sampler_loc_ < 0 || mvp_loc_ < 0) {
        LOG_ERROR("Rect2: shader/link or attrib/uniform lookup failed (prog=%u, pos=%d, uv=%d, samp=%d, mvp=%d)",
            (unsigned)prog_, pos_loc_, texcoord_loc_, sampler_loc_, mvp_loc_);
    }
    else {
        LOG_INFO("Rect2 shader program initialized");
    }

    // Cache size and build initial quad
    sw_ = screen_width;
    sh_ = screen_height;
    UpdateScreenRect(screen_width, screen_height, aspectRatio, rotated);
}

Rect2::~Rect2() {
    destroyGLObjects();
    if (prog_) {
        glDeleteProgram(prog_);
        LOG_INFO("Rect2 shader program deleted");
        prog_ = 0;
    }
}

void Rect2::createGLObjects() {
    // Create VAO, VBO, EBO and set static index data
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glGenBuffers(1, &ebo_);

    glBindVertexArray(vao_);

    // Index buffer (two triangles)
    static const GLushort indices[6] = { 0, 1, 2, 2, 3, 0 };
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);

    // Allocate vertex buffer (interleaved x,y,u,v) for 4 verts, data filled per Render
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(cpuInterleaved_), nullptr, GL_DYNAMIC_DRAW);

    // Vertex layout: a_position (location 0), a_texcoord (location 1)
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 4, (const void*)(0));

    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 4, (const void*)(sizeof(float) * 2));

    glBindVertexArray(0);
}

void Rect2::destroyGLObjects() {
    if (ebo_) { glDeleteBuffers(1, &ebo_); ebo_ = 0; }
    if (vbo_) { glDeleteBuffers(1, &vbo_); vbo_ = 0; }
    if (vao_) { glDeleteVertexArrays(1, &vao_); vao_ = 0; }
}

void Rect2::updateGPUVertexData(float scaley) {
    // Pack CPU interleaved array [x,y,u,v]*4 with top edge scaled by scaley.
    cpuInterleaved_[0] = verts_[0].x;              // BL
    cpuInterleaved_[1] = verts_[0].y;
    cpuInterleaved_[2] = verts_[0].tx;
    cpuInterleaved_[3] = verts_[0].ty;

    cpuInterleaved_[4] = verts_[1].x;              // TL (scaled)
    cpuInterleaved_[5] = verts_[1].y * scaley;
    cpuInterleaved_[6] = verts_[1].tx;
    cpuInterleaved_[7] = verts_[1].ty;

    cpuInterleaved_[8] = verts_[2].x;              // TR (scaled)
    cpuInterleaved_[9] = verts_[2].y * scaley;
    cpuInterleaved_[10] = verts_[2].tx;
    cpuInterleaved_[11] = verts_[2].ty;

    cpuInterleaved_[12] = verts_[3].x;              // BR
    cpuInterleaved_[13] = verts_[3].y;
    cpuInterleaved_[14] = verts_[3].tx;
    cpuInterleaved_[15] = verts_[3].ty;

    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(cpuInterleaved_), cpuInterleaved_);
}

void Rect2::Render(float scaley) {
    if (!prog_ || !vao_) return;

    // Defensive, presentation-friendly state
    GLboolean wasDepth = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasCull = glIsEnabled(GL_CULL_FACE);
    GLboolean wasBlend = glIsEnabled(GL_BLEND);
    GLboolean wasSciss = glIsEnabled(GL_SCISSOR_TEST);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);

    // Upload vertex data for this frame (accounts for scaley)
    updateGPUVertexData(scaley);

    // Program + VAO + uniforms
    glUseProgram(prog_);
    glBindVertexArray(vao_);

    if (mvp_loc_ >= 0) {
        float mvp[16];
        BuildOrtho(0.0f, (float)sw_, 0.0f, (float)sh_, mvp);
        glUniformMatrix4fv(mvp_loc_, 1, GL_FALSE, mvp);
    }

    // Draw
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (const void*)0);

    // Cleanup
    glBindVertexArray(0);
    glUseProgram(0);

    if (wasDepth) glEnable(GL_DEPTH_TEST);
    if (wasCull)  glEnable(GL_CULL_FACE);
    if (wasBlend) glEnable(GL_BLEND);
    if (wasSciss) glEnable(GL_SCISSOR_TEST);
}

void Rect2::UpdateScreenRect(int screen_width, int screen_height, float aspectRatio, int rotated) {
    sw_ = screen_width;
    sh_ = screen_height;

    // UV layouts for 4 rotation modes: normal, rotate right, rotate left, flip
    // (8 floats per mode: u0,v0, u1,v1, u2,v2, u3,v3)
    const float indices[32] = {
        // 0: normal
        0.0f, 0.0f,   0.0f, 1.0f,   1.0f, 1.0f,   1.0f, 0.0f,
        // 1: rotate right
        1.0f, 0.0f,   0.0f, 0.0f,   0.0f, 1.0f,   1.0f, 1.0f,
        // 2: rotate left
        0.0f, 1.0f,   1.0f, 1.0f,   1.0f, 0.0f,   0.0f, 0.0f,
        // 3: flip
        1.0f, 1.0f,   1.0f, 0.0f,   0.0f, 0.0f,   0.0f, 1.0f
    };

    LOG_INFO("Screen size: %d x %d aspect %f", screen_width, screen_height, aspectRatio);

    if (aspectRatio <= 0.0f) {
        LOG_INFO("Invalid aspect ratio: %f. Defaulting to 4:3.", aspectRatio);
        aspectRatio = 4.0f / 3.0f;
    }

    if (rotated) {
        aspectRatio = 1.0f / aspectRatio;
    }

    // Compute letterbox/pillarbox rectangle
    float used_width = (float)screen_height * aspectRatio;
    float used_height = (float)screen_height;
    float xadj = 0.0f, yadj = 0.0f;

    if (used_width > (float)screen_width) {
        used_width = (float)screen_width;
        used_height = used_width / aspectRatio;
        yadj = ((float)screen_height - used_height) * 0.5f;
    }
    else {
        xadj = ((float)screen_width - used_width) * 0.5f;
    }

    LOG_INFO("Target width: %f", used_width);
    LOG_INFO("X adjustment: %f", xadj);
    LOG_INFO("Y adjustment: %f", yadj);

    const int v = 8 * (rotated & 3);

    BottomLeft(xadj, yadj, indices[v + 0], indices[v + 1]);
    TopLeft(xadj, yadj + used_height, indices[v + 2], indices[v + 3]);
    TopRight(xadj + used_width, yadj + used_height, indices[v + 4], indices[v + 5]);
    BottomRight(xadj + used_width, yadj, indices[v + 6], indices[v + 7]);

    LOG_INFO("BL: (%f, %f)", xadj, yadj);
    LOG_INFO("TL: (%f, %f)", xadj, yadj + used_height);
    LOG_INFO("TR: (%f, %f)", xadj + used_width, yadj + used_height);
    LOG_INFO("BR: (%f, %f)", xadj + used_width, yadj);
}

void Rect2::BottomLeft(float x, float y, float tx, float ty) { SetVertex(0, x, y, tx, ty); }
void Rect2::TopLeft(float x, float y, float tx, float ty) { SetVertex(1, x, y, tx, ty); }
void Rect2::TopRight(float x, float y, float tx, float ty) { SetVertex(2, x, y, tx, ty); }
void Rect2::BottomRight(float x, float y, float tx, float ty) { SetVertex(3, x, y, tx, ty); }

void Rect2::SetVertex(int idx, float x, float y, float tx, float ty) {
    if (idx < 0 || idx > 3) return;
    verts_[idx].x = x;
    verts_[idx].y = y;
    verts_[idx].tx = tx;
    verts_[idx].ty = ty;
}
