/***************************************************************************
	Star Wars (Atari, 1983), revision 2 - colour vector game, stage 1 (silent).

	Driver from AAE drivers/starwars.cpp and machine/starwars_machine.cpp (MAME
	team code, Steve Baines' math box): memory maps, inputs, X2212 NVRAM, the
	matrix processor (math box) and divider, the yoke calibration hold.

	CPUs: the main 6809 and the sound 6809 (starwars_snd.cpp), both 1,512,000 Hz,
	AAE's cpu_m6809 core, scheduled by cpu_control like the 6502 and Z80 cores.
	The main IRQ is 3 kHz / 12 = 246.09 Hz, every 6144 main-CPU cycles, held until
	the program writes $4660 (irqclr). Unlike Space Duel this board is NOT slowed
	to put four IRQs in a frame: 6144 cycles is 4.1 per 60 Hz frame, so the IRQ is
	timed against the CPU's cycle count (a one-cycle poll timer on CPU 0), not
	against the frame.

	Video: the AVG state machine from AAE vidhrdwr/mame_late_avgdvg.cpp, the Star
	Wars variant (avg_starwars: vector RAM read straight, colour and 8-bit
	intensity from the STAT word), run to HALT when the game strobes VGGO and
	drawn straight away (this project's scheduler has no AVG timers). VG_HALT
	reads busy for as long as the list took on the real AVG. Points go through
	MAME's vector_update mapping (visible area -> 0..1024, clipped to the
	picture) into the beam renderer.
***************************************************************************/

#include "starwars.h"
#include "starwars_snd.h"
#include "asteroid.h"
#include "inptport.h"
#include "mame_driver.h"
#include "cpu_control.h"
#include "timer.h"
#include "rom_loader.h"
#include "vector_draw.h"
#include "colordefs.h"
#include "sys_log.h"
#include "iniFile.h"
#include "rawinput.h"
#include <cstdio>
#include <cstring>
#include <direct.h>
#include <random>
#include <vector>

extern int init_machine(void);   // asteroid.cpp: shadow input ports
extern HWND win_get_window();    // winmain.cpp

static const int kCpuHz = 1512000;               // MASTER_CLOCK / 8
static const int kMainIrqCycles = 6144;          // 3 kHz / 12
static const int kMasterPerCpuCycle = 8;         // 12.096 MHz AVG / math box clock per CPU cycle

// Visible area (AAE_DRIVER_SCREEN(1024, 768, 0, 250, 0, 280)).
static const int kVisMinX = 0, kVisMaxX = 250, kVisMinY = 0, kVisMaxY = 280;

static unsigned char s_avgProm[0x100];
static unsigned char s_mathProm[0x1000];

// ROM banking (0x6000-0x7fff): bank 0 = 0x6000, bank 1 = 0x10000 in GI[0].
static int bank1 = 0x06000;

