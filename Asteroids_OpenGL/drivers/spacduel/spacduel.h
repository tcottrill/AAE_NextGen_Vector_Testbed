#pragma once
// Space Duel driver (spacduel.cpp). The entry points are called through the
// driver table in aae_mame_driver.cpp (drv_spacduel); init_game() there loads
// the ROMs and does the shared setup and teardown.
#include "aae_mame_driver.h"

extern const AAEDriver drv_spacduel;

int  init_spacduel();     // returns 1 on success
void run_spacduel();      // one 60 Hz frame
void end_spacduel();      // game-specific shutdown (POKEYs, EAROM)
void spacduel_interrupt(int param);
