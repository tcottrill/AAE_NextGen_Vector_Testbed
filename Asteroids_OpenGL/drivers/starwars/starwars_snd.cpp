// -----------------------------------------------------------------------------
// Star Wars sound board. See starwars_snd.h.
//
// Ported from AAE sndhrdwr/starwars_snd.cpp, which is MAME 0.159 audio/starwars.c
// on top of a 6532 RIOT device (copyright the MAME team, GNU GPL v3 or later as
// the rest of this project).
// -----------------------------------------------------------------------------

#include "starwars_snd.h"
#include "riot6532.h"
#include "cpu_control.h"
#include "aae_mame_driver.h"
#include "timer.h"
#include "sys_log.h"
#include "pokey_lite.h"
#include "tms5220.h"
#include "mixer.h"

static const int kSoundCpu = 1;
static const UINT32 kSoundClock = 1512000;   // MASTER_CLOCK / 8

// Sound chips, levels from AAE sndhrdwr/starwars_snd.cpp (MAME 0.159):
//   four POKEYs at MASTER_CLOCK/8 = 1,512,000 Hz, each at mixing level 51 (0..255),
//   TMS5220 at MASTER_CLOCK/2/9 = 672,000 Hz (8400 Hz output), volume 128.
// AAE puts every chip on its own mixer stream and the mixer sums them, so the chips are
// not averaged: pokey_start() runs in per-chip-channel mode on mixer channels 12-15,
// speech on 16. sample_set_volume() and AAE's sample_set_volume_mixer() share one curve.
static const int kPokeyClock = 1512000;
static const int kPokeyLevel = 51;
static const int kPokeyFirstChannel = 12;    // 12..15
static const int kPokeyChips = 4;
static const int kTmsClock = 672000;
static const int kTmsLevel = 128;
static const int kTmsChannel = 16;

static UINT32 s_pokeyWrites[kPokeyChips] = {};
static UINT32 s_speechBytes = 0;
static bool s_pokeyOn = false;
static bool s_tmsOn = false;

// The RIOT lives on the sound CPU's bus and is clocked by it.
static riot6532_device g_riot;

// Main <-> sound 1-byte latches (MAME's m_main_data / m_sound_data). MAME defers the
// writes through scheduler().synchronize(); here they are applied at once and
// cpu_yield() ends the writer's timeslice so the other CPU runs right away.
static UINT8 main_data = 0;
static UINT8 sound_data = 0;

// TMS5220 /WS and /RS strobes ride on RIOT port A bits 0 and 1; the falling edge is
// what latches the bus.
static UINT8 riot_porta_prev = 0;
static UINT8 tms_status_latch = 0;

static bool sound_overrun_logged = false;
static UINT32 sound_overrun_count = 0;
static int s_pollTimer = -1;

/*************************************
 *
 *  RIOT port callbacks
 *
 *************************************/

/* Configured as follows:           */
/* d7 (in)  Main Ready Flag         */
/* d6 (in)  Sound Ready Flag        */
/* d5 (out) Mute Speech             */
/* d4 (in)  Not Sound Self Test     */
/* d3 (out) Hold Main CPU in Reset? */
/*          + enable delay circuit? */
/* d2 (in)  TMS5220 Not Ready       */
/* d1 (out) TMS5220 Not Read        */
/* d0 (out) TMS5220 Not Write       */
/* Note: bit 4 is always set to avoid sound self test */
static UINT8 r6532_porta_r()
{
	const UINT8 olddata = g_riot.porta_in_get();
	const int readyq = starwars_tms5220_ready() ? 0 : 1;

	return (UINT8)((olddata & 0xc0) | 0x10 | (readyq << 2));
}

static void r6532_porta_w(UINT8 data)
{
	const UINT8 prev = riot_porta_prev;

	/* /WS (bit 0) falling edge: the byte on port B goes to the TMS5220 */
	if ((prev & 0x01) && !(data & 0x01))
		starwars_tms5220_data_w(g_riot.portb_out_get());

	/* /RS (bit 1) falling edge: latch the status byte for the next port B read */
	if ((prev & 0x02) && !(data & 0x02))
		tms_status_latch = starwars_tms5220_status_r();

	riot_porta_prev = data;
}