/***************************************************************************
	AVG (avg_starwars)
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
unsigned char* s_vram = nullptr;   // CPU 0x0000: vector RAM 0x0000-0x2fff, vector ROM 0x3000-0x3fff
long long s_busyUntil = 0;         // main-CPU cycle when the AVG halts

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

// starwars_strobe2 + avg_common_strobe2: the STAT word carries an 8-bit intensity
// and a colour; the frame-cut at a jump to address 0 is not needed (the list ends
// with HALT and the picture is drawn when it does).
int strobe2()
{
	if ((OP2 == 0) && (vg.dvy12 == 0)) {
		vg.intensity = vg.dvy & 0xff;
		vg.color = (vg.dvy >> 8) & 0xf;
	}
	if (OP2) {
		if (OP0) vg.pc = vg.dvy << 1;   // jump
		else     vg.pc = vg.stack[vg.sp & 3];
	}
	else if (vg.dvy12) {
		vg.scale = vg.dvy & 0xff;
		vg.bin_scale = (vg.dvy >> 8) & 7;
	}
	return 0;
}

// avg_common_strobe3 + starwars_strobe3.
int strobe3()
{
	int cycles = 0;
	vg.halt = OP0;

	if ((vg.op & 5) == 0) {
		cycles = OP1 ? 0x100 - (vg.timer & 0xff) : 0x8000 - vg.timer;
		vg.timer = 0;
		vg.xpos += ((((vg.dvx >> 3) ^ vg.xdac_xor) - 0x200) * cycles * (vg.scale ^ 0xff)) >> 4;
		vg.ypos -= ((((vg.dvy >> 3) ^ vg.ydac_xor) - 0x200) * cycles * (vg.scale ^ 0xff)) >> 4;

		// Intensity as AAE draws it: the 3-bit Z from the vector word times the STAT
		// intensity, lifted by 0x3f so the dim end is visible, capped at 0xff. The
		// brightest vectors reach 0xff and are NOT normalised against the frame.
		int z = ((vg.int_latch >> 1) * vg.intensity) >> 3;
		if (z) z += 0x3f;
		if (z > 0xff) z = 0xff;
		add_point(vg.xpos, vg.ypos, color111(vg.color), z);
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

// MAME render_clip_line (Cohen-Sutherland): true = the line is entirely outside.
struct Bounds { float x0, y0, x1, y1; };

bool clip_line(Bounds* b, const Bounds& clip)
{
	for (;;) {
		int code0 = 0, code1 = 0;
		if (b->y0 > clip.y1) code0 |= 1;
		if (b->y0 < clip.y0) code0 |= 2;
		if (b->x0 > clip.x1) code0 |= 4;
		if (b->x0 < clip.x0) code0 |= 8;
		if (b->y1 > clip.y1) code1 |= 1;
		if (b->y1 < clip.y0) code1 |= 2;
		if (b->x1 > clip.x1) code1 |= 4;
		if (b->x1 < clip.x0) code1 |= 8;

		if ((code0 | code1) == 0) return false;   // trivial accept
		if ((code0 & code1) != 0) return true;    // trivial reject

		const int thiscode = code0 ? code0 : code1;
		float x, y;
		if (thiscode & 1) {          // off the bottom
			x = b->x0 + (b->x1 - b->x0) * (clip.y1 - b->y0) / (b->y1 - b->y0);
			y = clip.y1;
		}
		else if (thiscode & 2) {     // off the top
			x = b->x0 + (b->x1 - b->x0) * (clip.y0 - b->y0) / (b->y1 - b->y0);
			y = clip.y0;
		}
		else if (thiscode & 4) {     // off the right
			y = b->y0 + (b->y1 - b->y0) * (clip.x1 - b->x0) / (b->x1 - b->x0);
			x = clip.x1;
		}
		else {                       // off the left
			y = b->y0 + (b->y1 - b->y0) * (clip.x0 - b->x0) / (b->x1 - b->x0);
			x = clip.x0;
		}

		if (thiscode == code0) { b->x0 = x; b->y0 = y; }
		else                   { b->x1 = x; b->y1 = y; }
	}
}

// Draw the finished list: MAME vector_update, visible area -> 0..1024 (y down).
void avg_emit()
{
	// The first point is reached with the beam off (MAME vg_flush).
	if (s_points.empty()) return;
	const float xs = 1024.0f / (65536.0f * (kVisMaxX - kVisMinX));
	const float ys = 1024.0f / (65536.0f * (kVisMaxY - kVisMinY));
	const Bounds clip = { 0.0f, 0.0f, 1024.0f, 1024.0f };
	beam_clear();
	INT32 lastx = s_points[0].x, lasty = s_points[0].y;
	for (size_t i = 1; i < s_points.size(); ++i) {
		const AvgPoint& p = s_points[i];
		if (p.intensity != 0 && (p.col & 0x00FFFFFF)) {
			Bounds c;
			c.x0 = (lastx - kVisMinX * 65536.0f) * xs;
			c.y0 = (lasty - kVisMinY * 65536.0f) * ys;
			c.x1 = (p.x - kVisMinX * 65536.0f) * xs;
			c.y1 = (p.y - kVisMinY * 65536.0f) * ys;
			if (!clip_line(&c, clip))
				beam_add_line(c.x0, c.y0, c.x1 + 0.00001f, c.y1 + 0.00001f, p.intensity, p.col);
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
			vg.data = s_vram[vg.pc];   // avg_starwars: no byte swap
			master += kHandlers[vg.state_latch & 7]();
		}
		vg.state_latch = (UINT8)((vg.halt << 4) | (vg.state_latch & 0xf));
		master += 8;
	}

	// MAME keeps the old picture when a list is very short (go_w's > 10 test).
	if (s_points.size() > 10) avg_emit();
	s_busyUntil = cpu_get_eterna_ticks(CPU0) + master / kMasterPerCpuCycle;
}

int avg_done()
{
	return cpu_get_eterna_ticks(CPU0) >= s_busyUntil;
}

} // namespace

/***************************************************************************
	X2212 NVRAM (256 x 4-bit): a live SRAM side the CPU reads and writes, and an
	EEPROM side that only moves in bulk on a store (SRAM -> EEPROM) or recall
	(EEPROM -> SRAM) pulse. The EEPROM side is what is kept in nvram\starwars.nv.
***************************************************************************/
static UINT8 nvram_sram[0x100];     // live side, 0x4500-0x45ff
static UINT8 nvram_eeprom[0x100];   // non-volatile side; saved and loaded
static UINT8 x2212_store_state = 0;
static UINT8 x2212_recall_state = 0;
static const char* kNvramPath = "nvram\\starwars.nv";

static void x2212_store_now()
{
	memcpy(nvram_eeprom, nvram_sram, sizeof(nvram_eeprom));
}

// Store line (active high, rising-edge triggered).
static void x2212_store_line_w(int state)
{
	if (state != 0 && !x2212_store_state)
		x2212_store_now();
	x2212_store_state = (state != 0);
}

// Recall line (active high, rising-edge triggered).
static void x2212_recall_line_w(int state)
{
	if (state != 0 && !x2212_recall_state)
		memcpy(nvram_sram, nvram_eeprom, sizeof(nvram_sram));
	x2212_recall_state = (state != 0);
}

// Writes keep the low nibble; reads report the unused high nibble as all ones.
WRITE_HANDLER(sw_nvram_w) { nvram_sram[address & 0xff] = data & 0x0f; }
READ_HANDLER(sw_nvram_r) { return (nvram_sram[address & 0xff] & 0x0f) | 0xf0; }

// Power-up: the EEPROM side comes from the file (0xff on first boot), the live
// side always starts as all ones, both lines idle.
static void nvram_load()
{
	memset(nvram_eeprom, 0xff, sizeof(nvram_eeprom));
	FILE* f = fopen(kNvramPath, "rb");
	if (f) {
		if (fread(nvram_eeprom, 1, sizeof(nvram_eeprom), f) != sizeof(nvram_eeprom))
			memset(nvram_eeprom, 0xff, sizeof(nvram_eeprom));
		fclose(f);
	}
	memset(nvram_sram, 0xff, sizeof(nvram_sram));
	x2212_store_state = 0;
	x2212_recall_state = 0;
}

// Power-down: the chip's autostore copies the SRAM side over before the file is written.
static void nvram_save()
{
	x2212_store_now();
	_mkdir("nvram");
	FILE* f = fopen(kNvramPath, "wb");
	if (!f) { LOG_ERROR("Could not write %s", kNvramPath); return; }
	fwrite(nvram_eeprom, 1, sizeof(nvram_eeprom), f);
	fclose(f);
}

