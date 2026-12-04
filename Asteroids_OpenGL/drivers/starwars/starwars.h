#pragma once
// Star Wars (Atari, 1983) driver, rev 2 (starwars.cpp). The entry points are
// called through the driver table in aae_mame_driver.cpp (drv_starwars);
// init_game() there loads the ROMs and does the shared setup and teardown.
// Stage 1: runs silent, see starwars_snd.h.
#include "aae_mame_driver.h"

extern const AAEDriver drv_starwars;

int  init_starwars();     // returns 1 on success
void run_starwars();      // one 60 Hz frame
void end_starwars();      // game-specific shutdown (NVRAM, sound board, CPUs)
