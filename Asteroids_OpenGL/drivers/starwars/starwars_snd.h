#pragma once
// -----------------------------------------------------------------------------
// Star Wars sound board (Atari 1983): the sound 6809, the main <-> sound latches
// and ready flags, and the 6532 RIOT that sits on the sound CPU's bus. Ported
// from AAE sndhrdwr/starwars_snd.cpp (MAME 0.159 audio/starwars.c).
//
// STAGE 2: the sound CPU's chip writes reach real chips:
//   - four POKEYs (C012294, sys_audio/pokey_lite) at 0x1800-0x183f -> starwars_pokey_write()
//   - TMS5220 speech chip (tms5220.cpp), strobed by RIOT port A -> starwars_tms5220_*()
// Their audio goes to the mixer once per frame from starwars_snd_frame_end().
// -----------------------------------------------------------------------------

#include "cpu_fw.h"
#include "types.h"

// Lifecycle (called from starwars.cpp).
int  starwars_snd_start();        // after the CPUs are configured; returns 1 on success
void starwars_snd_stop();
void starwars_snd_machine_reset();// main-CPU reset: RIOT and the latches (MAME machine_reset)
void starwars_snd_frame_end();    // once per 60 Hz frame, after both CPUs ran (stage 2: mix out)

// Called after every sound-CPU instruction (RIOT timer).
void starwars_snd_poll();

// Main CPU side: 0x4400 read / write, 0x4401 flags, 0x46e0 sound reset.
UINT8 starwars_main_read_r(UINT32 address, struct MemoryReadByte* psMemRead);
UINT8 starwars_main_ready_flag_r(UINT32 address, struct MemoryReadByte* psMemRead);
void  starwars_main_wr_w(UINT32 address, UINT8 data, struct MemoryWriteByte* psMemWrite);
void  starwars_soundrst_w(UINT32 address, UINT8 data, struct MemoryWriteByte* psMemWrite);

// Sound CPU side: 0x0800 read / 0x0000 write latch, RIOT at 0x1080, POKEYs at 0x1800.
UINT8 starwars_sin_r(UINT32 address, struct MemoryReadByte* psMemRead);
void  starwars_sout_w(UINT32 address, UINT8 data, struct MemoryWriteByte* psMemWrite);
UINT8 starwars_riot_r(UINT32 address, struct MemoryReadByte* psMemRead);
void  starwars_riot_w(UINT32 address, UINT8 data, struct MemoryWriteByte* psMemWrite);
void  starwars_quadpokey_w(UINT32 address, UINT8 data, struct MemoryWriteByte* psMemWrite);

// Write counts since start (diagnostics): per-POKEY register writes, bytes sent to the speech chip.
void starwars_snd_stats(UINT32 pokeyWrites[4], UINT32* speechBytes);

// ---- Chip access (implemented in starwars_snd.cpp) -------------------------
// offset is the address inside 0x1800-0x183f (0..0x3f): chip = (offset >> 3) & ~4,
// register = (offset & 7) | ((offset & 0x20) >> 2), as AAE quad_pokey_w().
void starwars_pokey_write(int offset, UINT8 data);
// TMS5220: the sound CPU strobes /WS (data write) and /RS (status read) on RIOT port A.
void starwars_tms5220_data_w(UINT8 data);
UINT8 starwars_tms5220_status_r();
int  starwars_tms5220_ready();    // 1 = ready to take a byte (RIOT port A bit 2 reads the complement)
