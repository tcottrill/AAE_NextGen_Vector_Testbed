// license:BSD-3-Clause
// MAME copyright-holders:Nicola Salmoria
/***************************************************************************

*/

#include "inptport.h"
#include "asteroid.h"
#include "sys_log.h"
#include "mame_driver.h"
#include "raster.h"
#include "namco.h"
#include "timer.h"
#include "cpu_control.h"
#include "mame_fileio.h"
#include "rom_loader.h"
#include "rawinput.h"
#include "mixer.h"
#include "vector_draw.h"
#include "colordefs.h"
#include "MathUtils.h"
#include <cstdio>
#include <direct.h>
#include "er2055.h"
#include "pokey_lite.h"
#include "spacduel.h"
#include "solarq.h"
#include "starwars.h"

#include <vector>
#include <string>

using Vec2 = aae::math::vec2;
/*
	Asteroids Voice breakdown:
	0 - thump
	1 - saucer
	2 - player fire
	3 - saucer fire
	4 - player thrust
	5 - extra life
	6 - explosions
*/

float linewidth = 1.8;
float pointsize = 2;
int testsw = 0;
int lastret = 0;
struct osd_bitmap* main_bitmap;
struct rectangle* game_rect;

/* Constants for the sound names in the asteroid sample array */
/* Move the sounds Astdelux and Asteroid have in common to the */
/* beginning. BW */
/* Swapped High and Low thump. Corrected saucer sound stop */

#define kExplode1    0
#define kExplode2    1
#define kExplode3    2
#define kExplode4    3
#define kThrust      4
#define kHighThump   5
#define kLowThump    6
#define kFire        7
#define kLargeSaucer 8
#define kSmallSaucer 9
#define kSaucerFire	 10
#define kLife        11
/*
static struct POKEYinterface pokey_interface =
{
	1,			// 4 chips 
	1512000,
	255,	// volume 
	6,
	NO_CLIP,
	// The 8 pot handlers 
	{ 0 },
	{ 0 },
	{ 0 },
	{ 0 },
	{ 0 },
	{ 0 },
	{ 0 },
	{ 0},
	// The allpot handler 
	{ input_port_3_r }, //Dip here
};
*/

static const char* asteroidsamples[] =
{
	"asteroid.zip",
	"explode1.wav",
	"explode2.wav",
	"explode3.wav",
	"explode4.wav",
	"thrust.wav",
	"thumphi.wav",
	"thumplo.wav",
	"fire.wav",
	"lsaucer.wav",
	"ssaucer.wav",
	"sfire.wav",
	"life.wav",
	0	/* end of array */
};

// Asteroids Deluxe makes most of its sound with a POKEY; only these are samples.
static const char* deluxesamples[] =
{
	"astdelux.zip",
	"explode1.wav",
	"explode2.wav",
	"explode3.wav",
	"explode4.wav",
	"thrust.wav",
	0
};

// Mixer ids of each game's samples, indexed by the k* constants (-1 = none).
// Loaded once per game and kept, so switching games does not reload them.
static int  snd_ids[2][12];
static bool snd_loaded[2] = { false, false };
static int* ast_snd = nullptr;

static void ast_sample_start(int chan, int k, int loop)
{
	if (ast_snd && k >= 0 && k < 12 && ast_snd[k] >= 0)
		sample_start(chan, ast_snd[k], loop);
}

static void ast_sample_stop(int chan)
{
	if (ast_snd) sample_stop(chan);
}

static void load_game_samples(int game)
{
	const char** names = (game == GAME_ASTDELUX) ? deluxesamples : asteroidsamples;
	if (!snd_loaded[game])
	{
		char zipPath[64];
		snprintf(zipPath, sizeof(zipPath), "samples\\%s", names[0]);
		bool end = false;   // past the list's terminator, entries stay -1
		for (int i = 0; i < 12; i++)
		{
			if (!end && !names[i + 1]) end = true;
			snd_ids[game][i] = end ? -1 : load_sample(zipPath, names[i + 1]);
		}
		snd_loaded[game] = true;
	}
	ast_snd = snd_ids[game];
}

int twos_comp_val(int num, int bits)
{
	return (num << (32 - bits)) >> (32 - bits);
}

/***************************************************************************
	DVG (Digital Vector Generator)
	Ported from AAE old_mame_vecsim_dvg.cpp (design from Eric Smith's VECSIM).
	Vector RAM/ROM is the CPU's 0x4000-0x5fff; the display list is walked when
	the game writes VGGO (0x3000) and fed to the AAE beam renderer.
***************************************************************************/
#define VEC_SHIFT 16
#define vecmemrdwd(pc) ((dvg_ram[pc]) | (dvg_ram[(pc)+1] << 8))

static unsigned char* dvg_ram = nullptr;
static const int dvg_xmin = 0, dvg_xmax = 1040;
static const int dvg_ymin = 70, dvg_ymax = 950;
static long long dvg_busy_until = 0;   // CPU cycle count when the VG halts

static int dvg_busy()
{
	return cpu_get_eterna_ticks(CPU0) < dvg_busy_until;
}

// Effective scale S runs 2 << S input pulses of 8 master cycles @ 12.096 MHz
// (MAME 0.111 dvg_gostrobe). 8 master cycles = 1 CPU cycle at 1.512 MHz.
static int dvg_vector_timer(int scale)
{
	if (scale < 0) return 0;
	return 2 << scale;
}

// Zero-length lit vectors are the shots (asteroid family).
static void dvg_dot(int x, int y, int z)
{
	z = (z << 4) | 0x0f;
	beam_add_shot((float)x, (float)y, z, MAKE_RGBA(z, z, z, z));
}

static void dvg_line(int sx, int sy, int ex, int ey, int z)
{
	z = (z << 4) | 0x0f;
	beam_add_line((float)sx, (float)sy, (float)ex, (float)ey, z, MAKE_RGBA(z, z, z, 0xff));
}

