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
// aae_fileio.cpp - the shared ROM loader and the memory regions it fills.
// See aae_fileio.h.

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "aae_fileio.h"
#include "aae_mame_driver.h"   // Machine, memory.h (regions)
#include "cpu_control.h"       // GI[]
#include "sys_fileio.h"        // loadZip
#include "sys_log.h"

//============================================================================
// Memory regions (memory.h)
//============================================================================

unsigned char* memory_region(int num)
{
	if (num < 0 || num >= MAX_MEMORY_REGIONS) return nullptr;
	return Machine->memory_region[num];
}

void new_memory_region(int num, int size, int type)
{
	if (num < 0 || num >= MAX_MEMORY_REGIONS || size <= 0) return;

	free_memory_region(num);

	unsigned char* mem = (unsigned char*)malloc((size_t)size);
	if (!mem)
	{
		LOG_ERROR("new_memory_region: out of memory for region %d (%d bytes)", num, size);
		return;
	}
	memset(mem, 0, (size_t)size);

	Machine->memory_region[num] = mem;
	Machine->memory_region_length[num] = (unsigned int)size;
	Machine->memory_region_type[num] = type;

	// The CPU cores run in GI[cpunum].
	if (num >= REGION_CPU1 && num <= REGION_CPU4)
		GI[num - REGION_CPU1] = mem;
}

void free_memory_region(int num)
{
	if (num < 0 || num >= MAX_MEMORY_REGIONS) return;

	if (Machine->memory_region[num])
		free(Machine->memory_region[num]);

	Machine->memory_region[num] = nullptr;
	Machine->memory_region_length[num] = 0;
	Machine->memory_region_type[num] = 0;

	if (num >= REGION_CPU1 && num <= REGION_CPU4)
		GI[num - REGION_CPU1] = nullptr;
}

void free_all_memory_regions()
{
	for (int i = 0; i < MAX_MEMORY_REGIONS; i++)
		free_memory_region(i);
}

//============================================================================
// ROM loading
//============================================================================

int load_roms(const char* archname, const struct RomModule* p)
{
	if (!archname || !p)
	{
		LOG_ERROR("load_roms: no archive name or ROM table");
		return EXIT_FAILURE;
	}

	char zipname[260];
	snprintf(zipname, sizeof(zipname), "roms\\%s.zip", archname);

	unsigned char* region = nullptr;   // region being filled
	unsigned int regionSize = 0;
	unsigned char* file = nullptr;     // the last ROM_LOAD's file, kept for RELOAD/CONTINUE
	size_t fileSize = 0;
	size_t fileUsed = 0;               // bytes of `file` taken so far
	const char* fileName = "";

	for (; p->filename || p->romSize; p++)
	{
		if (!p->filename && p->loadAddr == ROM_REGION_START)
		{
			new_memory_region(p->loadtype, p->romSize, 0);
			region = memory_region(p->loadtype);
			regionSize = (unsigned int)p->romSize;
			if (!region) goto fail;
			continue;
		}

		const bool reload = (p->filename == (const char*)-1);
		const bool cont = (p->filename == (const char*)-2);
		// A 16-bit load writes every second byte.
		const size_t span = (p->loadtype == ROM_LOAD_16) ? (size_t)p->romSize * 2 - 1 : (size_t)p->romSize;

		if (!region || p->romSize <= 0 || (size_t)p->loadAddr + span > regionSize)
		{
			LOG_ERROR("load_roms: %s: entry at 0x%x (0x%x bytes) does not fit its region", zipname, p->loadAddr, p->romSize);
			goto fail;
		}

		size_t from = 0;
		if (reload || cont)
		{
			if (!file)
			{
				LOG_ERROR("load_roms: %s: ROM_RELOAD or ROM_CONTINUE without a ROM_LOAD before it", zipname);
				goto fail;
			}
			if (cont) from = fileUsed;
		}
		else
		{
			if (file) { free(file); file = nullptr; }
			fileName = p->filename;
			file = loadZip(zipname, fileName);
			fileSize = file ? getLastZSize() : 0;
			fileUsed = 0;
			if (!file || fileSize == 0)
			{
				LOG_ERROR("load_roms: %s not found in %s", fileName, zipname);
				goto fail;
			}
		}

		if (from + (size_t)p->romSize > fileSize)
		{
			LOG_ERROR("load_roms: %s in %s is too small (need 0x%zx bytes, has 0x%zx)",
				fileName, zipname, from + (size_t)p->romSize, fileSize);
			goto fail;
		}

		if (p->loadtype == ROM_LOAD_16)
		{
			for (int i = 0; i < p->romSize; i++)
				region[p->loadAddr + (size_t)i * 2] = file[from + i];
		}
		else
		{
			memcpy(region + p->loadAddr, file + from, (size_t)p->romSize);
		}

		if (!reload) fileUsed = from + (size_t)p->romSize;
	}

	if (file) free(file);
	LOG_INFO("load_roms: %s loaded", zipname);
	return EXIT_SUCCESS;

fail:
	if (file) free(file);
	free_all_memory_regions();
	return EXIT_FAILURE;
}
