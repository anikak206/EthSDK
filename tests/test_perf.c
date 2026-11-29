/* Unit tests for the benchmark support library (percentiles + timer). */
#include "unity.h"
#include "perf_stats.h"
#include "perf_timer.h"

void setUp(void) { }
void tearDown(void) { }

static void test_percentile_nearest_rank(void)
{
    const uint64_t samples[5] = { 5u, 1u, 3u, 2u, 4u };
    const uint64_t four[4] = { 40u, 10u, 30u, 20u };

    TEST_ASSERT_EQUAL_UINT64(3u, perf_percentile(samples, 5u, 50u));
    TEST_ASSERT_EQUAL_UINT64(5u, perf_percentile(samples, 5u, 99u));
    TEST_ASSERT_EQUAL_UINT64(1u, perf_percentile(samples, 5u, 1u));
    TEST_ASSERT_EQUAL_UINT64(20u, perf_percentile(four, 4u, 50u));
    TEST_ASSERT_EQUAL_UINT64(40u, perf_percentile(four, 4u, 99u));
    TEST_ASSERT_EQUAL_UINT64(0u, perf_percentile(NULL, 0u, 50u));
    /* Out-of-range percent clamp to 100, so this returns the maximum. */
    TEST_ASSERT_EQUAL_UINT64(5u, perf_percentile(samples, 5u, 150u));
}

static void test_summarize_known_values(void)
{
    const uint64_t samples[5] = { 500u, 100u, 300u, 200u, 400u };
    perf_summary summary;

    perf_summarize(samples, 5u, &summary);
    TEST_ASSERT_EQUAL_UINT64(5u, summary.count);
    TEST_ASSERT_EQUAL_UINT64(1500u, summary.total_ns);
    TEST_ASSERT_EQUAL_UINT64(100u, summary.min_ns);
    TEST_ASSERT_EQUAL_UINT64(500u, summary.max_ns);
    TEST_ASSERT_EQUAL_UINT64(300u, summary.p50_ns);
    TEST_ASSERT_EQUAL_UINT64(500u, summary.p99_ns);

    perf_summarize(NULL, 0u, &summary);
    TEST_ASSERT_EQUAL_UINT64(0u, summary.count);
    TEST_ASSERT_EQUAL_UINT64(0u, summary.p99_ns);
}

static void test_timer_is_monotonic(void)
{
    const uint64_t first = perf_now_ns();
    uint64_t second;

    volatile uint64_t sink = 0u;
    uint32_t i;

    for (i = 0u; i < 10000u; ++i) {
        sink += i;
    }
    second = perf_now_ns();
    TEST_ASSERT_TRUE(second >= first);
    TEST_ASSERT_TRUE(sink > 0u);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_percentile_nearest_rank);
    RUN_TEST(test_summarize_known_values);
    RUN_TEST(test_timer_is_monotonic);
    return UNITY_END();
}