static int dvg_generate_vector_list(void)
{
	int pc = 0;
	int sp = 0;
	int stack[8] = { 0 };
	int scale = 0;
	int done = 0;
	UINT16 firstwd = 0;
	UINT16 secondwd = 0;
	int opcode;
	int x, y, temp, z, a;
	int deltax, deltay;
	int currentx = 0;
	int currenty = 0;
	int total_length = 1;
	int guard = 0;

	beam_clear();

	while (!done && guard++ < 0x2000)
	{
		firstwd = vecmemrdwd(pc); pc += 2;
		opcode = firstwd >> 12;
		if (opcode < 0x0b)
		{
			secondwd = vecmemrdwd(pc);
			pc += 2;
		}

		switch (opcode)
		{
		case 0: case 1: case 2: case 3: case 4:
		case 5: case 6: case 7: case 8: case 9:
			z = secondwd >> 12;
			y = firstwd & 0x03ff;
			x = secondwd & 0x03ff;
			if (firstwd & 0x0400) { y = -y; }
			if (secondwd & 0x400) { x = -x; }

			temp = ((scale + opcode) & 0x0f);
			if (temp > 9) temp = -1;
			deltax = (x << VEC_SHIFT) >> (9 - temp);
			deltay = (y << VEC_SHIFT) >> (9 - temp);
			total_length += dvg_vector_timer(temp);

			if (z)
			{
				if (deltax == 0 && deltay == 0)
				{
					if (z != 4) dvg_dot(currentx >> VEC_SHIFT, currenty >> VEC_SHIFT, z);
					else dvg_line(currentx >> VEC_SHIFT, currenty >> VEC_SHIFT, currentx >> VEC_SHIFT, currenty >> VEC_SHIFT, z);
				}
				else
					dvg_line(currentx >> VEC_SHIFT, currenty >> VEC_SHIFT, (currentx + deltax) >> VEC_SHIFT, (currenty - deltay) >> VEC_SHIFT, z);
			}
			currentx += deltax;
			currenty -= deltay;
			break;

		case 0xa:
			x = twos_comp_val(secondwd, 12);
			y = twos_comp_val(firstwd, 12);
			scale = (secondwd >> 12) & 0x0f;
			currentx = (x - dvg_xmin) << VEC_SHIFT;
			currenty = (dvg_ymax - y) << VEC_SHIFT;
			break;

		case 0xb: done = 1; break;

		case 0xc:
			a = (firstwd & 0x0fff) << 1;
			stack[sp] = pc;
			if (sp == 4) { done = 1; sp = 0; }
			else { sp = sp + 1; pc = a; }
			break;

		case 0xd:
			if (sp > 0) sp = sp - 1;
			pc = stack[sp];
			break;

		case 0xe:
			pc = (firstwd & 0x0fff) << 1;
			break;

		case 0xf:
			z = (firstwd & 0xf0) >> 4;
			y = firstwd & 0x0300;
			x = (firstwd & 0x03) << 8;
			if (firstwd & 0x0400) { y = -y; }
			if (firstwd & 0x04) { x = -x; }

			temp = 2 + ((firstwd >> 2) & 0x02) + ((firstwd >> 11) & 0x01);
			temp = ((scale + temp) & 0x0f);
			if (temp > 9) temp = -1;
			deltax = (x << VEC_SHIFT) >> (9 - temp);
			deltay = (y << VEC_SHIFT) >> (9 - temp);
			total_length += dvg_vector_timer(temp);

			if (z > 2)
			{
				if (deltax == 0 && deltay == 0)
				{
					if (z != 4) dvg_dot(currentx >> VEC_SHIFT, currenty >> VEC_SHIFT, z);
					else dvg_line(currentx >> VEC_SHIFT, currenty >> VEC_SHIFT, currentx >> VEC_SHIFT, currenty >> VEC_SHIFT, z);
				}
				else
					dvg_line(currentx >> VEC_SHIFT, currenty >> VEC_SHIFT, (currentx + deltax) >> VEC_SHIFT, (currenty - deltay) >> VEC_SHIFT, z);
			}
			currentx += deltax;
			currenty -= deltay;
			break;
		}
		pc &= 0x1fff;
	}
	return total_length;
}

WRITE_HANDLER(asteroid_vg_go_w)
{
	if (dvg_busy()) return;
	const int total_length = dvg_generate_vector_list();
	dvg_busy_until = cpu_get_eterna_ticks(CPU0) + total_length;
}

