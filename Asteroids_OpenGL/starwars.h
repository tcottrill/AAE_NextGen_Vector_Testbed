#pragma once
// Star Wars (Atari, 1983) driver, rev 2 (starwars.cpp). Reached through
// init_asteroid / run_asteroid / end_asteroid with GAME_STARWARS; those handle the
// shared setup and teardown. Stage 1: runs silent, see starwars_snd.h.
int  init_starwars();     // returns 1 on success
void run_starwars();      // one 60 Hz frame
void end_starwars();      // game-specific shutdown (NVRAM, sound board, CPUs)
