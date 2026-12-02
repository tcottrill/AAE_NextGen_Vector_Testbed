/***************************************************************************
	Space Duel (Atari, 1980) - colour vector test game.

	Driver from AAE drivers/bwidow.cpp (MAME team code): memory map, inputs,
	two POKEYs with the DIP switches on ALLPOT, ER2055 EAROM, IRQ from the
	3 kHz clock / 12.

	Timing follows AAE's default DISPLAY SYNC ("lock60", machine_clock.h): the
	whole board runs 2.5% slow so its 246.09 Hz IRQ is exactly four per 60 Hz
	frame. CPU and POKEYs at 1,474,560 Hz, an IRQ every 6144 CPU cycles.

	Video: the AVG state machine from AAE vidhrdwr/mame_late_avgdvg.cpp
	(MAME avgdvg, avg_default variant), run to HALT when the game strobes
	VGGO instead of on AAE's timers (this project's scheduler has none). The
	halt bit reads busy for as long as the list took on the real AVG, the same
	way the Asteroids DVG here does. Points go through MAME's vector_update
	mapping (visible area -> 0..1024) into the AAE beam renderer.
***************************************************************************/

#include "spacduel.h"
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
#include "er2055.h"
#include "pokey_lite.h"
#include <cstdio>
#include <cstring>
#include <direct.h>
#include <vector>

extern int init_machine(void);   // asteroid.cpp: shadow input ports

// AAE lock60 board clock: 1,512,000 * 240 / 246.09375.
static const int kCpuHz = 1474560;
static const long long kAvgMasterHz = 12096000;   // AVG master clock
static const int kPokeyMixerChannel = 12;
static const int kPokeyVolume = 105;

// Visible area (AAE_DRIVER_SCREEN(1024, 768, 0, 520, 0, 395)).
static const int kVisMinX = 0, kVisMaxX = 520, kVisMinY = 0, kVisMaxY = 395;

static unsigned char s_avgProm[0x100];

