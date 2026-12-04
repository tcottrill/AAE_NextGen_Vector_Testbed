#pragma once


extern void video_update(int dummy);
extern void emu_init();
extern void emu_update();
// Re-present the last game frame at the current window size (live resize).
extern void emu_redraw();

// Settings > Game (the GAME_x numbers come from aae_mame_driver.h).
#include "aae_mame_driver.h"
extern int  emu_get_game();
extern void emu_select_game(int game);
// Settings > Artwork / Overlay / Textured Shots changed (artwork.h switches).
extern void emu_apply_art_settings();
extern void emu_end();