#if 0   // previous experimental DVG walker, kept for reference
#define memrdwd(address) ((GI[0][pc]) | (GI[0][pc+1]<<8))
void dvg_generate_vector_list_old()
{
	int pc = 0x4000;
	int sp = 0;

	int stack[8];
	int scale = 0;
	int done = 0;
	UINT16 firstwd, secondwd = 0;
	UINT16 opcode;
	int  x, y;
	int temp;
	int z;
	int a;
	double deltax, deltay;
	double currentx, currenty;
	int bright;

	//LOG_INFO("STARTING DVG RUN");
	while (!done)
	{
		firstwd = memrdwd(pc);
		opcode = firstwd & 0xf000;
		pc++;
		pc++;
		switch (opcode)
		{
		case 0xf000:

			// compute raw X and Y values //

			z = (firstwd & 0xf0) >> 4;
			y = firstwd & 0x0300;
			x = (firstwd & 0x03) << 8;

			//Check Sign Values and adjust as necessary
			if (firstwd & 0x0400) {	y = -y;	}
			if (firstwd & 0x04){ x = -x; }

			temp = 2 + ((firstwd >> 2) & 0x02) + ((firstwd >> 11) & 0x01);
			temp = ((scale + temp) & 0x0f);
			if (temp > 9)
				temp = -1;

			deltax = x >> (9 - temp);
			deltay = y >> (9 - temp);

			goto FINISH;
			break;

		case 0:
		case 0x1000:
		case 0x2000:
		case 0x3000:
		case 0x4000:
		case 0x5000:
		case 0x6000:
		case 0x7000:
		case 0x8000:
		case 0x9000:

			// Get Second Word
			secondwd = memrdwd(pc);
			pc++;
			pc++;
			// compute raw X and Y values and intensity //
			z = secondwd >> 12;
			y = firstwd & 0x03ff;
			x = secondwd & 0x03ff;
			//Scale Y best we can
			x = x * 4;
			y = y * 4;

			//Check Sign Values and adjust as necessary
			if (firstwd & 0x0400)	{y = -y;}
			if (secondwd & 0x400)	{x = -x;}
			// Do overall scaling
			temp = scale + (opcode >> 12);
			temp = temp & 0x0f;

			if (temp > 9) { temp = -1; }

			deltax = x >> (9 - temp);
			deltay = y >> (9 - temp);
			deltax = deltax / 4;
			deltay = deltay / 4;
		FINISH:

			if (z > 0)
			{
				bright = (z * 16) + 32;
				if (bright > 255) { bright = 255; }
				//glColor3ub(bright, bright, bright);

				
				if ((currentx == (currentx)+deltax) && (currenty == (currenty)-deltay))
				{
					vector_add_point(Vec2((float)currentx, (float)currenty), 2.5f, RGB_WHITE);
				}
				else {
					vector_add_line(Vec2((float) currentx, (float) currenty), Vec2((float)(currentx + deltax), (float)(currenty - deltay)), 2.5f,RGB_WHITE);
					LOG_INFO("Line %f, %f", Vec2((float)currentx, (float)currenty), Vec2((float)(currentx + deltax), (float)(currenty - deltay)));

				}
			}

			currentx += deltax;
			currenty -= deltay;
			deltax, deltay = 0;
			break;

		case 0xa000:

			secondwd = memrdwd(pc);
			pc++;
			pc++;
			x = twos_comp_val(secondwd, 12);
			y = twos_comp_val(firstwd, 12);

			//Do overall draw scaling
			scale = (secondwd >> 12) & 0x0f;

			currenty = (930 - y);
			currentx = x;

			break;

		case 0xb000:
			done = 1;
			break;

		case 0xc000:

			a = 0x4000 + ((firstwd & 0x1fff) << 1);

			stack[sp] = pc;

			if (sp == 4)
			{
				done = 1;
				sp = 0;
			}
			else
				sp = sp + 1;
			pc = a;

			break;

		case 0xd000:
			sp = sp - 1;
			pc = stack[sp];
			break;

		case 0xe000:

			a = 0x4000 + ((firstwd & 0x1fff) << 1);
			pc = a;
			break;
		}
	}
}
*/
void dvg_generate_vector_list()
{
	int pc = 0x4000;
	int sp = 0;
	int stack[8];
	int scale = 0;
	int done = 0;
	UINT16 firstwd, secondwd = 0;
	UINT16 opcode;
	int  x, y;
	int temp;
	int z;
	int a;
	double deltax = 0.0, deltay = 0.0;
	double currentx = 0.0, currenty = 0.0;
	int bright;

	//LOG_INFO("STARTING DVG RUN");
	while (!done)
	{
		firstwd = memrdwd(pc);
		opcode = firstwd & 0xf000;
		pc += 2;

		switch (opcode)
		{
		case 0xf000:
			// compute raw X and Y values
			z = (firstwd & 0x00f0) >> 4;
			y = (firstwd & 0x0300);
			x = (firstwd & 0x0003) << 8;

			// Check sign values and adjust as necessary
			if (firstwd & 0x0400) { y = -y; }
			if (firstwd & 0x0004) { x = -x; }

			temp = 2 + ((firstwd >> 2) & 0x02) + ((firstwd >> 11) & 0x01);
			temp = ((scale + temp) & 0x0f);
			if (temp > 9)
				temp = -1;

			deltax = x >> (9 - temp);
			deltay = y >> (9 - temp);

			goto FINISH;

		case 0x0000:
		case 0x1000:
		case 0x2000:
		case 0x3000:
		case 0x4000:
		case 0x5000:
		case 0x6000:
		case 0x7000:
		case 0x8000:
		case 0x9000:
			// Get Second Word
			secondwd = memrdwd(pc);
			pc += 2;

			// compute raw X and Y values and intensity
			z = secondwd >> 12;
			y = firstwd & 0x03ff;
			x = secondwd & 0x03ff;

			// Scale X/Y best we can (your original behavior)
			x = x * 4;
			y = y * 4;

			// Check sign values and adjust as necessary
			if (firstwd & 0x0400) { y = -y; }
			if (secondwd & 0x0400) { x = -x; }

			// Do overall scaling
			temp = scale + (opcode >> 12);
			temp &= 0x0f;
			if (temp > 9) { temp = -1; }

			deltax = x >> (9 - temp);
			deltay = y >> (9 - temp);

			deltax = deltax / 4.0;
			deltay = deltay / 4.0;

		FINISH:
			if (z > 0)
			{
				bright = (z * 16) + 32;
				if (bright > 255) { bright = 255; }

				// FLIP Y DIRECTION HERE:
				// Old: endY = currenty - deltay; currenty -= deltay;
				// New: endY = currenty + deltay; currenty += deltay;

				const double endx = currentx + deltax;
				const double endy = currenty + deltay;

				if ((currentx == endx) && (currenty == endy))
				{
					//vector_add_point(Vec2((float)currentx, (float)currenty), 2.5f, MAKE_RGBA(bright, bright, bright, 255));
				}
				else
				{
					//vector_add_point(Vec2((float)currentx, (float)currenty), 2.5f, MAKE_RGBA(bright, bright, bright, 255));

					//vector_add_point(Vec2((float)endx, (float)endy), 2.5f, MAKE_RGBA(bright, bright, bright, 255));
					//vector_add_line(Vec2((float)currentx, (float)currenty),Vec2((float)endx, (float)endy),2.8f,MAKE_RGBA(bright, bright, bright, 255));

					//LOG_INFO("Line %f,%f -> %f,%f",	(float)currentx, (float)currenty,(float)endx, (float)endy);
				}
			}

			currentx += deltax;
			currenty += deltay;

			deltax = 0.0;
			deltay = 0.0;
			break;

		case 0xa000:
			secondwd = memrdwd(pc);
			pc += 2;

			x = twos_comp_val(secondwd, 12);
			y = twos_comp_val(firstwd, 12);

			// Do overall draw scaling
			scale = (secondwd >> 12) & 0x0f;

			// FLIP Y FOR MOVES TOO:
			// Old: currenty = (930 - y);
			// New: currenty = y;
			currentx = (double)x;
			currenty = (double)y;
			break;

		case 0xb000:
			done = 1;
			break;

		case 0xc000:
			a = 0x4000 + ((firstwd & 0x1fff) << 1);
			stack[sp] = pc;

			if (sp == 4)
			{
				done = 1;
				sp = 0;
			}
			else
			{
				sp = sp + 1;
			}
			pc = a;
			break;

		case 0xd000:
			sp = sp - 1;
			pc = stack[sp];
			break;

		case 0xe000:
			a = 0x4000 + ((firstwd & 0x1fff) << 1);
			pc = a;
			break;
		}
	}
}

#endif

void asteroid_interrupt(int dummy)
{
	// Turn off interrupts if self-test is enabled
	if (!(readinputportbytag("IN0") & 0x80))
	{
		cpu_do_int_imm(CPU0, INT_TYPE_NMI);
	}
}

////////////  CALL ASTEROIDS SWAPRAM  ////////////////////////////////////////////
// RAMSEL swaps RAM pages 2 and 3 (player 1 / player 2 data). Modelled by
// swapping their contents; ram_bank records which way round they are.
static int ram_bank = 0;