/***************************************************************************
	Yoke calibration hold (AAE starwars.cpp).

	The game calibrates the yoke itself: RHLIM (IRQ, once per picture) keeps a low
	limit (RHS_LO) and a spread multiplier (RHS_SP) per pot and computes
	    normalised = (pot - LO) * (1 + SP/256) - $80
	and both only ever correct downward, one step per picture, while the yoke is
	held against a stop; everything else pushes them up (power-up, every game start,
	the value saved in NVRAM). An emulated pot that spans the whole ADC (0..$FF,
	centre $80) needs LO = SP = 0, and any upward drift puts a centred yoke off to
	one side. With yoke_cal on (the default) the driver keeps LO and SP at the
	values a perfectly calibrated full-travel pot has, so a centred yoke is the
	centre of the screen from the first frame.

	The two RAM blocks are found in the ROM itself: RHCTRL loads them as
	    LDX #RHEOP / LDA <PT_VL2 / NOP / JSR RHLIM / LDA RHS_NML,X / CMPA #..
	once for pitch and again for yaw ($F18D: blocks $4866 / $486F in this set).
***************************************************************************/
static const int kYokeRhsLo = 0;   // low limit
static const int kYokeRhsSp = 2;   // spread multiplier

static UINT16 yoke_block[2];
static int yoke_blocks = 0;
static bool yoke_cal = true;

static void yoke_cal_find()
{
	const UINT8* rom = GI[0];

	yoke_blocks = 0;
	for (int a = 0x6000; a < 0xfff0 && yoke_blocks < 2; a++)
	{
		if (rom[a] == 0x8e && rom[a + 3] == 0x96 && rom[a + 5] == 0x12 && rom[a + 6] == 0xbd
			&& rom[a + 9] == 0xa6 && rom[a + 10] == 0x04 && rom[a + 11] == 0x81)
		{
			const UINT16 block = (UINT16)((rom[a + 1] << 8) | rom[a + 2]);
			// Program RAM only, and not the block already found.
			if (block >= 0x4800 && block < 0x5000 - 8 && (yoke_blocks == 0 || yoke_block[0] != block))
				yoke_block[yoke_blocks++] = block;
		}
	}

	if (yoke_blocks == 2)
		LOG_INFO("starwars: yoke calibration blocks at $%04X (pitch) and $%04X (yaw)", yoke_block[0], yoke_block[1]);
	else
	{
		yoke_blocks = 0;
		LOG_INFO("starwars: no yoke calibration code found, yoke_cal has no effect");
	}
}

static void yoke_cal_hold()
{
	if (!yoke_cal) return;
	for (int i = 0; i < yoke_blocks; i++)
	{
		GI[0][yoke_block[i] + kYokeRhsLo] = 0;
		GI[0][yoke_block[i] + kYokeRhsSp] = 0;
	}
}

/***************************************************************************
	The yoke: two 8-bit pots read through the ADC (0..255, centre 0x80).
	Mouse: relative motion moves them. Arrow keys are the fallback: while held
	they push the pot, and on release a key-driven pot springs back to centre
	(a mouse-driven pot stays where it was left, like a real yoke).
***************************************************************************/
enum { POT_PITCH = 0, POT_YAW = 1 };
static float s_pot[2] = { 128.0f, 128.0f };
static bool  s_potByKey[2] = { false, false };
static float s_mouseSens = 0.3f;     // pot units per mouse count (ini [starwars] mouse_sensitivity)
static bool  s_mouseInvertY = false; // ini [starwars] mouse_invert_y
static const float kKeyStep = 4.0f;      // pot units per 60 Hz frame while an arrow is held
static const float kKeyRecentre = 8.0f;  // pot units per frame back to centre after release

static void pot_clamp(int i)
{
	if (s_pot[i] < 0.0f) s_pot[i] = 0.0f;
	if (s_pot[i] > 255.0f) s_pot[i] = 255.0f;
}

static void yoke_update()
{
	int dx = 0, dy = 0;
	get_mouse_mickeys(&dx, &dy);   // always drain, so old motion cannot pile up
	if (GetForegroundWindow() != win_get_window()) dx = dy = 0;

	if (dx) { s_pot[POT_YAW] += dx * s_mouseSens; s_potByKey[POT_YAW] = false; }
	if (dy) { s_pot[POT_PITCH] += (s_mouseInvertY ? -dy : dy) * s_mouseSens; s_potByKey[POT_PITCH] = false; }

	// Keys: left/right = yaw, up/down = pitch (up lowers the value, as MAME's AD stick).
	const int keys = (int)readinputportbytag("YOKE");
	const int yawDir = ((keys & 0x02) ? 1 : 0) - ((keys & 0x01) ? 1 : 0);
	const int pitchDir = ((keys & 0x08) ? 1 : 0) - ((keys & 0x04) ? 1 : 0);
	const int dirs[2] = { pitchDir, yawDir };
	for (int i = 0; i < 2; i++) {
		if (dirs[i]) {
			s_pot[i] += dirs[i] * kKeyStep;
			s_potByKey[i] = true;
		}
		else if (s_potByKey[i]) {
			if (s_pot[i] > 128.0f)      { s_pot[i] -= kKeyRecentre; if (s_pot[i] <= 128.0f) { s_pot[i] = 128.0f; s_potByKey[i] = false; } }
			else if (s_pot[i] < 128.0f) { s_pot[i] += kKeyRecentre; if (s_pot[i] >= 128.0f) { s_pot[i] = 128.0f; s_potByKey[i] = false; } }
			else s_potByKey[i] = false;
		}
		pot_clamp(i);
	}
}

/***************************************************************************
	Math box (matrix processor + divider), AAE machine/starwars_machine.cpp
***************************************************************************/
/* Control select values for ADC_R */
#define kPitch		0
#define kYaw		1
#define kThrust		2

/* Constants for matrix processor operations */
#define M_NOP		0x00
#define LAC			0x01
#define READ_ACC	0x02
#define M_HALT		0x04
#define INC_BIC		0x08
#define CLEAR_ACC	0x10
#define LDC			0x20
#define LDB			0x40
#define LDA			0x80