/***************************************************************************
	AVG (avg_default)
***************************************************************************/
namespace {

struct AvgState {
	UINT16 pc;
	UINT8  sp;
	UINT16 dvx, dvy;
	UINT8  dvy12;
	UINT16 timer;
	UINT16 stack[4];
	UINT16 data;
	UINT8  state_latch, int_latch, scale, bin_scale, intensity, color, op, halt;
	UINT16 xdac_xor, ydac_xor;
	INT32  xpos, ypos;
};

struct AvgPoint { INT32 x, y; rgb_t col; int intensity; };

AvgState  vg;
std::vector<AvgPoint> s_points;
INT32     s_xcenter, s_ycenter;
unsigned char* s_vram = nullptr;   // CPU 0x2000: vector RAM 0x2000-0x27ff, ROM 0x2800-0x3fff
long long s_busyUntil = 0;       // CPU cycle when the AVG halts

#define OP0 (vg.op & 1)
#define OP1 (vg.op & 2)
#define OP2 (vg.op & 4)
#define ST3 (vg.state_latch & 8)

// RGB bits 2..0 -> red, green, blue (AAE VECTOR_COLOR111), packed as the beam renderer wants.
rgb_t color111(int c)
{
	return MAKE_RGBA(((c >> 2) & 1) * 0xff, ((c >> 1) & 1) * 0xff, (c & 1) * 0xff, 0xff);
}

void add_point(INT32 x, INT32 y, rgb_t col, int intensity)
{
	if (s_points.size() < 10000) s_points.push_back({ x, y, col, intensity });
}

UINT8 state_addr()
{
	return (UINT8)((((vg.state_latch >> 4) ^ 1) << 7) | (vg.op << 4) | (vg.state_latch & 0xf));
}

int latch0() { vg.dvy = (vg.dvy & 0x1f00) | vg.data; vg.pc++; return 0; }

int latch1()
{
	vg.dvy12 = (vg.data >> 4) & 1;
	vg.op = vg.data >> 5;
	vg.int_latch = 0;
	vg.dvy = (vg.dvy12 << 12) | ((vg.data & 0xf) << 8);
	vg.dvx = 0;
	vg.pc++;
	return 0;
}

int latch2() { vg.dvx = (vg.dvx & 0x1f00) | vg.data; vg.pc++; return 0; }

int latch3()
{
	vg.int_latch = vg.data >> 4;
	vg.dvx = ((vg.int_latch & 1) << 12) | ((vg.data & 0xf) << 8) | (vg.dvx & 0xff);
	vg.pc++;
	return 0;
}

int strobe0()
{
	if (OP0) {
		vg.stack[vg.sp & 3] = vg.pc;
	}
	else {
		// Normalise (see Jed Margolin's essay); cut off after 16 shifts.
		int i = 0;
		while ((((vg.dvy ^ (vg.dvy << 1)) & 0x1000) == 0)
			&& (((vg.dvx ^ (vg.dvx << 1)) & 0x1000) == 0)
			&& (i++ < 16))
		{
			vg.dvy = (vg.dvy & 0x1000) | ((vg.dvy << 1) & 0x1fff);
			vg.dvx = (vg.dvx & 0x1000) | ((vg.dvx << 1) & 0x1fff);
			vg.timer >>= 1;
			vg.timer |= 0x4000 | (OP1 << 6);
		}
		if (OP1) vg.timer &= 0xff;
	}
	return 0;
}

int strobe1()
{
	if (OP2 == 0) {
		for (int i = vg.bin_scale; i > 0; i--) {
			vg.timer >>= 1;
			vg.timer |= 0x4000 | (OP1 << 6);
		}
		if (OP1) vg.timer &= 0xff;
	}
	if (OP2) {
		if (OP1) vg.sp = (vg.sp - 1) & 0xf;
		else     vg.sp = (vg.sp + 1) & 0xf;
	}
	return 0;
}

int strobe2()
{
	if ((OP2 == 0) && (vg.dvy12 == 0)) {
		vg.color = vg.dvy & 0x7;
		vg.intensity = (vg.dvy >> 4) & 0xf;
	}
	if (OP2) {
		if (OP0) vg.pc = vg.dvy << 1;   // jump (Space Duel ends its list with HALT, not a jump to 0)
		else     vg.pc = vg.stack[vg.sp & 3];
	}
	else if (vg.dvy12) {
		vg.scale = vg.dvy & 0xff;
		vg.bin_scale = (vg.dvy >> 8) & 7;
	}
	return 0;
}

int strobe3()
{
	int cycles = 0;
	vg.halt = OP0;

	if ((vg.op & 5) == 0) {
		cycles = OP1 ? 0x100 - (vg.timer & 0xff) : 0x8000 - vg.timer;
		vg.timer = 0;
		vg.xpos += ((((vg.dvx >> 3) ^ vg.xdac_xor) - 0x200) * cycles * (vg.scale ^ 0xff)) >> 4;
		vg.ypos -= ((((vg.dvy >> 3) ^ vg.ydac_xor) - 0x200) * cycles * (vg.scale ^ 0xff)) >> 4;
		add_point(vg.xpos, vg.ypos, color111(vg.color),
			(((vg.int_latch >> 1) == 1) ? vg.intensity : vg.int_latch & 0xe) << 4);
	}
	if (OP2) {
		cycles = 0x8000 - vg.timer;
		vg.timer = 0;
		vg.xpos = s_xcenter;
		vg.ypos = s_ycenter;
		add_point(vg.xpos, vg.ypos, 0, 0);
	}
	return cycles;
}

int (*const kHandlers[8])() = { latch0, latch1, latch2, latch3, strobe0, strobe1, strobe2, strobe3 };

void avg_reset()
{
	vg.state_latch = 0;
	vg.bin_scale = 0;
	vg.scale = 0;
	vg.color = 0;
	vg.halt = 1;
	s_busyUntil = 0;
}

// Draw the finished list: MAME vector_update, visible area -> 0..1024 (y down).
void avg_emit()
{
	// The first point is reached with the beam off (MAME vg_flush).
	if (s_points.empty()) return;
	const float xs = 1024.0f / (65536.0f * (kVisMaxX - kVisMinX));
	const float ys = 1024.0f / (65536.0f * (kVisMaxY - kVisMinY));
	beam_clear();
	INT32 lastx = s_points[0].x, lasty = s_points[0].y;
	for (size_t i = 1; i < s_points.size(); ++i) {
		const AvgPoint& p = s_points[i];
		if (p.intensity != 0 && (p.col & 0x00FFFFFF)) {
			const float x0 = (lastx - kVisMinX * 65536.0f) * xs, y0 = (lasty - kVisMinY * 65536.0f) * ys;
			const float x1 = (p.x - kVisMinX * 65536.0f) * xs, y1 = (p.y - kVisMinY * 65536.0f) * ys;
			beam_add_line(x0, y0, x1 + 0.00001f, y1 + 0.00001f, p.intensity, p.col);
		}
		lastx = p.x;
		lasty = p.y;
	}
}

// VGGO: run the list to HALT now; the halt bit stays low for the time it takes.
void avg_go()
{
	vg.pc = 0;
	vg.sp = 0;
	vg.halt = 0;
	s_points.clear();

	long long master = 0;   // 12.096 MHz master clocks (8 per CPU cycle)
	int states = 0;
	while (!vg.halt) {
		if (++states > 2000000) {   // a runaway list: give up on it
			LOG_ERROR("AVG: no HALT after %d states, list dropped", states);
			s_points.clear();
			break;
		}
		vg.state_latch = (vg.state_latch & 0x10) | (s_avgProm[state_addr()] & 0xf);
		if (ST3) {
			vg.data = s_vram[(vg.pc ^ 1) & 0x1fff];
			master += kHandlers[vg.state_latch & 7]();
		}
		vg.state_latch = (UINT8)((vg.halt << 4) | (vg.state_latch & 0xf));
		master += 8;
	}

	// MAME keeps the old picture when a list is very short (go_w's > 10 test).
	if (s_points.size() > 10) avg_emit();
	// The AVG runs off the 12.096 MHz master clock; the CPU here runs at
	// kCpuHz (1,474,560 Hz, as AAE runs Space Duel), so convert by the ratio.
	const long long busy = master * kCpuHz / kAvgMasterHz;
	s_busyUntil = cpu_get_eterna_ticks(CPU0) + busy;
}

int avg_done()
{
	return cpu_get_eterna_ticks(CPU0) >= s_busyUntil;
}

} // namespace

