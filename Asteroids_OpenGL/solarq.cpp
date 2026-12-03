/***************************************************************************
	Solar Quest (Cinematronics, 1981) - a black-and-white vector game played
	under a multicoloured overlay gel (red score band, blue field, yellow sun).

	From AAE (MAME team code, driver by Aaron Giles):
	  - drivers/cinematronics_driver.cpp: Solar Quest inputs, coin latch,
	    switch shuffle, ROM layout (solarq), init_solarq.
	  - vidhrdwr/cinematronics_video.cpp: vector callback, 64-level colour.
	  - sndhrdwr/cinematronics_sound.cpp: the sound shift register and
	    solarq_sound sample triggers.
	  - cpu_code/ccpu.cpp: the Cinematronics CPU (Aaron Giles), unchanged
	    apart from the hooks noted at its top.

	Timing: CPU at 4,980,750 Hz (19.923 MHz / 4); the frame clock is
	MASTER_CLOCK/4/16/16/16/16/2 = 38 Hz, i.e. 131,072 CPU cycles. This
	project runs a 60 Hz loop, so the CPU gets 1/60 s of cycles per loop
	frame and the 38 Hz frame ticks fall where they fall inside it. A tick
	ends the game's frame (FRM waits for it): the vectors drawn since the
	last tick become the picture, and the watchdog is pulsed.

	Orientation: ORIENTATION_FLIP_Y ^ ORIENTATION_FLIP_X (MAME's GAME line);
	the visible area is 0..1024 x 0..768.
***************************************************************************/

#include "solarq.h"
#include "asteroid.h"
#include "inptport.h"
#include "mame_driver.h"
#include "cpu_control.h"
#include "timer.h"
#include "rom_loader.h"
#include "mixer.h"
#include "vector_draw.h"
#include "colordefs.h"
#include "sys_log.h"
#include "ccpu.h"
#include <cstring>
#include <vector>

extern int init_machine(void);   // asteroid.cpp: shadow input ports

static const int kCpuHz = 4980750;
static const int kCyclesPerTick = 131072;   // 38 Hz frame clock
static const int kVisW = 1024, kVisH = 768;

/***************************************************************************
	Inputs and coin latch (cinematronics_driver.cpp)
***************************************************************************/
static UINT8 coin_detected, coin_last_reset, coin_last_input;

static void coin_sample()
{
	const int coin_inserted = (readinputportbytag("SWITCHES") & 0x80) ? 1 : 0;
	// On the falling edge of a new coin, set the coin_detected flag.
	if (coin_inserted == 0 && coin_last_input != 0)
		coin_detected = 1;
	coin_last_input = (UINT8)coin_inserted;
}

UINT16 get_ccpu_inputs(int offset)
{
	return (readinputportbytag("INPUTS") >> offset) & 1;
}

UINT16 get_ccpu_switches(int offset)
{
	static const UINT8 switch_shuffle[8] = { 2,5,4,3,0,1,6,7 };
	// Bit 7 is the coin latch: set on a coin's falling edge, held until the
	// game pulses coin reset on output 5.
	if (offset == 7)
	{
		coin_sample();
		return (!coin_detected) & 1;
	}
	return (readinputportbytag("SWITCHES") >> switch_shuffle[offset]) & 1;
}

void coin_handler(int data)
{
	// On the rising edge of a coin reset, clear the coin_detected flag.
	if (coin_last_reset != data && data != 0)
		coin_detected = 0;
	coin_last_reset = (UINT8)data;
}

// Solar Quest has no analog stick (JMI jumper); init_ccpu still links this.
UINT8 joystick_read(void)
{
	return 0;
}

/***************************************************************************
	Video (cinematronics_video.cpp, COLOR_64LEVEL)
***************************************************************************/
namespace {

struct CineVec { INT16 sx, sy, ex, ey; rgb_t col; int intensity; bool point; };

std::vector<CineVec> s_building;   // vectors drawn since the last frame tick
rgb_t s_vectorColor = 0;
UINT8 s_lastControl = 0;
int   s_tickLeft = kCyclesPerTick;  // CPU cycles to the next 38 Hz tick

inline rgb_t grey(int i) { return (rgb_t)(i | (i << 8) | (i << 16)); }   // r in the low byte

// Game coordinates (y up) -> the 1024 x 1024 vector texture (y down):
// FLIP_X and FLIP_Y, then the 768 rows stretched over 1024.
inline float map_x(INT16 x) { return (float)(kVisW - x); }
inline float map_y(INT16 y) { return (float)(kVisH - y) * (1024.0f / kVisH); }

// The finished frame becomes the picture.
void publish_frame()
{
	beam_clear();
	for (const CineVec& v : s_building)
	{
		if (v.point)
			beam_add_shot(map_x(v.ex), map_y(v.ey), v.intensity, v.col);
		else
			beam_add_line(map_x(v.sx), map_y(v.sy), map_x(v.ex), map_y(v.ey), v.intensity, v.col);
	}
	s_building.clear();
}

} // namespace

