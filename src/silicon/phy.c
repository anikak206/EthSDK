/* phy.c - MDIO register access and a small autoneg state machine. */
#include <string.h>
#include "hw_phy.h"

void ethsim_phy_init(ethsim_phy *phy, uint32_t phy_addr)
{
    if (phy == NULL) {
        return;
    }
    memset(phy, 0, sizeof(*phy));
    phy->phy_addr = phy_addr;
    phy->regs[ETH_PHY_BMCR] = ETH_BMCR_ANEG_EN; /* power-on default */
    phy->regs[ETH_PHY_BMSR] = ETH_BMSR_ANEG_ABLE;
    phy->regs[ETH_PHY_ANAR] =
        ETH_ADV_10 | ETH_ADV_100 | ETH_ADV_1000 | ETH_ADV_DUPLEX;
    phy->regs[ETH_PHY_ANLPAR] =
        ETH_ADV_10 | ETH_ADV_100 | ETH_ADV_1000 | ETH_ADV_DUPLEX;
    phy->state = ETH_PHY_DOWN;
}

uint16_t ethsim_phy_mdio_read(const ethsim_phy *phy, uint8_t reg)
{
    if (phy == NULL || reg >= ETH_PHY_REG_COUNT) {
        return 0u;
    }
    return phy->regs[reg];
}

void ethsim_phy_mdio_write(ethsim_phy *phy, uint8_t reg, uint16_t value)
{
    if (phy == NULL || reg >= ETH_PHY_REG_COUNT) {
        return;
    }
    phy->regs[reg] = value;

    if (reg == ETH_PHY_BMCR && (value & ETH_BMCR_RESET) != 0u) {
        /* A software reset restores advertisement defaults but keeps link. */
        const int was_up = phy->link_up;
        phy->regs[ETH_PHY_BMCR] = ETH_BMCR_ANEG_EN;
        phy->regs[ETH_PHY_BMSR] = ETH_BMSR_ANEG_ABLE;
        phy->regs[ETH_PHY_ANAR] = ETH_ADV_10 | ETH_ADV_100 | ETH_ADV_1000 |
                                  ETH_ADV_DUPLEX;
        phy->link_up = was_up;
        phy->speed_mbps = 0u;
        phy->full_duplex = 0;
        phy->aneg_ticks = 0u;
        phy->state = was_up ? ETH_PHY_LINK_DETECT : ETH_PHY_DOWN;
        return;
    }

    if (reg == ETH_PHY_BMCR &&
        ((value & ETH_BMCR_RESTART_ANEG) != 0u ||
         (value & ETH_BMCR_ANEG_EN) != 0u)) {
        phy->regs[ETH_PHY_BMSR] &= (uint16_t)~ETH_BMSR_ANEG_DONE;
        phy->aneg_ticks = 0u;
        if (phy->link_up) {
            phy->state = ETH_PHY_LINK_DETECT;
        }
    }
}

void ethsim_phy_set_link(ethsim_phy *phy, int up)
{
    if (phy == NULL || phy->link_up == up) {
        return;
    }
    phy->link_up = up;
    if (up) {
        phy->regs[ETH_PHY_BMSR] |= ETH_BMSR_LINK_STATUS;
        phy->regs[ETH_PHY_BMSR] &= (uint16_t)~ETH_BMSR_ANEG_DONE;
        phy->aneg_ticks = 0u;
        phy->state = ETH_PHY_LINK_DETECT;
    } else {
        phy->regs[ETH_PHY_BMSR] &= (uint16_t)~ETH_BMSR_LINK_STATUS;
        phy->regs[ETH_PHY_BMSR] &= (uint16_t)~ETH_BMSR_ANEG_DONE;
        phy->speed_mbps = 0u;
        phy->full_duplex = 0;
        phy->aneg_ticks = 0u;
        phy->state = ETH_PHY_DOWN;
    }
}

void ethsim_phy_tick(ethsim_phy *phy)
{
    uint16_t local;
    uint16_t remote;

    if (phy == NULL) {
        return;
    }

    switch (phy->state) {
    case ETH_PHY_DOWN:
        break;
    case ETH_PHY_LINK_DETECT:
        phy->state = ETH_PHY_AUTONEG;
        phy->aneg_ticks = 0u;
        break;
    case ETH_PHY_AUTONEG:
        if (!phy->link_up) {
            phy->state = ETH_PHY_DOWN;
            break;
        }
        if ((phy->regs[ETH_PHY_BMCR] & ETH_BMCR_ANEG_EN) == 0u) {
            /* Forced mode: speed/duplex come straight from BMCR. */
            phy->speed_mbps =
                (phy->regs[ETH_PHY_BMCR] & ETH_BMCR_SPEED_100) != 0u ? 100u : 10u;
            phy->full_duplex =
                (phy->regs[ETH_PHY_BMCR] & ETH_BMCR_DUPLEX) != 0u;
        } else if (++phy->aneg_ticks >= 4u) {
            local = phy->regs[ETH_PHY_ANAR];
            remote = phy->regs[ETH_PHY_ANLPAR];
            if ((local & remote & ETH_ADV_1000) != 0u) {
                phy->speed_mbps = 1000u;
            } else if ((local & remote & ETH_ADV_100) != 0u) {
                phy->speed_mbps = 100u;
            } else {
                phy->speed_mbps = 10u;
            }
            phy->full_duplex = (local & remote & ETH_ADV_DUPLEX) != 0u;
        } else {
            break; /* still negotiating */
        }
        phy->state = ETH_PHY_LINK_UP;
        phy->regs[ETH_PHY_BMSR] |= ETH_BMSR_ANEG_DONE;
        break;
    case ETH_PHY_LINK_UP:
        if (!phy->link_up) {
            phy->state = ETH_PHY_DOWN;
        }
        break;
    default:
        break;
    }
}

const char *ethsim_phy_state_name(ethsim_phy_state state)
{
    switch (state) {
    case ETH_PHY_DOWN:       return "DOWN";
    case ETH_PHY_LINK_DETECT: return "LINK_DETECT";
    case ETH_PHY_AUTONEG:    return "AUTONEG";
    case ETH_PHY_LINK_UP:    return "LINK_UP";
    default:                 return "UNKNOWN";
    }
}
