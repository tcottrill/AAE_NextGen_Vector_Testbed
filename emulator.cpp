#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <process.h>
#include <memory.h>
#include <chrono>

#include "emulator.h"
#include "framework.h"
#include "sys_log.h"
#include "rawinput.h"
#include "sys_fileio.h"
#include "mixer.h"
//#include "vector_draw.h"
#include "fast_poly.h"
//#include "debug_draw.h"
// Headers for Emulator
#include "raster.h"
#include "namco.h"
#include "config.h"
#include "asteroid.h"
#include "cpu_control.h"
#include "aae_mame_driver.h"
#include "inptport.h"
#include "input_intf.h"
#include "colordefs.h"
#include "FrameLimiter.h"
#include "wintimer.h"
// Texture Loader
#include "sys_texture.h"
// Font Code
#include "bmfont.h"
// OTher globals
// Main Rendering Code
#include "sys_gl.h"
#include "vector_draw.h"
#include "artwork.h"
#include "fbo_modern.h"
#include "screen_quad_gl4.h"
#include "iniFile.h"
#include "MathUtils.h"
#include "winmain.h"
#include "crt_post.h"
#include "vk_renderer.h"
#include "picture_size.h"

// Debug primitive Drawing Code
#include "debug_draw.h"
#include "gl_prim_debug.h"

#pragma warning( disable : 4996 4244)

int screenw;
int screenh;
int windowed;

// For Frame Limiting
int throttle = 1;

BMFont* g_font = nullptr;

// For FPS Counter
static double g_lastFrameTimestampMs = 0.0;
extern struct osd_bitmap* main_bitmap;
extern struct rectangle* game_rect;

#pragma warning(disable : 4996 4244)

static TEX          g_tex;
TEX fireTex;

// Fast Poly
static Fpoly g_poly;
static bool  g_polyInit = false;
static bool  g_fontInit = false;
int g_Snapshot_taken = 0;

double GetCurrentTimeA()
{
	using namespace std::chrono;
	static auto start = steady_clock::now();
	auto now = steady_clock::now();
	return duration<double>(now - start).count();
}

float vid_scale = 4.0f;

// This is the quick video update.
// No dirty rectangles, no only updating portions of an image already uploaded to GPU vram, no render to texture,  etc.
// That's all coming next update.

void update_gl_screen(void)
{
	int x, y;
	unsigned char c = 0;
	int r = 0, g = 0, b = 0;
	const int gameH = (game_rect->max_y - game_rect->min_y);

	for (x = game_rect->min_y; x < game_rect->max_y; x++) // x = row (Y)
	{
		for (y = game_rect->min_x; y < game_rect->max_x; y++) // y = col (X)
		{
			c = (unsigned char)read_pixel(main_bitmap, y, x);

			r = raster_pal[c * 3 + 0];
			g = raster_pal[c * 3 + 1];
			b = raster_pal[c * 3 + 2];

			const float px = (float)(y - game_rect->min_x) * vid_scale;
			const float py = (float)(gameH - 1 - (x - game_rect->min_y)) * vid_scale;

			g_poly.addPoly(px, py, vid_scale, MAKE_RGBA(r, g, b, 0xff));
		}
	}
}

void video_update(int dummy)
{
	//update_gl_screen();
	inputport_vblank_end();
	//timer_clear_all_eof();
	cpu_clear_cyclecount_eof();

	if (osd_key_pressed_memory(OSD_KEY_RESET_MACHINE))
	{
		cpu_reset_all();
	}
	if (osd_key_pressed_memory(OSD_KEY_SHOW_FPS))
	{
		show_fps ^= 1;
	}
	if (osd_key_pressed_memory(OSD_KEY_F10))
	{
		throttle ^= 1;
		frameavg = 0; fps_count = 0;
	}
	if (show_fps)
	{
		if (g_fontInit) {
			g_font->fPrint(0.00, 15.0, RGB_WHITE, .8f, 0.0f, "Speed: %2.0f%% %2.0f out of %d FPS",
				((fps_count / frameavg) / Machine->gamedrv->fps) * 100,
				fps_count / frameavg, Machine->gamedrv->fps
			);
		}
	}
	//LOG_INFO("FRAME --------------------------------------------------------------------------");

	// Update FPS counters
	const double now = TimerGetTimeMS();
	if (frames > 60) {
		frameavg++;
		if (frameavg > 10000) { frameavg = 0; fps_count = 0.0; }
		const double dt = now - g_lastFrameTimestampMs;
		if (dt > 0.0) {
			fps_count += 1000.0 / dt;   // instantaneous FPS accumulator
		}
	}
	g_lastFrameTimestampMs = now;

	frames++;
	if (frames > 0xfffffff) { frames = 0; }
}

