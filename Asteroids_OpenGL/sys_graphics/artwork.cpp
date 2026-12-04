// -----------------------------------------------------------------------------
// artwork.cpp - Cabinet artwork (backdrop, overlay, shot sprite). See artwork.h.
// Copyright (C) 2025-2026 Tim Cottrill - GNU GPL v3 or later.
// -----------------------------------------------------------------------------
#include "artwork.h"
#include "sys_texture.h"
#include "sys_log.h"
#include "iniFile.h"
#include "aae_mame_driver.h"
#include "sys_fileio.h"
#include "stb_image.h"
#include "vk_renderer.h"
#include <cstdlib>
#include <memory>

// Where each layer comes from, per game (AAE asteroid_braze.cpp ART_LOAD lists).
struct ArtFile { const char* archive; const char* file; };
static const ArtFile kNone = { nullptr, nullptr };
static const ArtFile kShot = { "artwork\\custom.zip", "shot.png" };

static const struct {
	ArtFile backdrop, overlay, shot;
} k_gameArt[GAME_COUNT] = {
	{ kNone, kNone, kShot },                                          // asteroid
	{ { "artwork\\astdelux.zip", "astdelux.png" },
	  { "artwork\\custom.zip",   "astdelux_overlay.png" }, kShot },   // astdelux
	{ kNone, kNone, kNone },                                          // spacduel
	{ { "artwork\\solarq_aae.zip", "solarquest_backdrop.png" },
	  { "artwork\\solarq_aae.zip", "solarquest_overlay.png" },
	  { "artwork\\solarq_aae.zip", "cineshot.png" } },                // solarq
	{ kNone, kNone, kNone },                                          // starwars: no artwork
};

static std::unique_ptr<TEX> s_backdrop, s_overlay, s_shot;
static bool s_backdropOn = true, s_overlayOn = true, s_shotsTextured = true;

static GLuint s_prog = 0, s_vao = 0, s_vbo = 0;
static GLint  uTint = -1;

// Vulkan mode: the renderer owns the textures; this only knows which loaded.
static bool s_vulkan = false;
static bool s_vkHave[3] = { false, false, false };   // backdrop, overlay, shot

static const char* kVs = R"(
#version 330 core
layout(location=0) in vec2 aPos;
layout(location=1) in vec2 aUV;
out vec2 vUV;
void main(){ vUV = aUV; gl_Position = vec4(aPos, 0.0, 1.0); }
)";

static const char* kFs = R"(
#version 330 core
in vec2 vUV;
out vec4 frag;
uniform sampler2D uTex;
uniform vec4 uTint;
void main(){ frag = texture(uTex, vUV) * uTint; }
)";

static GLuint compile(GLenum type, const char* src)
{
	GLuint s = glCreateShader(type);
	glShaderSource(s, 1, &src, nullptr);
	glCompileShader(s);
	GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[2048]; GLsizei n = 0;
		glGetShaderInfoLog(s, sizeof(log), &n, log);
		LOG_ERROR("Artwork shader: %.*s", n, log);
		glDeleteShader(s);
		return 0;
	}
	return s;
}

bool art_init(bool vulkan)
{
	s_backdropOn    = get_config_int("main", "artwork", 1) != 0;
	s_overlayOn     = get_config_int("main", "overlay", 1) != 0;
	s_shotsTextured = get_config_int("main", "shots_textured", 1) != 0;

	s_vulkan = vulkan;
	if (vulkan) {
		LOG_INFO("Artwork (Vulkan): backdrop %s, overlay %s, shots %s", s_backdropOn ? "on" : "off",
			s_overlayOn ? "on" : "off", s_shotsTextured ? "textured" : "procedural");
		return true;
	}

	GLuint vs = compile(GL_VERTEX_SHADER, kVs), fs = compile(GL_FRAGMENT_SHADER, kFs);
	if (vs && fs) {
		s_prog = glCreateProgram();
		glAttachShader(s_prog, vs);
		glAttachShader(s_prog, fs);
		glLinkProgram(s_prog);
		GLint ok = 0; glGetProgramiv(s_prog, GL_LINK_STATUS, &ok);
		if (!ok) { LOG_ERROR("Artwork shader: link failed"); glDeleteProgram(s_prog); s_prog = 0; }
	}
	if (vs) glDeleteShader(vs);
	if (fs) glDeleteShader(fs);
	if (!s_prog) return false;

	glUseProgram(s_prog);
	glUniform1i(glGetUniformLocation(s_prog, "uTex"), 0);
	uTint = glGetUniformLocation(s_prog, "uTint");
	glUseProgram(0);

	// Full-viewport quad; the PNGs load bottom-up (TEX flips them), so v = 0 is the bottom.
	const float quad[] = {
		-1.f, -1.f, 0.f, 0.f,   1.f, -1.f, 1.f, 0.f,   1.f, 1.f, 1.f, 1.f,
		-1.f, -1.f, 0.f, 0.f,   1.f,  1.f, 1.f, 1.f,  -1.f, 1.f, 0.f, 1.f,
	};
	glGenVertexArrays(1, &s_vao);
	glGenBuffers(1, &s_vbo);
	glBindVertexArray(s_vao);
	glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	LOG_INFO("Artwork: backdrop %s, overlay %s, shots %s", s_backdropOn ? "on" : "off",
		s_overlayOn ? "on" : "off", s_shotsTextured ? "textured" : "procedural");
	return true;
}

void art_shutdown()
{
	s_backdrop.reset(); s_overlay.reset(); s_shot.reset();
	s_vkHave[0] = s_vkHave[1] = s_vkHave[2] = false;
	if (s_vbo) glDeleteBuffers(1, &s_vbo);
	if (s_vao) glDeleteVertexArrays(1, &s_vao);
	if (s_prog) glDeleteProgram(s_prog);
	s_vbo = s_vao = s_prog = 0;
}

