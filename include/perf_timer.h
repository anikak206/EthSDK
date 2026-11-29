/* perf_timer.h - monotonic nanosecond clock for the benchmark harness. */
#ifndef ETHSDK_PERF_TIMER_H
#define ETHSDK_PERF_TIMER_H

#include <stdint.h>

/* Returns a monotonically increasing timestamp in nanoseconds. The origin is
 * unspecified; only differences are meaningful. */
uint64_t perf_now_ns(void);

#endif /* ETHSDK_PERF_TIMER_H */
