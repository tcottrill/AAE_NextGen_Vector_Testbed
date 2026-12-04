//============================================================================
// AAE is a poorly written M.A.M.E (TM) derivitave based on early MAME
// code, 0.29 through .90 mixed with code of my own. This emulator was
// created solely for my amusement and learning and is provided only
// as an archival experience.
//
// All MAME code used and abused in this emulator remains the copyright
// of the dedicated people who spend countless hours creating it. All
// MAME code should be annotated as belonging to the MAME TEAM.
//
// SOME CODE BELOW IS FROM MAME and COPYRIGHT the MAME TEAM.
//============================================================================
//
// asteroid.h - Atari Asteroids and Asteroids Deluxe driver entry points.

#pragma once
#ifndef ASTEROID_H
#define ASTEROID_H

#ifdef _MSC_VER
#pragma warning(disable:4996 4102)
#endif

#include "aae_mame_driver.h"

int  init_asteroid();    // return 1 on success
int  init_astdelux();
void run_asteroid();     // one 60 Hz frame
void run_astdelux();
void end_asteroid();
void end_astdelux();

extern const AAEDriver drv_asteroid;
extern const AAEDriver drv_astdelux;

#endif
