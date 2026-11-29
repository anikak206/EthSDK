/* stats.c - nearest-rank percentiles and summary statistics. */
#include <stdlib.h>
#include "perf_stats.h"

static int compare_u64(const void *a, const void *b)
{
    const uint64_t left = *(const uint64_t *)a;
    const uint64_t right = *(const uint64_t *)b;

    return left < right ? -1 : (left > right ? 1 : 0);
}

uint64_t perf_percentile(const uint64_t *samples, size_t count,
                         unsigned percent)
{
    uint64_t *sorted;
    uint64_t rank;
    uint64_t result;

    if (samples == NULL || count == 0u) {
        return 0u;
    }
    if (percent == 0u) {
        percent = 1u;
    }
    if (percent > 100u) {
        percent = 100u;
    }

    sorted = (uint64_t *)malloc(count * sizeof(*sorted));
    if (sorted == NULL) {
        return 0u;
    }
    for (size_t i = 0u; i < count; ++i) {
        sorted[i] = samples[i];
    }
    qsort(sorted, count, sizeof(*sorted), compare_u64);

    rank = ((uint64_t)count * (uint64_t)percent + 99u) / 100u;
    if (rank == 0u) {
        rank = 1u;
    }
    if (rank > (uint64_t)count) {
        rank = (uint64_t)count;
    }
    result = sorted[(size_t)(rank - 1u)];
    free(sorted);
    return result;
}

void perf_summarize(const uint64_t *samples, size_t count, perf_summary *out)
{
    uint64_t min_ns = 0u;
    uint64_t max_ns = 0u;
    uint64_t total_ns = 0u;

    if (out == NULL) {
        return;
    }
    out->count = (uint64_t)count;
    out->total_ns = 0u;
    out->min_ns = 0u;
    out->max_ns = 0u;
    out->p50_ns = 0u;
    out->p99_ns = 0u;
    if (samples == NULL || count == 0u) {
        return;
    }

    for (size_t i = 0u; i < count; ++i) {
        const uint64_t value = samples[i];

        total_ns += value;
        if (i == 0u || value < min_ns) {
            min_ns = value;
        }
        if (i == 0u || value > max_ns) {
            max_ns = value;
        }
    }
    out->total_ns = total_ns;
    out->min_ns = min_ns;
    out->max_ns = max_ns;
    out->p50_ns = perf_percentile(samples, count, 50u);
    out->p99_ns = perf_percentile(samples, count, 99u);
}
