/* perf_stats.h - tiny percentile helpers shared by perf_bench and its tests.
 *
 * Percentiles use the nearest-rank definition: rank = ceil(count * pct / 100),
 * with the rank clamped to [1, count]. For 100 batches, p50 is sample 50 and
 * p99 is sample 99 after sorting.
 */
#ifndef ETHSDK_PERF_STATS_H
#define ETHSDK_PERF_STATS_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t count;
    uint64_t total_ns;
    uint64_t min_ns;
    uint64_t max_ns;
    uint64_t p50_ns;
    uint64_t p99_ns;
} perf_summary;

uint64_t perf_percentile(const uint64_t *samples, size_t count,
                         unsigned percent);
void perf_summarize(const uint64_t *samples, size_t count,
                    perf_summary *out);

#endif /* ETHSDK_PERF_STATS_H */