static void set_ram_bank(int newbank)
{
	if (ram_bank == newbank) return;
	UINT8 buffer[0x100];
	ram_bank = newbank;
	memcpy(buffer, GI[CPU0] + 0x200, 0x100);
	memcpy(GI[CPU0] + 0x200, GI[CPU0] + 0x300, 0x100);
	memcpy(GI[CPU0] + 0x300, buffer, 0x100);
}

WRITE_HANDLER(asteroid_bank_switch_w)   // Asteroids: $3200 bit 2
{
	set_ram_bank((data >> 2) & 1);
}

WRITE_HANDLER(astdelux_bank_switch_w)   // Asteroids Deluxe: $3C04 bit 7
{
	set_ram_bank((data >> 7) & 1);
}

READ_HANDLER(asteroid_DSW1_r)
{
	int res;
	int res1;

	res1 = readinputportbytag("DSW1");

	res = 0xfc | ((res1 >> (2 * (3 - (address & 0x3)))) & 0x3);
	return res;
}


READ_HANDLER(asteroid_IN0_r)
{
	int res = readinputportbytag("IN0");
	const int bitmask = (1 << (address & 7));

	// 3 kHz clock on bit 1 (12.096 MHz / 4096 = CPU clock / 512).
	if (cpu_get_eterna_ticks(CPU0) & 0x100)
		res |= 0x02;
	// VG_HALT on bit 2: set while the vector generator is still drawing.
	if (dvg_busy())
		res |= 0x04;

	return (res & bitmask) ? 0x80 : 0x7f;
}


READ_HANDLER(asteroid_IN1_r)
{
	int res;
	int bitmask;

	res = readinputportbytag("IN1");

	address &= 0xf;

	bitmask = (1 << address);

	if (res & bitmask)
		res = 0x80;
	else
		res = ~0x80;
	return (res);
}

/*************************************
*
*	Sound Handlers
*
*************************************/
WRITE_HANDLER(asteroid_thump_w)
{
	/* is the volume bit on? */
	if (data & 0x10)
	{
		int sound;

		if (data & 0x0f)
			sound = kLowThump;
		else
			sound = kHighThump;
		ast_sample_start(7, sound, 0);
	}
}

// From AAE. $3600 is the explosion timer: on a hit the ROM loads it with
// (size << 6) | 0x3F and then writes it here every frame while counting the
// pitch bits (0-5) down. A new explosion is the moment the pitch jumps back
// up; bits 6-7 pick the size, and so the sample.
WRITE_HANDLER(asteroid_explode_w)
{
	static const int explode_sample[4] = { kExplode1, kExplode2, kExplode3, kExplode4 };
	static UINT8 prev = 0;
	const UINT8 pitch = data & 0x3F;
	const UINT8 prev_pitch = prev & 0x3F;

	if (pitch > prev_pitch && pitch >= 0x3C)
		ast_sample_start(8, explode_sample[data >> 6], 0);

	prev = data;
}

// Asteroids Deluxe: thrust on $3C03 bit 7 (the rest of its sound is POKEY).
WRITE_HANDLER(astdelux_sounds_w)
{
	static int lastthrust = 0;
	if ((data & 0x80) && !(lastthrust & 0x80)) ast_sample_start(4, kThrust, 1);
	if (!(data & 0x80) && (lastthrust & 0x80)) ast_sample_stop(4);
	lastthrust = data;
}

WRITE_HANDLER(asteroid_sounds_w)
{
	static int fire = 0;
	static int sfire = 0;
	static int saucer = 0;
	static int lastsaucer = 0;
	static int lastthrust = 0;
	int sound;
	int fire2;
	int sfire2;

	switch (address & 0xf)
	{
	case 0: // Saucer sounds
		if ((data & 0x80) && !(lastsaucer & 0x80))
		{
			if (saucer)
				sound = kLargeSaucer;
			else
				sound = kSmallSaucer;
			ast_sample_start(2, sound, 1);
		}
		if (!(data & 0x80) && (lastsaucer & 0x80))
			ast_sample_stop(2);
		lastsaucer = data;
		break;
	case 1: // Saucer fire
		sfire2 = data & 0x80;
		if (sfire2 != sfire)
		{
			ast_sample_stop(3);
			if (sfire2) ast_sample_start(3, kSaucerFire, 0);
		}
		sfire = sfire2;
		break;
	case 2: // Saucer sound select
		saucer = data & 0x80;
		break;
	case 3:
		if ((data & 0x80) && !(lastthrust & 0x80))
		{
			ast_sample_start(4, kThrust, 1);
		}
		if (!(data & 0x80) && (lastthrust & 0x80))
		{
			ast_sample_stop(4);
		}
		lastthrust = data;
		break;
	case 4: // Player fire
		fire2 = data & 0x80;
		if (fire2 != fire)
		{
			ast_sample_stop(5);
			if (fire2) ast_sample_start(5, kFire, 0);
		}
		fire = fire2;
		break;
	case 5: // life sound
		if (data & 0x80) ast_sample_start(6, kLife, 0);
		break;
	}
}


WRITE_HANDLER(asteroid_noise_reset_w)
{
	//sample_stop (2);
}



INPUT_PORTS_START(asteroid)
PORT_START("IN0") /* IN0 */
PORT_BIT(0x01, IP_ACTIVE_HIGH, IPT_UNKNOWN)
/* Bit 2 and 3 are handled in the machine dependent part. */
/* Bit 2 is the 3 KHz source and Bit 3 the VG_HALT bit    */
PORT_BIT(0x02, IP_ACTIVE_HIGH, IPT_UNKNOWN)
PORT_BIT(0x04, IP_ACTIVE_HIGH, IPT_UNKNOWN)
PORT_BIT(0x08, IP_ACTIVE_HIGH, IPT_BUTTON3)
PORT_BIT(0x10, IP_ACTIVE_HIGH, IPT_BUTTON1)
PORT_BITX(0x20, IP_ACTIVE_HIGH, IPT_SERVICE, "Diagnostic Step", OSD_KEY_F1, IP_JOY_NONE)
PORT_BIT(0x40, IP_ACTIVE_HIGH, IPT_TILT)
PORT_SERVICE(0x80, IP_ACTIVE_HIGH)

