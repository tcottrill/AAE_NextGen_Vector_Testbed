// -----------------------------------------------------------------------------
// bg_renderer.cpp
// See header for usage. This file owns all GL objects and the texture.
// -----------------------------------------------------------------------------

#include "bg_renderer_simple.h"

#include <vector>
#include <algorithm>
#include <string>
#include <cstdio>
#include <cstring>

#include "sys_texture.h"   // TEX, TextureInfo, TEX::UseTextureUnit
#include "shader_util.h"   // CompileShader, LinkShaderProgram
#include "sys_log.h"       // LOG_INFO, LOG_ERROR
#include "path_helper.h"   // getpathM

// Internal renderer state
namespace {
	struct BGState {
		std::string baseDir;   // Base directory for images (default "data")
		TEX* tex = nullptr;

		GLuint program = 0;    // Linked shader program
		GLuint vao = 0;        // VAO for the background quad
		GLuint vbo = 0;        // VBO with interleaved positions and UVs

		GLint uScreenLoc = -1; // Uniform location for screen size
		GLint uTexLoc = -1; // Uniform location for sampler2D

		int texW = 0;          // Cached texture width
		int texH = 0;          // Cached texture height
		bool initialized = false;
	} g_bg;

	// Minimal GLSL for a textured screen quad in pixel space.
	// aPos is in pixel coordinates relative to bottom-left of the render target.
	// We convert to clip space using uScreen (screen width/height in pixels).
	static const char* kVS = R"(#version 330 core
layout (location = 0) in vec2 aPosPx;   // pixel coords
layout (location = 1) in vec2 aUV;      // 0..1
uniform vec2 uScreen;                    // (screenW, screenH) in pixels
out vec2 vUV;
void main() {
    // Map pixel coordinates to NDC:
    // NDC.x = (x / screenW) * 2 - 1
    // NDC.y = (y / screenH) * 2 - 1
    vec2 ndc = (aPosPx / uScreen) * 2.0 - 1.0;
    vUV = aUV;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)";

	static const char* kFS = R"(#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uTex;
void main() {
    fragColor = texture(uTex, vUV);
}
)";
}

// -----------------------------------------------------------------------------
// makeProgram
// Compiles and links the simple textured quad program.
// -----------------------------------------------------------------------------
static bool makeProgram() {
	GLuint vs = CompileShader(GL_VERTEX_SHADER, kVS, "BG VS");
	GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kFS, "BG FS");
	g_bg.program = LinkShaderProgram(vs, fs);
	if (!g_bg.program) return false;

	g_bg.uScreenLoc = glGetUniformLocation(g_bg.program, "uScreen");
	g_bg.uTexLoc = glGetUniformLocation(g_bg.program, "uTex");
	return true;
}

// -----------------------------------------------------------------------------
// buildQuad
// Creates VAO/VBO for a 6-vertex tri-list quad. UVs are constant (0..1).
// Positions will be updated per draw call in pixel space.
// Layout per-vertex: [px, py, u, v] (all floats).
// -----------------------------------------------------------------------------
static void buildQuad() {
	glCreateVertexArrays(1, &g_bg.vao);
	glCreateBuffers(1, &g_bg.vbo);

	const size_t stride = sizeof(float) * 4;
	const size_t vertCount = 6;
	const size_t bytes = stride * vertCount;

	std::vector<float> initData(vertCount * 4, 0.0f);

	// UV template
	const float uv[6][2] = {
		{0,0}, {1,0}, {1,1},
		{1,1}, {0,1}, {0,0}
	};
	for (int i = 0; i < 6; ++i) {
		initData[i * 4 + 2] = uv[i][0];
		initData[i * 4 + 3] = uv[i][1];
	}

	glNamedBufferData(g_bg.vbo, bytes, initData.data(), GL_DYNAMIC_DRAW);

	glVertexArrayVertexBuffer(g_bg.vao, 0, g_bg.vbo, 0, (GLsizei)stride);
	glEnableVertexArrayAttrib(g_bg.vao, 0);
	glEnableVertexArrayAttrib(g_bg.vao, 1);
	glVertexArrayAttribFormat(g_bg.vao, 0, 2, GL_FLOAT, GL_FALSE, 0);
	glVertexArrayAttribFormat(g_bg.vao, 1, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 2);
	glVertexArrayAttribBinding(g_bg.vao, 0, 0);
	glVertexArrayAttribBinding(g_bg.vao, 1, 0);

	LOG_INFO("BG: Quad built (vao=%u vbo=%u).", g_bg.vao, g_bg.vbo);
}

