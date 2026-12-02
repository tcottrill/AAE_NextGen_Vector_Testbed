// screen_quad_gl4.h
// Fullscreen textured quad (OpenGL 4+ core).
// Uses shader_util.h CompileShader + LinkShaderProgram.
// ASCII-only comments.

#pragma once

#include <stdint.h>
#include "sys_gl.h"
#include "sys_log.h"
#include "shader_util.h"

struct ScreenQuadGL4
{
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint program = 0;
    GLint  uTexLoc = -1;

    // -----------------------------------------------------------------------------
    // Init
    // Creates VAO/VBO and compiles the shader program.
    //
    // Returns:
    //   true on success, false on failure.
    // -----------------------------------------------------------------------------
    bool Init()
    {
        if (program != 0)
            return true;

        // Simple passthrough shaders. Draws the texture as-is.
        // If your textures are upside down, flip vUV.y in the VS or FS.
        static const char* kVS = R"GLSL(
#version 430 core
layout(location=0) in vec2 aPos;
layout(location=1) in vec2 aUV;
out vec2 vUV;
void main()
{
    vUV = aUV;
    gl_Position = vec4(aPos.xy, 0.0, 1.0);
}
)GLSL";

        static const char* kFS = R"GLSL(
#version 430 core
in vec2 vUV;
layout(location=0) out vec4 oColor;
uniform sampler2D uTex;
void main()
{
    oColor = texture(uTex, vUV);
}
)GLSL";

        GLuint vs = CompileShader(GL_VERTEX_SHADER, kVS, "ScreenQuadVS");
        GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kFS, "ScreenQuadFS");
        if (vs == 0 || fs == 0)
        {
            if (vs) glDeleteShader(vs);
            if (fs) glDeleteShader(fs);
            return false;
        }

        program = LinkShaderProgram(vs, fs);
        if (program == 0)
            return false;

        uTexLoc = glGetUniformLocation(program, "uTex");

        // Fullscreen quad in clip space using two triangles.
        // Vertex format: pos.xy, uv.xy
        // UVs are (0,0) bottom-left -> (1,1) top-right.
        const float verts[] =
        {
            // tri 1
            -1.0f, -1.0f,  0.0f, 0.0f,
             1.0f, -1.0f,  1.0f, 0.0f,
             1.0f,  1.0f,  1.0f, 1.0f,
             // tri 2
              1.0f,  1.0f,  1.0f, 1.0f,
             -1.0f,  1.0f,  0.0f, 1.0f,
             -1.0f, -1.0f,  0.0f, 0.0f,
        };

        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);

        glGenBuffers(1, &vbo);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof(verts), verts, GL_STATIC_DRAW);

        glEnableVertexAttribArray(0); // aPos
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), (void*)0);

        glEnableVertexAttribArray(1); // aUV
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), (void*)(2 * sizeof(float)));

        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);

        return true;
    }

    // -----------------------------------------------------------------------------
    // Shutdown
    // Releases GL resources.
    // -----------------------------------------------------------------------------
    void Shutdown()
    {
        if (vbo) { glDeleteBuffers(1, &vbo); vbo = 0; }
        if (vao) { glDeleteVertexArrays(1, &vao); vao = 0; }
        if (program) { glDeleteProgram(program); program = 0; }
        uTexLoc = -1;
    }

    // -----------------------------------------------------------------------------
    // Render
    // Draws texId fullscreen to the currently bound framebuffer.
    //
    // Parameters:
    //   texId - GL texture object name (GL_TEXTURE_2D)
    //   fbW   - framebuffer width  (glViewport)
    //   fbH   - framebuffer height (glViewport)
    // -----------------------------------------------------------------------------
    void Render(GLuint texId, int fbW, int fbH)
    {
        Render(texId, 0, 0, fbW, fbH);
    }

    // Draws texId into the viewport rectangle (x, y, w, h) of the bound framebuffer.
    void Render(GLuint texId, int x, int y, int w, int h)
    {
        if (!program || !vao || texId == 0)
            return;

        glViewport(x, y, w, h);

        // Typical "present" state.
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);

        // If your pipeline expects blending, enable it here.
        // Otherwise keep it off for a pure blit.
        glDisable(GL_BLEND);

        glUseProgram(program);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texId);
        if (uTexLoc >= 0)
            glUniform1i(uTexLoc, 0);

        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glBindVertexArray(0);

        glBindTexture(GL_TEXTURE_2D, 0);
        glUseProgram(0);
    }
};
