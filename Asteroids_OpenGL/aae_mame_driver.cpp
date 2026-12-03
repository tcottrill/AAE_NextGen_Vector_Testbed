#include "aae_mame_driver.h"
#include "timer.h"   // MAX_CPU

static_assert(MAX_CPU == sizeof(AAEDriver::cpu) / sizeof(AAEDriver::cpu[0]),
	"AAEDriver::cpu must hold MAX_CPU entries: the drivers loop to MAX_CPU");

// -----------------------------------------------------------------------------
// Core globals
// -----------------------------------------------------------------------------
Settings config = {};
GameOptions options = {};

static RunningMachine g_machine = {};
RunningMachine* Machine = &g_machine;

// The one active driver. Each game's init (asteroid.cpp, spacduel.cpp,
// solarq.cpp, starwars.cpp) sets its name, description, CPUs, fps and visible
// area here before starting the CPUs.
static AAEDriver g_active_driver = {};

AAEDriver* const drivers[] =
{
	&g_active_driver,
	nullptr
};