///////////////////////  MAIN LOOP /////////////////////////////////////

// -----------------------------------------------------------------------------
// Video pipeline
//   1. The beams are drawn straight into g_gameFbo, the game frame, in the
//      driver's canvas units (Asteroids: raw VECSIM coordinates, x 0..1040,
//      y 0..880 top to bottom; the AVG games and Solar Quest: 0..1024). The
//      projection is the game's rect (video_vecsim.ini's full_* values: where
//      a 1024 x 1024 beam canvas sits on a 1024 x 1024 frame canvas) turned
//      round, so the picture lands where AAE's VECSIM path put it, without
//      the 1024 x 1024 texture in between (picture_size.h pic_beam_view).
//      The colour overlay is multiplied in, then the frame's mip chain.
//   2. present_game_frame() draws g_gameFbo to the window: letterboxed at
//      4:3, or stretched over the whole client (Settings > Keep 4:3 Aspect).
// The game frame is the picture's size on screen (Settings > Render
// Resolution > Match Window), so the beams are drawn at the display's own
// resolution, or 1024 x 768 (scaled up, as before). Knobs in frame pixels are
// in 1024 x 768 reference units (crt_post.cpp scales them).
// -----------------------------------------------------------------------------
static multifbo* g_gameFbo = nullptr;
static int g_gameFboW = PIC_REF_W, g_gameFboH = PIC_REF_H;
static ScreenQuadGL4 g_screenQuad;

// Where the beam canvas goes on the 1024 x 1024 frame canvas, per game.
struct GameRect { float left, right, bottom, top; };
static GameRect g_gameRect[GAME_COUNT] = {
	{ 0.0f, 1024.0f, -225.0f, 1067.0f },   // asteroid (AAE video_vecsim.ini)
	{ 0.0f, 1024.0f, -200.0f, 1050.0f },   // astdelux
	{ 0.0f, 1024.0f,    0.0f, 1024.0f },   // spacduel: AVG, drawn over the whole texture (MAME vector mapping)
	{ 0.0f, 1024.0f,    0.0f, 1024.0f },   // solarq: 1024x768 visible area, stretched over the texture by solarq.cpp
	{ 0.0f, 1024.0f,    0.0f, 1024.0f },   // starwars: AVG, 250 x 280 visible area drawn over the whole texture (4:3 after the frame squash, as MAME)
};
static const char* g_gameKey[GAME_COUNT] = { "asteroid", "astdelux", "spacduel", "solarq", "starwars" };
static const char* g_gameName[GAME_COUNT] = { "Asteroids", "Asteroids Deluxe", "Space Duel", "Solar Quest", "Star Wars" };
// Colour vector monitors (Wells-Gardner 6100, Amplifone) have a slot mask; the
// black-and-white tubes do not.
static const bool g_gameColor[GAME_COUNT] = { false, false, true, false, true };

static int current_game_index()
{
	const int g = asteroid_current_game();
	return (g >= 0 && g < GAME_COUNT) ? g : GAME_ASTEROID;
}

static bool g_emuReady = false;

// Settings > Renderer, as read at start-up. true = the Vulkan chain
// (vk_renderer.cpp) draws every frame and no GL context exists.
static bool g_vulkan = false;

// What the Vulkan chain needs for one frame (the GL code reads the same values).
static VkrFrame vk_frame(double elapsedSeconds)
{
	const GameRect& r = g_gameRect[current_game_index()];
	VkrFrame f;
	f.rectLeft = r.left; f.rectRight = r.right; f.rectBottom = r.bottom; f.rectTop = r.top;
	f.keepAspect = win_get_keep_aspect();
	f.nativeRes = win_get_render_native();
	f.elapsedSeconds = elapsedSeconds;
	return f;
}

// Load the running game's afterglow and bloom settings into the CRT pass.
static void crt_select_game()
{
	const int g = current_game_index();
	crt_set_game(g_gameKey[g], g_gameName[g], g_gameColor[g]);
}

