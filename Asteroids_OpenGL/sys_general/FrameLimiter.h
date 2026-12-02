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
//   if (!FrameLimiter::Init(60.0)) { ... handle fail ... }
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

// Logging
#include "sys_log.h"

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
    // ResetInternalState
    // Clear internal state so Throttle() becomes a safe no-op.
    // -----------------------------------------------------------------------------
    static inline void ResetInternalState()
    {
        s_inited = false;
        s_qpcFreq.QuadPart = 0;
        s_ticksPerFrame = 0;
        s_nextTick.QuadPart = 0;
    }

    // -------------------------------------------------------------------------
    // Init
    // Initialize for target FPS. Call once before loop.
    //
    // Parameters:
    //   fps - target frames per second (defaults to 60 if invalid)
    //
    // Returns:
    //   1 on success, 0 on failure (limiter disabled).
    // -----------------------------------------------------------------------------
    inline int Init(double fps)
    {
        if (fps <= 0.0)
        {
            LOG_ERROR("FrameLimiter::Init: invalid fps=%f, forcing 60.0", fps);
            fps = 60.0;
        }

        // If called twice, cleanly shut down the prior timer period.
        if (s_inited)
        {
            LOG_INFO("FrameLimiter::Init: reinitializing (previous init detected)");
            MMRESULT mmrEnd = timeEndPeriod(s_timerPeriodMs);
            if (mmrEnd != TIMERR_NOERROR)
            {
                LOG_ERROR("FrameLimiter::Init: timeEndPeriod(%u) failed during reinit (MMRESULT=%u)",
                    (unsigned)s_timerPeriodMs, (unsigned)mmrEnd);
            }
            ResetInternalState();
        }

        // Improve Sleep() granularity.
        MMRESULT mmr = timeBeginPeriod(s_timerPeriodMs);
        if (mmr != TIMERR_NOERROR)
        {
            // Not fatal; limiter can still work, but Sleep() may be coarse.
            LOG_ERROR("FrameLimiter::Init: timeBeginPeriod(%u) failed (MMRESULT=%u)",
                (unsigned)s_timerPeriodMs, (unsigned)mmr);
        }

        if (!QueryPerformanceFrequency(&s_qpcFreq) || s_qpcFreq.QuadPart <= 0)
        {
            LOG_ERROR("FrameLimiter::Init: QueryPerformanceFrequency failed (freq=%lld)",
                (long long)s_qpcFreq.QuadPart);
            ResetInternalState();
            return 0;
        }

        s_ticksPerFrame = (long long)((double)s_qpcFreq.QuadPart / fps);
        if (s_ticksPerFrame <= 0)
        {
            LOG_ERROR("FrameLimiter::Init: computed ticksPerFrame=%lld (freq=%lld fps=%f) - disabling limiter",
                (long long)s_ticksPerFrame,
                (long long)s_qpcFreq.QuadPart,
                fps);
            ResetInternalState();
            return 0;
        }

        LARGE_INTEGER now;
        if (!QueryPerformanceCounter(&now))
        {
            LOG_ERROR("FrameLimiter::Init: QueryPerformanceCounter failed");
            ResetInternalState();
            return 0;
        }

        s_nextTick.QuadPart = now.QuadPart + s_ticksPerFrame;
        s_inited = true;

        LOG_INFO("FrameLimiter::Init: OK fps=%f freq=%lld ticksPerFrame=%lld",
            fps,
            (long long)s_qpcFreq.QuadPart,
            (long long)s_ticksPerFrame);

        return 1;
    }

    // -------------------------------------------------------------------------
    // Shutdown
    // Restore timer resolution and disable limiter state.
    // -----------------------------------------------------------------------------
    inline void Shutdown()
    {
        if (s_inited)
        {
            MMRESULT mmr = timeEndPeriod(s_timerPeriodMs);
            if (mmr != TIMERR_NOERROR)
            {
                LOG_ERROR("FrameLimiter::Shutdown: timeEndPeriod(%u) failed (MMRESULT=%u)",
                    (unsigned)s_timerPeriodMs, (unsigned)mmr);
            }
        }

        ResetInternalState();
        LOG_INFO("FrameLimiter::Shutdown: done");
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
            if (!QueryPerformanceCounter(&now))
                return;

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
        if (!QueryPerformanceCounter(&now))
            return;

        if (now.QuadPart > s_nextTick.QuadPart)
        {
            const long long behind = now.QuadPart - s_nextTick.QuadPart;

            // Guaranteed non-zero by guard above.
            const long long framesBehind = (behind / s_ticksPerFrame) + 1;
            s_nextTick.QuadPart += framesBehind * s_ticksPerFrame;
        }
    }
}
