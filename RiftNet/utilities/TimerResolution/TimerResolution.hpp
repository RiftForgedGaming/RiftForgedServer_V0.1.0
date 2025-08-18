// TimerResolution.hpp
#pragma once
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")

struct TimerResolutionScope {
    UINT period{ 1 }; // request 1 ms
    bool ok{ false };
    TimerResolutionScope(UINT desiredMs = 1) {
        TIMECAPS tc{};
        if (timeGetDevCaps(&tc, sizeof(tc)) == TIMERR_NOERROR) {
            period = (desiredMs < tc.wPeriodMin) ? tc.wPeriodMin :
                (desiredMs > tc.wPeriodMax) ? tc.wPeriodMax : desiredMs;
        }
        ok = (timeBeginPeriod(period) == TIMERR_NOERROR);
    }
    ~TimerResolutionScope() {
        if (ok) timeEndPeriod(period);
    }
};