static UINT8 control_num = kPitch;

static int MPA; /* PROM address counter */
static int BIC; /* Block index counter  */

/* Matrix processor busy flag (IN1 bit 7): the main-CPU cycle the last run_mproc()
 * finishes at, from the 12.096 MHz clock (matrix_flag_r / m_math_timer in MAME). */
static long long math_busy_until = 0;

static INT16 A, B, C;
static INT32 ACC;

/* Starwars divider state - UINT16 so the restoring-division wraparound matches MAME. */
static UINT16 dvd_shift;
static UINT16 quotient_shift;
static UINT16 divisor;
static UINT16 dividend;

/* Decoded PROM elements */
static UINT8 PROM_STR[1024]; /* instruction strobe only */
static UINT8 PROM_MAS[1024]; /* direct address only */
static UINT8 PROM_AM[1024];  /* address mode select only */

static void swmathbox_init(void)
{
	const UINT8* src = s_mathProm;

	for (int cnt = 0; cnt < 1024; cnt++)
	{
		/* translate PROMS into 16 bit code */
		int val = (src[0x0c00 + cnt]) & 0x000f; /* Set LS nibble */
		val |= (src[0x0800 + cnt] << 4) & 0x00f0;
		val |= (src[0x0400 + cnt] << 8) & 0x0f00;
		val |= (src[0x0000 + cnt] << 12) & 0xf000; /* Set MS nibble */

		/* perform pre-decoding */
		PROM_STR[cnt] = (UINT8)((val >> 8) & 0x00ff);
		PROM_MAS[cnt] = (UINT8)(val & 0x007f);
		PROM_AM[cnt] = (UINT8)((val >> 7) & 0x0001);
	}
}

static void swmathbox_reset(void)
{
	MPA = BIC = 0;
	math_busy_until = 0;
}

static void run_mproc(void)
{
	UINT8* RAM = GI[0];
	int RAMWORD = 0;
	int MA_byte;
	int tmp;
	int M_STOP = 100000; /* Limit on number of instructions allowed before halt */
	int MA;
	int IP15_8, IP7, IP6_0; /* Instruction PROM values */
	int mptime = 0;

	/* loop until finished */
	while (M_STOP > 0)
	{
		/* each step of the matrix processor takes five clock cycles */
		mptime += 5;

		/* fetch the current instruction data */
		IP15_8 = PROM_STR[MPA];
		IP7 = PROM_AM[MPA];
		IP6_0 = PROM_MAS[MPA];

		/* construct the current RAM address */
		if (IP7 == 0)
			MA = (IP6_0 & 3) | ((BIC & 0x01ff) << 2);	/* MA10-2 set to BIC8-0 */
		else
			MA = IP6_0;

		/* convert RAM offset to eight bit addressing (2kx8 rather than 1k*16)
			and apply the base address of the math RAM (0x5000 in the main map). */
		MA_byte = 0x5000 + (MA << 1);
		RAMWORD = (RAM[MA_byte + 1] & 0x00ff) | ((RAM[MA_byte] & 0x00ff) << 8);

		/*
		 * RAMWORD is the sixteen bit Math RAM value for the selected address
		 * MA_byte is the base address of this location as seen by the main CPU
		 * IP is the 16 bit instruction word from the PROM. IP7_0 have already
		 * been used in the address selection stage
		 * IP15_8 provide the instruction strobes
		 */

		/* The accumulator is built from two ls299 (msb) and two ls164
		 * (lsb). You can only read/write the 16 msb. The lsb are
		 * used while adding up multiplication results giving better
		 * accuracy.
		 */

		/* 0x10 - CLEAR_ACC */
		if (IP15_8 & CLEAR_ACC)
		{
			ACC = 0;
		}

		/* 0x01 - LAC (also clears lsb)*/
		if (IP15_8 & LAC)
			ACC = (INT32)((UINT32)RAMWORD << 16);

		/* 0x02 - READ_ACC */
		if (IP15_8 & READ_ACC)
		{
			RAM[MA_byte + 1] = (UINT8)((ACC >> 16) & 0xff);
			RAM[MA_byte] = (UINT8)((ACC >> 24) & 0xff);
		}

		/* 0x04 - M_HALT */
		if (IP15_8 & M_HALT)
			M_STOP = 0;

		/* 0x08 - INC_BIC */
		if (IP15_8 & INC_BIC)
			BIC = (BIC + 1) & 0x1ff; /* Restrict to 9 bits */

		/* 0x20 - LDC*/
		if (IP15_8 & LDC)
		{
			C = (INT16)RAMWORD;

			/* This is a serial subtractor - multiplier (74ls384) -
			 * accumulator. For the full calculation 33 GMCLK pulses
			 * are generated. The calculation performed is:
			 *
			 * ACC = ACC + (A - B) * C
			 */

			ACC += (((INT32)(A - B) << 1) * C) << 1;

			/* A and B are sign extended (requred by the ls384). After
			 * multiplication they just contain the sign.
			 */
			A = (INT16)((A & 0x8000) ? 0xffff : 0);
			B = (INT16)((B & 0x8000) ? 0xffff : 0);

			/* The multiply-add holds the main matrix processor counter
			 * for 33 cycles
			 */
			mptime += 33;
		}

		/* 0x40 - LDB */
		if (IP15_8 & LDB)
			B = (INT16)RAMWORD;

		/* 0x80 - LDA */
		if (IP15_8 & LDA)
			A = (INT16)RAMWORD;

		/*
		 * Now update the PROM address counter
		 * Done like this because the top two bits are not part of the counter
		 * This means that each of the four pages should wrap around rather than
		 * leaking from one to another.
		 */
		tmp = MPA + 1;
		MPA = (MPA & 0x0300) | (tmp & 0x00ff); /* New MPA value */

		M_STOP--; /* Decrease count */
	}

	/* MATH_RUN reads set until mptime master clocks (8 per CPU cycle) have elapsed. */
	math_busy_until = cpu_get_eterna_ticks(CPU0) + mptime / kMasterPerCpuCycle;
}

