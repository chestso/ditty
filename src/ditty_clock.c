/* ditty_clock.c - see ditty_clock.h */

#include "ditty_clock.h"

#ifdef _WIN32
#include <windows.h>

uint64_t ditty_monotonic_ns(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    if (freq.QuadPart == 0)
        QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    uint64_t f = (uint64_t)freq.QuadPart, c = (uint64_t)now.QuadPart;
    /* split: c * 1e9 overflows 64 bits after ~30 minutes at 10 MHz */
    return c / f * 1000000000ULL + c % f * 1000000000ULL / f;
}
#else
#include <time.h>

uint64_t ditty_monotonic_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}
#endif
