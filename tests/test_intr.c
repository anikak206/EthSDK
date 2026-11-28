/* Unit tests for the interrupt controller and coalescing policy. */
#include "unity.h"
#include "ethsim.h"

static ethsim_device *dev;

void setUp(void)
{
    dev = ethsim_create(4u, 128u, 1u);
    TEST_ASSERT_NOT_NULL(dev);
}

void tearDown(void)
{
    ethsim_destroy(dev);
}

static void test_mask_gating_and_w1c(void)
{
    ethsim_mmio_write(dev, ETH_REG_IMR, ETH_IRQ_TX_DONE);
    ethsim_irq_raise(dev, ETH_IRQ_RX_READY);
    TEST_ASSERT_EQUAL_HEX32(0u, ethsim_irq_pending(dev));

    ethsim_irq_raise(dev, ETH_IRQ_TX_DONE);
    TEST_ASSERT_EQUAL_HEX32(ETH_IRQ_TX_DONE, ethsim_irq_pending(dev));
    TEST_ASSERT_EQUAL_HEX32(ETH_STATUS_IRQ_PENDING,
        ethsim_mmio_read(dev, ETH_REG_STATUS) & ETH_STATUS_IRQ_PENDING);

    /* W1C: writing zero bits must leave the other latch bits untouched. */
    ethsim_mmio_write(dev, ETH_REG_ICR, ETH_IRQ_LINK_CHG);
    TEST_ASSERT_EQUAL_HEX32(ETH_IRQ_TX_DONE, ethsim_irq_pending(dev));
    ethsim_irq_ack(dev, ETH_IRQ_TX_DONE);
    TEST_ASSERT_EQUAL_HEX32(0u, ethsim_irq_pending(dev));
}

static void test_packet_count_coalescing(void)
{
    ethsim_irq_configure(dev, 1000u, 4u);
    TEST_ASSERT_EQUAL_HEX32(0u, ethsim_irq_pending(dev));

    ethsim_irq_raise(dev, ETH_IRQ_RX_READY);
    ethsim_irq_raise(dev, ETH_IRQ_RX_READY);
    ethsim_irq_raise(dev, ETH_IRQ_RX_READY);
    TEST_ASSERT_EQUAL_HEX32(0u, ethsim_irq_pending(dev));
    TEST_ASSERT_EQUAL_UINT32(3u, dev->irq_coalesced);

    ethsim_irq_raise(dev, ETH_IRQ_RX_READY);
    TEST_ASSERT_EQUAL_HEX32(ETH_IRQ_RX_READY, ethsim_irq_pending(dev));
    TEST_ASSERT_EQUAL_UINT32(1u, dev->irq_fired);
    TEST_ASSERT_EQUAL_UINT32(0u, dev->armed_events);
}

static void test_timer_coalescing(void)
{
    ethsim_irq_configure(dev, 100u, 16u);
    ethsim_irq_raise(dev, ETH_IRQ_LINK_CHG);
    TEST_ASSERT_EQUAL_HEX32(0u, ethsim_irq_pending(dev));

    ethsim_tick(dev, 50u);
    TEST_ASSERT_EQUAL_HEX32(0u, ethsim_irq_pending(dev));
    ethsim_tick(dev, 100u);
    TEST_ASSERT_EQUAL_HEX32(ETH_IRQ_LINK_CHG, ethsim_irq_pending(dev));
    TEST_ASSERT_EQUAL_UINT32(1u, dev->irq_fired);
}

static void test_irq_cfg_register_and_state(void)
{
    ethsim_mmio_write(dev, ETH_REG_IRQ_CFG, (2u << ETH_IRQ_CFG_PKTS_SHIFT) | 50u);
    TEST_ASSERT_EQUAL_UINT32(50u, dev->coalesce_us);
    TEST_ASSERT_EQUAL_UINT32(2u, dev->coalesce_pkts);

    ethsim_irq_raise(dev, ETH_IRQ_RX_READY);
    TEST_ASSERT_EQUAL_HEX32(0u, ethsim_irq_pending(dev));
    TEST_ASSERT_EQUAL_UINT32(1u,
        ethsim_mmio_read(dev, ETH_REG_IRQ_STATE) & ETH_IRQ_STATE_ARMED_MASK);

    ethsim_irq_raise(dev, ETH_IRQ_ERR);
    TEST_ASSERT_EQUAL_UINT32(1u,
        (ethsim_mmio_read(dev, ETH_REG_IRQ_STATE) >> ETH_IRQ_STATE_FIRED_SHIFT) & 0xFFFFu);
    TEST_ASSERT_EQUAL_HEX32(ETH_IRQ_RX_READY | ETH_IRQ_ERR, ethsim_irq_pending(dev));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_mask_gating_and_w1c);
    RUN_TEST(test_packet_count_coalescing);
    RUN_TEST(test_timer_coalescing);
    RUN_TEST(test_irq_cfg_register_and_state);
    return UNITY_END();
}
