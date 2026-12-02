// -----------------------------------------------------------------------------
// FrameLimiter.h
// High-precision Windows frame rate limiter (header-only, shared state).
//
// IMPORTANT:
//   This file uses C++17 inline variables so the internal state is shared across
//   all translation units. This prevents "Init() in one .cpp, Throttle() in
//   another .cpp" crashes caused by header-only static state duplication.
//
// Usage:
//   FrameLimiter::Init(60.0);
//   while (running) {
//       ... update, render ...
//       FrameLimiter::Throttle();
//   }
//   FrameLimiter::Shutdown();
// -----------------------------------------------------------------------------

#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <intrin.h> // YieldProcessor()

#pragma comment(lib, "winmm.lib")

namespace FrameLimiter
{
    // -------------------------------------------------------------------------
    // Shared state (C++17 inline variables)
    // -------------------------------------------------------------------------
    inline LARGE_INTEGER s_qpcFreq = {};
    inline LARGE_INTEGER s_nextTick = {};
    inline long long     s_ticksPerFrame = 0;
    inline UINT          s_timerPeriodMs = 1;
    inline bool          s_inited = false;

    // -------------------------------------------------------------------------
    // TicksToMs
    // Convert QPC ticks to milliseconds. Safe if QPC is unavailable.
    // -----------------------------------------------------------------------------
    static inline double TicksToMs(long long ticks)
    {
        if (s_qpcFreq.QuadPart <= 0)
            return 0.0;

        return (1000.0 * (double)ticks) / (double)s_qpcFreq.QuadPart;
    }

    // -------------------------------------------------------------------------
    // Init
    // Initialize for target FPS. Call once before loop.
    //
    // Parameters:
    //   fps - target frames per second (defaults to 60 if invalid)
    // -----------------------------------------------------------------------------
    inline void Init(double fps)
    {
        if (fps <= 0.0)
            fps = 60.0;

        // Improve Sleep() granularity.
        timeBeginPeriod(s_timerPeriodMs);

        if (!QueryPerformanceFrequency(&s_qpcFreq) || s_qpcFreq.QuadPart <= 0)
        {
            // If QPC is not available, disable limiter safely.
            s_qpcFreq.QuadPart = 0;
            s_ticksPerFrame = 0;
            s_nextTick.QuadPart = 0;
            s_inited = false;
            return;
        }

        s_ticksPerFrame = (long long)((double)s_qpcFreq.QuadPart / fps);
        if (s_ticksPerFrame <= 0)
        {
            // Extremely unlikely unless fps is absurdly high or QPC is broken.
            s_ticksPerFrame = 0;
            s_nextTick.QuadPart = 0;
            s_inited = false;
            return;
        }

        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        s_nextTick.QuadPart = now.QuadPart + s_ticksPerFrame;

        s_inited = true;
    }

    // -------------------------------------------------------------------------
    // Shutdown
    // Restore timer resolution and disable limiter state.
    // -----------------------------------------------------------------------------
    inline void Shutdown()
    {
        // Only end the period if we ever began it successfully.
        if (s_inited)
            timeEndPeriod(s_timerPeriodMs);

        s_inited = false;
        s_qpcFreq.QuadPart = 0;
        s_ticksPerFrame = 0;
        s_nextTick.QuadPart = 0;
    }

    // -------------------------------------------------------------------------
    // Throttle
    // Wait until next frame boundary, then schedule the next one.
    // Safe no-op if Init() was not called or failed.
    // -----------------------------------------------------------------------------
    inline void Throttle()
    {
        // Prevent divide-by-zero and uninitialized use.
        if (!s_inited || s_qpcFreq.QuadPart <= 0 || s_ticksPerFrame <= 0)
            return;

        LARGE_INTEGER now;

        // Wait until we reach the scheduled tick.
        for (;;)
        {
            QueryPerformanceCounter(&now);

            const long long ticksRemaining = s_nextTick.QuadPart - now.QuadPart;
            if (ticksRemaining <= 0)
                break;

            const double msRemaining = TicksToMs(ticksRemaining);

            // Coarse sleep when there's enough time left.
            if (msRemaining > 2.0)
            {
                const DWORD sleepMs = (DWORD)(msRemaining - 1.0);
                if (sleepMs > 0)
                    Sleep(sleepMs);
            }
            else
            {
                // Fine-grained yield/spin near the boundary.
                SwitchToThread();
                for (int i = 0; i < 50; ++i) { YieldProcessor(); }
            }
        }

        // Schedule the next frame boundary.
        s_nextTick.QuadPart += s_ticksPerFrame;

        // If we overslept, snap forward to avoid drift.
        QueryPerformanceCounter(&now);
        if (now.QuadPart > s_nextTick.QuadPart)
        {
            const long long behind = now.QuadPart - s_nextTick.QuadPart;

            // Guaranteed non-zero by guard above.
            const long long framesBehind = (behind / s_ticksPerFrame) + 1;
            s_nextTick.QuadPart += framesBehind * s_ticksPerFrame;
        }
    }
}