static UINT8 r6532_portb_r()
{
	return tms_status_latch;
}

static void r6532_irq_cb(int state)
{
	if (m_cpu_6809[kSoundCpu])
		m_cpu_6809[kSoundCpu]->irq_line(state != 0);
}

/*************************************
 *
 *  Start / stop / reset
 *
 *************************************/

int starwars_snd_start()
{
	g_riot.init(kSoundCpu, kSoundClock);
	g_riot.set_in_pa_cb(r6532_porta_r);
	g_riot.set_out_pa_cb(r6532_porta_w);
	g_riot.set_in_pb_cb(r6532_portb_r);
	g_riot.set_irq_cb(r6532_irq_cb);

	// The RIOT timer is an absolute cycle count; this callback, run after every
	// sound-CPU instruction, takes its expiry (half a cycle period: every step).
	s_pollTimer = timer_set(0.5 / (double)kSoundClock, kSoundCpu, [](int) { g_riot.poll(); });

	// Audio chips. POKEYs are clocked by the sound CPU's cycle count (CPU 1).
	s_pokeyOn = pokey_start(kPokeyClock, kPokeyFirstChannel, kPokeyLevel, kPokeyChips, kSoundCpu, true);
	if (!s_pokeyOn) LOG_ERROR("starwars_snd: POKEY start failed");
	static struct TMS5220interface tmsIntf;
	tmsIntf.clock = kTmsClock;
	tmsIntf.volume = kTmsLevel;
	tmsIntf.irq = nullptr;                   // AAE wires no IRQ; the ready line goes to RIOT port A bit 2
	tmsIntf.mixer_channel = kTmsChannel;
	s_tmsOn = (tms5220_sh_start(&tmsIntf) == 0);
	if (!s_tmsOn) LOG_ERROR("starwars_snd: TMS5220 start failed");
	for (int i = 0; i < kPokeyChips; ++i) s_pokeyWrites[i] = 0;
	s_speechBytes = 0;

	sound_overrun_count = 0;
	starwars_snd_machine_reset();
	return 1;
}

void starwars_snd_stop()
{
	if (sound_overrun_count > 0)
		LOG_INFO("starwars_snd: %u sound command(s) overwritten before being read this session", sound_overrun_count);
	timer_remove(s_pollTimer);
	s_pollTimer = -1;
	if (s_pokeyOn) pokey_stop();
	if (s_tmsOn) tms5220_sh_stop();
	s_pokeyOn = s_tmsOn = false;
}

// MAME resets the RIOT (and the latches) only on a machine reset, not on the
// soundrst latch-clear at 0x46e0.
void starwars_snd_machine_reset()
{
	g_riot.reset();
	riot_porta_prev = 0;
	tms_status_latch = 0;
	main_data = 0;
	sound_data = 0;
	sound_overrun_logged = false;
}

// Exactly one frame of samples from each chip, the way the other games do it
// (pokey_frame_end() / AAE's pokey_sh_update() + tms5220_sh_update()).
void starwars_snd_frame_end()
{
	if (s_pokeyOn) pokey_frame_end();
	if (s_tmsOn) tms5220_sh_update();
}

void starwars_snd_stats(UINT32 pokeyWrites[4], UINT32* speechBytes)
{
	for (int i = 0; i < kPokeyChips; ++i) pokeyWrites[i] = s_pokeyWrites[i];
	*speechBytes = s_speechBytes;
}

void starwars_snd_poll()
{
	g_riot.poll();
}

/*************************************
 *
 *  Sound CPU to/from main CPU
 *
 *************************************/

UINT8 starwars_sin_r(UINT32, struct MemoryReadByte*)
{
	g_riot.porta_in_set(0x00, 0x80);
	return sound_data;
}

