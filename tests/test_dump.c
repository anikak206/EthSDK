/* Unit tests for read-only register/ring/state dumps. */
#include <stdio.h>
#include <string.h>
#include "unity.h"
#include "ethsim.h"
#include "dump.h"

static ethsim_device *dev;
static FILE *out;
static uint8_t frame[64];

static void capture_text(char *buf, size_t cap)
{
    size_t n;

    rewind(out);
    n = fread(buf, 1u, cap - 1u, out);
    buf[n] = '\0';
}

void setUp(void)
{
    uint32_t i;

    dev = ethsim_create(4u, 128u, 2u);
    TEST_ASSERT_NOT_NULL(dev);
    ethsim_mmio_write(dev, ETH_REG_CTRL, ETH_CTRL_EN | ETH_CTRL_TX_EN |
                      ETH_CTRL_RX_EN | ETH_CTRL_RSS_EN);
    out = tmpfile();
    TEST_ASSERT_NOT_NULL(out);

    memset(frame, 0, sizeof(frame));
    frame[12] = 0x08u;
    frame[13] = 0x00u;
    frame[14] = 0x45u;
    for (i = 15u; i < sizeof(frame); ++i) {
        frame[i] = (uint8_t)i;
    }
}

void tearDown(void)
{
    if (out != NULL) {
        (void)fclose(out);
        out = NULL;
    }
    ethsim_destroy(dev);
    dev = NULL;
}

static void test_register_dump_decodes_bits(void)
{
    char buf[2048];

    ethsim_irq_configure(dev, 100u, 4u);
    ethsim_dump_regs(dev, out);
    capture_text(buf, sizeof(buf));

    TEST_ASSERT_TRUE(strstr(buf, "== MMIO registers ==\n") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "0x00 CTRL") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "decode: CTRL[EN=1 TX=1 RX=1 RSS=1 LOOP=0]") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "ICR=0x0 IMR=0xF IRQ_CFG[us=100 pkts=4]") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "coalesced=0") != NULL);
}

static void test_ring_dumps_show_ownership_and_indices(void)
{
    char buf[4096];

    TEST_ASSERT_EQUAL_INT(0, ethsim_tx_send(dev, frame, 46u));
    TEST_ASSERT_EQUAL_UINT32(1u, dev->tx_ring.tail);
    ethsim_dump_ring(dev, 1, 0u, out);
    capture_text(buf, sizeof(buf));

    TEST_ASSERT_TRUE(strstr(buf, "== TX ring ==\n") == buf);
    TEST_ASSERT_TRUE(strstr(buf, "head=0 tail=1 size=4 buf_size=128 busy=1") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "desc[00] addr=0x00000000 len=   46") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "OWN=1 EOP=1") != NULL);

    (void)fclose(out);
    out = tmpfile();
    TEST_ASSERT_NOT_NULL(out);
    ethsim_dump_ring(dev, 0, 1u, out);
    capture_text(buf, sizeof(buf));
    TEST_ASSERT_TRUE(strstr(buf, "== RX ring queue 1 ==\n") == buf);
    TEST_ASSERT_TRUE(strstr(buf, "OWN=1") != NULL);
}

static void test_state_dump_includes_statistics(void)
{
    char buf[8192];

    (void)ethsim_tx_send(dev, frame, 46u);
    ethsim_mmio_write(dev, ETH_REG_TDT, dev->tx_ring.tail);
    TEST_ASSERT_EQUAL_INT(0, ethsim_rx_inject(dev, frame, 46u, 0u));

    ethsim_dump_state(dev, out);
    capture_text(buf, sizeof(buf));

    TEST_ASSERT_TRUE(strstr(buf, "== MMIO registers ==") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "== TX ring ==") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "== RX ring queue 0 ==") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "== RX ring queue 1 ==") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "== Statistics ==") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "tx_packets=1 tx_bytes=46 rx_packets=1 "
                                "rx_bytes=46") != NULL);
}

static void test_dump_handles_null_and_bad_arguments(void)
{
    char buf[256];

    ethsim_dump_regs(NULL, out);
    ethsim_dump_regs(dev, NULL);
    ethsim_dump_ring(dev, 0, ETHSIM_MAX_QUEUES, out);
    ethsim_dump_state(dev, NULL);
    capture_text(buf, sizeof(buf));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)strlen(buf));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_register_dump_decodes_bits);
    RUN_TEST(test_ring_dumps_show_ownership_and_indices);
    RUN_TEST(test_state_dump_includes_statistics);
    RUN_TEST(test_dump_handles_null_and_bad_arguments);
    return UNITY_END();
}
