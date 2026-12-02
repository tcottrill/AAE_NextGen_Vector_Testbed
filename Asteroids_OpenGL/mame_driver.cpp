#include "mame_driver.h"

// -----------------------------------------------------------------------------
// Core globals
// -----------------------------------------------------------------------------
Settings config = {};
GameOptions options = {};

static RunningMachine g_machine = {};
RunningMachine* Machine = &g_machine;

// -----------------------------------------------------------------------------
// Single-driver list 
// Minimal "Bosconian" driver descriptor.
// Assign fields explicitly so struct changes don't break aggregate init.
// -----------------------------------------------------------------------------
static GameDriver g_driver_bosconian = {};

static void InitDriver_Bosconian()
{
    // Reset to defaults (nullptr/0) in a C++-safe way.
    g_driver_bosconian = GameDriver{};

    g_driver_bosconian.name = "bosconian";
    g_driver_bosconian.description = "Bosconian (driver in asteroid.cpp test harness)";
    g_driver_bosconian.year = "1981";
    g_driver_bosconian.manufacturer = "Namco";

    g_driver_bosconian.drv = nullptr; // MachineDriver*
    g_driver_bosconian.input_ports = nullptr; // InputPort*
    g_driver_bosconian.driver_init = nullptr; // void (*)()
    g_driver_bosconian.rom = nullptr; // RomModule*

    g_driver_bosconian.color_prom = nullptr; // const unsigned char*
    g_driver_bosconian.palette = nullptr; // const unsigned char*
    g_driver_bosconian.colortable = nullptr; // const unsigned char*
     // cpu[] will be filled by asteroid.cpp at runtime after Machine->gamedrv is assigned.
}

// Null-terminated list (drivers[last] == nullptr)
GameDriver* const drivers[] =
{
    &g_driver_bosconian,
    nullptr
};

// Ensure the driver is initialized before anyone uses `drivers[]`.
struct DriverListAutoInit
{
    DriverListAutoInit() { InitDriver_Bosconian(); }
};

static DriverListAutoInit g_driverListAutoInit;