PORT_START("IN1") /* IN1 */
PORT_BIT(0x01, IP_ACTIVE_HIGH, IPT_COIN1)
PORT_BIT(0x02, IP_ACTIVE_HIGH, IPT_COIN2)
PORT_BIT(0x04, IP_ACTIVE_HIGH, IPT_COIN3)
PORT_BIT(0x08, IP_ACTIVE_HIGH, IPT_START1)
PORT_BIT(0x10, IP_ACTIVE_HIGH, IPT_START2)
PORT_BIT(0x20, IP_ACTIVE_HIGH, IPT_BUTTON2)
PORT_BIT(0x40, IP_ACTIVE_HIGH, IPT_JOYSTICK_RIGHT | IPF_2WAY)
PORT_BIT(0x80, IP_ACTIVE_HIGH, IPT_JOYSTICK_LEFT | IPF_2WAY)

PORT_START("DSW1") /* DSW 1 */
PORT_DIPNAME(0x03, 0x00, "Language")
PORT_DIPSETTING(0x00, "English")
PORT_DIPSETTING(0x01, "German")
PORT_DIPSETTING(0x02, "French")
PORT_DIPSETTING(0x03, "Spanish")
PORT_DIPNAME(0x04, 0x04, DEF_STR(Lives))
PORT_DIPSETTING(0x04, "3")
PORT_DIPSETTING(0x00, "4")
PORT_DIPNAME(0x08, 0x00, "Center Mech")
PORT_DIPSETTING(0x00, "X 1")
PORT_DIPSETTING(0x08, "X 2")
PORT_DIPNAME(0x30, 0x00, "Right Mech")
PORT_DIPSETTING(0x00, "X 1")
PORT_DIPSETTING(0x10, "X 4")
PORT_DIPSETTING(0x20, "X 5")
PORT_DIPSETTING(0x30, "X 6")
PORT_DIPNAME(0xc0, 0x80, DEF_STR(Coinage))
PORT_DIPSETTING(0xc0, DEF_STR(2C_1C))
PORT_DIPSETTING(0x80, DEF_STR(1C_1C))
PORT_DIPSETTING(0x40, DEF_STR(1C_2C))
PORT_DIPSETTING(0x00, DEF_STR(Free_Play))

PORT_START("COCKTAIL")// Fake Cocktail Switch
PORT_DIPNAME(0x01, 0x00, "Cabinet")
PORT_DIPSETTING(0x00, "Upright")
PORT_DIPSETTING(0x01, "Cocktail")
PORT_BIT(0xfe, IP_ACTIVE_HIGH, IPT_UNKNOWN)
INPUT_PORTS_END

INPUT_PORTS_START(asterock)
PORT_START("IN0")
// Bit 0 is VG_HALT, handled in the machine dependent part
PORT_BIT(0x01, IP_ACTIVE_HIGH, IPT_UNKNOWN)
/* Bit 2 and 3 are handled in the machine dependent part. */
/* Bit 2 is the 3 KHz source and Bit 3 the VG_HALT bit    */
PORT_BIT(0x02, IP_ACTIVE_HIGH, IPT_UNKNOWN)
PORT_BIT(0x04, IP_ACTIVE_HIGH, IPT_UNKNOWN)
PORT_BIT(0x08, IP_ACTIVE_LOW, IPT_BUTTON3)
PORT_BIT(0x10, IP_ACTIVE_HIGH, IPT_BUTTON1)
PORT_BITX(0x20, IP_ACTIVE_HIGH, IPT_SERVICE, "Diagnostic Step", OSD_KEY_F1, IP_JOY_NONE)
PORT_BIT(0x40, IP_ACTIVE_LOW, IPT_TILT)
PORT_SERVICE(0x80, IP_ACTIVE_HIGH)

PORT_START("IN1")
PORT_BIT(0x01, IP_ACTIVE_HIGH, IPT_COIN1)
PORT_BIT(0x02, IP_ACTIVE_HIGH, IPT_COIN2)
PORT_BIT(0x04, IP_ACTIVE_HIGH, IPT_COIN3)
PORT_BIT(0x08, IP_ACTIVE_HIGH, IPT_START1)
PORT_BIT(0x10, IP_ACTIVE_HIGH, IPT_START2)
PORT_BIT(0x20, IP_ACTIVE_HIGH, IPT_BUTTON2)
PORT_BIT(0x40, IP_ACTIVE_HIGH, IPT_JOYSTICK_RIGHT | IPF_2WAY)
PORT_BIT(0x80, IP_ACTIVE_HIGH, IPT_JOYSTICK_LEFT | IPF_2WAY)

PORT_START("DSW")
PORT_DIPNAME(0x03, 0x03, "Language")
PORT_DIPSETTING(0x00, "English")
PORT_DIPSETTING(0x01, "French")
PORT_DIPSETTING(0x02, "German")
PORT_DIPSETTING(0x03, "Italian")
PORT_DIPNAME(0x0C, 0x04, DEF_STR(Lives))
PORT_DIPSETTING(0x00, "2")
PORT_DIPSETTING(0x04, "3")
PORT_DIPSETTING(0x08, "4")
PORT_DIPSETTING(0x0c, "5")
PORT_DIPNAME(0x10, 0x00, "Records Table")
PORT_DIPSETTING(0x00, DEF_STR(Off))
PORT_DIPSETTING(0x10, DEF_STR(On))
PORT_DIPNAME(0x20, 0x00, DEF_STR(Unknown))
PORT_DIPSETTING(0x00, DEF_STR(Off))
PORT_DIPSETTING(0x20, DEF_STR(On))
PORT_DIPNAME(0x80, 0x80, DEF_STR(Coinage))
PORT_DIPSETTING(0xc0, DEF_STR(2C_1C))
PORT_DIPSETTING(0x80, DEF_STR(1C_1C))
PORT_DIPSETTING(0x40, DEF_STR(1C_2C))
PORT_DIPSETTING(0x00, DEF_STR(Free_Play))

PORT_START("COCKTAIL")// Fake Cocktail Switch
PORT_DIPNAME(0x01, 0x00, "Cabinet")
PORT_DIPSETTING(0x00, "Upright")
PORT_DIPSETTING(0x01, "Cocktail")
PORT_BIT(0xfe, IP_ACTIVE_HIGH, IPT_UNKNOWN)

INPUT_PORTS_END