// -----------------------------------------------------------------------------
// updatePositionsFromRectPx
// Updates VBO positions for an explicit rectangle in pixel space.
// Inputs:
//   leftPx, bottomPx, rightPx, topPx  in pixel coordinates
// Assumes bottom-left origin and Y-up. If your rendering origin is top-left,
// we can add an option to flip Y, but for now we keep the standard bottom-left.
// -----------------------------------------------------------------------------
static void updatePositionsFromRectPx(float leftPx, float bottomPx,
	float rightPx, float topPx)
{
	if (rightPx < leftPx) std::swap(rightPx, leftPx);
	if (topPx < bottomPx) std::swap(topPx, bottomPx);

	// Tri list positions (pixel space), matching the UV layout.
	const float positions[6][2] = {
		{leftPx,  bottomPx}, {rightPx, bottomPx}, {rightPx, topPx},
		{rightPx, topPx},    {leftPx,  topPx},    {leftPx,  bottomPx}
	};

	float mapped[6 * 4];
	for (int i = 0; i < 6; ++i) {
		mapped[i * 4 + 0] = positions[i][0];
		mapped[i * 4 + 1] = positions[i][1];
		static const float uv[6][2] = {
			{0,0}, {1,0}, {1,1},
			{1,1}, {0,1}, {0,0}
		};
		mapped[i * 4 + 2] = uv[i][0];
		mapped[i * 4 + 3] = uv[i][1];
	}

	glNamedBufferSubData(g_bg.vbo, 0, sizeof(mapped), mapped);
}

// -----------------------------------------------------------------------------
// drawBoundQuad
// Issues the GL draw for the current VBO contents using the loaded texture.
// Assumes: positions updated; uScreen set by caller prior to this.
// -----------------------------------------------------------------------------
static void drawBoundQuad() {
	glUseProgram(g_bg.program);

	// Bind texture on unit 0 and set sampler.
	if (g_bg.tex) {
		g_bg.tex->UseTextureUnit(0);
	}
	if (g_bg.uTexLoc >= 0) {
		glUniform1i(g_bg.uTexLoc, 0);
	}

	glDisable(GL_DEPTH_TEST);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	glBindVertexArray(g_bg.vao);
	glDrawArrays(GL_TRIANGLES, 0, 6);

	glBindVertexArray(0);
	glUseProgram(0);
}

// Public API
// -----------------------------------------------------------------------------

bool BG_Init(const char* baseDir) {
	if (g_bg.initialized) {
		LOG_INFO("BG_Init called twice; ignoring.");
		return true;
	}

	g_bg.baseDir = (baseDir && *baseDir) ? baseDir : "data";

	if (!makeProgram()) {
		LOG_ERROR("BG_Init: shader program failed.");
		return false;
	}

	buildQuad();

	// No texture yet.
	g_bg.tex = nullptr;
	g_bg.texW = g_bg.texH = 0;
	g_bg.initialized = true;

	LOG_INFO("BG_Init OK (baseDir=%s).", g_bg.baseDir.c_str());
	return true;
}