void starwars_sout_w(UINT32, UINT8 data, struct MemoryWriteByte*)
{
	/* The main CPU's command routine at ROM $BCE9 only waits ~210 cycles for this
	   reply flag before giving up; ending the sound CPU's timeslice here lets the
	   main CPU see the flag inside that window (MAME's synchronize()). */
	g_riot.porta_in_set(0x40, 0x40);
	main_data = data;
	cpu_yield();
}

/*************************************
 *
 *  Main CPU to/from sound CPU
 *
 *************************************/

UINT8 starwars_main_read_r(UINT32, struct MemoryReadByte*)
{
	g_riot.porta_in_set(0x00, 0x40);
	return main_data;
}

UINT8 starwars_main_ready_flag_r(UINT32, struct MemoryReadByte*)
{
	return (UINT8)(g_riot.porta_in_get() & 0xc0);   /* only the upper two flag bits are mapped */
}

void starwars_main_wr_w(UINT32, UINT8 data, struct MemoryWriteByte*)
{
	if (g_riot.porta_in_get() & 0x80)
	{
		sound_overrun_count++;
		if (!sound_overrun_logged)
		{
			LOG_INFO("starwars_snd: sound data not read %x", sound_data);
			sound_overrun_logged = true;
		}
	}
	else
	{
		sound_overrun_logged = false;
	}

	/* The ROM routine at $BCE9 polls $4401 bit 7 for ~210 cycles for the previous
	   command to be read, then overwrites it: end the main CPU's timeslice so the
	   sound CPU runs right behind it and clears the flag inside that window. */
	g_riot.porta_in_set(0x80, 0x80);
	sound_data = data;
	cpu_yield();
}

void starwars_soundrst_w(UINT32, UINT8, struct MemoryWriteByte*)
{
	g_riot.porta_in_set(0x00, 0xc0);

	/* Reset the sound CPU now (MAME resets only the CPU here, not the RIOT).
	   cpu_reset() runs in the target CPU's context and restores the caller's. */
	cpu_reset(kSoundCpu);
}

/*************************************
 *
 *  RIOT register access (0x1080-0x109f)
 *
 *************************************/

UINT8 starwars_riot_r(UINT32 address, struct MemoryReadByte*)
{
	return g_riot.reg_r((UINT8)(address & 0x1f));
}

void starwars_riot_w(UINT32 address, UINT8 data, struct MemoryWriteByte*)
{
	g_riot.reg_w((UINT8)(address & 0x1f), data);
}

void starwars_quadpokey_w(UINT32 address, UINT8 data, struct MemoryWriteByte*)
{
	starwars_pokey_write((int)address, data);
}

/*************************************
 *
 *  Sound chips (stage 2)
 *
 *************************************/

// Quad POKEY write, AAE quad_pokey_w(): chip = (offset >> 3) & ~4, reg = (offset & 7) | ((offset & 0x20) >> 2).
// The map has no POKEY reads and AAE sets no pot or ALLPOT handlers, so none are provided.
void starwars_pokey_write(int offset, UINT8 data)
{
	offset &= 0x3f;                                   // offset inside 0x1800-0x183f
	const int chip = (offset >> 3) & ~0x04;
	const int reg = (offset & 7) | ((offset & 0x20) >> 2);
	s_pokeyWrites[chip]++;
	if (s_pokeyOn) pokey_write_chip(chip, reg, data);
}

// /WS falling edge: a byte for the speech chip (AAE tms5220_data_w).
void starwars_tms5220_data_w(UINT8 data)
{
	s_speechBytes++;
	if (s_tmsOn) tms5220_data_w(0, data);
}

// /RS falling edge: the chip's status byte (AAE tms5220_status_r, which first brings the
// chip up to the present cycle).
UINT8 starwars_tms5220_status_r()
{
	return s_tmsOn ? (UINT8)tms5220_status_r(0) : 0x60;
}

// 1 = the chip can take another byte; port A bit 2 reads the complement (AAE tms5220_ready_r).
int starwars_tms5220_ready()
{
	return s_tmsOn ? tms5220_ready_r() : 1;
}
