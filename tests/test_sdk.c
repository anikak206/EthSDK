/* Unit tests for the public SDK API and its bindings' ABI surface. */
#include <string.h>
#include "unity.h"
#include "ethsdk.h"
#include "ethsim.h"       /* internal masks used only by tests */
#include "hw_offload.h"

static ethsdk_device *dev;
static uint8_t frame[64];

static void build_frame(void)
{
    memset(frame, 0, sizeof(frame));
    frame[12] = 0x08u;
    frame[13] = 0x00u;
    frame[14] = 0x45u;
    ethsim_write_be16(frame + 16, 32u);
    frame[23] = 17u; /* UDP */
    frame[26] = 192u; frame[27] = 168u; frame[28] = 0u; frame[29] = 1u;
    frame[30] = 192u; frame[31] = 168u; frame[32] = 0u; frame[33] = 2u;
    ethsim_write_be16(frame + 34, 1234u);
    ethsim_write_be16(frame + 36, 4321u);
    ethsim_write_be16(frame + 38, 12u);
    memcpy(frame + 42, "PING", 4u);
}

void setUp(void)
{
    ethsdk_config cfg;
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_default_config(&cfg));
    cfg.loopback = 1u;
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_init(&dev, &cfg));
    TEST_ASSERT_NOT_NULL(dev);
    build_frame();
}

void tearDown(void)
{
    ethsdk_shutdown(dev);
    dev = NULL;
}

static void test_version_and_status_strings(void)
{
    uint32_t major = 0u, minor = 0u, patch = 0u, abi = 0u;
    ethsdk_version(&major, &minor, &patch, &abi);
    TEST_ASSERT_EQUAL_UINT32(ETHSDK_VERSION_MAJOR, major);
    TEST_ASSERT_EQUAL_UINT32(ETHSDK_VERSION_MINOR, minor);
    TEST_ASSERT_EQUAL_UINT32(ETHSDK_VERSION_PATCH, patch);
    TEST_ASSERT_EQUAL_UINT32(ETHSDK_ABI_VERSION, abi);
    TEST_ASSERT_EQUAL_STRING("OK", ethsdk_status_string(ETHSDK_OK));
    TEST_ASSERT_EQUAL_STRING("invalid argument",
                             ethsdk_status_string(ETHSDK_ERR_INVALID));
    TEST_ASSERT_EQUAL_STRING("unknown error", ethsdk_status_string((ethsdk_status)99));
}

static void test_defaults_and_config_validation(void)
{
    ethsdk_config cfg;
    ethsdk_config saved;
    ethsdk_device *bad = NULL;

    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_default_config(&cfg));
    TEST_ASSERT_EQUAL_UINT32(16u, cfg.tx_ring_entries);
    TEST_ASSERT_EQUAL_UINT32(1u, cfg.coalesce_pkts);
    TEST_ASSERT_EQUAL_INT(ETHSDK_ERR_INVALID, ethsdk_default_config(NULL));

    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_get_config(dev, &saved));
    TEST_ASSERT_EQUAL_UINT8(1u, saved.loopback);

    cfg.tx_ring_entries = 3u;
    TEST_ASSERT_EQUAL_INT(ETHSDK_ERR_INVALID, ethsdk_init(&bad, &cfg));
    cfg = saved;
    cfg.rx_queues = 0u;
    TEST_ASSERT_EQUAL_INT(ETHSDK_ERR_INVALID, ethsdk_init(&bad, &cfg));
    cfg = saved;
    cfg.coalesce_us = 70000u;
    TEST_ASSERT_EQUAL_INT(ETHSDK_ERR_INVALID, ethsdk_init(&bad, &cfg));
    TEST_ASSERT_EQUAL_INT(ETHSDK_ERR_INVALID, ethsdk_init(NULL, &cfg));
    TEST_ASSERT_NULL(bad);

    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_set_loopback(dev, 0));
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_get_config(dev, &cfg));
    TEST_ASSERT_EQUAL_UINT8(0u, cfg.loopback);
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_set_loopback(dev, 1));
    ethsdk_shutdown(NULL); /* must be a no-op */
}

static void test_loopback_echo_and_stats(void)
{
    uint8_t out[sizeof(frame)];
    uint32_t len = 0u;
    uint32_t status = 0u;
    ethsdk_stats stats;

    TEST_ASSERT_EQUAL_INT(ETHSDK_ERR_INVALID, ethsdk_tx(dev, NULL, 1u));
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_tx(dev, frame, (uint32_t)sizeof(frame)));
    TEST_ASSERT_EQUAL_INT(1, ethsdk_rx_poll(dev, 0u, out, sizeof(out),
                                            &len, &status));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)sizeof(frame), len);
    TEST_ASSERT_EQUAL_MEMORY(frame, out, sizeof(frame));
    TEST_ASSERT_EQUAL_INT(0, ethsdk_rx_poll(dev, 0u, out, sizeof(out),
                                            &len, &status));

    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_get_stats(dev, &stats));
    TEST_ASSERT_EQUAL_UINT64(1u, stats.tx_packets);
    TEST_ASSERT_EQUAL_UINT64(1u, stats.rx_packets);
    TEST_ASSERT_EQUAL_UINT64(sizeof(frame), stats.tx_bytes);

    TEST_ASSERT_EQUAL_INT((int)ETHSDK_ERR_INVALID,
                          ethsdk_rx_poll(NULL, 0u, out, sizeof(out), NULL, NULL));
    TEST_ASSERT_EQUAL_INT(ETHSDK_ERR_INVALID, ethsdk_get_stats(dev, NULL));
}

