// -----------------------------------------------------------------------------
// pokey_lite.h - One- or two-chip adapter for the c012294 POKEY core (from AAE).
//
// A cut-down version of AAE's c012294_interface.cpp for this project: the
// chips are clocked by catch-up from CPU 0's running cycle count. Before every
// register access, and once at the end of each frame, the CPU cycles that
// passed since the last catch-up are turned into POKEY clocks
// (pokey_timebase.h) and the core is advanced by them. At frame end the
// finished audio of all chips goes to one mixer stream channel.
// -----------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include "cpu_fw.h"

// Start the chips (1 or 2). clock_hz: POKEY clock; mixer_ch: a free mixer
// channel; volume: 0..255. Returns true on success.
bool pokey_start(int clock_hz, int mixer_ch, int volume, int chips = 1);
void pokey_stop();

// Pin levels for the eight pot inputs (DIP switches strapped to them, as on
// Asteroids Deluxe and Space Duel): read back through ALLPOT.
void pokey_set_allpot(uint8_t lines);              // chip 0
void pokey_set_allpot_n(int chip, uint8_t lines);

// Bring the chips to the end of the frame and hand their audio to the mixer.
void pokey_frame_end();

// Memory handlers for chips mapped over 16 bytes each.
unsigned char pokey_1_r(unsigned int address, struct MemoryReadByte* psMemRead);
void          pokey_1_w(unsigned int address, unsigned char data, struct MemoryWriteByte* psMemWrite);
unsigned char pokey_2_r(unsigned int address, struct MemoryReadByte* psMemRead);
void          pokey_2_w(unsigned int address, unsigned char data, struct MemoryWriteByte* psMemWrite);