// Load the running game's artwork and pick its shot style.
static void art_select_game()
{
	art_load_game(current_game_index());
	beam_set_shot_texture(art_shot_texture());
}

static void load_game_rects()
{
	for (int i = 0; i < GAME_COUNT; i++)
	{
		GameRect& r = g_gameRect[i];
		r.left = get_config_float(g_gameKey[i], "full_left", r.left);
		r.right = get_config_float(g_gameKey[i], "full_right", r.right);
		r.bottom = get_config_float(g_gameKey[i], "full_bottom", r.bottom);
		r.top = get_config_float(g_gameKey[i], "full_top", r.top);
	}
}

// The picture's place in the window now (GL coordinates).
static void picture_viewport(int* vx, int* vy, int* vw, int* vh)
{
	int cw = 0, ch = 0;
	win_get_client_size(&cw, &ch);
	pic_viewport(cw, ch, win_get_keep_aspect(), vx, vy, vw, vh);
}

// Size the game frame for the window as it is now (picture_size.h). true =
// it was rebuilt, so its old picture is gone and must be drawn again.
static bool ensure_game_fbo()
{
	int vx, vy, vw, vh;
	picture_viewport(&vx, &vy, &vw, &vh);
	if (vw <= 0 || vh <= 0) return false;   // minimised: keep the frame as it is
	int fw, fh;
	pic_frame_size(win_get_render_native(), vw, vh, &fw, &fh);
	if (fw == g_gameFboW && fh == g_gameFboH) return false;
	g_gameFbo->Resize(fw, fh);
	g_gameFboW = fw;
	g_gameFboH = fh;
	return true;
}

static void render_game_to_fbo()
{
	ensure_game_fbo();

	// 1. Beams straight into the game frame, through the game's rect; the
	//    scissor clips them where the old 1024 x 1024 beam canvas ended.
	g_gameFbo->Begin();
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	const GameRect& r = g_gameRect[current_game_index()];
	const PicBeamView v = pic_beam_view(r.left, r.right, r.bottom, r.top, g_gameFboW, g_gameFboH);
	const aae::math::mat4 proj = aae::math::ortho(v.left, v.right, v.bottom, v.top);
	glEnable(GL_SCISSOR_TEST);
	glScissor(v.sx, v.sy, v.sw, v.sh);
	beam_draw_all(proj, false);
	glDisable(GL_SCISSOR_TEST);
	// Colour gel over the whole picture (Settings > Overlay), before the CRT
	// pass so its glow and afterglow take the gel's colour.
	art_draw_overlay(0, 0, g_gameFboW, g_gameFboH);
	g_gameFbo->End(0);    // back to the window's backbuffer

	// Fresh mips: the CRT pass's halation reads them, and the plain blit
	// minifies from them when the window is smaller than the frame.
	glBindTexture(GL_TEXTURE_2D, g_gameFbo->GetTexture(0));
	glGenerateMipmap(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, 0);
}

// elapsedSeconds: emulated time since the last new frame (drives the
// phosphor afterglow); 0 when only redrawing the same frame.
static void present_game_frame(double elapsedSeconds)
{
	int cw = 0, ch = 0;
	win_get_client_size(&cw, &ch);
	if (cw <= 0 || ch <= 0) return;

	glViewport(0, 0, cw, ch);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);

	int vx, vy, vw, vh;
	pic_viewport(cw, ch, win_get_keep_aspect(), &vx, &vy, &vw, &vh);
	// Backdrop (Settings > Artwork) behind the picture; the picture is then
	// added on top of it, as on the cabinet's half-silvered mirror.
	const bool backdrop = art_backdrop_active();
	if (backdrop)
		art_draw_backdrop(vx, vy, vw, vh);

	// CRT monitor pass (Settings > CRT Effects), else the plain blit.
	const GLuint frameTex = g_gameFbo->GetTexture(0);
	if (!crt_present(frameTex, g_gameFboW, g_gameFboH, elapsedSeconds, vx, vy, vw, vh, backdrop))
	{
		if (backdrop) art_draw_additive(frameTex, vx, vy, vw, vh);
		else g_screenQuad.Render(frameTex, vx, vy, vw, vh);
	}

	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

