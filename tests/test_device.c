/* Integration tests for the simulated device: MMIO side effects and data path. */
#include <string.h>
#include "unity.h"
#include "ethsim.h"
#include "hw_offload.h"

#define ENABLE_BITS (ETH_CTRL_EN | ETH_CTRL_TX_EN | ETH_CTRL_RX_EN)

static ethsim_device *dev;
static uint8_t frame[64];
static uint32_t frame_len;

static void build_frame(void)
{
    memset(frame, 0, sizeof(frame));
    frame[12] = 0x08u; /* IPv4 */
    frame[13] = 0x00u;
    frame[14] = 0x45u;
    ethsim_write_be16(frame + 16, 20u + 8u + 4u);
    frame[23] = 17u; /* UDP */
    frame[26] = 192u; frame[27] = 168u; frame[28] = 0u; frame[29] = 1u;
    frame[30] = 192u; frame[31] = 168u; frame[32] = 0u; frame[33] = 2u;
    ethsim_write_be16(frame + 34, 1234u);
    ethsim_write_be16(frame + 36, 4321u);
    ethsim_write_be16(frame + 38, 12u);
    memcpy(frame + 42, "PING", 4u);
    frame_len = 46u;
}

void setUp(void)
{
    dev = ethsim_create(4u, 128u, 2u);
    TEST_ASSERT_NOT_NULL(dev);
    build_frame();
}

void tearDown(void)
{
    ethsim_destroy(dev);
}

static void enable(ethsim_device *d, uint32_t extra)
{
    ethsim_mmio_write(d, ETH_REG_CTRL, ENABLE_BITS | extra);
}

static void test_create_rejects_bad_geometry(void)
{
    TEST_ASSERT_NULL(ethsim_create(3u, 64u, 1u));
    TEST_ASSERT_NULL(ethsim_create(4u, 4096u, 1u));
    TEST_ASSERT_NULL(ethsim_create(4u, 64u, 0u));
    TEST_ASSERT_NULL(ethsim_create(4u, 64u, 5u));
}

static void test_mmio_defaults_and_reset(void)
{
    TEST_ASSERT_EQUAL_HEX32(UINT32_C(0x1000),
                            ethsim_mmio_read(dev, ETH_REG_TDBA));
    TEST_ASSERT_EQUAL_HEX32(UINT32_C(0x2000),
                            ethsim_mmio_read(dev, ETH_REG_RDBA));
    TEST_ASSERT_EQUAL_HEX32(2u, ethsim_mmio_read(dev, ETH_REG_RSS));
    TEST_ASSERT_EQUAL_HEX32(0u, ethsim_mmio_read(dev, 0x100u)); /* unmapped */

    enable(dev, ETH_CTRL_LOOPBACK);
    TEST_ASSERT_TRUE(ethsim_loopback_enabled(dev));
    ethsim_mmio_write(dev, ETH_REG_CTRL, ETH_CTRL_RESET);
    TEST_ASSERT_EQUAL_HEX32(0u, ethsim_mmio_read(dev, ETH_REG_CTRL));
    TEST_ASSERT_FALSE(ethsim_loopback_enabled(dev));
}

static void test_tx_loopback_data_path(void)
{
    uint8_t out[128];
    uint32_t len = 0u;
    uint32_t status = 0u;

    TEST_ASSERT_EQUAL_INT(-1, ethsim_tx_send(dev, frame, frame_len));
    enable(dev, ETH_CTRL_LOOPBACK);

    TEST_ASSERT_EQUAL_INT(0, ethsim_tx_send(dev, frame, frame_len));
    TEST_ASSERT_EQUAL_UINT32(1u, ethsim_ring_tx_busy_count(&dev->tx_ring));
    TEST_ASSERT_EQUAL_INT(1, ethsim_tx_complete(dev));
    TEST_ASSERT_EQUAL_UINT32(1u, dev->tx_packets);
    TEST_ASSERT_EQUAL_UINT32(frame_len, dev->tx_bytes);

    TEST_ASSERT_EQUAL_HEX32(ETH_IRQ_TX_DONE | ETH_IRQ_RX_READY,
                            ethsim_irq_pending(dev));
    TEST_ASSERT_EQUAL_INT(1, ethsim_rx_poll(dev, 0u, out, sizeof(out),
                                            &len, &status));
    TEST_ASSERT_EQUAL_UINT32(frame_len, len);
    TEST_ASSERT_EQUAL_MEMORY(frame, out, frame_len);
    TEST_ASSERT_EQUAL_UINT32(1u, dev->rx_packets);
    TEST_ASSERT_EQUAL_UINT32(0u, dev->rx_errors);
}

