#pragma once
// -----------------------------------------------------------------------------
// CRT monitor post pass for the vector picture, ported from PetGPT's pet_gl.cpp
// (mono monitor shader, phosphor persistence, dual-filter bloom pyramid) with
// the improved beam-spot sampling from AAE's monoMonitorFrag. No phosphor tint:
// the picture keeps its own (white) colour.
//
// Per frame:
//   1. Phosphor state update: R = fast, G = slow tail, max(lit, prev * decay),
//      RG16F ping-pong, decay from emulated time so it is frame-rate free.
//   2. Bloom: prefilter (live picture + afterglow) -> 4-level dual-filter
//      pyramid down and back up (Kawase/Bjorge, as AAE's glow_filter=1).
//   3. Monitor pass to the window: Gaussian beam spot, beam overdrive,
//      halation from the source's mip pyramid, bloom, black-level lift.
// Settings live in the ini per game ([crt_asteroid], [crt_astdelux]) and are
// saved on every change.
// -----------------------------------------------------------------------------
#include "glew.h"

// Knob order, as in PetGPT's dialog (its scanline ripple is left out):
//   0 blur_h, 1 blur_v, 2 halation, 3 halation_radius, 4 contrast,
//   5 brightness, 6 persistence, 7 persist_ms, 8 persist_tail,
//   9 persist_tail_ms, 10 white_boost, 11 white_threshold, 12 white_curve,
//   13 trail_dim, 14 bloom, 15 bloom_spread, 16 bloom_tail, 17 bloom_core,
//   18 bloom_gain, 19 hdr_paper_white, 20 hdr_beam_peak (nits; Vulkan HDR output only),
//   21 line_width, 22 endpoint_size (beam geometry; apply with crt_apply_beam_knobs),
//   23 mask_strength, 24 mask_pitch (slot mask; colour games only)
enum { CRT_KNOB_COUNT = 25 };
// Knob indices for crt_get_knob (the Vulkan pass reads them this way).
enum CrtKnob {
    CRT_K_BLUR_H, CRT_K_BLUR_V, CRT_K_HAL, CRT_K_HAL_R, CRT_K_CONTRAST, CRT_K_BRIGHT,
    CRT_K_PERSIST, CRT_K_PERSIST_MS, CRT_K_TAIL, CRT_K_TAIL_MS,
    CRT_K_WBOOST, CRT_K_WTHRESH, CRT_K_WCURVE, CRT_K_TRAIL_DIM,
    CRT_K_BLOOM, CRT_K_BSPREAD, CRT_K_BTAIL, CRT_K_BCORE, CRT_K_BGAIN,
    CRT_K_HDR_PAPER, CRT_K_HDR_PEAK,
    CRT_K_LINE_WIDTH, CRT_K_ENDPOINT,
    CRT_K_MASK, CRT_K_MASK_PITCH
};
// Bumped whenever the afterglow must be dropped (a game change). A renderer
// that keeps its own phosphor state clears it when this changes.
unsigned crt_afterglow_epoch();

bool  crt_init();       // after the GL context; reads the ini. false = shaders failed (plain blit is used)
void  crt_shutdown();

// srcTex must have a mipmapped min filter and fresh mips (halation reads them).
// elapsedSeconds = emulated time since the last advancing call; 0 = redraw of
// the same picture (window resize), which does not fade the afterglow.
// Draws into the currently bound framebuffer at viewport (x, y, w, h).
// Returns false when the effect is off or unavailable; the caller then blits.
// additive: add the picture onto what is there (a backdrop) instead of replacing it.
bool  crt_present(GLuint srcTex, int srcW, int srcH, double elapsedSeconds,
                  int x, int y, int w, int h, bool additive = false);

// Every setting (enable and all knobs) is stored per game in the ini section
// [crt_<key>]. Loads that game's values and clears the afterglow. Call after
// every game change.
// colorTube: the game's monitor is a colour tube, which has a slot mask;
// black-and-white vector tubes have none, and the mask knobs are then ignored.
void  crt_set_game(const char* key, const char* displayName, bool colorTube = false);
const char* crt_game_name();

bool  crt_get_enabled();
void  crt_set_enabled(bool on);              // saves to the ini
const char* crt_knob_label(int idx);
float crt_get_knob(int idx);
void  crt_set_knob(int idx, float v);        // clamps and saves to the ini
void  crt_knob_range(int idx, float* lo, float* hi, float* step);
void  crt_restore_defaults();                // this game's knobs, saved to the ini
bool  crt_knob_available(int idx);           // false = no effect for this game (mask on a B/W tube)
// Slot mask as the monitor pass needs it: strength (0 for a black-and-white
// game) and the width of one RGB triad in output pixels for a picture drawn
// pictureW pixels wide.
float crt_mask_strength();
bool  crt_color_tube();                      // the running game has a colour tube
float crt_mask_pitch_px(int pictureW);

// Copies the Vector lines knobs (line width, endpoint size) into beam_cfg.
// They apply whether or not the CRT effects are on. Call before each emulated
// frame: a line takes its width when the game draws it.
void  crt_apply_beam_knobs();
