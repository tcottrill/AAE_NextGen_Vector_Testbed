#pragma once
// Space Duel driver (spacduel.cpp). Reached through init_asteroid / run_asteroid /
// end_asteroid with GAME_SPACDUEL; those handle the shared setup and teardown.
int  init_spacduel();     // returns 1 on success
void run_spacduel();      // one 60 Hz frame
void end_spacduel();      // game-specific shutdown (POKEYs, EAROM)
void spacduel_interrupt(int param);