static void test_tx_offloads_checksum_and_vlan(void)
{
    uint8_t out[128];
    uint32_t len = 0u;
    uint32_t status = 0u;

    enable(dev, ETH_CTRL_LOOPBACK);
    ethsim_mmio_write(dev, ETH_REG_TXCKSUM,
                      ETH_TXCKSUM_IPV4 | ETH_TXCKSUM_UDP);
    ethsim_mmio_write(dev, ETH_REG_VLAN,
                      (UINT32_C(0x0064) << ETH_VLAN_TCI_SHIFT) |
                      ETH_VLAN_INSERT_EN | ETH_VLAN_STRIP_EN);

    TEST_ASSERT_EQUAL_INT(0, ethsim_tx_send(dev, frame, frame_len));
    TEST_ASSERT_EQUAL_INT(1, ethsim_tx_complete(dev));
    TEST_ASSERT_EQUAL_INT(1, ethsim_rx_poll(dev, 0u, out, sizeof(out),
                                            &len, &status));
    TEST_ASSERT_EQUAL_UINT32(frame_len, len); /* inserted then stripped */
    TEST_ASSERT_TRUE((status & ETHSIM_STS_VLAN_STRIPPED) != 0u);

    /* Rebuild a non-loopback TX frame to inspect the offloaded bytes. */
    build_frame();
    TEST_ASSERT_EQUAL_INT(0, ethsim_tx_send(dev, frame, frame_len));
    TEST_ASSERT_EQUAL_INT(1, ethsim_tx_complete(dev));
    {
        const uint32_t idx = 1u; /* second descriptor */
        uint8_t *buf = dev->tx_buffers + idx * dev->tx_ring.buf_size;
        TEST_ASSERT_EQUAL_HEX16(UINT16_C(0x8100), ethsim_read_be16(buf + 12));
        TEST_ASSERT_EQUAL_HEX16(UINT16_C(0x0064), ethsim_read_be16(buf + 14));
        /* VLAN tag pushes the original EtherType to 16 and IPv4 to 18. */
        TEST_ASSERT_EQUAL_HEX16(UINT16_C(0x0800), ethsim_read_be16(buf + 16));
        TEST_ASSERT_EQUAL_HEX16(0u,
            ethsim_l4_checksum(buf + 18, buf + 38, 12u));
    }
}

static void test_rx_inject_per_queue_and_mdio(void)
{
    uint8_t out[128];
    uint32_t len = 0u;

    enable(dev, 0u);
    TEST_ASSERT_EQUAL_INT(0, ethsim_rx_inject(dev, frame, frame_len, 1u));
    TEST_ASSERT_EQUAL_INT(1, ethsim_rx_poll(dev, 1u, out, sizeof(out), &len, NULL));
    TEST_ASSERT_EQUAL_UINT32(frame_len, len);
    TEST_ASSERT_EQUAL_INT(0, ethsim_rx_poll(dev, 0u, out, sizeof(out), &len, NULL));

    ethsim_mmio_write(dev, ETH_REG_MDIO,
                      ETH_MDIO_READ | (1u << ETH_MDIO_PHY_SHIFT) |
                      (uint32_t)ETH_PHY_BMSR);
    TEST_ASSERT_TRUE((ethsim_mmio_read(dev, ETH_REG_MDIO) & 0xFFFFu) != 0u);

    ethsim_phy_set_link(&dev->phy, 1);
    ethsim_tick(dev, 100u);
    TEST_ASSERT_TRUE(ethsim_link_up(dev));
}

static void test_tick_and_status_after_reset(void)
{
    enable(dev, 0u);
    ethsim_irq_configure(dev, 100u, 8u);
    ethsim_irq_raise(dev, ETH_IRQ_LINK_CHG);
    TEST_ASSERT_EQUAL_HEX32(0u, ethsim_irq_pending(dev));
    ethsim_tick(dev, 100u);
    TEST_ASSERT_EQUAL_HEX32(ETH_IRQ_LINK_CHG, ethsim_irq_pending(dev));
    TEST_ASSERT_TRUE((ethsim_mmio_read(dev, ETH_REG_STATUS) &
                      ETH_STATUS_IRQ_PENDING) != 0u);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_create_rejects_bad_geometry);
    RUN_TEST(test_mmio_defaults_and_reset);
    RUN_TEST(test_tx_loopback_data_path);
    RUN_TEST(test_tx_offloads_checksum_and_vlan);
    RUN_TEST(test_rx_inject_per_queue_and_mdio);
    RUN_TEST(test_tick_and_status_after_reset);
    return UNITY_END();
}
