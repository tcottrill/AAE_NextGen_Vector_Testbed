// -----------------------------------------------------------------------------
// pokey_lite.cpp - One- or two-chip adapter for the c012294 POKEY core (from AAE).
// See pokey_lite.h. Time model and frame drain follow AAE's
// c012294_interface.cpp; board profiles and traces are left out.
// -----------------------------------------------------------------------------
#include "pokey_lite.h"
#include "c012294.h"
#include "pokey_timebase.h"
#include "mixer.h"
#include "aae_mame_driver.h"
#include "cpu_control.h"
#include "sys_log.h"
#include "timer.h"
#include <vector>

namespace {

const int kMaxChips = 4;

struct Chip {
	ad_pokey chip;
	uint64_t last_cycles = 0;
	uint64_t remainder = 0;
	int16_t  last_sample = 0;
	std::vector<int16_t> buffer;
};

Chip                 g_chips[kMaxChips];
int                  g_num_chips = 0;
bool                 g_running = false;
int                  g_mixer_ch = -1;
int                  g_buffer_len = 0;
uint32_t             g_clock = 0;
uint64_t             g_cpu_hz = 1;
int                  g_cpu = 0;          // CPU whose cycle count clocks the chips
bool                 g_per_chip = false; // one mixer channel per chip (mixer_ch + i), summed by the mixer
std::vector<int16_t> g_mix;

// Advance a chip to its CPU's present cycle count.
void catch_up(Chip& c)
{
	const uint64_t now = (uint64_t)cpu_get_eterna_ticks(g_cpu);
	if (now <= c.last_cycles) { c.last_cycles = now; return; }
	const uint64_t elapsed = now - c.last_cycles;
	c.last_cycles = now;
	const uint32_t clocks = pokey_clocks_elapsed(elapsed, g_clock, g_cpu_hz, &c.remainder);
	if (clocks) ad_pokey_advance(&c.chip, clocks);
}

Chip* chip_at(int n)
{
	return (g_running && n >= 0 && n < g_num_chips) ? &g_chips[n] : nullptr;
}

} // namespace

bool pokey_start(int clock_hz, int mixer_ch, int volume, int chips, int cpu, bool per_chip_channels)
{
	pokey_stop();

	const int fps = (Machine->gamedrv->fps > 0) ? Machine->gamedrv->fps : 60;
	const int rate = (config.audio_samplerate >= 8000) ? config.audio_samplerate : 44100;
	g_buffer_len = rate / fps;
	if (clock_hz <= 0 || mixer_ch < 0 || g_buffer_len <= 0 || chips < 1 || chips > kMaxChips ||
		cpu < 0 || cpu >= MAX_CPU || (per_chip_channels && mixer_ch + chips > 20)) {
		LOG_ERROR("pokey_start: bad arguments");
		return false;
	}

	g_clock = (uint32_t)clock_hz;
	g_cpu = cpu;
	g_per_chip = per_chip_channels;
	const int f = Machine->gamedrv->cpu[cpu].cpu_freq;
	g_cpu_hz = (uint64_t)(f > 0 ? f : 1);
	g_num_chips = chips;
	g_mix.assign((size_t)g_buffer_len, 0);
	const uint64_t now = (uint64_t)cpu_get_eterna_ticks(g_cpu);

	for (int i = 0; i < g_num_chips; ++i) {
		Chip& c = g_chips[i];
		c.buffer.assign((size_t)g_buffer_len, 0);
		c.last_sample = 0;
		c.remainder = 0;
		c.last_cycles = now;
		// The mixer takes a fixed block per frame; run the core at exactly that
		// many samples per second so nothing piles up in its queue.
		ad_pokey_init(&c.chip, g_clock, (uint32_t)(g_buffer_len * fps));
		ad_pokey_set_measured_audio(&c.chip, 20.0, 1.0);   // core DAC curve, 20 Hz DC removal
		ad_pokey_set_allpot(&c.chip, 0xFF);
	}

	g_mixer_ch = mixer_ch;
	for (int i = 0; i < (g_per_chip ? g_num_chips : 1); ++i) {
		stream_start(g_mixer_ch + i, 0, 16, fps, false);
		sample_set_volume(g_mixer_ch + i, volume);
	}

	g_running = true;
	LOG_INFO("POKEY started: %d chip(s), %d Hz, %d samples per frame, mixer channel %d",
		chips, clock_hz, g_buffer_len, mixer_ch);
	return true;
}

