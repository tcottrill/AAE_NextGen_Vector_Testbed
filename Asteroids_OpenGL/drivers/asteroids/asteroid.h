#pragma once
#ifndef DRIVER_H
#define DRIVER_H

#ifdef _MSC_VER
#pragma warning(disable:4996 4102)
#endif

#include "types.h"
#include "cpu_fw.h"

// Games this driver runs (Settings > Game).
enum { GAME_ASTEROID = 0, GAME_ASTDELUX = 1, GAME_SPACDUEL = 2, GAME_SOLARQ = 3, GAME_STARWARS = 4 };
enum { GAME_COUNT = 5 };

// Driver entry points
int  init_asteroid(int game);    // returns 1 on success
void run_asteroid();             // one 60 Hz frame
void end_asteroid();
int  asteroid_current_game();

// NMI callbacks (defined in asteroid.cpp)
extern void asteroid_interrupt(int param);

#endif
