/* Unit tests for MDIO register access and autoneg state transitions. */
#include "unity.h"
#include "hw_phy.h"

static ethsim_phy phy;

void setUp(void)
{
    ethsim_phy_init(&phy, 3u);
}

void tearDown(void) { }

static uint16_t anar(void)
{
    return ethsim_phy_mdio_read(&phy, ETH_PHY_ANAR);
}

static void test_defaults(void)
{
    TEST_ASSERT_EQUAL_UINT32(3u, phy.phy_addr);
    TEST_ASSERT_EQUAL_STRING("DOWN", ethsim_phy_state_name(phy.state));
    TEST_ASSERT_EQUAL_UINT32(0u, phy.link_up);
    TEST_ASSERT_EQUAL_UINT32(0u, phy.speed_mbps);
    TEST_ASSERT_TRUE((ethsim_phy_mdio_read(&phy, ETH_PHY_BMSR) &
                      ETH_BMSR_ANEG_ABLE) != 0u);
    TEST_ASSERT_TRUE((anar() & ETH_ADV_1000) != 0u);
}

static void test_mdio_write_and_reset(void)
{
    ethsim_phy_mdio_write(&phy, ETH_PHY_ANLPAR, ETH_ADV_100);
    TEST_ASSERT_EQUAL_HEX16(ETH_ADV_100,
                            ethsim_phy_mdio_read(&phy, ETH_PHY_ANLPAR));

    ethsim_phy_mdio_write(&phy, ETH_PHY_BMCR, ETH_BMCR_RESET);
    TEST_ASSERT_EQUAL_HEX16(ETH_BMCR_ANEG_EN,
                            ethsim_phy_mdio_read(&phy, ETH_PHY_BMCR));
    TEST_ASSERT_TRUE((anar() & ETH_ADV_10) != 0u); /* defaults restored */
    TEST_ASSERT_EQUAL_STRING("DOWN", ethsim_phy_state_name(phy.state));
}

static void test_autoneg_resolves_highest_common_speed(void)
{
    ethsim_phy_set_link(&phy, 1);
    TEST_ASSERT_EQUAL_STRING("LINK_DETECT", ethsim_phy_state_name(phy.state));
    ethsim_phy_tick(&phy);
    TEST_ASSERT_EQUAL_STRING("AUTONEG", ethsim_phy_state_name(phy.state));

    ethsim_phy_mdio_write(&phy, ETH_PHY_ANLPAR, ETH_ADV_10 | ETH_ADV_100 |
                                                ETH_ADV_DUPLEX);
    ethsim_phy_tick(&phy);
    ethsim_phy_tick(&phy);
    ethsim_phy_tick(&phy);
    TEST_ASSERT_EQUAL_UINT32(0u, phy.speed_mbps); /* still negotiating */
    ethsim_phy_tick(&phy);
    TEST_ASSERT_EQUAL_STRING("LINK_UP", ethsim_phy_state_name(phy.state));
    TEST_ASSERT_EQUAL_UINT32(100u, phy.speed_mbps);
    TEST_ASSERT_EQUAL_INT(1, phy.full_duplex);
    TEST_ASSERT_TRUE((ethsim_phy_mdio_read(&phy, ETH_PHY_BMSR) &
                      ETH_BMSR_ANEG_DONE) != 0u);
}

static void test_forced_mode_and_link_down(void)
{
    ethsim_phy_set_link(&phy, 1);
    ethsim_phy_mdio_write(&phy, ETH_PHY_BMCR,
                          ETH_BMCR_SPEED_100 | ETH_BMCR_DUPLEX);
    ethsim_phy_tick(&phy);
    ethsim_phy_tick(&phy);
    TEST_ASSERT_EQUAL_UINT32(100u, phy.speed_mbps);
    TEST_ASSERT_EQUAL_INT(1, phy.full_duplex);

    ethsim_phy_set_link(&phy, 0);
    TEST_ASSERT_EQUAL_STRING("DOWN", ethsim_phy_state_name(phy.state));
    TEST_ASSERT_EQUAL_UINT32(0u, phy.speed_mbps);
    TEST_ASSERT_TRUE((ethsim_phy_mdio_read(&phy, ETH_PHY_BMSR) &
                      ETH_BMSR_LINK_STATUS) == 0u);
}

static void test_restart_autoneg(void)
{
    ethsim_phy_set_link(&phy, 1);
    for (int i = 0; i < 8; ++i) {
        ethsim_phy_tick(&phy);
    }
    TEST_ASSERT_EQUAL_STRING("LINK_UP", ethsim_phy_state_name(phy.state));
    ethsim_phy_mdio_write(&phy, ETH_PHY_BMCR, ETH_BMCR_RESTART_ANEG);
    TEST_ASSERT_EQUAL_STRING("LINK_DETECT", ethsim_phy_state_name(phy.state));
    TEST_ASSERT_TRUE((ethsim_phy_mdio_read(&phy, ETH_PHY_BMSR) &
                      ETH_BMSR_ANEG_DONE) == 0u);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_defaults);
    RUN_TEST(test_mdio_write_and_reset);
    RUN_TEST(test_autoneg_resolves_highest_common_speed);
    RUN_TEST(test_forced_mode_and_link_down);
    RUN_TEST(test_restart_autoneg);
    return UNITY_END();
}
