// -----------------------------------------------------------------------------
// Game Engine Alpha - Generic Module
// Generic component or utility file for the Game Engine Alpha project. This
// file may contain helpers, shared utilities, or subsystems that integrate
// seamlessly with the engine's rendering, audio, and gameplay frameworks.
//
// Integration:
//   This library is part of the **Game Engine Alpha** project and is tightly
//   integrated with its texture management, logging, and math utility systems.
//
// Usage:
//   Include this module where needed. It is designed to work as a building block
//   for engine subsystems such as rendering, input, audio, or game logic.
//
// License:
//   This program is free software: you can redistribute it and/or modify
//   it under the terms of the GNU General Public License as published by
//   the Free Software Foundation, either version 3 of the License, or
//   (at your option) any later version.
//
//   This program is distributed in the hope that it will be useful,
//   but WITHOUT ANY WARRANTY; without even the implied warranty of
//   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
//   GNU General Public License for more details.
//
//   You should have received a copy of the GNU General Public License
//   along with this program. If not, see <https://www.gnu.org/licenses/>.
//
// -----------------------------------------------------------------------------


#ifndef WINTIMER_H
#define WINTIMER_H

#include <windows.h>
#include <time.h>

// -----------------------------------------------------------------------------
// Description
// Simple high-resolution timer system using performance counter if available.
// Falls back to multimedia timer. Supports millisecond resolution with
// timeBeginPeriod(1) and timeEndPeriod(1).
// -----------------------------------------------------------------------------

// Timer structure
typedef struct timer_s
{
	__int64			frequency;					// Timer frequency
	float			resolution;					// Timer resolution
	unsigned long	mm_timer_start;				// Multimedia timer start
	unsigned long	mm_timer_elapsed;			// Multimedia timer elapsed
	BOOL			performance_timer;			// Are we using performance counter?
	__int64			performance_timer_start;	// Performance counter start
	__int64			performance_timer_elapsed;	// Performance counter elapsed
} timer_t;

extern timer_t g_timer;

// -----------------------------------------------------------------------------
// Initialization and shutdown
// -----------------------------------------------------------------------------
void TimerInit(void);       // Call once to initialize the timer
void TimerShutdown(void);   // Call on program exit to clean up

// -----------------------------------------------------------------------------
// Time query
// -----------------------------------------------------------------------------
float TimerGetTime(void);   // Returns time in seconds since TimerInit
float TimerGetTimeMS(void); // Returns time in milliseconds
float TimerElapsedSinceLastCall();
bool TimerIsHighResolution(void);
void TimerReset(void);

#endif