void cinemat_vector_callback(INT16 sx, INT16 sy, INT16 ex, INT16 ey, UINT8 shift)
{
	CineVec v;
	v.sx = sx; v.sy = sy; v.ex = ex; v.ey = ey;
	v.col = s_vectorColor;
	// Point intensity is set by the shift value; lines are full intensity.
	v.point = (sx == ex && sy == ey);
	v.intensity = v.point ? 0x1ff * shift / 8 : 0xff;
	if (v.intensity > 0xff) v.intensity = 0xff;
	if (v.intensity <= 0 || (v.col & 0x00ffffff) == 0) return;
	s_building.push_back(v);
}

void vec_control_write(int data)
{
	// On the rising edge of the data value, latch bits 2-7 of the X register
	// as the intensity (inverted).
	if (data != s_lastControl && data)
	{
		int xval = cpunum_get_reg(0, CCPU_X);
		xval = (~xval >> 2) & 0x3f;
		const int i = (xval + 1) * 255 / 64;
		s_vectorColor = grey(i);
	}
	s_lastControl = (UINT8)data;
}

/***************************************************************************
	Sound (cinematronics_sound.cpp: shift register + solarq_sound)
***************************************************************************/
static const char* kSampleZip = "samples\\solarq.zip";
static const char* kSampleNames[] = {
	"bigexpl.wav", "smexpl.wav", "lthrust.wav", "slaser.wav", "pickup.wav",
	"nuke1.wav", "nuke2.wav", "hypersp.wav", "extra.wav", "phase.wav", "efire.wav",
};
static const int kSampleCount = sizeof(kSampleNames) / sizeof(kSampleNames[0]);
static int  s_snd[kSampleCount];
static bool s_sndLoaded = false;

static UINT8  sound_control;
static UINT32 current_shift, last_shift, last_shift16;

static void sq_start(int chan, int k, int loop) { if (s_snd[k] >= 0) sample_start(chan, s_snd[k], loop); }
static void sq_start_mixer(int chan, int k, int loop) { if (s_snd[k] >= 0) sample_start_mixer(chan, s_snd[k], loop); }

static void cinemat_shift(UINT8 sound_val, UINT8 bits_changed, UINT8 A1, UINT8 CLK)
{
	if ((bits_changed & CLK) && (0 == (sound_val & CLK)))
	{
		current_shift <<= 1;
		if (sound_val & A1)
			current_shift |= 1;
	}
}

static void solarq_sound(UINT8 sound_val, UINT8 bits_changed)
{
	cinemat_shift(sound_val, bits_changed, 0x80, 0x10);

	if ((bits_changed & 0x01) && (0 == (sound_val & 0x01)))
	{
		const UINT32 shift_diff16 = current_shift ^ last_shift16;
		if ((shift_diff16 & 0x1) && (current_shift & 0x1))
		{
			switch (current_shift & 0xffff)
			{
			case 0xceb3: sq_start(7, 7, 0);  break;   // Hyperspace
			case 0x13f3: sq_start(7, 8, 0);  break;   // Extra
			case 0xfdf3: sq_start(7, 9, 0);  break;   // Phase
			case 0x7bf3: sq_start(7, 10, 0); break;   // Enemy fire
			default: break;
			}
		}
		last_shift16 = current_shift;
	}

	// Act on the shifted data on the falling edge of bit 1.
	if ((bits_changed & 0x02) && (0 == (sound_val & 0x02)))
	{
		const UINT32 shift_diff = current_shift ^ last_shift;

		if ((shift_diff & 0x01) && (0 == (current_shift & 0x01))) sq_start(0, 0, 0);   // loud expl.
		if ((shift_diff & 0x02) && (0 == (current_shift & 0x02))) sq_start(1, 1, 0);   // soft expl.
		if (shift_diff & 0x04)   // thrust
		{
			if (current_shift & 0x04) sample_end_mixer(2);
			else { sq_start_mixer(2, 2, 1); sample_set_volume(2, 255); }
		}
		if ((shift_diff & 0x08) && (0 == (current_shift & 0x08))) sq_start(3, 3, 0);   // fire
		if ((shift_diff & 0x10) && (0 == (current_shift & 0x10))) sq_start(4, 4, 0);   // capture
		if (shift_diff & 0x20)   // nuke
		{
			if (current_shift & 0x20) sq_start_mixer(6, 6, 1);
			else sample_end_mixer(6);
		}
		if ((shift_diff & 0x40) && (0 == (current_shift & 0x40))) sq_start(5, 5, 0);   // photon

		last_shift = current_shift;
	}
}