INPUT_PORTS_START(astdelux)
PORT_START("IN0") /* IN0 */
PORT_BIT(0x01, IP_ACTIVE_HIGH, IPT_UNKNOWN)
/* Bit 2 and 3 are handled in the machine dependent part. */
/* Bit 2 is the 3 KHz source and Bit 3 the VG_HALT bit    */
PORT_BIT(0x02, IP_ACTIVE_HIGH, IPT_UNKNOWN)
PORT_BIT(0x04, IP_ACTIVE_HIGH, IPT_UNKNOWN)
PORT_BIT(0x08, IP_ACTIVE_HIGH, IPT_BUTTON3)
PORT_BIT(0x10, IP_ACTIVE_HIGH, IPT_BUTTON1)
PORT_BITX(0x20, IP_ACTIVE_HIGH, IPT_SERVICE, "Diagnostic Step", OSD_KEY_F1, IP_JOY_NONE)
PORT_BIT(0x40, IP_ACTIVE_HIGH, IPT_TILT)
PORT_SERVICE(0x80, IP_ACTIVE_HIGH)

PORT_START("IN1") /* IN1 */
PORT_BIT(0x01, IP_ACTIVE_HIGH, IPT_COIN1)
PORT_BIT(0x02, IP_ACTIVE_HIGH, IPT_COIN2)
PORT_BIT(0x04, IP_ACTIVE_HIGH, IPT_COIN3)
PORT_BIT(0x08, IP_ACTIVE_HIGH, IPT_START1)
PORT_BIT(0x10, IP_ACTIVE_HIGH, IPT_START2)
PORT_BIT(0x20, IP_ACTIVE_HIGH, IPT_BUTTON2)
PORT_BIT(0x40, IP_ACTIVE_HIGH, IPT_JOYSTICK_RIGHT | IPF_2WAY)
PORT_BIT(0x80, IP_ACTIVE_HIGH, IPT_JOYSTICK_LEFT | IPF_2WAY)

PORT_START("DSW1") /* DSW 1 */
PORT_DIPNAME(0x03, 0x00, "Language")
PORT_DIPSETTING(0x00, "English")
PORT_DIPSETTING(0x01, "German")
PORT_DIPSETTING(0x02, "French")
PORT_DIPSETTING(0x03, "Spanish")
PORT_DIPNAME(0x0c, 0x04, DEF_STR(Lives))
PORT_DIPSETTING(0x00, "2-4")
PORT_DIPSETTING(0x04, "3-5")
PORT_DIPSETTING(0x08, "4-6")
PORT_DIPSETTING(0x0c, "5-7")
PORT_DIPNAME(0x10, 0x00, "Minimum plays")
PORT_DIPSETTING(0x00, "1")
PORT_DIPSETTING(0x10, "2")
PORT_DIPNAME(0x20, 0x00, DEF_STR(Difficulty))
PORT_DIPSETTING(0x00, "Hard")
PORT_DIPSETTING(0x20, "Easy")
PORT_DIPNAME(0xc0, 0x00, DEF_STR(Bonus_Life))
PORT_DIPSETTING(0x00, "10000")
PORT_DIPSETTING(0x40, "12000")
PORT_DIPSETTING(0x80, "15000")
PORT_DIPSETTING(0xc0, "None")

PORT_START("DSW2") /* DSW 2, read through the POKEY's pot inputs */
PORT_DIPNAME(0x03, 0x01, DEF_STR(Coinage))
PORT_DIPSETTING(0x00, DEF_STR(2C_1C))
PORT_DIPSETTING(0x01, DEF_STR(1C_1C))
PORT_DIPSETTING(0x02, DEF_STR(1C_2C))
PORT_DIPSETTING(0x03, DEF_STR(Free_Play))
PORT_DIPNAME(0x0c, 0x0c, "Right Coin")
PORT_DIPSETTING(0x00, "*6")
PORT_DIPSETTING(0x04, "*5")
PORT_DIPSETTING(0x08, "*4")
PORT_DIPSETTING(0x0c, "*1")
PORT_DIPNAME(0x10, 0x10, "Center Coin")
PORT_DIPSETTING(0x00, "*2")
PORT_DIPSETTING(0x10, "*1")
PORT_DIPNAME(0xe0, 0x80, "Bonus Coins")
PORT_DIPSETTING(0x60, "1 each 5")
PORT_DIPSETTING(0x80, "2 each 4")
PORT_DIPSETTING(0xa0, "1 each 4")
PORT_DIPSETTING(0xc0, "1 each 2")
PORT_DIPSETTING(0xe0, "None")

PORT_START("COCKTAIL")// Fake Cocktail Switch
PORT_DIPNAME(0x01, 0x00, "Cabinet")
PORT_DIPSETTING(0x00, "Upright")
PORT_DIPSETTING(0x01, "Cocktail")
PORT_BIT(0xfe, IP_ACTIVE_HIGH, IPT_UNKNOWN)
INPUT_PORTS_END

/*************************************
*
*	Asteroids Deluxe EAROM (ER2055)
*	From AAE / MAME asteroid.cpp. CK = DB0, C1 = /DB2, C2 = DB1, CS1 = DB3,
*	/CS2 = GND. Holds the high scores; kept in nvram\astdelux.ear.
*
*************************************/
static er2055 earom;
static const char* kEaromPath = "nvram\\astdelux.ear";

READ_HANDLER(earom_read)
{
	return er2055_data(&earom);
}

WRITE_HANDLER(earom_write)
{
	er2055_set_address(&earom, address & 0x3f);
	er2055_set_data(&earom, data);
}

WRITE_HANDLER(earom_control_w)
{
	er2055_set_control(&earom, (data >> 3) & 1, true, !((data >> 2) & 1), (data >> 1) & 1);
	er2055_set_clk(&earom, data & 1);
}

static void earom_load()
{
	er2055_init(&earom);
	FILE* f = fopen(kEaromPath, "rb");
	if (f)
	{
		if (fread(earom.rom, 1, sizeof(earom.rom), f) != sizeof(earom.rom))
			memset(earom.rom, 0, sizeof(earom.rom));
		fclose(f);
	}
	earom_control_w(0, 0, nullptr);   // MAME machine_reset(): earom_control_w(0)
}

static void earom_save()
{
	_mkdir("nvram");
	FILE* f = fopen(kEaromPath, "wb");
	if (!f) { LOG_ERROR("Could not write %s", kEaromPath); return; }
	fwrite(earom.rom, 1, sizeof(earom.rom), f);
	fclose(f);
}

/*************************************
*
*	Memory maps
*
*************************************/
MEM_READ(AsteroidRead)
MEM_ADDR(0x0000, 0x03ff, MRA_RAM)
MEM_ADDR(0x2000, 0x2007, asteroid_IN0_r)
MEM_ADDR(0x2400, 0x2407, asteroid_IN1_r)
MEM_ADDR(0x2800, 0x2803, asteroid_DSW1_r) /* DSW1 */
MEM_ADDR(0x4000, 0x47ff, MRA_RAM)
MEM_ADDR(0x5000, 0x57ff, MRA_ROM)
MEM_ADDR(0x6800, 0x7fff, MRA_ROM)
MEM_END