// Redraw the last game frame at the window's current size without running
// the game (used while the window is being resized).
void emu_redraw()
{
	if (!g_emuReady) return;
	if (g_vulkan) { vkr_redraw(vk_frame(0.0)); return; }
	// A new window size or Render Resolution rebuilds the frame: the beams
	// (kept until the game's next frame) are drawn into it again.
	if (ensure_game_fbo()) render_game_to_fbo();
	present_game_frame(0.0);
	GLSwapBuffers();
}

void emu_update()
{
	if (!g_emuReady)
	{
		if (throttle) FrameLimiter::Throttle();
		if (g_vulkan) vkr_present_blank();
		else GLSwapBuffers();
		return;
	}

	// Run one 60 Hz frame of the game. The DVG fills the beam lists when the
	// game strobes VGGO; they stay retained until the next strobe. The Vector
	// lines knobs go in first: each line takes its width as it is drawn.
	crt_apply_beam_knobs();
	run_asteroid();
	video_update(1);
	mixer_update();

	if (g_vulkan)
	{
		// Records and submits the whole frame; presents at the end. The
		// throttle then holds the loop to 60 Hz as it does for GL.
		vkr_render_frame(vk_frame(1.0 / 60.0));
		if (throttle) FrameLimiter::Throttle();
		return;
	}

	render_game_to_fbo();
	present_game_frame(1.0 / 60.0);   // one emulated 60 Hz frame

	if (throttle)
	{
		FrameLimiter::Throttle();   // waits until the next frame boundary
	}

	GLSwapBuffers();
}

void emu_init()
{
	bool ok = true;

	LOG_INFO("emu_init: starting");

	// game.ini first: Settings > Renderer decides which graphics API starts.
	setup_config();
	if (get_config_int("main", "renderer", 0) == 1)
	{
		vkr_set_hdr(get_config_int("main", "hdr", 0) != 0);   // Settings > HDR Output
		g_vulkan = vkr_init();
		if (!g_vulkan)
		{
			LOG_ERROR("emu_init: Vulkan could not start; using OpenGL");
			MessageBoxA(win_get_window(),
				"Vulkan could not start on this system, so the game is drawn with OpenGL.\n\n"
				"The reason is in emulatorlog.txt.",
				"Renderer", MB_ICONEXCLAMATION | MB_OK);
		}
	}
	LOG_INFO("emu_init: renderer %s", g_vulkan ? "Vulkan" : "OpenGL");

	if (!g_vulkan)
	{
		if (!OpenGL3Enable())
		{
			LOG_ERROR("emu_init: OpenGL init failed");
			ok = false;
		}
		ViewOrtho(SCREEN_W, SCREEN_H);
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	}

	// LOAD Font (OpenGL only; nothing draws it yet in either renderer)
	if (ok && !g_vulkan && !g_fontInit)
	{
		g_font = new BMFont(SCREEN_W, SCREEN_H);
		g_font->setPath("assets\\");
		if (!g_font->loadFont("OpenSans.fnt")) {
			LOG_ERROR("Failed to load font.");
			ok = false;
		}
		if (!g_font->InitGL()) {
			LOG_ERROR("BMFont InitGL failed.");
			ok = false;
		}
	}
	// The rest of init depends on ok
	if (ok)
	{
		// Configure audio from Settings (INI) and keep GameOptions/RunningMachine in sync.
		int sr = config.audio_samplerate;
		if (sr < 8000) sr = 44100;

		if (!mixer_init(sr, 60)) {
			LOG_ERROR("Audio init failed");
			ok = false;
		}
		static rectangle s_game_rect = { 0, 0, 0, 0 };
		game_rect = &s_game_rect;

		int game = get_config_int("main", "game", GAME_ASTEROID);
		if (game < 0 || game >= GAME_COUNT) game = GAME_ASTEROID;
		LOG_INFO("starting game init (%d)", game);
		if (!init_asteroid(game))
		{
			// A set that will not load falls back to Asteroids.
			if (game != GAME_ASTEROID && init_asteroid(GAME_ASTEROID))
				LOG_ERROR("emu_init: %s failed to start, running Asteroids", g_gameName[game]);
			else
			{
				LOG_ERROR("emu_init: init_asteroid() failed");
				ok = false;
			}
		}
	}

	// Vector beam renderer (AAE line rendering) and its settings.
	if (ok)
	{
		beam_cfg.linewidth = get_config_float("main", "linewidth", 2.0f);
		beam_cfg.gain = get_config_int("main", "gain", 1);
		beam_cfg.line_smoothing = get_config_float("main", "line_smoothing", 1.0f);
		beam_cfg.corner_strength = get_config_float("main", "corner_strength", 0.85f);
		beam_cfg.fire_point_size = (float)get_config_int("main", "fire_point_size", 12);
		load_game_rects();

		if (g_vulkan)
		{
			// The Vulkan chain made its own targets and pipelines in vkr_init;
			// the CRT settings and artwork are shared with the GL path.
			crt_select_game();
			art_init(true);
			art_select_game();
		}
	}

	if (ok && !g_vulkan)
	{
		beam_init();

		// Made at the reference size; the first frame sizes it for the window.
		g_gameFboW = PIC_REF_W;
		g_gameFboH = PIC_REF_H;
		g_gameFbo = new multifbo(g_gameFboW, g_gameFboH, 1, 0, fboFilter::Trilinear);
		g_gameFbo->BindFBOOnly();
		const bool fboOk = (g_gameFbo->CheckFBOStatus() == GL_FRAMEBUFFER_COMPLETE);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		if (!fboOk)
		{
			LOG_ERROR("emu_init: the game framebuffer is incomplete");
			ok = false;
		}
		if (!g_screenQuad.Init())
		{
			LOG_ERROR("emu_init: screen quad init failed");
			ok = false;
		}
		if (crt_init())   // a failure only leaves the plain blit
			crt_select_game();
		if (art_init())   // a failure only leaves the game without artwork
			art_select_game();
	}

	if (ok)
	{
		g_emuReady = true;
		throttle = 1;
		if (!FrameLimiter::Init(60.0))
		{
			LOG_ERROR("FrameLimiter init failed - disabling throttle");
			throttle = 0;
		}
		frameavg = 0;
		fps_count = 0;
		frames = 0;
		g_lastFrameTimestampMs = TimerGetTimeMS();

		LOG_INFO("emu_init: OK");
		return;
	}

	// Fail path: clean up partial init
	LOG_ERROR("emu_init: FAILED, calling emu_end()");
	emu_end();
}