READ_HANDLER(sw_prng_r)
{
	/* MAME 0.159 returns machine().rand(); AAE uses a Mersenne Twister seeded from entropy. */
	static std::mt19937 rng(std::random_device{}());
	static std::uniform_int_distribution<int> dist(0, 255);
	return (UINT8)dist(rng);
}

READ_HANDLER(sw_divider_reh_r) { return (UINT8)((quotient_shift & 0xff00) >> 8); }
READ_HANDLER(sw_divider_rel_r) { return (UINT8)(quotient_shift & 0x00ff); }

WRITE_HANDLER(sw_mathbox_w)
{
	int i;

	data &= 0xff;
	switch (address)
	{
	case 0:	/* mw0 */
		MPA = data << 2;	/* Set starting PROM address */
		run_mproc();		/* and run the Matrix Processor */
		break;

	case 1:	/* mw1 */
		BIC = (BIC & 0x00ff) | ((data & 0x01) << 8);
		break;

	case 2:	/* mw2 */
		BIC = (BIC & 0x0100) | data;
		break;

	case 4: /* dvsrh */
		divisor = (UINT16)((divisor & 0x00ff) | (data << 8));
		dvd_shift = dividend;
		quotient_shift = 0;
		break;

	case 5: /* dvsrl */
		/* Divide is triggered by the write to the low byte (the 6809 writes 16 bits
		 * high byte first). */
		divisor = (UINT16)((divisor & 0xff00) | data);

		/*
		 * Simple restoring division as shown in the schematics. The algorithm
		 * produces the same "wrong" results as the hardware if divisor < 2*dividend
		 * or divisor > 0x8000.
		 */
		for (i = 1; i < 16; i++)
		{
			quotient_shift <<= 1;
			if (((INT32)dvd_shift + (divisor ^ 0xffff) + 1) & 0x10000)
			{
				quotient_shift |= 1;
				dvd_shift = (UINT16)((dvd_shift + (divisor ^ 0xffff) + 1) << 1);
			}
			else
			{
				dvd_shift <<= 1;
			}
		}
		break;

	case 6: /* dvddh */
		dividend = (UINT16)((dividend & 0x00ff) | (data << 8));
		break;

	case 7: /* dvddl */
		dividend = (UINT16)((dividend & 0xff00) | data);
		break;

	default:
		break;
	}
}

/***************************************************************************
	Inputs and I/O
***************************************************************************/

// IN1: bit 6 = VG_HALT (the AVG has finished), bit 7 = MATH_RUN (matrix processor
// busy). Both thumb-trigger bits (0x10 / 0x20) come from the one yoke trigger: the
// real yoke has two switches wired to the same job, so any fire press, from either
// bit's key or the left mouse button, pulls both down.
READ_HANDLER(sw_in1_r)
{
	int x = (int)readinputportbytag("IN1");

	const bool fire = ((x & 0x30) != 0x30)
		|| (mouse_b & 1)
		|| osd_key_pressed(OSD_KEY_LCONTROL) || osd_key_pressed(OSD_KEY_RCONTROL);
	if (fire) x &= ~0x30;

	if (cpu_get_eterna_ticks(CPU0) < math_busy_until) x |= 0x80; else x &= ~0x80;
	if (avg_done()) x |= 0x40; else x &= ~0x40;
	return (UINT8)x;
}

READ_HANDLER(sw_in0_r) { return (UINT8)readinputportbytag("IN0"); }
READ_HANDLER(sw_dsw0_r) { return (UINT8)readinputportbytag("DSW"); }
READ_HANDLER(sw_dsw1_r) { return (UINT8)readinputportbytag("DS1"); }

READ_HANDLER(sw_adc_r)
{
	if (control_num == kPitch) return (UINT8)(int)s_pot[POT_PITCH];   /* pitch */
	if (control_num == kYaw)   return (UINT8)(int)s_pot[POT_YAW];     /* yaw */
	return 0;                                                          /* unused thrust */
}

WRITE_HANDLER(sw_adc_select_w) { control_num = (UINT8)address; }

// A write anywhere in $46a0-$46bf pulses /STORE: SRAM -> EEPROM.
WRITE_HANDLER(sw_nstore_w)
{
	x2212_store_line_w(0);
	x2212_store_line_w(1);
	x2212_store_line_w(0);
}

// Output latch: $4680-$469f, register selected by the low 3 address bits.
WRITE_HANDLER(sw_out_w)
{
	switch (address & 7)
	{
	case 0:		/* coin counter 1 */
	case 1:		/* coin counter 2 */
	case 2:		/* LED 3 */
	case 3:		/* LED 2 */
		break;

	case 4:		/* bank switch */
		bank1 = (data & 0x80) ? 0x10000 : 0x06000;
		break;

	case 5:		/* reset PRNG: MAME 0.159 does nothing here */
		break;

	case 6:		/* LED 1 */
		break;

	case 7:		/* NVRAM array recall (active low) */
		x2212_recall_line_w(~data & 0x80);
		break;
	}
}

WRITE_HANDLER(sw_vg_go_w) { avg_go(); }
WRITE_HANDLER(sw_vg_reset_w) { avg_reset(); }

// A write anywhere in $4660-$467f clears the latched main IRQ (MAME irq_ack_w).
WRITE_HANDLER(sw_irqclr) { m_cpu_6809[0]->irq_line(false); }

READ_HANDLER(sw_bank1_r) { return GI[0][bank1 + address]; }