/***************************************************************************
	EAROM (ER2055), kept in nvram\spacduel.ear
***************************************************************************/
static er2055 s_earom;
static const char* kEaromPath = "nvram\\spacduel.ear";

READ_HANDLER(sd_earom_read) { return er2055_data(&s_earom); }

WRITE_HANDLER(sd_earom_write)
{
	er2055_set_address(&s_earom, address & 0x3f);
	er2055_set_data(&s_earom, data);
}

WRITE_HANDLER(sd_earom_control_w)
{
	er2055_set_control(&s_earom, (data >> 3) & 1, true, !((data >> 2) & 1), (data >> 1) & 1);
	er2055_set_clk(&s_earom, data & 1);
}

static void earom_load()
{
	er2055_init(&s_earom);
	FILE* f = fopen(kEaromPath, "rb");
	if (f) {
		if (fread(s_earom.rom, 1, sizeof(s_earom.rom), f) != sizeof(s_earom.rom))
			memset(s_earom.rom, 0, sizeof(s_earom.rom));
		fclose(f);
	}
	sd_earom_control_w(0, 0, nullptr);   // MAME machine_reset(): earom_control_w(0)
}

static void earom_save()
{
	_mkdir("nvram");
	FILE* f = fopen(kEaromPath, "wb");
	if (!f) { LOG_ERROR("Could not write %s", kEaromPath); return; }
	fwrite(s_earom.rom, 1, sizeof(s_earom.rom), f);
	fclose(f);
}

/***************************************************************************
	Inputs and I/O (AAE bwidow.cpp)
***************************************************************************/
#define IN_LEFT   (1 << 0)
#define IN_RIGHT  (1 << 1)
#define IN_FIRE   (1 << 2)
#define IN_SHIELD (1 << 3)
#define IN_THRUST (1 << 4)
#define IN_P1     (1 << 5)
#define IN_P2     (1 << 6)

void spacduel_interrupt(int)
{
	cpu_do_int_imm(CPU0, INT_TYPE_INT);
}

READ_HANDLER(sd_IN0_r)
{
	int val = readinputportbytag("IN0");
	// 3 kHz clock on bit 7 (CPU clock / 512).
	if (cpu_get_eterna_ticks(CPU0) & 0x100) val |= 0x80;
	// VG HALT on bit 6: high once the vector generator has finished.
	if (avg_done()) val |= 0x40; else val &= ~0x40;
	return val;
}