void emu_end()
{
	// Call the driver shutdown.

	// emu_init's fail path already ran this once; the exit path calls it again.
	static bool s_ended = false;
	if (s_ended) return;
	s_ended = true;

	LOG_INFO("Calling Emu End");
	g_emuReady = false;
	crt_shutdown();
	art_shutdown();
	g_screenQuad.Shutdown();
	delete g_gameFbo;
	g_gameFbo = nullptr;
	beam_shutdown();
	vkr_shutdown();   // no-op under OpenGL
	FrameLimiter::Shutdown();
	end_asteroid();   // before the mixer goes: it stops samples and the POKEY stream
	mixer_end();
	LOG_INFO("emu_end: done");
}

int emu_get_game()
{
	return asteroid_current_game();
}

// Settings > Game: stop the running game and start the other one. If the new
// one cannot start (ROMs missing), the previous game is started again.
void emu_select_game(int game)
{
	if (!g_emuReady || game == asteroid_current_game()) return;

	const int previous = asteroid_current_game();
	LOG_INFO("Switching game %d -> %d", previous, game);
	end_asteroid();
	if (!init_asteroid(game))
	{
		const int gi = (game >= 0 && game < GAME_COUNT) ? game : GAME_ASTEROID;
		char msg[256];
		snprintf(msg, sizeof(msg), "%s could not start. Check that roms\\%s.zip is present.",
			g_gameName[gi], g_gameKey[gi]);
		LOG_ERROR("%s", msg);
		MessageBoxA(win_get_window(), msg, "Game", MB_ICONEXCLAMATION | MB_OK);
		if (!init_asteroid(previous))
		{
			LOG_ERROR("emu_select_game: could not restart the previous game");
			g_emuReady = false;
			return;
		}
	}
	crt_select_game();
	art_select_game();
	FrameLimiter::Init(60.0);
	frameavg = 0; fps_count = 0; frames = 0;
}

// Settings > Artwork / Overlay / Textured Shots changed: apply and redraw.
void emu_apply_art_settings()
{
	if (!g_emuReady) return;
	beam_set_shot_texture(art_shot_texture());
	emu_redraw();
}