static std::unique_ptr<TEX> load_layer(const ArtFile& f, const char* what)
{
	if (!f.file) return nullptr;
	std::unique_ptr<TEX> t(new TEX(f.file, f.archive, FILTER_MIPMAP_LINEAR));
	if (!t->GetTexID() || !t->GetInfo().loaded) {
		LOG_ERROR("Artwork: %s %s not found in %s; layer skipped", what, f.file, f.archive);
		return nullptr;
	}
	LOG_INFO("Artwork: %s %s from %s", what, f.file, f.archive);
	return t;
}

// Vulkan: decode as TEX does (RGBA8, flipped so v = 0 is the bottom row) and
// give the pixels to the renderer.
static bool load_layer_vk(int layer, const ArtFile& f, const char* what)
{
	if (!f.file) { vkr_art_set_layer(layer, nullptr, 0, 0); return false; }
	unsigned char* zipBuf = loadZip(f.archive, f.file);
	const size_t zsize = getLastZSize();
	unsigned char* px = nullptr;
	int w = 0, h = 0, comp = 0;
	if (zipBuf && zsize) {
		stbi_set_flip_vertically_on_load(true);
		px = stbi_load_from_memory(zipBuf, (int)zsize, &w, &h, &comp, STBI_rgb_alpha);
	}
	if (zipBuf) free(zipBuf);
	if (!px) {
		LOG_ERROR("Artwork: %s %s not found in %s; layer skipped", what, f.file, f.archive);
		vkr_art_set_layer(layer, nullptr, 0, 0);
		return false;
	}
	const bool ok = vkr_art_set_layer(layer, px, w, h);
	stbi_image_free(px);
	if (ok) LOG_INFO("Artwork: %s %s from %s (%dx%d, Vulkan)", what, f.file, f.archive, w, h);
	else LOG_ERROR("Artwork: %s %s could not be uploaded; layer skipped", what, f.file);
	return ok;
}

void art_load_game(int game)
{
	s_backdrop.reset(); s_overlay.reset(); s_shot.reset();
	if (s_vulkan) {
		const bool valid = (game >= 0 && game < GAME_COUNT);
		static const ArtFile none = { nullptr, nullptr };
		s_vkHave[0] = load_layer_vk(0, valid ? k_gameArt[game].backdrop : none, "backdrop");
		s_vkHave[1] = load_layer_vk(1, valid ? k_gameArt[game].overlay : none, "overlay");
		s_vkHave[2] = load_layer_vk(2, valid ? k_gameArt[game].shot : none, "shot");
		return;
	}
	if (game < 0 || game >= GAME_COUNT) return;
	s_backdrop = load_layer(k_gameArt[game].backdrop, "backdrop");
	s_overlay  = load_layer(k_gameArt[game].overlay, "overlay");
	s_shot     = load_layer(k_gameArt[game].shot, "shot");
}

bool art_get_backdrop_enabled() { return s_backdropOn; }
void art_set_backdrop_enabled(bool on) { s_backdropOn = on; set_config_int("main", "artwork", on ? 1 : 0); }
bool art_get_overlay_enabled() { return s_overlayOn; }
void art_set_overlay_enabled(bool on) { s_overlayOn = on; set_config_int("main", "overlay", on ? 1 : 0); }
bool art_get_shots_textured() { return s_shotsTextured; }
void art_set_shots_textured(bool on) { s_shotsTextured = on; set_config_int("main", "shots_textured", on ? 1 : 0); }

bool art_backdrop_active()
{
	if (s_vulkan) return s_backdropOn && s_vkHave[0];
	return s_prog && s_backdropOn && s_backdrop;
}
bool art_overlay_active()
{
	if (s_vulkan) return s_overlayOn && s_vkHave[1];
	return s_prog && s_overlayOn && s_overlay;
}
GLuint art_shot_texture()
{
	if (s_vulkan) return (s_shotsTextured && s_vkHave[2]) ? 1u : 0u;
	return (s_shotsTextured && s_shot) ? s_shot->GetTexID() : 0;
}

static void draw_quad(GLuint tex, int x, int y, int w, int h, float r, float g, float b, float a)
{
	glViewport(x, y, w, h);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_CULL_FACE);
	glUseProgram(s_prog);
	glUniform4f(uTint, r, g, b, a);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, tex);
	glBindVertexArray(s_vao);
	glDrawArrays(GL_TRIANGLES, 0, 6);
	glBindVertexArray(0);
	glBindTexture(GL_TEXTURE_2D, 0);
	glUseProgram(0);
}

void art_draw_backdrop(int x, int y, int w, int h)
{
	if (!art_backdrop_active()) return;
	glDisable(GL_BLEND);
	draw_quad(s_backdrop->GetTexID(), x, y, w, h, 0.5f, 0.5f, 0.5f, 1.0f);
}

void art_draw_overlay(int x, int y, int w, int h)
{
	if (!art_overlay_active()) return;
	glEnable(GL_BLEND);
	glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);   // 2 x gel x picture (AAE overlay1)
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);   // keep the frame's shot tag (alpha)
	draw_quad(s_overlay->GetTexID(), x, y, w, h, 1.0f, 1.0f, 1.0f, 1.0f);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void art_draw_additive(GLuint tex, int x, int y, int w, int h)
{
	if (!s_prog || !tex) return;
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ONE);
	draw_quad(tex, x, y, w, h, 1.0f, 1.0f, 1.0f, 1.0f);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}