READ_HANDLER(sd_controls_r)
{
	const int p1 = readinputportbytag("IN3");
	const int p2 = readinputportbytag("IN4");
	int res = 0x00;
	switch (address & 0x07) {
	case 0: if (p1 & IN_SHIELD) res |= 0x80; if (p1 & IN_FIRE) res |= 0x40; break;
	case 1: if (p2 & IN_SHIELD) res |= 0x80; if (p2 & IN_FIRE) res |= 0x40; break;
	case 2: if (p1 & IN_LEFT) res |= 0x80; if (p1 & IN_RIGHT) res |= 0x40; break;
	case 3: if (p2 & IN_LEFT) res |= 0x80; if (p2 & IN_RIGHT) res |= 0x40; break;
	case 4: if (p1 & IN_THRUST) res |= 0x80; if (p1 & IN_P1) res |= 0x40; break;
	case 5: if (p2 & IN_THRUST) res |= 0x80; break;
	case 6: if (p1 & IN_P2) res |= 0x80; break;
	case 7: res = 0x00; break;   // upright cabinet
	}
	return res;
}

WRITE_HANDLER(sd_vg_go_w) { avg_go(); }
WRITE_HANDLER(sd_vg_reset_w) { avg_reset(); }

MEM_READ(SpaceDuelRead)
MEM_ADDR(0x0800, 0x0800, sd_IN0_r)
MEM_ADDR(0x0900, 0x0907, sd_controls_r)
MEM_ADDR(0x0a00, 0x0a00, sd_earom_read)
MEM_ADDR(0x1000, 0x100f, pokey_1_r)
MEM_ADDR(0x1400, 0x140f, pokey_2_r)
MEM_END

MEM_WRITE(SpaceDuelWrite)
MEM_ADDR(0x0905, 0x0906, MWA_ROM)
MEM_ADDR(0x0c00, 0x0c00, MWA_NOP)            // start lamps
MEM_ADDR(0x0c80, 0x0c80, sd_vg_go_w)
MEM_ADDR(0x0d00, 0x0d00, watchdog_reset_w)
MEM_ADDR(0x0d80, 0x0d80, sd_vg_reset_w)
MEM_ADDR(0x0e00, 0x0e00, MWA_NOP)            // IRQ acknowledge
MEM_ADDR(0x0e80, 0x0e80, sd_earom_control_w)
MEM_ADDR(0x0f00, 0x0f3f, sd_earom_write)
MEM_ADDR(0x1000, 0x100f, pokey_1_w)
MEM_ADDR(0x1400, 0x140f, pokey_2_w)
MEM_ADDR(0x2800, 0x8fff, MWA_ROM)
MEM_ADDR(0xf000, 0xffff, MWA_ROM)
MEM_END

INPUT_PORTS_START(spacduel)
PORT_START("IN0")
PORT_BIT(0x01, IP_ACTIVE_LOW, IPT_COIN1)
PORT_BIT(0x02, IP_ACTIVE_LOW, IPT_COIN2)
PORT_BIT(0x0c, IP_ACTIVE_LOW, IPT_UNUSED)
PORT_BITX(0x10, 0x10, IPT_DIPSWITCH_NAME | IPF_TOGGLE, DEF_STR(Service_Mode), OSD_KEY_F2, IP_JOY_NONE)
PORT_DIPSETTING(0x10, DEF_STR(Off))
PORT_DIPSETTING(0x00, DEF_STR(On))
PORT_BITX(0x20, IP_ACTIVE_LOW, IPT_SERVICE, "Diagnostic Step", OSD_KEY_F1, IP_JOY_NONE)
PORT_BIT(0x40, IP_ACTIVE_HIGH, IPT_UNKNOWN)   // VG HALT
PORT_BIT(0x80, IP_ACTIVE_HIGH, IPT_UNKNOWN)   // 3 kHz clock

PORT_START("DSW0")
PORT_DIPNAME(0x03, 0x01, DEF_STR(Lives))
PORT_DIPSETTING(0x01, "3")
PORT_DIPSETTING(0x00, "4")
PORT_DIPSETTING(0x03, "5")
PORT_DIPSETTING(0x02, "6")
PORT_DIPNAME(0x0c, 0x00, DEF_STR(Difficulty))
PORT_DIPSETTING(0x04, "Easy")
PORT_DIPSETTING(0x00, "Normal")
PORT_DIPSETTING(0x0c, "Medium")
PORT_DIPSETTING(0x08, "Hard")
PORT_DIPNAME(0x30, 0x00, "Language")
PORT_DIPSETTING(0x00, "English")
PORT_DIPSETTING(0x10, "German")
PORT_DIPSETTING(0x20, "French")
PORT_DIPSETTING(0x30, "Spanish")
PORT_DIPNAME(0xc0, 0x00, DEF_STR(Bonus_Life))
PORT_DIPSETTING(0xc0, "8000")
PORT_DIPSETTING(0x00, "10000")
PORT_DIPSETTING(0x40, "15000")
PORT_DIPSETTING(0x80, "None")