void cini_sound_control_w(int offset, int data)
{
	const UINT8 oldval = sound_control;
	sound_control = (UINT8)((sound_control & ~(1 << offset)) | ((data & 1) << offset));
	if (sound_control != oldval)
		solarq_sound(sound_control, sound_control ^ oldval);
}

// QB3 is not part of this port; ccpu.cpp still links its sound hook.
void qb3_sound_w(int) {}

/***************************************************************************
	Inputs (cinematronics_driver.cpp INPUT_PORTS_START(solarq))
***************************************************************************/
INPUT_PORTS_START(solarq)
PORT_START("SWITCHES")
PORT_DIPNAME(0x05, 0x05, DEF_STR(Coinage))
PORT_DIPSETTING(0x01, DEF_STR(2C_1C))
PORT_DIPSETTING(0x00, DEF_STR(4C_3C))
PORT_DIPSETTING(0x05, DEF_STR(1C_1C))
PORT_DIPSETTING(0x04, DEF_STR(2C_3C))
PORT_DIPNAME(0x02, 0x02, DEF_STR(Bonus_Life))
PORT_DIPSETTING(0x02, "25 captures")
PORT_DIPSETTING(0x00, "40 captures")
PORT_DIPNAME(0x18, 0x10, DEF_STR(Lives))
PORT_DIPSETTING(0x18, "2")
PORT_DIPSETTING(0x08, "3")
PORT_DIPSETTING(0x10, "4")
PORT_DIPSETTING(0x00, "5")
PORT_DIPNAME(0x20, 0x20, DEF_STR(Free_Play))
PORT_DIPSETTING(0x20, DEF_STR(Off))
PORT_DIPSETTING(0x00, DEF_STR(On))
PORT_SERVICE(0x40, IP_ACTIVE_HIGH)
PORT_BIT(0x80, IP_ACTIVE_LOW, IPT_COIN1)

PORT_START("INPUTS")
PORT_BIT(0xffc0, IP_ACTIVE_LOW, IPT_UNUSED)
PORT_BIT(0x0020, IP_ACTIVE_LOW, IPT_JOYSTICK_LEFT | IPF_2WAY | IPF_PLAYER1)
PORT_BIT(0x0010, IP_ACTIVE_LOW, IPT_JOYSTICK_RIGHT | IPF_2WAY | IPF_PLAYER1)
PORT_BIT(0x0008, IP_ACTIVE_LOW, IPT_START1)                 // also hyperspace
PORT_BIT(0x0008, IP_ACTIVE_LOW, IPT_BUTTON3 | IPF_PLAYER1)
PORT_BIT(0x0004, IP_ACTIVE_LOW, IPT_BUTTON2 | IPF_PLAYER1)
PORT_BIT(0x0002, IP_ACTIVE_LOW, IPT_BUTTON1 | IPF_PLAYER1)
PORT_BIT(0x0001, IP_ACTIVE_LOW, IPT_START2)                 // also nova
PORT_BIT(0x0001, IP_ACTIVE_LOW, IPT_BUTTON4 | IPF_PLAYER1)
INPUT_PORTS_END