/***************************************************************************
	Main IRQ: every 6144 main-CPU cycles, timed against the CPU's own cycle
	count so it neither drifts nor depends on the frame rate. Raised from a
	one-cycle poll timer on CPU 0 (a step is never shorter), held (the core
	treats the line as a latch) until the program writes $4660.
***************************************************************************/
static long long s_nextIrq = 0;
static int s_irqPollTimer = -1;

static void main_irq_poll(int)
{
	const long long now = cpu_get_eterna_ticks(CPU0);
	while (now >= s_nextIrq) {
		m_cpu_6809[0]->irq_line(true);
		s_nextIrq += kMainIrqCycles;
	}
}

// starwars_state::machine_reset(): rebank to entry 0, reset the math box, clear the
// main IRQ line and reset the sound board's RIOT and latches. Runs after the main
// CPU's own reset (also on F3).
static void starwars_machine_reset()
{
	bank1 = 0x06000;
	swmathbox_reset();
	m_cpu_6809[0]->irq_line(false);
	starwars_snd_machine_reset();
}

/***************************************************************************
	Memory maps
***************************************************************************/
MEM_READ(StarWarsRead)
MEM_ADDR(0x4300, 0x431f, sw_in0_r)                       // input port 0
MEM_ADDR(0x4320, 0x433f, sw_in1_r)                       // input port 1 (VG_HALT, MATH_RUN)
MEM_ADDR(0x4340, 0x435f, sw_dsw0_r)                      // DIP switches bank 0
MEM_ADDR(0x4360, 0x437f, sw_dsw1_r)                      // DIP switches bank 1
MEM_ADDR(0x4380, 0x439f, sw_adc_r)                       // ADC (yoke pots)
MEM_ADDR(0x4400, 0x4400, starwars_main_read_r)           // sound latch
MEM_ADDR(0x4401, 0x4401, starwars_main_ready_flag_r)     // sound ready flags
MEM_ADDR(0x4500, 0x45ff, sw_nvram_r)                     // X2212
MEM_ADDR(0x4700, 0x4700, sw_divider_reh_r)
MEM_ADDR(0x4701, 0x4701, sw_divider_rel_r)
MEM_ADDR(0x4703, 0x4703, sw_prng_r)
MEM_ADDR(0x4800, 0x5fff, MRA_RAM)                        // CPU and math RAM
MEM_ADDR(0x6000, 0x7fff, sw_bank1_r)                     // banked ROM
MEM_END                                                  // 0x8000-0xffff: plain ROM

MEM_WRITE(StarWarsWrite)
MEM_ADDR(0x0000, 0x2fff, MWA_RAM)                        // vector RAM
MEM_ADDR(0x3000, 0x3fff, MWA_ROM)                        // vector ROM
MEM_ADDR(0x4400, 0x4400, starwars_main_wr_w)             // sound latch
MEM_ADDR(0x4500, 0x45ff, sw_nvram_w)
MEM_ADDR(0x4600, 0x461f, sw_vg_go_w)                     // VGGO
MEM_ADDR(0x4620, 0x463f, sw_vg_reset_w)                  // VGRST
MEM_ADDR(0x4640, 0x465f, watchdog_reset_w)               // WDCLR
MEM_ADDR(0x4660, 0x467f, sw_irqclr)                      // clear periodic interrupt
MEM_ADDR(0x4680, 0x469f, sw_out_w)
MEM_ADDR(0x46a0, 0x46bf, sw_nstore_w)
MEM_ADDR(0x46c0, 0x46c2, sw_adc_select_w)                // which ADC channel (0-2) is read
MEM_ADDR(0x46e0, 0x46e0, starwars_soundrst_w)
MEM_ADDR(0x4700, 0x4707, sw_mathbox_w)
MEM_ADDR(0x4800, 0x5fff, MWA_RAM)                        // CPU and math RAM
MEM_ADDR(0x6000, 0xffff, MWA_ROM)                        // main ROM
MEM_END

// Sound CPU (starwars_snd.cpp). 0x4000-0xffff is ROM, 0x2000-0x27ff and the RIOT's 128
// bytes at 0x1000 are RAM.
MEM_READ(StarWarsAudioRead)
MEM_ADDR(0x0800, 0x0fff, starwars_sin_r)                 // main -> sound latch
MEM_ADDR(0x1000, 0x107f, MRA_RAM)                        // 6532 RAM
MEM_ADDR(0x1080, 0x109f, starwars_riot_r)                // 6532 registers
MEM_ADDR(0x2000, 0x27ff, MRA_RAM)                        // program RAM
MEM_ADDR(0x4000, 0xbfff, MRA_ROM)
MEM_ADDR(0xc000, 0xffff, MRA_ROM)
MEM_END

MEM_WRITE(StarWarsAudioWrite)
MEM_ADDR(0x0000, 0x07ff, starwars_sout_w)                // sound -> main latch
MEM_ADDR(0x1000, 0x107f, MWA_RAM)                        // 6532 RAM
MEM_ADDR(0x1080, 0x109f, starwars_riot_w)
MEM_ADDR(0x1800, 0x183f, starwars_quadpokey_w)           // four POKEYs
MEM_ADDR(0x2000, 0x27ff, MWA_RAM)                        // program RAM
MEM_ADDR(0x4000, 0xbfff, MWA_ROM)
MEM_ADDR(0xc000, 0xffff, MWA_ROM)
MEM_END