PORT_START("DSW1")
PORT_DIPNAME(0x03, 0x00, DEF_STR(Coinage))
PORT_DIPSETTING(0x01, DEF_STR(2C_1C))
PORT_DIPSETTING(0x00, DEF_STR(1C_1C))
PORT_DIPSETTING(0x03, DEF_STR(1C_2C))
PORT_DIPSETTING(0x02, DEF_STR(Free_Play))
PORT_DIPNAME(0x0c, 0x00, DEF_STR(Coin_B))
PORT_DIPSETTING(0x00, "*1")
PORT_DIPSETTING(0x04, "*4")
PORT_DIPSETTING(0x08, "*5")
PORT_DIPSETTING(0x0c, "*6")
PORT_DIPNAME(0x10, 0x00, DEF_STR(Coin_A))
PORT_DIPSETTING(0x00, "*1")
PORT_DIPSETTING(0x10, "*2")
PORT_DIPNAME(0xe0, 0x00, "Bonus Coins")
PORT_DIPSETTING(0x00, "None")
PORT_DIPSETTING(0x20, "3 credits/2 coins")
PORT_DIPSETTING(0xa0, "4 credits/3 coins")
PORT_DIPSETTING(0x40, "5 credits/4 coins")
PORT_DIPSETTING(0x60, "6 credits/4 coins")
PORT_DIPSETTING(0x80, "6 credits/6 coins")

PORT_START("IN3")   // Player 1, spread over 8 addresses
PORT_BIT(0x01, IP_ACTIVE_HIGH, IPT_JOYSTICK_LEFT | IPF_2WAY)
PORT_BIT(0x02, IP_ACTIVE_HIGH, IPT_JOYSTICK_RIGHT | IPF_2WAY)
PORT_BIT(0x04, IP_ACTIVE_HIGH, IPT_BUTTON1)
PORT_BIT(0x08, IP_ACTIVE_HIGH, IPT_BUTTON3)
PORT_BIT(0x10, IP_ACTIVE_HIGH, IPT_BUTTON2)
PORT_BIT(0x20, IP_ACTIVE_HIGH, IPT_START1)
PORT_BIT(0x40, IP_ACTIVE_HIGH, IPT_START2)
PORT_BIT(0x80, IP_ACTIVE_HIGH, IPT_UNUSED)

PORT_START("IN4")   // Player 2, spread over 8 addresses
PORT_BIT(0x01, IP_ACTIVE_HIGH, IPT_JOYSTICK_LEFT | IPF_2WAY | IPF_PLAYER2)
PORT_BIT(0x02, IP_ACTIVE_HIGH, IPT_JOYSTICK_RIGHT | IPF_2WAY | IPF_PLAYER2)
PORT_BIT(0x04, IP_ACTIVE_HIGH, IPT_BUTTON1 | IPF_PLAYER2)
PORT_BIT(0x08, IP_ACTIVE_HIGH, IPT_BUTTON2 | IPF_PLAYER2)
PORT_BIT(0x10, IP_ACTIVE_HIGH, IPT_BUTTON3 | IPF_PLAYER2)
PORT_BIT(0x20, IP_ACTIVE_HIGH, IPT_START1)
PORT_BIT(0x40, IP_ACTIVE_HIGH, IPT_START2)
PORT_BIT(0x80, IP_ACTIVE_HIGH, IPT_UNUSED)
INPUT_PORTS_END

