/* hw_regs.h - memory-mapped NIC register map and volatile access helpers.
 *
 * The simulator exposes a flat array of 32-bit registers. Real NIC drivers
 * talk to hardware through volatile pointers; we keep that discipline here so
 * the compiler cannot cache register values across reads.
 */
#ifndef ETHSDK_HW_REGS_H
#define ETHSDK_HW_REGS_H

#include <stdint.h>

/* Byte offsets; every register is exactly 32 bits wide. */
#define ETH_REG_CTRL      0x00u
#define ETH_REG_STATUS    0x04u
#define ETH_REG_IMR       0x08u
#define ETH_REG_ICR       0x0Cu
#define ETH_REG_TDBA      0x10u
#define ETH_REG_RDBA      0x14u
#define ETH_REG_TDH       0x18u
#define ETH_REG_TDT       0x1Cu
#define ETH_REG_RDH       0x20u
#define ETH_REG_RDT       0x24u
#define ETH_REG_TXCKSUM   0x28u
#define ETH_REG_VLAN      0x2Cu
#define ETH_REG_RSS       0x30u
#define ETH_REG_MDIO      0x34u
#define ETH_REG_IRQ_CFG   0x38u
#define ETH_REG_IRQ_STATE 0x3Cu
#define ETH_REG_COUNT     16u /* 0x3C / 4 + 1 */

/* CTRL: device enable and feature gates. */
#define ETH_CTRL_EN        (UINT32_C(1) << 0)
#define ETH_CTRL_RESET     (UINT32_C(1) << 1)
#define ETH_CTRL_LOOPBACK  (UINT32_C(1) << 2)
#define ETH_CTRL_TX_EN     (UINT32_C(1) << 3)
#define ETH_CTRL_RX_EN     (UINT32_C(1) << 4)
#define ETH_CTRL_RSS_EN    (UINT32_C(1) << 5)

/* STATUS: read-only view of live device state. */
#define ETH_STATUS_LINK_UP    (UINT32_C(1) << 0)
#define ETH_STATUS_TX_IDLE    (UINT32_C(1) << 1)
#define ETH_STATUS_RX_IDLE    (UINT32_C(1) << 2)
#define ETH_STATUS_IRQ_PENDING (UINT32_C(1) << 3)

/* IMR / ICR: interrupt mask and write-one-to-clear interrupt cause. */
#define ETH_IRQ_TX_DONE  (UINT32_C(1) << 0)
#define ETH_IRQ_RX_READY (UINT32_C(1) << 1)
#define ETH_IRQ_LINK_CHG (UINT32_C(1) << 2)
#define ETH_IRQ_ERR      (UINT32_C(1) << 3)
#define ETH_IRQ_ALL      0x0Fu

/* TXCKSUM: transmit checksum offload enables. */
#define ETH_TXCKSUM_IPV4 (UINT32_C(1) << 0)
#define ETH_TXCKSUM_TCP  (UINT32_C(1) << 1)
#define ETH_TXCKSUM_UDP  (UINT32_C(1) << 2)

/* VLAN: insert on TX / strip on RX, with the 16-bit tag in the high half. */
#define ETH_VLAN_INSERT_EN (UINT32_C(1) << 0)
#define ETH_VLAN_STRIP_EN  (UINT32_C(1) << 1)
#define ETH_VLAN_TCI_MASK  UINT32_C(0xFFFF0000)
#define ETH_VLAN_TCI_SHIFT 16u

/* RSS: number of receive queues, 1..4, stored directly in bits 0..2. */
#define ETH_RSS_QUEUES_MASK UINT32_C(0x7)

/* MDIO: a single command register models the MDIO bus transaction.
 * The busy bit self-clears on the next read to emulate a complete transfer. */
#define ETH_MDIO_REG_MASK  UINT32_C(0x1F)
#define ETH_MDIO_PHY_SHIFT 8u
#define ETH_MDIO_PHY_MASK  (UINT32_C(0x1F) << ETH_MDIO_PHY_SHIFT)
#define ETH_MDIO_DATA_SHIFT 16u
#define ETH_MDIO_DATA_MASK  (UINT32_C(0xFFFF) << ETH_MDIO_DATA_SHIFT)
#define ETH_MDIO_BUSY      (UINT32_C(1) << 15)
#define ETH_MDIO_READ      (UINT32_C(1) << 30)
#define ETH_MDIO_WRITE     (UINT32_C(1) << 31)

/* IRQ_CFG: low 16 bits = coalescing delay in microseconds,
 *           high 16 bits = maximum events before an interrupt is fired. */
#define ETH_IRQ_CFG_US_MASK   UINT32_C(0xFFFF)
#define ETH_IRQ_CFG_PKTS_SHIFT 16u
#define ETH_IRQ_CFG_PKTS_MASK (UINT32_C(0xFFFF) << ETH_IRQ_CFG_PKTS_SHIFT)

/* IRQ_STATE: read-only counters (armed low 16, fired high 16). */
#define ETH_IRQ_STATE_ARMED_MASK UINT32_C(0xFFFF)
#define ETH_IRQ_STATE_FIRED_SHIFT 16u

/* Volatile single-register accessors. The volatile qualifier is the whole
 * point: reads must not be hoisted and writes must not be optimized away. */
static inline uint32_t ethsim_reg_read32(volatile uint32_t *reg)
{
    return *reg;
}

static inline void ethsim_reg_write32(volatile uint32_t *reg, uint32_t value)
{
    *reg = value;
}

/* Bit-field helpers, written without compiler intrinsics for portability. */
uint32_t ethsim_field_shift(uint32_t mask);
uint32_t ethsim_field_get(uint32_t value, uint32_t mask);
uint32_t ethsim_field_set(uint32_t value, uint32_t mask, uint32_t field);

#endif /* ETHSDK_HW_REGS_H */
