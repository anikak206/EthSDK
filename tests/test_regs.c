/* Unit tests for register bit-field helpers and volatile accessors. */
#include "unity.h"
#include "hw_regs.h"

void setUp(void) { }
void tearDown(void) { }

static void test_register_map_is_dense_32bit(void)
{
    TEST_ASSERT_EQUAL_UINT32(0x40u, ETH_REG_COUNT * 4u);
    TEST_ASSERT_EQUAL_UINT32(ETH_REG_COUNT - 1u, ETH_REG_IRQ_STATE >> 2);
}

static void test_field_shift_and_get(void)
{
    TEST_ASSERT_EQUAL_UINT32(0u, ethsim_field_shift(UINT32_C(0x0000000F)));
    TEST_ASSERT_EQUAL_UINT32(16u, ethsim_field_shift(ETH_VLAN_TCI_MASK));
    TEST_ASSERT_EQUAL_UINT32(3u,
        ethsim_field_get(UINT32_C(0x0000000B), UINT32_C(0x00000007)));
    TEST_ASSERT_EQUAL_UINT32(0x1234u,
        ethsim_field_get(UINT32_C(0x12340000), ETH_VLAN_TCI_MASK));
}

static void test_field_set_preserves_other_bits(void)
{
    uint32_t value = UINT32_C(0xA5A5A5A5);
    value = ethsim_field_set(value, UINT32_C(0x000000FF), UINT32_C(0x3C));
    TEST_ASSERT_EQUAL_HEX32(UINT32_C(0xA5A5A53C), value);

    value = ethsim_field_set(value, ETH_VLAN_TCI_MASK, UINT32_C(0x0064));
    TEST_ASSERT_EQUAL_HEX32(UINT32_C(0x0064A53C), value);
}

static void test_volatile_accessor_roundtrip(void)
{
    volatile uint32_t reg = 0u;
    ethsim_reg_write32(&reg, UINT32_C(0xDEADBEEF));
    TEST_ASSERT_EQUAL_HEX32(UINT32_C(0xDEADBEEF), ethsim_reg_read32(&reg));

    /* A write must take effect even though the value is not "used" locally. */
    ethsim_reg_write32(&reg, 0u);
    TEST_ASSERT_EQUAL_HEX32(0u, ethsim_reg_read32(&reg));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_register_map_is_dense_32bit);
    RUN_TEST(test_field_shift_and_get);
    RUN_TEST(test_field_set_preserves_other_bits);
    RUN_TEST(test_volatile_accessor_roundtrip);
    return UNITY_END();
}
