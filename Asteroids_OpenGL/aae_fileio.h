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
// aae_fileio.h - ROM set tables and the shared ROM loader, cut down from
// AAE's fileio/aae_fileio.h. Each driver describes its ROM set with
// ROM_START ... ROM_END; load_roms() reads roms\<archname>.zip into the
// memory regions the table names.
//
// Left out from AAE: CRC and SHA-1 checks, parent (clone) archives and the
// nibble load types. A ROM is found by file name and checked for size only.

#ifndef AAE_FILEIO_H
#define AAE_FILEIO_H

struct RomModule
{
	const char* filename;   // file inside the zip; NULL for a region or the end entry
	unsigned int loadAddr;  // offset in the region; ROM_REGION_START for a region entry
	int romSize;            // bytes to load; the region size for a region entry
	int loadtype;           // ROM_LOAD_*; the region number for a region entry
};

#define ROM_LOAD_NORMAL   0
#define ROM_LOAD_16       1   // every second byte, starting at loadAddr

#define ROM_REGION_START 999

#define ROM_START(name) static struct RomModule rom_##name[] = {
// The third argument (AAE's dispose flag) is accepted and ignored.
#define ROM_REGION(romSize, regionId, disposableFlag) { NULL, ROM_REGION_START, (romSize), (regionId) },
#define ROM_LOAD(filename, loadAddr, romSize) { filename, loadAddr, romSize, ROM_LOAD_NORMAL },
#define ROM_LOAD16_BYTE(filename, loadAddr, romSize) { filename, loadAddr, romSize, ROM_LOAD_16 },
// The same bytes as the last ROM_LOAD again, at another address.
#define ROM_RELOAD(loadAddr, romSize) { (char *)-1, loadAddr, romSize, ROM_LOAD_NORMAL },
// The next bytes of the last ROM_LOAD's file, at another address.
#define ROM_CONTINUE(loadAddr, romSize) { (char *)-2, loadAddr, romSize, ROM_LOAD_NORMAL },
#define ROM_END { NULL, 0, 0, 0 } };

// Loads the ROM set `p` from roms\<archname>.zip. Every ROM_REGION is allocated
// and cleared to zero first; REGION_CPU1..REGION_CPU4 also become GI[0..3], the
// memory the CPU cores run in. Returns EXIT_SUCCESS, or EXIT_FAILURE with all
// regions freed again.
int load_roms(const char* archname, const struct RomModule* p);

#endif