void pokey_stop()
{
	if (!g_running) return;
	for (int i = 0; i < g_num_chips; ++i)
		if (ad_pokey_audio_overruns(&g_chips[i].chip))
			LOG_ERROR("POKEY %d audio: %llu dropped samples", i,
				(unsigned long long)ad_pokey_audio_overruns(&g_chips[i].chip));
	if (g_mixer_ch >= 0)
		for (int i = 0; i < (g_per_chip ? g_num_chips : 1); ++i) stream_stop(g_mixer_ch + i, 0);
	g_mixer_ch = -1;
	g_num_chips = 0;
	g_running = false;
}

void pokey_set_allpot(uint8_t lines)
{
	pokey_set_allpot_n(0, lines);
}

void pokey_set_allpot_n(int chip, uint8_t lines)
{
	if (Chip* c = chip_at(chip)) ad_pokey_set_allpot(&c->chip, lines);
}

void pokey_frame_end()
{
	if (!g_running) return;
	for (int s = 0; s < g_buffer_len; ++s) g_mix[(size_t)s] = 0;

	for (int i = 0; i < g_num_chips; ++i) {
		Chip& c = g_chips[i];
		catch_up(c);
		const int got = ad_pokey_audio_read(&c.chip, c.buffer.data(), g_buffer_len);
		if (got > 0) c.last_sample = c.buffer[(size_t)got - 1];
		// Short block (first frame, or after a reset): hold the last level.
		for (int s = (got > 0 ? got : 0); s < g_buffer_len; ++s) c.buffer[(size_t)s] = c.last_sample;
		if (g_per_chip) {
			if (g_mixer_ch >= 0) stream_update(g_mixer_ch + i, c.buffer.data());
		}
		else if (g_num_chips == 1) {
			g_mix = c.buffer;
		}
		else {
			// Two chips: average, as the board's summing amplifier does.
			for (int s = 0; s < g_buffer_len; ++s)
				g_mix[(size_t)s] = (int16_t)(g_mix[(size_t)s] + c.buffer[(size_t)s] / g_num_chips);
		}
	}
	if (!g_per_chip && g_mixer_ch >= 0) stream_update(g_mixer_ch, g_mix.data());
}

static unsigned char pokey_read(int n, unsigned int address)
{
	Chip* c = chip_at(n);
	if (!c) return 0xFF;
	catch_up(*c);
	return ad_pokey_read(&c->chip, (uint8_t)(address & 0x0F));
}

void pokey_write_chip(int n, int reg, uint8_t data)
{
	if (Chip* c = chip_at(n)) {
		catch_up(*c);
		ad_pokey_write(&c->chip, (uint8_t)(reg & 0x0F), data);
	}
}

static void pokey_write(int n, unsigned int address, unsigned char data)
{
	Chip* c = chip_at(n);
	if (!c) return;
	catch_up(*c);
	ad_pokey_write(&c->chip, (uint8_t)(address & 0x0F), (uint8_t)data);
}

unsigned char pokey_1_r(unsigned int address, struct MemoryReadByte*) { return pokey_read(0, address); }
unsigned char pokey_2_r(unsigned int address, struct MemoryReadByte*) { return pokey_read(1, address); }
void pokey_1_w(unsigned int address, unsigned char data, struct MemoryWriteByte*) { pokey_write(0, address, data); }
void pokey_2_w(unsigned int address, unsigned char data, struct MemoryWriteByte*) { pokey_write(1, address, data); }
