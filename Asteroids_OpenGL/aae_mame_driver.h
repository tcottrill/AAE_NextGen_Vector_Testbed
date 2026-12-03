#pragma once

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
// aae_mame_driver.h - the driver description and the running machine, cut
// down from AAE's aae_mame_driver.h to what this test bed uses. Names follow
// AAE (AAEDriver, desc); the full AAE driver table (init/run/end pointers,
// ROM and artwork lists) is not used here: emulator.cpp picks the game, and
// each game's init fills in the one active AAEDriver at run time.

#ifndef AAE_MAME_DRIVER_H
#define AAE_MAME_DRIVER_H

#include "types.h"
#include "raster.h"   // osd_bitmap, rectangle, MAX_MEMORY_REGIONS, MAX_GFX_ELEMENTS
#include "memory.h"

struct InputPort;

#define	ROT0	0
#define	ROT90	(ORIENTATION_SWAP_XY|ORIENTATION_FLIP_X)	/* rotate clockwise 90 degrees */
#define	ROT180	(ORIENTATION_FLIP_X|ORIENTATION_FLIP_Y)		/* rotate 180 degrees */
#define	ROT270	(ORIENTATION_SWAP_XY|ORIENTATION_FLIP_Y)	/* rotate counter-clockwise 90 degrees */

#define	ORIENTATION_DEFAULT		0x00
#define	ORIENTATION_FLIP_X		0x01	/* mirror everything in the X direction */
#define	ORIENTATION_FLIP_Y		0x02	/* mirror everything in the Y direction */
#define ORIENTATION_SWAP_XY		0x04	/* mirror along the top-left/bottom-right diagonal */
#define	ORIENTATION_ROTATE_90	(ORIENTATION_SWAP_XY|ORIENTATION_FLIP_X)	/* rotate clockwise 90 degrees */
#define	ORIENTATION_ROTATE_180	(ORIENTATION_FLIP_X|ORIENTATION_FLIP_Y)	/* rotate 180 degrees */
#define	ORIENTATION_ROTATE_270	(ORIENTATION_SWAP_XY|ORIENTATION_FLIP_Y)	/* rotate counter-clockwise 90 degrees */
/* IMPORTANT: to perform more than one transformation, DO NOT USE |, use ^ instead. */
/* For example, to rotate 90 degrees counterclockwise and flip horizontally, use: */
/* ORIENTATION_ROTATE_270 ^ ORIENTATION_FLIP_X*/
/* Always remember that FLIP is performed *after* SWAP_XY. */

// STRUCTS AND GLOBAL VARIABLES START HERE

struct MachineCPU
{
	int cpu_type;               // 6502, etc...
	int cpu_freq;               // CPU Frequency
	int cpu_divisions;          // Divisions per frame cycle
	int cpu_intpass_per_frame;  // Passes from above before interrupt called.(Interrupt Period)
	int cpu_int_type;           // Main type of CPU interrupt
	void (*int_cpu)(int);       // Interrupt Handler, gets the CPU number
};

struct AAEDriver
{
	const char* name;
	const char* desc;

	struct InputPort* input_ports;
	MachineCPU cpu[4];          // MAX_CPU (timer.h); checked in aae_mame_driver.cpp

	int fps;
	struct rectangle visible_area;
};

struct RunningMachine
{
	const char* name;           // game name, used for the input config file
	unsigned char* memory_region[MAX_MEMORY_REGIONS];
	unsigned int memory_region_length[MAX_MEMORY_REGIONS];	/* some drivers might find this useful */
	int memory_region_type[MAX_MEMORY_REGIONS];

	struct AAEDriver* gamedrv;	/* contains the definition of the game machine */
	const struct AAEDriver* drv;	/* same as gamedrv */
	struct InputPort* input_ports;	/* the input ports definition from the driver */
	int orientation;	/* see the ORIENTATION_ defines above */
	int sample_rate;	/* audio output rate, from config.audio_samplerate */
};

// Program settings read from the ini (config.cpp). Not part of AAE's driver
// header; kept here because everything that needs them already includes it.
struct Settings
{
	char* rompath;

	int ksfps;
	int kquit;
	int kreset;
	int ktest;
	int kmenu;
	int kpause;
	int ksnap;
	int klstate;
	int ksstate;

	int overlay;
	int colordepth;
	int screenw;
	int screenh;
	int windowed;
	int language;
	int translucent;
	float translevel;
	int lives;
	int freeplay;
	int plays;
	int usetimer;
	float linewidth;
	float pointsize;
	int gamma_adj;

	int accumlevel;
	int bonuslevel;
	int difficulty;
	int cocktail;
	int mainvol;
	int pokeyvol;
	int artwork;
	int bezel;
	int artcrop;
	int vid_rotate;
	int vectorglow;

	int mouse1xs;
	int mouse1ys;
	int mouse1x_invert;
	int mouse1y_invert;
	int mouse1b1;
	int mouse1b2;
	int psnoise;
	int hvnoise;
	int pshiss;
	int noisevol;
	int snappng;
	int showfps;

	int prescale;
	int anisfilter;
	int priority;
	int forcesync;

	int showinfo;
	int hack;

	int samplelevel;

	// Audio output sample rate in Hz (used to configure the mixer/audio backend).
	int audio_samplerate;
};

extern struct Settings config;

extern struct RunningMachine* Machine;

// The active game's driver: drivers[0], filled in by that game's init.
// Null-terminated like AAE's table.
extern AAEDriver* const drivers[];

inline unsigned int frames = 0;
inline int frameavg = 0;
inline double fps_count = 0.0;
inline int show_fps = 0;

struct GameOptions {
	int cheat;
};

extern struct GameOptions options;

#endif
