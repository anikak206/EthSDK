/* timer.c - monotonic wall clock: QueryPerformanceCounter on Windows,
 * clock_gettime(CLOCK_MONOTONIC) elsewhere. C11 has no monotonic clock that
 * MinGW implements, so this is the one deliberately platform-specific file in
 * the benchmark layer. */

/* POSIX feature macros must be defined before ANY system header. Including
 * perf_timer.h first would pull in <stdint.h> and lock the feature set, hiding
 * clock_gettime/CLOCK_MONOTONIC under strict -std=c11 on glibc. */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "perf_timer.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

uint64_t perf_now_ns(void)
{
    static LONGLONG frequency = 0;
    static int initialized = 0;
    LARGE_INTEGER value;
    LARGE_INTEGER queried_frequency;
    uint64_t whole_seconds;
    uint64_t remainder;

    if (!initialized) {
        if (QueryPerformanceFrequency(&queried_frequency) != 0) {
            frequency = queried_frequency.QuadPart;
        }
        initialized = 1;
    }
    if (frequency <= 0 || QueryPerformanceCounter(&value) == 0) {
        return 0u;
    }
    whole_seconds = (uint64_t)(value.QuadPart / frequency);
    remainder = (uint64_t)(value.QuadPart % frequency);
    return whole_seconds * UINT64_C(1000000000) +
           (remainder * UINT64_C(1000000000)) / (uint64_t)frequency;
}
#else
#include <time.h>

uint64_t perf_now_ns(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0u;
    }
    return ((uint64_t)ts.tv_sec * UINT64_C(1000000000)) +
           (uint64_t)ts.tv_nsec;
}
#endif
