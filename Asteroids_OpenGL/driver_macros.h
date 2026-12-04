#pragma once

// driver_macros.h - the macros that write an AAEDriver entry, cut down from
// AAE's driver_macros.h to the fields this test bed has. The macros are
// positional: use them in the order below, which is the order of the fields
// in struct AAEDriver (aae_mame_driver.h).
//
//   AAE_DRIVER_BEGIN(drv_asteroid, "asteroid", "Asteroids")
//   AAE_DRIVER_ROM(rom_asteroid)
//   AAE_DRIVER_FUNCS(&init_asteroid, &run_asteroid, &end_asteroid)
//   AAE_DRIVER_INPUT(input_ports_asteroid)
//   AAE_DRIVER_CPUS(AAE_CPU_ENTRY(...), AAE_CPU_NONE_ENTRY(), AAE_CPU_NONE_ENTRY(), AAE_CPU_NONE_ENTRY())
//   AAE_DRIVER_VIDEO_CORE(60, VIDEO_TYPE_VECTOR | VECTOR_USES_BW)
//   AAE_DRIVER_SCREEN(0, 1040, 70, 950)
//   AAE_DRIVER_END()

#ifndef DRIVER_MACROS_H
#define DRIVER_MACROS_H

// The short name is also the ROM zip name (roms\<shortname>.zip) and the
// game's section name in game.ini.
#define AAE_DRIVER_BEGIN(sym, shortname, longname) \
	const AAEDriver sym = { (shortname), (longname),

#define AAE_DRIVER_ROM(romset) (romset),

// init returns 1 on success; run does one 60 Hz frame.
#define AAE_DRIVER_FUNCS(init, run, end) (init), (run), (end),

#define AAE_DRIVER_INPUT(inputs) (inputs),

// type, clock in Hz, slices per frame, slices between interrupts, interrupt
// type, interrupt handler.
#define AAE_CPU_ENTRY(type_, freq_, div_, ipf_, inttype_, cb_) \
	{ (type_), (freq_), (div_), (ipf_), (inttype_), (cb_) }

#define AAE_CPU_NONE_ENTRY() { CPU_NONE, 0, 0, 1, 0, nullptr }

#define AAE_DRIVER_CPUS(e0, e1, e2, e3) { e0, e1, e2, e3 },

// Frames per second and the VIDEO_TYPE_* / VECTOR_USES_* flags.
#define AAE_DRIVER_VIDEO_CORE(fps_, vattr_) (fps_), (vattr_),

// The visible area in the game's own vector units.
#define AAE_DRIVER_SCREEN(xmin_, xmax_, ymin_, ymax_) { (xmin_), (xmax_), (ymin_), (ymax_) },

#define AAE_DRIVER_END() };

#endif
