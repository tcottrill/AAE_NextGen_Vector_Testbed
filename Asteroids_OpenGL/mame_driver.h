// license:BSD-3-Clause
// copyright-holders:Nicola Salmoria, Aaron Giles
/***************************************************************************

    mame.h

    Controls execution of the core MAME system.
***************************************************************************/

#pragma once
#ifndef MAME_DRIVER_H
#define MAME_DRIVER_H

#include "types.h"
#include "raster.h"   // Needed for osd_bitmap + rectangle (RunningMachine stores rectangle by value).
#include "memory.h"
// -----------------------------------------------------------------------------
// Forward declarations (keeps this header usable in more places)
// -----------------------------------------------------------------------------

struct MemoryReadByte;
struct MemoryWriteByte;
struct z80PortRead;
struct z80PortWrite;

struct MachineDriver;
struct InputPort;
struct RomModule;

// -----------------------------------------------------------------------------
// Core MAME-like structs
// -----------------------------------------------------------------------------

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

#define	ROMREGION_DISPOSE 0x10

// Raster Defines, new.
#define MAX_GFX_ELEMENTS 10
#define MAX_PENS 256    /* can't handle more than 256 colors on screen */
#define MAX_LAYERS 4    /* MAX_LAYERS is the maximum number of gfx layers */
                        /* which we can handle. Currently, 4 is enough. */
#define MAX_SOUND 4

struct GameOptions
{
    int cheat;
    int gui_host;

    int samplerate;
    int use_samples;
    int use_emulated_ym3812;
    int use_filter;
    int color_depth;    // 8 or 16, any other value means auto
    int vector_width;   // requested width for vector games; 0 means default (640)
    int vector_height;  // requested height for vector games; 0 means default (480)
    int debug_width;    // initial size of the debug_bitmap
    int debug_height;
    int norotate;
    int ror;
    int rol;
    int flipx;
    int flipy;
    int beam;
    float vector_flicker;
    int translucency;
    int antialias;
    int use_artwork;
    char savegame;
    float gl_line_width;
    int bloom;
    float bloom_amt;
    int phosp;
    int phosp_amt;
};

struct MachineCPU
{
    int cpu_type;               //6502, etc...
    int cpu_freq;               // CPU Frequency
    int cpu_divisions;          // Divisions per frame cycle
    int cpu_intpass_per_frame;  // Passes from above before interrupt called.(Interrupt Period)
    int cpu_int_type;           // Main type of CPU interrupt
    void (*int_cpu)(int);       //Interrupt Handler CPU 0/4
};

struct GameDriver
{
    const char* name;
    const char* description;
    const char* year;
    const char* manufacturer;

    MachineCPU cpu[4];
    const MachineDriver* drv;
    InputPort* input_ports;
    int fps;
    void (*driver_init)(void); // optional init called during machine init
    rectangle visible_area;
    const RomModule* rom;
    const char** samplenames;
    const unsigned char* color_prom;
    const unsigned char* palette;
    const unsigned char* colortable;
    int orientation;    /* orientation of the monitor; see defines below */
   
    int (*hiscore_load)(void);  /* will be called every vblank until it */
    /* returns nonzero */
    void (*hiscore_save)(void); /* will not be called if hiscore_load() hasn't yet */
    /* returned nonzero, to avoid saving an invalid table */
    int vectorram; //Vectorram start address
    unsigned int vectorram_size;
    void (*nvram_handler)(void* file, int read_or_write);
};

struct RunningMachine
{
    const char* name;
    const char* parent;
    unsigned char* memory_region[MAX_MEMORY_REGIONS];
    unsigned int memory_region_length[MAX_MEMORY_REGIONS];    /* some drivers might find this useful */
    int memory_region_type[MAX_MEMORY_REGIONS];
    osd_bitmap* scrbitmap;       // bitmap to draw into
    GfxElement* gfx[MAX_GFX_ELEMENTS];         // graphic sets (chars, sprites)

    unsigned short* pens;        // remapped palette pen numbers
    unsigned short* colortable;

    GameDriver* gamedrv;   // game definition
    const MachineDriver* drv;    // same as gamedrv->drv (may be null in test harness)

    InputPort* input_ports;

    int vector_width;
    int vector_height;
    int orientation;
    int vectortype;
       
    int sample_rate;
    int video_attributes;
};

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
    // Kept separate from GameOptions::samplerate to avoid naming confusion.
    int audio_samplerate;
};

// -----------------------------------------------------------------------------
// Globals
// -----------------------------------------------------------------------------

extern Settings config;

extern GameOptions options;
extern RunningMachine* Machine;

// Null-terminated list (drivers[last] == nullptr)
extern GameDriver* const drivers[];

// Non-MAME Variables
inline unsigned int frames = 0;
inline int frameavg = 0;
inline double fps_count = 0.0;
inline int show_fps = 0;

#endif