bool BG_Load(const char* filename, int textureFilter) {
	if (!g_bg.initialized) {
		LOG_ERROR("BG_Load called before BG_Init.");
		return false;
	}
	if (!filename || !*filename) {
		LOG_ERROR("BG_Load: invalid filename.");
		return false;
	}

	// Resolve "<exe>/<baseDir>/<filename>".
	std::string full = getpathM(g_bg.baseDir.c_str(), filename);

	// Dispose any previous texture.
	delete g_bg.tex;
	g_bg.tex = nullptr;
	g_bg.texW = g_bg.texH = 0;

	try {
		g_bg.tex = new TEX(full, "", textureFilter, true);
	}
	catch (...) {
		g_bg.tex = nullptr;
	}

	if (!g_bg.tex) {
		LOG_ERROR("BG_Load: allocation failed for %s", full.c_str());
		return false;
	}

	TextureInfo info = g_bg.tex->GetInfo();
	if (!info.loaded) {
		LOG_ERROR("BG_Load: failed to load %s", full.c_str());
		delete g_bg.tex;
		g_bg.tex = nullptr;
		return false;
	}

	g_bg.texW = info.width;
	g_bg.texH = info.height;

	LOG_INFO("BG_Load OK: %s (%dx%d)", full.c_str(), g_bg.texW, g_bg.texH);
	return true;
}

void BG_Render(int screenW, int screenH) {
	if (!g_bg.initialized || !g_bg.program || !g_bg.vao || !g_bg.vbo) {
		LOG_ERROR("BG_Render: not initialized.");
		return;
	}
	if (!g_bg.tex) {
		// Nothing to draw; allowed.
		return;
	}
	if (screenW <= 0 || screenH <= 0) {
		LOG_ERROR("BG_Render: invalid screen size.");
		return;
	}

	// Set screen size uniform for pixel-to-NDC conversion.
	glUseProgram(g_bg.program);
	if (g_bg.uScreenLoc >= 0) {
		glUniform2f(g_bg.uScreenLoc, (float)screenW, (float)screenH);
	}
	glUseProgram(0);

	// Native-size centered rectangle in pixel space.
	const float left = (screenW - g_bg.texW) * 0.5f;
	const float right = left + g_bg.texW;
	const float bottom = (screenH - g_bg.texH) * 0.5f;
	const float top = bottom + g_bg.texH;

	updatePositionsFromRectPx(left, bottom, right, top);
	drawBoundQuad();
}

void BG_RenderToCenter(float centerX, float centerY, float width, float height,
	int screenW, int screenH)
{
	if (!g_bg.initialized || !g_bg.program || !g_bg.vao || !g_bg.vbo) {
		LOG_ERROR("BG_RenderToCenter: not initialized.");
		return;
	}
	if (!g_bg.tex) {
		// Nothing to draw; allowed.
		return;
	}
	if (screenW <= 0 || screenH <= 0 || width <= 0.0f || height <= 0.0f) {
		LOG_ERROR("BG_RenderToCenter: invalid inputs.");
		return;
	}

	// Set screen size uniform once per call.
	glUseProgram(g_bg.program);
	if (g_bg.uScreenLoc >= 0) {
		glUniform2f(g_bg.uScreenLoc, (float)screenW, (float)screenH);
	}
	glUseProgram(0);

	const float halfW = width * 0.5f;
	const float halfH = height * 0.5f;

	const float left = centerX - halfW;
	const float right = centerX + halfW;
	const float bottom = centerY - halfH;
	const float top = centerY + halfH;

	updatePositionsFromRectPx(left, bottom, right, top);
	drawBoundQuad();
}

void BG_RenderToCenter(const Vec2& center, const Vec2& size,
	int screenW, int screenH)
{
	BG_RenderToCenter(center.x, center.y, size.x, size.y, screenW, screenH);
}

void BG_Shutdown() {
	if (g_bg.vbo) { glDeleteBuffers(1, &g_bg.vbo); g_bg.vbo = 0; }
	if (g_bg.vao) { glDeleteVertexArrays(1, &g_bg.vao); g_bg.vao = 0; }
	if (g_bg.program) { glDeleteProgram(g_bg.program); g_bg.program = 0; }

	delete g_bg.tex;
	g_bg.tex = nullptr;

	g_bg.texW = g_bg.texH = 0;
	g_bg.baseDir.clear();
	g_bg.initialized = false;

	LOG_INFO("BG_Shutdown complete.");
}