typedef struct {
    uint32_t callbacks;
    uint32_t last_mask;
} irq_ctx;

static void count_irq(void *user, uint32_t mask)
{
    irq_ctx *ctx = (irq_ctx *)user;
    ++ctx->callbacks;
    ctx->last_mask = mask;
}

static void test_irq_handler_acks_and_callback(void)
{
    irq_ctx ctx;
    ethsdk_stats stats;
    uint8_t out[sizeof(frame)];

    memset(&ctx, 0, sizeof(ctx));
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK,
                          ethsdk_set_irq_callback(dev, count_irq, &ctx));
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_tx(dev, frame, (uint32_t)sizeof(frame)));

    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_irq_handler(dev));
    TEST_ASSERT_EQUAL_UINT32(1u, ctx.callbacks);
    TEST_ASSERT_TRUE((ctx.last_mask & (ETH_IRQ_TX_DONE | ETH_IRQ_RX_READY)) != 0u);

    /* ICR was cleared: a second handler call must not invoke the callback. */
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_irq_handler(dev));
    TEST_ASSERT_EQUAL_UINT32(1u, ctx.callbacks);
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_get_stats(dev, &stats));
    TEST_ASSERT_EQUAL_UINT64(1u, stats.irq_count);
    TEST_ASSERT_EQUAL_INT(1, ethsdk_rx_poll(dev, 0u, out, sizeof(out), NULL, NULL));
}

static void test_coalescing_through_sdk_tick(void)
{
    ethsdk_config cfg;
    ethsdk_device *coalesced = NULL;
    irq_ctx ctx;
    ethsdk_stats stats;

    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_default_config(&cfg));
    cfg.loopback = 1u;
    cfg.coalesce_pkts = 100u;
    cfg.coalesce_us = 100u;
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_init(&coalesced, &cfg));

    memset(&ctx, 0, sizeof(ctx));
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK,
                          ethsdk_set_irq_callback(coalesced, count_irq, &ctx));
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK,
                          ethsdk_tx(coalesced, frame, (uint32_t)sizeof(frame)));

    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_tick(coalesced, 50u));
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_irq_handler(coalesced));
    TEST_ASSERT_EQUAL_UINT32(0u, ctx.callbacks);

    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_tick(coalesced, 100u));
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_irq_handler(coalesced));
    TEST_ASSERT_EQUAL_UINT32(1u, ctx.callbacks);
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_get_stats(coalesced, &stats));
    /* One loopback TX raises two events: RX_READY and TX_DONE. */
    TEST_ASSERT_EQUAL_UINT64(2u, stats.irq_coalesced);
    ethsdk_shutdown(coalesced);
}

static void test_link_info_and_sim_control(void)
{
    ethsdk_link_info info;

    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_get_link(dev, &info));
    TEST_ASSERT_EQUAL_INT(ETHSDK_LINK_DOWN, info.state);
    TEST_ASSERT_EQUAL_UINT32(0u, info.speed_mbps);

    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_sim_set_link(dev, 1));
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_get_link(dev, &info));
    TEST_ASSERT_EQUAL_INT(ETHSDK_LINK_UP, info.state);
    TEST_ASSERT_EQUAL_UINT32(1000u, info.speed_mbps);
    TEST_ASSERT_EQUAL_INT(1, info.full_duplex);

    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_sim_set_link(dev, 0));
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_get_link(dev, &info));
    TEST_ASSERT_EQUAL_INT(ETHSDK_LINK_DOWN, info.state);
}

static void test_vlan_and_checksum_config(void)
{
    ethsdk_config cfg;
    ethsdk_device *offloaded = NULL;
    uint8_t out[sizeof(frame)];
    uint32_t len = 0u;
    uint32_t status = 0u;

    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_default_config(&cfg));
    cfg.loopback = 1u;
    cfg.vlan_insert = 1u;
    cfg.vlan_strip = 1u;
    cfg.vlan_tci = 100u;
    cfg.checksum_offload = 0x1u | 0x4u; /* IPv4 + UDP */
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_init(&offloaded, &cfg));

    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_tx(offloaded, frame, 46u));
    TEST_ASSERT_EQUAL_INT(1, ethsdk_rx_poll(offloaded, 0u, out, sizeof(out),
                                            &len, &status));
    TEST_ASSERT_EQUAL_UINT32(46u, len);
    TEST_ASSERT_TRUE((status & ETHSIM_STS_VLAN_STRIPPED) != 0u);
    TEST_ASSERT_EQUAL_HEX16(0u, ethsim_l4_checksum(out + 14, out + 34, 12u));
    ethsdk_shutdown(offloaded);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_version_and_status_strings);
    RUN_TEST(test_defaults_and_config_validation);
    RUN_TEST(test_loopback_echo_and_stats);
    RUN_TEST(test_irq_handler_acks_and_callback);
    RUN_TEST(test_coalescing_through_sdk_tick);
    RUN_TEST(test_link_info_and_sim_control);
    RUN_TEST(test_vlan_and_checksum_config);
    return UNITY_END();
}