/***************************************************************************
	Entry points (called from asteroid.cpp's init/run/end for GAME_SPACDUEL)
***************************************************************************/
int init_spacduel()
{
	LOG_INFO("Starting Space Duel init");

	Machine->gamedrv = drivers[0];
	Machine->drv = (Machine->gamedrv) ? Machine->gamedrv->drv : nullptr;
	Machine->gamedrv->name = "spacduel";
	Machine->gamedrv->description = "Space Duel";
	Machine->name = Machine->gamedrv->name;
	Machine->input_ports = input_ports_spacduel;

	for (int i = 0; i < 3; i++) {
		GI[i] = (unsigned char*)malloc(0x10000);
		if (!GI[i]) { LOG_ERROR("Space Duel: out of memory"); goto fail; }
		memset(GI[i], 0, 0x10000);
	}

	{
		// ROM names and places from AAE's rom_spacduel.
		const char* kZip = "roms\\spacduel.zip";
		struct { const char* name; int addr, size; } roms[] = {
			{ "136006-106.r7",  0x2800, 0x0800 },   // vector ROM
			{ "136006-107.np7", 0x3000, 0x1000 },
			{ "136006-201.r1",  0x4000, 0x1000 },   // program ROM
			{ "136006-102.np1", 0x5000, 0x1000 },
			{ "136006-103.m1",  0x6000, 0x1000 },
			{ "136006-104.kl1", 0x7000, 0x1000 },
			{ "136006-105.j1",  0x8000, 0x1000 },
		};
		for (auto& r : roms)
			if (!loadRom(GI[0], kZip, r.name, r.addr, r.size)) { LOG_ERROR("Space Duel: ROM %s failed", r.name); goto fail; }
		// 136006-105.j1 is mirrored up to 0xffff (reset and IRQ vectors).
		for (int a = 0x9000; a < 0x10000; a += 0x1000) memcpy(GI[0] + a, GI[0] + 0x8000, 0x1000);
		if (!loadRom(s_avgProm, kZip, "136002-125.n4", 0x0000, 0x0100)) { LOG_ERROR("Space Duel: AVG PROM failed"); goto fail; }
	}

	// CPU: 6502, IRQ four times a frame (6144 CPU cycles apart).
	if (m_cpu_6502[0]) { delete m_cpu_6502[0]; m_cpu_6502[0] = nullptr; }
	init6502(SpaceDuelRead, SpaceDuelWrite, 0xffff, 0);
	for (int i = 0; i < MAX_CPU; i++) {
		Machine->gamedrv->cpu[i].cpu_type = CPU_NONE;
		Machine->gamedrv->cpu[i].cpu_freq = 0;
		Machine->gamedrv->cpu[i].cpu_divisions = 0;
		Machine->gamedrv->cpu[i].cpu_intpass_per_frame = 1;
		Machine->gamedrv->cpu[i].cpu_int_type = 0;
		Machine->gamedrv->cpu[i].int_cpu = nullptr;
	}
	Machine->gamedrv->cpu[0].cpu_type = CPU_M6502;
	Machine->gamedrv->cpu[0].cpu_freq = kCpuHz;
	Machine->gamedrv->cpu[0].cpu_divisions = 100;
	Machine->gamedrv->cpu[0].cpu_intpass_per_frame = 4;
	Machine->gamedrv->cpu[0].cpu_int_type = INT_TYPE_INT;
	Machine->gamedrv->cpu[0].int_cpu = &spacduel_interrupt;
	Machine->gamedrv->fps = 60;
	Machine->sample_rate = config.audio_samplerate;

	init_cpu_config();
	timer_init();
	init_machine();

	// Video
	Machine->gamedrv->visible_area.min_x = kVisMinX;
	Machine->gamedrv->visible_area.max_x = kVisMaxX;
	Machine->gamedrv->visible_area.min_y = kVisMinY;
	Machine->gamedrv->visible_area.max_y = kVisMaxY;
	s_vram = GI[0] + 0x2000;
	s_xcenter = ((kVisMaxX + kVisMinX) / 2) << 16;
	s_ycenter = ((kVisMaxY + kVisMinY) / 2) << 16;
	vg.xdac_xor = 0x200;
	vg.ydac_xor = 0x200;
	vg.xpos = s_xcenter;
	vg.ypos = s_ycenter;
	avg_reset();
	beam_clear();

	// Sound: two POKEYs at the CPU clock (the games read ALLPOT 4 cycles after POTGO).
	if (!pokey_start(kCpuHz, kPokeyMixerChannel, kPokeyVolume, 2)) {
		LOG_ERROR("Space Duel: POKEY start failed");
		goto fail;
	}
	earom_load();
	load_input_port_settings();

	LOG_INFO("Finished Space Duel init");
	return 1;

fail:
	pokey_stop();
	for (int i = 0; i < 3; i++) { if (GI[i]) { free(GI[i]); GI[i] = nullptr; } }
	return 0;
}

void run_spacduel()
{
	update_input_ports();
	pokey_set_allpot_n(0, (uint8_t)readinputportbytag("DSW0"));
	pokey_set_allpot_n(1, (uint8_t)readinputportbytag("DSW1"));
	cpu_run_all();
	pokey_frame_end();
}

void end_spacduel()
{
	pokey_stop();
	earom_save();
}
