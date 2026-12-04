#pragma once
// Solar Quest (Cinematronics, 1981): see solarq.cpp. The entry points are
// called through the driver table in aae_mame_driver.cpp (drv_solarq).
#include "aae_mame_driver.h"

extern const AAEDriver drv_solarq;

int  init_solarq();
void run_solarq();
void end_solarq();
