/* Unit tests for the live-capture abstraction.
 *
 * Opening an AF_PACKET socket needs CAP_NET_RAW, so tests only cover the
 * availability contract and argument validation; the CLI exercises the real
 * socket path on a Linux host with the right capability.
 */
#include "unity.h"
#include "live_capture.h"

void setUp(void)
{
}

void tearDown(void)
{
}

static void test_availability_contract(void)
{
    const int available = live_capture_available();
    TEST_ASSERT_TRUE(available == 0 || available == 1);
}

static void test_argument_validation(void)
{
    TEST_ASSERT_EQUAL_INT(-1, live_capture_run(NULL, 0u, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(-1, live_capture_run("eth0", 1u, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(-1, live_capture_run("eth0", 1u, NULL, (void *)1));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_availability_contract);
    RUN_TEST(test_argument_validation);
    return UNITY_END();
}
