/* Named regressions for the five injected customer bugs (docs/cases/CASE-0N).
 *
 * These tests pass in the normal build and fail in the -DETHSDK_INJECT_BUGS=ON
 * build. Keeping one named test per ticket turns `make bugs` into a reproducible
 * customer-support replay instead of a wall of anonymous failures.
 */
#include <string.h>
#include "unity.h"
#include "ethsdk.h"
#include "ethsim.h"
#include "hw_offload.h"
#include "hw_regs.h"
#include "debug_log.h"
#include "sdk_debug.h"

static ethsdk_device *dev;
static ethsim_device *hw;
static uint8_t frame[64];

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

static void build_frame(void)
{
    memset(frame, 0, sizeof(frame));
    frame[12] = 0x08u; /* IPv4 */
    frame[13] = 0x00u;
    frame[14] = 0x45u;
    ethsim_write_be16(frame + 16, 32u);
    frame[23] = 17u; /* UDP */
    frame[26] = 192u; frame[27] = 168u; frame[28] = 0u; frame[29] = 1u;
    frame[30] = 192u; frame[31] = 168u; frame[32] = 0u; frame[33] = 2u;
    ethsim_write_be16(frame + 34, 1234u);
    ethsim_write_be16(frame + 36, 4321u);
    ethsim_write_be16(frame + 38, 12u);
    memcpy(frame + 42, "CASE", 4u);
}

void setUp(void)
{
    ethsdk_config cfg;

    dbg_set_level(DBG_OFF); /* keep CTest output focused on assertions */
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_default_config(&cfg));
    cfg.loopback = 1u;
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_init(&dev, &cfg));
    hw = ethsdk_debug_hw(dev);
    TEST_ASSERT_NOT_NULL(hw);
    build_frame();
}

void tearDown(void)
{
    ethsdk_shutdown(dev);
    dev = NULL;
    hw = NULL;
    dbg_set_level(DBG_WARN);
}

/* CASE-01: a completely full TX ring has head == tail, but every descriptor
 * is still device-owned. A single batched doorbell must drain all slots. */
static void test_case_01_full_tx_ring_is_known_to_be_full(void)
{
    const uint32_t slots = hw->tx_ring.size;
    uint32_t i;

    for (i = 0u; i < slots; ++i) {
        TEST_ASSERT_EQUAL_INT(0, ethsim_tx_send(hw, frame, (uint32_t)sizeof(frame)));
    }
    TEST_ASSERT_EQUAL_UINT32(slots, ethsim_ring_tx_busy_count(&hw->tx_ring));
    TEST_ASSERT_EQUAL_UINT32(hw->tx_ring.head, hw->tx_ring.tail);

    ethsim_mmio_write(hw, ETH_REG_TDT, hw->tx_ring.tail); /* one batched kick */
    TEST_ASSERT_EQUAL_UINT32(0u, ethsim_ring_tx_busy_count(&hw->tx_ring));
    TEST_ASSERT_EQUAL_UINT64(slots, hw->tx_packets);
}

/* CASE-02: ICR is write-one-to-clear. Servicing must clear exactly the bits
 * passed to the callback, otherwise the next handler call re-enters it. */
static void test_case_02_irq_latch_is_acked_after_service(void)
{
    irq_ctx ctx;

    memset(&ctx, 0, sizeof(ctx));
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK,
                          ethsdk_set_irq_callback(dev, count_irq, &ctx));
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK,
                          ethsdk_tx(dev, frame, (uint32_t)sizeof(frame)));
    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_irq_handler(dev));
    TEST_ASSERT_EQUAL_UINT32(1u, ctx.callbacks);
    TEST_ASSERT_EQUAL_HEX32(0u, ethsim_irq_pending(hw));

    TEST_ASSERT_EQUAL_INT(ETHSDK_OK, ethsdk_irq_handler(dev));
    TEST_ASSERT_EQUAL_UINT32(1u, ctx.callbacks);
}

/* CASE-03: checksums and VLAN TCIs are network-order (big-endian) fields. */
static void test_case_03_be16_write_uses_network_order(void)
{
    uint8_t bytes[4];

    memset(bytes, 0, sizeof(bytes));
    ethsim_write_be16(bytes, UINT16_C(0x1234));
    TEST_ASSERT_EQUAL_HEX8(0x12u, bytes[0]);
    TEST_ASSERT_EQUAL_HEX8(0x34u, bytes[1]);
    TEST_ASSERT_EQUAL_HEX16(UINT16_C(0x1234), ethsim_read_be16(bytes));

    ethsim_write_be32(bytes, UINT32_C(0xDEADBEEF));
    TEST_ASSERT_EQUAL_HEX8(0xDEu, bytes[0]);
    TEST_ASSERT_EQUAL_HEX8(0xEFu, bytes[3]);
}

/* CASE-04: stripping a 4-byte 802.1Q tag must shrink the reported frame
 * length as well as move the bytes. */
static void test_case_04_vlan_strip_shrinks_reported_length(void)
{
    uint8_t tagged[sizeof(frame) + 4u];
    uint8_t saved[sizeof(frame)];
    uint16_t tci = 0u;
    uint32_t len = (uint32_t)sizeof(frame) + 4u;

    /* Build the tagged frame by hand so CASE-03 cannot mask this assertion:
     * the bytes are already valid network-order 802.1Q before strip runs. */
    memcpy(saved, frame, sizeof(frame));
    memcpy(tagged, frame, sizeof(frame));
    memmove(tagged + 16, tagged + 12, sizeof(frame) - 12u);
    tagged[12] = 0x81u; tagged[13] = 0x00u; /* 802.1Q EtherType */
    tagged[14] = 0x00u; tagged[15] = 0x64u; /* VLAN 100 */

    TEST_ASSERT_EQUAL_INT(0, ethsim_vlan_strip(tagged, &len, &tci));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)sizeof(frame), len);
    TEST_ASSERT_EQUAL_HEX16(100u, tci);
    TEST_ASSERT_EQUAL_MEMORY(saved, tagged, sizeof(frame));
}

/* CASE-05: a timer armed at t=0 with a 100us budget fires at t=100, not 101. */
static void test_case_05_coalescing_timer_expires_at_deadline(void)
{
    ethsim_mmio_write(hw, ETH_REG_IRQ_CFG,
                      (16u << ETH_IRQ_CFG_PKTS_SHIFT) | 100u);
    ethsim_irq_raise(hw, ETH_IRQ_LINK_CHG);
    TEST_ASSERT_EQUAL_HEX32(0u, ethsim_irq_pending(hw));

    ethsim_tick(hw, 99u);
    TEST_ASSERT_EQUAL_HEX32(0u, ethsim_irq_pending(hw));

    ethsim_tick(hw, 100u);
    TEST_ASSERT_EQUAL_HEX32(ETH_IRQ_LINK_CHG, ethsim_irq_pending(hw));
    TEST_ASSERT_EQUAL_UINT32(1u, hw->irq_fired);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_case_01_full_tx_ring_is_known_to_be_full);
    RUN_TEST(test_case_02_irq_latch_is_acked_after_service);
    RUN_TEST(test_case_03_be16_write_uses_network_order);
    RUN_TEST(test_case_04_vlan_strip_shrinks_reported_length);
    RUN_TEST(test_case_05_coalescing_timer_expires_at_deadline);
    return UNITY_END();
}