INPUT_PORTS_START(starwars)
PORT_START("IN0")
PORT_BIT(0x01, IP_ACTIVE_LOW, IPT_COIN2)
PORT_BIT(0x02, IP_ACTIVE_LOW, IPT_COIN1)
PORT_BIT(0x04, IP_ACTIVE_LOW, IPT_COIN3)
PORT_BIT(0x08, IP_ACTIVE_LOW, IPT_TILT)
PORT_BITX(0x10, 0x10, IPT_DIPSWITCH_NAME | IPF_TOGGLE, "Service Mode", OSD_KEY_F2, IP_JOY_NONE)
PORT_DIPSETTING(0x10, "Off")
PORT_DIPSETTING(0x00, "On")
PORT_BIT(0x20, IP_ACTIVE_HIGH, IPT_UNUSED)
PORT_BIT(0x40, IP_ACTIVE_LOW, IPT_START2)
PORT_BIT(0x80, IP_ACTIVE_LOW, IPT_START1)

PORT_START("IN1")
PORT_BIT(0x03, IP_ACTIVE_HIGH, IPT_UNUSED)
PORT_BITX(0x04, IP_ACTIVE_LOW, IPT_SERVICE, "Diagnostic Step", OSD_KEY_F1, IP_JOY_NONE)
PORT_BIT(0x08, IP_ACTIVE_HIGH, IPT_UNUSED)
PORT_BIT(0x10, IP_ACTIVE_LOW, IPT_BUTTON2)
PORT_BIT(0x20, IP_ACTIVE_LOW, IPT_BUTTON1)
PORT_BIT(0x40, IP_ACTIVE_HIGH, IPT_UNUSED)   // VG_HALT, added by sw_in1_r
PORT_BIT(0x80, IP_ACTIVE_HIGH, IPT_UNUSED)   // MATH_RUN, added by sw_in1_r

PORT_START("DSW")
PORT_DIPNAME(0x03, 0x00, "Shields")
PORT_DIPSETTING(0x00, "6")
PORT_DIPSETTING(0x01, "7")
PORT_DIPSETTING(0x02, "8")
PORT_DIPSETTING(0x03, "9")
PORT_DIPNAME(0x0c, 0x04, "Difficulty")
PORT_DIPSETTING(0x00, "Easy")
PORT_DIPSETTING(0x04, "Moderate")
PORT_DIPSETTING(0x08, "Hard")
PORT_DIPSETTING(0x0c, "Hardest")
PORT_DIPNAME(0x30, 0x00, "Bonus Shields")
PORT_DIPSETTING(0x00, "0")
PORT_DIPSETTING(0x10, "1")
PORT_DIPSETTING(0x20, "2")
PORT_DIPSETTING(0x30, "3")
PORT_DIPNAME(0x40, 0x00, "Attract Music")
PORT_DIPSETTING(0x00, "On")
PORT_DIPSETTING(0x40, "Off")
PORT_DIPNAME(0x80, 0x80, "Game Mode")
PORT_DIPSETTING(0x00, "Freeze")
PORT_DIPSETTING(0x80, "Normal")

PORT_START("DS1")
PORT_DIPNAME(0x03, 0x02, "Credits/Coin")
PORT_DIPSETTING(0x00, "Free Play")
PORT_DIPSETTING(0x01, "2")
PORT_DIPSETTING(0x02, "1")
PORT_DIPSETTING(0x03, "1/2")
PORT_BIT(0xfc, IP_ACTIVE_HIGH, IPT_UNKNOWN)

// The yoke's keyboard fallback (the pots themselves are read by yoke_update).
PORT_START("YOKE")
PORT_BIT(0x01, IP_ACTIVE_HIGH, IPT_JOYSTICK_LEFT)
PORT_BIT(0x02, IP_ACTIVE_HIGH, IPT_JOYSTICK_RIGHT)
PORT_BIT(0x04, IP_ACTIVE_HIGH, IPT_JOYSTICK_UP)
PORT_BIT(0x08, IP_ACTIVE_HIGH, IPT_JOYSTICK_DOWN)
INPUT_PORTS_END

