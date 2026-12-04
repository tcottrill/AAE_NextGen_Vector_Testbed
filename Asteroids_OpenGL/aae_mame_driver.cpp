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
// aae_mame_driver.cpp - the core globals, the driver table and the start,
// run and stop steps every game shares.

#include <cstdlib>

#include "aae_mame_driver.h"
#include "aae_fileio.h"
#include "cpu_control.h"
#include "inptport.h"
#include "mixer.h"
#include "sys_log.h"
#include "timer.h"         // MAX_CPU
#include "vector_draw.h"   // beam_clear

#include "asteroid.h"
#include "spacduel.h"
#include "solarq.h"
#include "starwars.h"

static_assert(MAX_CPU == sizeof(AAEDriver::cpu) / sizeof(AAEDriver::cpu[0]),
	"AAEDriver::cpu must hold MAX_CPU entries: the drivers loop to MAX_CPU");

//============================================================================
// Core globals
//============================================================================
Settings config = {};
GameOptions options = {};

static RunningMachine g_machine = {};
RunningMachine* Machine = &g_machine;

//============================================================================
// DRIVERS
//============================================================================
// In the order of the game enum in aae_mame_driver.h.
const AAEDriver* const drivers[] =
{
	&drv_asteroid,
	&drv_astdelux,
	&drv_spacduel,
	&drv_solarq,
	&drv_starwars,
	nullptr
};

static_assert(sizeof(drivers) / sizeof(drivers[0]) == GAME_COUNT + 1,
	"drivers[] must have one entry per game, then nullptr");

static int g_game = GAME_ASTEROID;

int current_game()
{
	return g_game;
}

//============================================================================
// Start, run and stop the selected game
//============================================================================
int init_game(int game)
{
	if (game < 0 || game >= GAME_COUNT) return 0;

	const AAEDriver* drv = drivers[game];
	g_game = game;

	LOG_INFO("Starting %s init", drv->desc);

	// Set Game driver pointers
	Machine->gamedrv = drv;
	Machine->drv = drv;
	Machine->name = drv->name;
	Machine->input_ports = drv->input_ports;
	Machine->sample_rate = config.audio_samplerate;

	if (load_roms(drv->name, drv->rom) != EXIT_SUCCESS)
	{
		LOG_ERROR("%s: ROM load failed", drv->desc);
		return 0;
	}

	if (!drv->init_game())
	{
		LOG_ERROR("%s: init failed", drv->desc);
		free_all_memory_regions();
		return 0;
	}

	LOG_INFO("Finished %s init", drv->desc);
	return 1;
}

void run_game()
{
	Machine->gamedrv->run_game();
}

void end_game()
{
	samples_stop_all();

	if (Machine->gamedrv)
		Machine->gamedrv->end_game();

	if (Machine->input_ports)
		save_input_port_settings();   // save keys and dips

	// Machine->input_ports points at the driver's static port table: do not free it.
	Machine->input_ports = nullptr;

	beam_clear();

	if (m_cpu_6502[0]) { delete m_cpu_6502[0]; m_cpu_6502[0] = nullptr; }

	free_all_memory_regions();

	LOG_INFO("Freed game memory");
}
