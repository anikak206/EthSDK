/* Unit tests for TX/RX descriptor ownership and wraparound. */
#include <string.h>
#include "unity.h"
#include "hw_ring.h"

#define RING_SIZE 4u
#define BUF_SIZE  64u

static ethsim_desc desc[RING_SIZE];
static uint8_t buffers[RING_SIZE * BUF_SIZE];
static ethsim_ring ring;
static uint8_t frame[BUF_SIZE];

void setUp(void)
{
    memset(desc, 0, sizeof(desc));
    memset(buffers, 0, sizeof(buffers));
    memset(frame, 0xAB, sizeof(frame));
    ethsim_ring_init(&ring, desc, buffers, RING_SIZE, BUF_SIZE);
}

void tearDown(void) { }

static void test_init_rejects_bad_geometry(void)
{
    ethsim_ring bad;
    ethsim_ring_init(&bad, desc, buffers, 3u, BUF_SIZE);
    TEST_ASSERT_EQUAL_UINT32(0u, bad.size);

    ethsim_ring_init(&bad, desc, buffers, RING_SIZE, ETHSIM_BUFFER_MAX + 1u);
    TEST_ASSERT_EQUAL_UINT32(0u, bad.size);
}

static void test_tx_submit_and_reap(void)
{
    uint32_t len = 0u;
    uint32_t status = 0u;

    TEST_ASSERT_EQUAL_INT(0, ethsim_ring_tx_submit(&ring, frame, 20u,
                                                   ETHSIM_DESC_CKSUM));
    TEST_ASSERT_EQUAL_UINT32(1u, ethsim_ring_tx_busy_count(&ring));
    TEST_ASSERT_EQUAL_UINT32(1u, ring.tail);

    TEST_ASSERT_EQUAL_INT(1, ethsim_ring_tx_reap(&ring, &len, &status));
    TEST_ASSERT_EQUAL_UINT32(20u, len);
    TEST_ASSERT_EQUAL_HEX32(ETHSIM_STS_DONE | 20u, status);
    TEST_ASSERT_EQUAL_UINT32(0u, ethsim_ring_tx_busy_count(&ring));
    TEST_ASSERT_EQUAL_UINT32(1u, ring.head);
    TEST_ASSERT_EQUAL_INT(0, ethsim_ring_tx_reap(&ring, &len, &status));
}

static void test_tx_full_and_wraparound(void)
{
    uint32_t i;
    uint32_t len;

    /* Fill the ring completely, including the head == tail full condition. */
    for (i = 0u; i < RING_SIZE; ++i) {
        TEST_ASSERT_EQUAL_INT(0, ethsim_ring_tx_submit(&ring, frame, 8u, 0u));
    }
    TEST_ASSERT_EQUAL_INT(-1, ethsim_ring_tx_submit(&ring, frame, 8u, 0u));
    TEST_ASSERT_EQUAL_UINT32(0u, ring.tail); /* wrapped */

    /* Drain and refill across the wrap boundary several times. */
    for (i = 0u; i < RING_SIZE; ++i) {
        TEST_ASSERT_EQUAL_INT(1, ethsim_ring_tx_reap(&ring, &len, NULL));
    }
    for (i = 0u; i < RING_SIZE * 3u; ++i) {
        TEST_ASSERT_EQUAL_INT(0, ethsim_ring_tx_submit(&ring, frame, 8u, 0u));
        TEST_ASSERT_EQUAL_INT(1, ethsim_ring_tx_reap(&ring, &len, NULL));
        TEST_ASSERT_EQUAL_UINT32(8u, len);
    }
    TEST_ASSERT_EQUAL_UINT32((RING_SIZE * 3u) & (RING_SIZE - 1u), ring.head);
}

static void test_tx_rejects_oversized_frame(void)
{
    TEST_ASSERT_EQUAL_INT(-1, ethsim_ring_tx_submit(&ring, frame, BUF_SIZE + 1u, 0u));
    TEST_ASSERT_EQUAL_UINT32(0u, ring.tail);
}

static void test_rx_inject_poll_and_rearm(void)
{
    uint8_t out[BUF_SIZE];
    uint32_t len = 0u;
    uint32_t status = 0u;

    ethsim_ring_rx_rearm(&ring);
    TEST_ASSERT_EQUAL_INT(0, ethsim_ring_rx_inject(&ring, frame, 32u,
                                                    ETHSIM_STS_DONE));
    TEST_ASSERT_EQUAL_UINT32(1u, ring.tail);
    TEST_ASSERT_EQUAL_HEX32(0u, desc[0].ctrl); /* host owns the new frame */

    TEST_ASSERT_EQUAL_INT(1, ethsim_ring_rx_poll(&ring, out, sizeof(out),
                                                 &len, &status));
    TEST_ASSERT_EQUAL_UINT32(32u, len);
    TEST_ASSERT_EQUAL_HEX32(ETHSIM_STS_DONE | 32u, status);
    TEST_ASSERT_EQUAL_MEMORY(frame, out, 32u);
    TEST_ASSERT_EQUAL_HEX32(ETHSIM_DESC_OWN, desc[0].ctrl); /* re-armed */
    TEST_ASSERT_EQUAL_INT(0, ethsim_ring_rx_poll(&ring, out, sizeof(out),
                                                 &len, &status));
    TEST_ASSERT_EQUAL_UINT32(0u, len);
}

static void test_rx_wraparound_and_truncated_copy(void)
{
    uint8_t out[8];
    uint32_t i;
    uint32_t len;

    ethsim_ring_rx_rearm(&ring);
    for (i = 0u; i < RING_SIZE * 2u; ++i) {
        TEST_ASSERT_EQUAL_INT(0, ethsim_ring_rx_inject(&ring, frame, 16u, 0u));
        TEST_ASSERT_EQUAL_INT(1, ethsim_ring_rx_poll(&ring, out, sizeof(out),
                                                     &len, NULL));
        TEST_ASSERT_EQUAL_UINT32(16u, len); /* original length is reported */
        TEST_ASSERT_EQUAL_MEMORY(frame, out, sizeof(out));
    }

    for (i = 0u; i < RING_SIZE; ++i) {
        TEST_ASSERT_EQUAL_INT(0, ethsim_ring_rx_inject(&ring, frame, 4u, 0u));
    }
    TEST_ASSERT_EQUAL_INT(-1, ethsim_ring_rx_inject(&ring, frame, 4u, 0u));
    ethsim_ring_rx_rearm(&ring);
    TEST_ASSERT_EQUAL_UINT32(0u, ring.head);
    TEST_ASSERT_EQUAL_UINT32(0u, ring.tail);
    TEST_ASSERT_EQUAL_INT(0, ethsim_ring_rx_poll(&ring, out, sizeof(out),
                                                 &len, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_rejects_bad_geometry);
    RUN_TEST(test_tx_submit_and_reap);
    RUN_TEST(test_tx_full_and_wraparound);
    RUN_TEST(test_tx_rejects_oversized_frame);
    RUN_TEST(test_rx_inject_poll_and_rearm);
    RUN_TEST(test_rx_wraparound_and_truncated_copy);
    return UNITY_END();
}
