/* hw_phy.h - simplified MDIO-managed PHY with link and autoneg states.
 *
 * The register bits follow the spirit of IEEE 802.3 clause 22 (BMCR/BMSR)
 * but the advertised-speed encoding is intentionally simplified and documented
 * in docs/DESIGN.md, so tests can exercise autoneg deterministically.
 */
#ifndef ETHSDK_HW_PHY_H
#define ETHSDK_HW_PHY_H

#include <stdint.h>

#define ETH_PHY_REG_COUNT 32u
#define ETH_PHY_BMCR      0u
#define ETH_PHY_BMSR      1u
#define ETH_PHY_ANAR      4u
#define ETH_PHY_ANLPAR    5u

/* BMCR */
#define ETH_BMCR_RESET       UINT16_C(0x8000)
#define ETH_BMCR_SPEED_100   UINT16_C(0x2000)
#define ETH_BMCR_ANEG_EN     UINT16_C(0x1000)
#define ETH_BMCR_RESTART_ANEG UINT16_C(0x0200)
#define ETH_BMCR_DUPLEX      UINT16_C(0x0100)

/* BMSR */
#define ETH_BMSR_ANEG_ABLE   UINT16_C(0x0008)
#define ETH_BMSR_LINK_STATUS UINT16_C(0x0004)
#define ETH_BMSR_ANEG_DONE   UINT16_C(0x0020)

/* Simplified advertisement bits in ANAR / ANLPAR. */
#define ETH_ADV_10   UINT16_C(0x0020)
#define ETH_ADV_100  UINT16_C(0x0040)
#define ETH_ADV_1000 UINT16_C(0x0080)
#define ETH_ADV_DUPLEX UINT16_C(0x0100)

typedef enum {
    ETH_PHY_DOWN = 0,
    ETH_PHY_LINK_DETECT,
    ETH_PHY_AUTONEG,
    ETH_PHY_LINK_UP
} ethsim_phy_state;

typedef struct {
    uint16_t regs[ETH_PHY_REG_COUNT];
    ethsim_phy_state state;
    uint32_t phy_addr;
    uint32_t speed_mbps;
    uint32_t aneg_ticks;
    int link_up;
    int full_duplex;
} ethsim_phy;

void ethsim_phy_init(ethsim_phy *phy, uint32_t phy_addr);
uint16_t ethsim_phy_mdio_read(const ethsim_phy *phy, uint8_t reg);
void ethsim_phy_mdio_write(ethsim_phy *phy, uint8_t reg, uint16_t value);

/* Link changes are asynchronous events; callers raise ETH_IRQ_LINK_CHG. */
void ethsim_phy_set_link(ethsim_phy *phy, int up);

/* Advance the autoneg state machine by one tick. */
void ethsim_phy_tick(ethsim_phy *phy);

const char *ethsim_phy_state_name(ethsim_phy_state state);

#endif /* ETHSDK_HW_PHY_H */