MEM_WRITE(AsteroidWrite)
MEM_ADDR(0x0000, 0x03ff, MWA_RAM)
MEM_ADDR(0x3000, 0x3000, asteroid_vg_go_w)
MEM_ADDR(0x3200, 0x3200, asteroid_bank_switch_w)
MEM_ADDR(0x3400, 0x3400, watchdog_reset_w)
MEM_ADDR(0x3600, 0x3600, asteroid_explode_w)
MEM_ADDR(0x3a00, 0x3a00, asteroid_thump_w)
MEM_ADDR(0x3c00, 0x3c05, asteroid_sounds_w)
MEM_ADDR(0x4000, 0x47ff, MWA_RAM)
MEM_ADDR(0x5000, 0x57ff, MWA_ROM) //Vector Rom
MEM_ADDR(0x6800, 0x7fff, MWA_ROM) //Program Rom
MEM_END

MEM_READ(AsteroidDeluxeRead)
MEM_ADDR(0x0000, 0x03ff, MRA_RAM)
MEM_ADDR(0x2000, 0x2007, asteroid_IN0_r)
MEM_ADDR(0x2400, 0x2407, asteroid_IN1_r)
MEM_ADDR(0x2800, 0x2803, asteroid_DSW1_r)
MEM_ADDR(0x2c00, 0x2c0f, pokey_1_r)
MEM_ADDR(0x2c40, 0x2c7f, earom_read)
MEM_ADDR(0x4000, 0x47ff, MRA_RAM)
MEM_ADDR(0x4800, 0x57ff, MRA_ROM)   // vector ROM
MEM_ADDR(0x6000, 0x7fff, MRA_ROM)   // program ROM
MEM_END

MEM_WRITE(AsteroidDeluxeWrite)
MEM_ADDR(0x0000, 0x03ff, MWA_RAM)
MEM_ADDR(0x2c00, 0x2c0f, pokey_1_w)
MEM_ADDR(0x3000, 0x3000, asteroid_vg_go_w)
MEM_ADDR(0x3200, 0x323f, earom_write)
MEM_ADDR(0x3400, 0x3400, watchdog_reset_w)
MEM_ADDR(0x3600, 0x3600, asteroid_explode_w)
MEM_ADDR(0x3a00, 0x3a00, earom_control_w)
MEM_ADDR(0x3c00, 0x3c01, MWA_NOP)   // start lamps
MEM_ADDR(0x3c03, 0x3c03, astdelux_sounds_w)
MEM_ADDR(0x3c04, 0x3c04, astdelux_bank_switch_w)
MEM_ADDR(0x3c05, 0x3c07, MWA_NOP)   // coin counters
MEM_ADDR(0x3e00, 0x3e00, asteroid_noise_reset_w)
MEM_ADDR(0x4000, 0x47ff, MWA_RAM)
MEM_ADDR(0x4800, 0x7fff, MWA_ROM)
MEM_END

/*************************************
*
*	Driver entry points
*
*************************************/
static int g_game = GAME_ASTEROID;

int asteroid_current_game()
{
	return g_game;
}

void run_asteroid()
{
	if (g_game == GAME_SPACDUEL) { run_spacduel(); return; }
	if (g_game == GAME_SOLARQ) { run_solarq(); return; }
	if (g_game == GAME_STARWARS) { run_starwars(); return; }
	update_input_ports();
	if (g_game == GAME_ASTDELUX)
		pokey_set_allpot((uint8_t)readinputportbytag("DSW2"));
	cpu_run_all();
	if (g_game == GAME_ASTDELUX)
		pokey_frame_end();
}

/*************************************
 *
 *	MAME Shadow input port creation for
 * the Menu system and save
 *
 *************************************/

int init_machine(void)
{
	LOG_INFO("Calling init machine to build shadow input ports");

	if (Machine->gamedrv->input_ports)
	{
		int total = 1;
		const struct InputPort* from;
		struct InputPort* to;

		from = Machine->gamedrv->input_ports;

		total = 0;
		do
		{
			total++;
		} while ((from++)->type != IPT_END);

		if ((Machine->input_ports = (InputPort*)malloc(total * sizeof(struct InputPort))) == 0)
			return 1;

		from = Machine->gamedrv->input_ports;
		to = Machine->input_ports;

		do
		{
			memcpy(to, from, sizeof(struct InputPort));

			to++;
		} while ((from++)->type != IPT_END);
	}
	return 0;
}

// POKEY mixer channel (samples use 2..8).
static const int kPokeyMixerChannel = 12;
static const int kPokeyVolume = 105;