/***************************************************************************
	Entry points (called from asteroid.cpp for GAME_SOLARQ)
***************************************************************************/
int init_solarq()
{
	LOG_INFO("Starting Solar Quest init");

	Machine->gamedrv = drivers[0];
	Machine->drv = (Machine->gamedrv) ? Machine->gamedrv->drv : nullptr;
	Machine->gamedrv->name = "solarq";
	Machine->gamedrv->description = "Solar Quest";
	Machine->name = Machine->gamedrv->name;
	Machine->input_ports = input_ports_solarq;

	for (int i = 0; i < 3; i++) {
		GI[i] = (unsigned char*)malloc(0x10000);
		if (!GI[i]) { LOG_ERROR("Solar Quest: out of memory"); goto fail; }
		memset(GI[i], 0, 0x10000);
	}

	{
		// ROM_LOAD16_BYTE: each pair of 4K ROMs is interleaved, even bytes then odd.
		const char* kZip = "roms\\solarq.zip";
		struct { const char* name; int base; } roms[] = {
			{ "solar.6t", 0x0000 }, { "solar.6p", 0x0001 },
			{ "solar.6u", 0x2000 }, { "solar.6r", 0x2001 },
		};
		unsigned char* tmp = GI[1];
		for (auto& r : roms) {
			if (!loadRom(tmp, kZip, r.name, 0, 0x1000)) { LOG_ERROR("Solar Quest: ROM %s failed", r.name); goto fail; }
			for (int i = 0; i < 0x1000; i++) GI[0][r.base + i * 2] = tmp[i];
		}
		memset(GI[1], 0, 0x10000);
	}

	// No cpu_control CPUs: the CCPU is run directly by run_solarq.
	for (int i = 0; i < MAX_CPU; i++) {
		Machine->gamedrv->cpu[i].cpu_type = CPU_NONE;
		Machine->gamedrv->cpu[i].cpu_freq = 0;
		Machine->gamedrv->cpu[i].cpu_divisions = 0;
		Machine->gamedrv->cpu[i].cpu_intpass_per_frame = 1;
		Machine->gamedrv->cpu[i].cpu_int_type = 0;
		Machine->gamedrv->cpu[i].int_cpu = nullptr;
	}
	if (m_cpu_6502[0]) { delete m_cpu_6502[0]; m_cpu_6502[0] = nullptr; }
	Machine->gamedrv->fps = 60;
	Machine->sample_rate = config.audio_samplerate;
	Machine->gamedrv->visible_area.min_x = 0;
	Machine->gamedrv->visible_area.max_x = kVisW;
	Machine->gamedrv->visible_area.min_y = 0;
	Machine->gamedrv->visible_area.max_y = kVisH;
	init_cpu_config();
	timer_init();
	init_machine();

	// init_cinemat + init_solarq
	coin_detected = 0;
	coin_last_reset = 0;
	coin_last_input = 1;
	MUX_VAL = 0;
	ccpu_set_qb3_mode(false);
	sound_control = 0x9f;
	current_shift = last_shift = last_shift16 = 0xffff;
	s_vectorColor = 0;
	s_lastControl = 0;
	s_building.clear();
	s_tickLeft = kCyclesPerTick;
	ccpu_set_rom(GI[0]);
	init_ccpu(0, 16);   // JMI jumper, 16K program
	beam_clear();

	if (!s_sndLoaded) {
		for (int k = 0; k < kSampleCount; k++) {
			s_snd[k] = load_sample(kSampleZip, kSampleNames[k]);
			if (s_snd[k] < 0) LOG_ERROR("Solar Quest: sample %s missing from %s", kSampleNames[k], kSampleZip);
		}
		s_sndLoaded = true;
	}

	load_input_port_settings();
	LOG_INFO("Finished Solar Quest init");
	return 1;

fail:
	for (int i = 0; i < 3; i++) { if (GI[i]) { free(GI[i]); GI[i] = nullptr; } }
	return 0;
}

void run_solarq()
{
	update_input_ports();
	coin_sample();

	// One 60 Hz loop frame of CPU time, split at the 38 Hz frame ticks.
	static int s_frac = 0;
	int budget = kCpuHz / 60;
	s_frac += kCpuHz % 60;
	if (s_frac >= 60) { budget++; s_frac -= 60; }

	while (budget > 0)
	{
		const int slice = (budget < s_tickLeft) ? budget : s_tickLeft;
		run_ccpu(slice);
		budget -= slice;
		s_tickLeft -= slice;
		if (s_tickLeft <= 0)
		{
			publish_frame();
			ccpu_wdt_timer_trigger();   // ends FRM's wait, pulses the watchdog
			s_tickLeft += kCyclesPerTick;
		}
	}
}

void end_solarq()
{
	sample_end_mixer(2);
	sample_end_mixer(6);
	ccpu_reset();
	s_building.clear();
}