/***************************************************************************
	Entry points (called from asteroid.cpp's init/run/end for GAME_STARWARS)
***************************************************************************/
int init_starwars()
{
	LOG_INFO("Starting Star Wars init");

	Machine->gamedrv = drivers[0];
	Machine->drv = (Machine->gamedrv) ? Machine->gamedrv->drv : nullptr;
	Machine->gamedrv->name = "starwars";
	Machine->gamedrv->description = "Star Wars";
	Machine->name = Machine->gamedrv->name;
	Machine->input_ports = input_ports_starwars;

	// CPU 0: 0x14000 bytes (the second ROM bank sits at 0x10000); CPU 1: 64K.
	GI[0] = (unsigned char*)malloc(0x14000);
	GI[1] = (unsigned char*)malloc(0x10000);
	GI[2] = (unsigned char*)malloc(0x10000);   // unused; keeps the shared teardown happy
	for (int i = 0; i < 3; i++) {
		if (!GI[i]) { LOG_ERROR("Star Wars: out of memory"); goto fail; }
	}
	memset(GI[0], 0, 0x14000);
	memset(GI[1], 0, 0x10000);
	memset(GI[2], 0, 0x10000);

	{
		// ROM names and places from AAE's ROM_START(starwars) (MAME set "starwars", rev 2).
		const char* kZip = "roms\\starwars.zip";
		struct { const char* name; int addr, size; } main_roms[] = {
			{ "136021-105.1l",   0x3000, 0x1000 },   // vector ROM
			{ "136021.102.1hj",  0x8000, 0x2000 },
			{ "136021.203.1jk",  0xa000, 0x2000 },
			{ "136021.104.1kl",  0xc000, 0x2000 },
			{ "136021.206.1m",   0xe000, 0x2000 },
		};
		for (auto& r : main_roms)
			if (!loadRom(GI[0], kZip, r.name, r.addr, r.size)) { LOG_ERROR("Star Wars: ROM %s failed", r.name); goto fail; }

		// 136021.214.1f is 16K: bank 0 at 0x6000 and bank 1 at 0x10000 (ROM_CONTINUE).
		static unsigned char bankrom[0x4000];
		if (!loadRom(bankrom, kZip, "136021.214.1f", 0x0000, 0x4000)) { LOG_ERROR("Star Wars: ROM 136021.214.1f failed"); goto fail; }
		memcpy(GI[0] + 0x6000, bankrom, 0x2000);
		memcpy(GI[0] + 0x10000, bankrom + 0x2000, 0x2000);

		// Sound ROMs, each also loaded where the vectors and interrupt vectors are read.
		static unsigned char sndrom[0x2000];
		if (!loadRom(sndrom, kZip, "136021-107.1jk", 0x0000, 0x2000)) { LOG_ERROR("Star Wars: ROM 136021-107.1jk failed"); goto fail; }
		memcpy(GI[1] + 0x4000, sndrom, 0x2000);
		memcpy(GI[1] + 0xc000, sndrom, 0x2000);
		if (!loadRom(sndrom, kZip, "136021-208.1h", 0x0000, 0x2000)) { LOG_ERROR("Star Wars: ROM 136021-208.1h failed"); goto fail; }
		memcpy(GI[1] + 0x6000, sndrom, 0x2000);
		memcpy(GI[1] + 0xe000, sndrom, 0x2000);

		// Math box PROMs and the AVG state PROM.
		const char* mathProms[4] = { "136021-110.7h", "136021-111.7j", "136021-112.7k", "136021-113.7l" };
		for (int i = 0; i < 4; i++)
			if (!loadRom(s_mathProm, kZip, mathProms[i], i * 0x400, 0x400)) { LOG_ERROR("Star Wars: PROM %s failed", mathProms[i]); goto fail; }
		if (!loadRom(s_avgProm, kZip, "136021-109.4b", 0x0000, 0x0100)) { LOG_ERROR("Star Wars: AVG PROM failed"); goto fail; }
	}

	// CPUs: two 6809s at 1.512 MHz. The main IRQ and the RIOT come from poll timers
	// timed against each CPU's own cycle count, so the scheduler injects no interrupts.
	for (int i = 0; i < MAX_CPU; i++) {
		Machine->gamedrv->cpu[i].cpu_type = CPU_NONE;
		Machine->gamedrv->cpu[i].cpu_freq = 0;
		Machine->gamedrv->cpu[i].cpu_divisions = 0;
		Machine->gamedrv->cpu[i].cpu_intpass_per_frame = 1;
		Machine->gamedrv->cpu[i].cpu_int_type = 0;
		Machine->gamedrv->cpu[i].int_cpu = nullptr;
	}
	for (int i = 0; i < 2; i++) {
		Machine->gamedrv->cpu[i].cpu_type = CPU_6809;
		Machine->gamedrv->cpu[i].cpu_freq = kCpuHz;
		Machine->gamedrv->cpu[i].cpu_divisions = 100;
		Machine->gamedrv->cpu[i].cpu_intpass_per_frame = 0;
		Machine->gamedrv->cpu[i].cpu_int_type = INT_TYPE_INT;
	}
	Machine->gamedrv->fps = 60;
	Machine->sample_rate = config.audio_samplerate;

	for (int i = 0; i < 2; i++) { delete m_cpu_6809[i]; m_cpu_6809[i] = nullptr; }
	timer_init();
	init_cpu_config();
	init6809(StarWarsRead, StarWarsWrite, 0);
	init6809(StarWarsAudioRead, StarWarsAudioWrite, 1);
	init_machine();

	// Video
	Machine->gamedrv->visible_area.min_x = kVisMinX;
	Machine->gamedrv->visible_area.max_x = kVisMaxX;
	Machine->gamedrv->visible_area.min_y = kVisMinY;
	Machine->gamedrv->visible_area.max_y = kVisMaxY;
	s_vram = GI[0];
	s_xcenter = ((kVisMaxX + kVisMinX) / 2) << 16;
	s_ycenter = ((kVisMaxY + kVisMinY) / 2) << 16;
	vg.xdac_xor = 0x200;
	vg.ydac_xor = 0x200;
	vg.xpos = s_xcenter;
	vg.ypos = s_ycenter;
	avg_reset();
	beam_clear();

	// Machine
	swmathbox_init();
	yoke_cal = get_config_int("starwars", "yoke_cal", 1) != 0;
	yoke_cal_find();
	s_mouseSens = get_config_float("starwars", "mouse_sensitivity", 0.3f);
	s_mouseInvertY = get_config_int("starwars", "mouse_invert_y", 0) != 0;
	s_pot[POT_PITCH] = s_pot[POT_YAW] = 128.0f;
	s_potByKey[0] = s_potByKey[1] = false;
	control_num = kPitch;
	nvram_load();

	// Sound board (silent in stage 1: starwars_snd.h)
	if (!starwars_snd_start()) { LOG_ERROR("Star Wars: sound board start failed"); goto fail; }

	// Main IRQ and the reset hook
	s_nextIrq = cpu_get_eterna_ticks(CPU0) + kMainIrqCycles;
	s_irqPollTimer = timer_set(0.5 / (double)kCpuHz, CPU0, main_irq_poll);
	cpu_set_reset_callback(CPU0, starwars_machine_reset);
	starwars_machine_reset();

	load_input_port_settings();

	LOG_INFO("Finished Star Wars init");
	return 1;

fail:
	for (int i = 0; i < 3; i++) { if (GI[i]) { free(GI[i]); GI[i] = nullptr; } }
	return 0;
}

void run_starwars()
{
	update_input_ports();
	yoke_update();
	yoke_cal_hold();
	cpu_run_all();
	starwars_snd_frame_end();
}

void end_starwars()
{
	cpu_set_reset_callback(CPU0, nullptr);
	timer_remove(s_irqPollTimer);
	s_irqPollTimer = -1;
	starwars_snd_stop();
	nvram_save();
	for (int i = 0; i < 2; i++) { delete m_cpu_6809[i]; m_cpu_6809[i] = nullptr; }
}