int init_asteroid(int game)
{
	if (game == GAME_SPACDUEL)
	{
		g_game = GAME_SPACDUEL;
		return init_spacduel();
	}
	if (game == GAME_SOLARQ)
	{
		g_game = GAME_SOLARQ;
		return init_solarq();
	}
	if (game == GAME_STARWARS)
	{
		g_game = GAME_STARWARS;
		return init_starwars();
	}

	const bool deluxe = (game == GAME_ASTDELUX);
	LOG_INFO("Starting %s init", deluxe ? "Asteroids Deluxe" : "Asteroids");

	#define INIT_FAIL(MSG, ...) do { LOG_ERROR("init_asteroid FAIL: " MSG, ##__VA_ARGS__); goto fail; } while (0)
	#define CHECK_ALLOC(PTR, NAME) do { if (!(PTR)) { INIT_FAIL("malloc failed for %s", NAME); } } while (0)
	#define CHECK_ROM(OK, WHAT) do { if (!(OK)) { INIT_FAIL("ROM load failed: %s", WHAT); } } while (0)

	g_game = deluxe ? GAME_ASTDELUX : GAME_ASTEROID;

	// Set Game driver pointers
	Machine->gamedrv = drivers[0];
	Machine->drv = (Machine->gamedrv) ? Machine->gamedrv->drv : nullptr;
	Machine->gamedrv->name = deluxe ? "astdelux" : "asteroid";
	Machine->gamedrv->description = deluxe ? "Asteroids Deluxe" : "Asteroids";
	Machine->name = Machine->gamedrv->name;
	Machine->input_ports = deluxe ? input_ports_astdelux : input_ports_asteroid;

	// -------------------------------------------------------------------------
	// Memory: one 64K CPU space (GI[1..2] kept for the shared CPU code)
	// -------------------------------------------------------------------------
	for (int i = 0; i < 3; i++)
	{
		GI[i] = (unsigned char*)malloc(0x10000);
		CHECK_ALLOC(GI[i], "GI");
		memset(GI[i], 0, 0x10000);
	}

	if (deluxe)
	{
		const char* kZip = "roms\\astdelux.zip";
		CHECK_ROM(loadRom(GI[0], kZip, "036430-02.d1", 0x6000, 0x0800), "036430-02.d1");
		CHECK_ROM(loadRom(GI[0], kZip, "036431-02.ef1", 0x6800, 0x0800), "036431-02.ef1");
		CHECK_ROM(loadRom(GI[0], kZip, "036432-02.fh1", 0x7000, 0x0800), "036432-02.fh1");
		CHECK_ROM(loadRom(GI[0], kZip, "036433-03.j1", 0x7800, 0x0800), "036433-03.j1");
		CHECK_ROM(loadRom(GI[0], kZip, "036433-03.j1", 0xf800, 0x0800), "036433-03.j1 (vectors)");
		CHECK_ROM(loadRom(GI[0], kZip, "036800-02.r2", 0x4800, 0x0800), "036800-02.r2");
		CHECK_ROM(loadRom(GI[0], kZip, "036799-01.np2", 0x5000, 0x0800), "036799-01.np2");
	}
	else
	{
		const char* kZip = "roms\\asteroid.zip";
		CHECK_ROM(loadRom(GI[0], kZip, "035127.01", 0x5000, 0x0800), "CPU0 3n");
		CHECK_ROM(loadRom(GI[0], kZip, "035145.01", 0x6800, 0x0800), "CPU0 3m");
		CHECK_ROM(loadRom(GI[0], kZip, "035144.01", 0x7000, 0x0800), "CPU0 3l");
		CHECK_ROM(loadRom(GI[0], kZip, "035143.01", 0x7800, 0x0800), "CPU0 3k");
		CHECK_ROM(loadRom(GI[0], kZip, "035143.01", 0xf800, 0x0800), "CPU0 3k");
	}

	// -------------------------------------------------------------------------
	// CPU: 6502 at 1.512 MHz, NMI four times a frame
	// -------------------------------------------------------------------------
	if (m_cpu_6502[0]) { delete m_cpu_6502[0]; m_cpu_6502[0] = nullptr; }
	if (deluxe) init6502(AsteroidDeluxeRead, AsteroidDeluxeWrite, 0x7fff, 0);
	else        init6502(AsteroidRead, AsteroidWrite, 0x7fff, 0);

	for (int i = 0; i < MAX_CPU; i++)
	{
		Machine->gamedrv->cpu[i].cpu_type = CPU_NONE;
		Machine->gamedrv->cpu[i].cpu_freq = 0;
		Machine->gamedrv->cpu[i].cpu_divisions = 0;
		Machine->gamedrv->cpu[i].cpu_intpass_per_frame = 1;
		Machine->gamedrv->cpu[i].cpu_int_type = 0;
		Machine->gamedrv->cpu[i].int_cpu = nullptr;
	}
	Machine->gamedrv->cpu[0].cpu_type = CPU_M6502;
	Machine->gamedrv->cpu[0].cpu_freq = 1512000;
	Machine->gamedrv->cpu[0].cpu_divisions = 100;
	Machine->gamedrv->cpu[0].cpu_intpass_per_frame = 4;
	Machine->gamedrv->cpu[0].cpu_int_type = INT_TYPE_NMI;
	Machine->gamedrv->cpu[0].int_cpu = &asteroid_interrupt;

	Machine->gamedrv->fps = 60;
	Machine->sample_rate = config.audio_samplerate;

	init_cpu_config();
	timer_init();
	init_machine();

	// -------------------------------------------------------------------------
	// Video: the DVG reads vector RAM/ROM straight from the CPU map.
	// -------------------------------------------------------------------------
	ram_bank = 0;
	dvg_ram = GI[0] + 0x4000;
	dvg_busy_until = 0;
	Machine->gamedrv->visible_area.min_x = dvg_xmin;
	Machine->gamedrv->visible_area.max_x = dvg_xmax;
	Machine->gamedrv->visible_area.min_y = dvg_ymin;
	Machine->gamedrv->visible_area.max_y = dvg_ymax;
	beam_clear();

	// -------------------------------------------------------------------------
	// Sound
	// -------------------------------------------------------------------------
	load_game_samples(g_game);
	if (deluxe)
	{
		if (!pokey_start(1512000, kPokeyMixerChannel, kPokeyVolume))
			INIT_FAIL("POKEY start failed");
		earom_load();
	}

	load_input_port_settings();
	if (!game_rect)
	{
		game_rect = (rectangle*)malloc(sizeof(rectangle));
		if (game_rect)
		{
			game_rect->min_x = Machine->gamedrv->visible_area.min_x;
			game_rect->max_x = Machine->gamedrv->visible_area.max_x;
			game_rect->min_y = Machine->gamedrv->visible_area.min_y;
			game_rect->max_y = Machine->gamedrv->visible_area.max_y;
		}
	}

	LOG_INFO("Finished %s init", deluxe ? "Asteroids Deluxe" : "Asteroids");
	return 1;

fail:
	pokey_stop();
	for (int i = 0; i < 3; i++)
	{
		if (GI[i]) { free(GI[i]); GI[i] = nullptr; }
	}

#undef INIT_FAIL
#undef CHECK_ALLOC
#undef CHECK_ROM

	return 0;
}


void end_asteroid()
{
	samples_stop_all();
	if (g_game == GAME_ASTDELUX)
	{
		pokey_stop();
		earom_save();
	}
	else if (g_game == GAME_SPACDUEL)
	{
		end_spacduel();
	}
	else if (g_game == GAME_SOLARQ)
	{
		end_solarq();
	}
	else if (g_game == GAME_STARWARS)
	{
		end_starwars();
	}

	if (Machine && Machine->input_ports)
		save_input_port_settings(); //save keys and dips

	// Machine->input_ports points at a static port table: do not free it.
	if (Machine)
	{
		Machine->input_ports = nullptr;
	}

	beam_clear();

	if (m_cpu_6502[0]) { delete m_cpu_6502[0]; m_cpu_6502[0] = nullptr; }

	for (int i = 0; i < 4; i++)
	{
		if (GI[i])
		{
			free(GI[i]);
			GI[i] = nullptr;
		}
	}

	LOG_INFO("Freed game memory");
}
