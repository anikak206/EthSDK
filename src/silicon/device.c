/* device.c - top-level simulated NIC: MMIO side effects and data path. */
#include <stdlib.h>
#include <string.h>
#include "ethsim.h"
#include "hw_offload.h"

static int is_power_of_two(uint32_t value)
{
    return value != 0u && (value & (value - 1u)) == 0u;
}

/* Internal RX injection with a caller-supplied status word (used by loopback). */
static int rx_inject_internal(ethsim_device *dev, const uint8_t *frame,
                              uint32_t len, uint32_t queue, uint32_t status);

ethsim_device *ethsim_create(uint32_t ring_entries, uint32_t buffer_size,
                             uint32_t queues)
{
    ethsim_device *dev;

    if (!is_power_of_two(ring_entries) || ring_entries > ETHSIM_RING_MAX ||
        buffer_size == 0u || buffer_size > ETHSIM_BUFFER_MAX ||
        queues == 0u || queues > ETHSIM_MAX_QUEUES) {
        return NULL;
    }

    dev = (ethsim_device *)calloc(1, sizeof(*dev));
    if (dev == NULL) {
        return NULL;
    }
    dev->ring_entries = ring_entries;
    dev->buffer_size = buffer_size;
    dev->queues = queues;
    ethsim_reset(dev);
    return dev;
}

void ethsim_destroy(ethsim_device *dev)
{
    free(dev);
}

void ethsim_reset(ethsim_device *dev)
{
    uint32_t i;
    uint32_t entries;
    uint32_t buf_size;

    if (dev == NULL) {
        return;
    }

    for (i = 0u; i < ETH_REG_COUNT; ++i) {
        dev->regs[i] = 0u;
    }
    dev->regs[ETH_REG_IMR >> 2] = ETH_IRQ_ALL;
    dev->regs[ETH_REG_TDBA >> 2] = UINT32_C(0x00001000);
    dev->regs[ETH_REG_RDBA >> 2] = UINT32_C(0x00002000);

    entries = dev->ring_entries == 0u ? ETHSIM_RING_MAX : dev->ring_entries;
    buf_size = dev->buffer_size == 0u ? ETHSIM_BUFFER_MAX : dev->buffer_size;
    if (dev->queues == 0u || dev->queues > ETHSIM_MAX_QUEUES) {
        dev->queues = 1u;
    }
    dev->regs[ETH_REG_RSS >> 2] = dev->queues;

    memset(dev->tx_desc, 0, sizeof(dev->tx_desc));
    memset(dev->rx_desc, 0, sizeof(dev->rx_desc));
    memset(dev->tx_buffers, 0, sizeof(dev->tx_buffers));
    memset(dev->rx_buffers, 0, sizeof(dev->rx_buffers));

    ethsim_ring_init(&dev->tx_ring, dev->tx_desc, dev->tx_buffers,
                     entries, buf_size);
    for (i = 0u; i < dev->queues; ++i) {
        ethsim_ring_init(&dev->rx_ring[i], dev->rx_desc[i], dev->rx_buffers[i],
                         entries, buf_size);
        ethsim_ring_rx_rearm(&dev->rx_ring[i]);
    }

    ethsim_phy_init(&dev->phy, 0u);
    dev->now_us = 0u;
    dev->armed_mask = 0u;
    dev->armed_events = 0u;
    dev->armed_since_us = 0u;
    dev->irq_fired = 0u;
    dev->irq_coalesced = 0u;
    ethsim_irq_configure(dev, 0u, 1u);

    dev->tx_packets = 0u;
    dev->tx_bytes = 0u;
    dev->rx_packets = 0u;
    dev->rx_bytes = 0u;
    dev->tx_errors = 0u;
    dev->rx_errors = 0u;
}

/* STATUS is partly computed from live state, so reads cannot simply return
 * the stored register value. */
static uint32_t compute_status(const ethsim_device *dev)
{
    uint32_t status = dev->regs[ETH_REG_STATUS >> 2];
    uint32_t i;

    status &= ~(ETH_STATUS_LINK_UP | ETH_STATUS_TX_IDLE | ETH_STATUS_RX_IDLE |
                ETH_STATUS_IRQ_PENDING);
    if (dev->phy.link_up) {
        status |= ETH_STATUS_LINK_UP;
    }
    if (ethsim_ring_tx_busy_count(&dev->tx_ring) == 0u) {
        status |= ETH_STATUS_TX_IDLE;
    }
    for (i = 0u; i < dev->queues; ++i) {
        if (dev->rx_ring[i].head != dev->rx_ring[i].tail) {
            break;
        }
    }
    if (i == dev->queues) {
        status |= ETH_STATUS_RX_IDLE;
    }
    if (ethsim_irq_pending(dev) != 0u) {
        status |= ETH_STATUS_IRQ_PENDING;
    }
    return status;
}

uint32_t ethsim_mmio_read(ethsim_device *dev, uint32_t offset)
{
    uint32_t index;

    if (dev == NULL || offset > ETH_REG_COUNT * 4u - 4u || (offset & 3u) != 0u) {
        return 0u; /* unimplemented register reads as zero */
    }
    index = offset >> 2;

    if (offset == ETH_REG_STATUS) {
        return compute_status(dev);
    }
    if (offset == ETH_REG_IRQ_STATE) {
        return (dev->armed_events & ETH_IRQ_STATE_ARMED_MASK) |
               ((dev->irq_fired << ETH_IRQ_STATE_FIRED_SHIFT) & 0xFFFF0000u);
    }
    if (offset == ETH_REG_TDH) {
        return dev->tx_ring.head;
    }
    if (offset == ETH_REG_TDT) {
        return dev->tx_ring.tail;
    }
    if (offset == ETH_REG_RDH) {
        return dev->rx_ring[0].head;
    }
    if (offset == ETH_REG_RDT) {
        return dev->rx_ring[0].tail;
    }
    if (offset == ETH_REG_MDIO) {
        /* The simulated transaction completes as soon as it is observed. */
        dev->regs[index] &= ~ETH_MDIO_BUSY;
    }
    return ethsim_reg_read32(&dev->regs[index]);
}

void ethsim_mmio_write(ethsim_device *dev, uint32_t offset, uint32_t value)
{
    uint32_t index;
    uint32_t phy_addr;
    uint32_t reg_addr;
    uint32_t queues;
    uint32_t i;

    if (dev == NULL || offset > ETH_REG_COUNT * 4u - 4u || (offset & 3u) != 0u) {
        return;
    }
    index = offset >> 2;

    switch (offset) {
    case ETH_REG_CTRL:
        if ((value & ETH_CTRL_RESET) != 0u) {
            ethsim_reset(dev);
            return;
        }
        ethsim_reg_write32(&dev->regs[index], value);
        break;
    case ETH_REG_STATUS: /* read-only */
        break;
    case ETH_REG_IMR:
        ethsim_reg_write32(&dev->regs[index], value & ETH_IRQ_ALL);
        break;
    case ETH_REG_ICR: /* write-one-to-clear */
        dev->regs[index] &= ~value;
        break;
    case ETH_REG_TDBA:
    case ETH_REG_RDBA:
        ethsim_reg_write32(&dev->regs[index], value);
        break;
    case ETH_REG_TDH:
    case ETH_REG_RDH: /* read-only head pointers */
        break;
    case ETH_REG_TDT: /* tail write kicks the TX engine */
        ethsim_reg_write32(&dev->regs[index], value);
        (void)ethsim_tx_complete(dev);
        break;
    case ETH_REG_RDT: /* tail write posts receive buffers */
        ethsim_reg_write32(&dev->regs[index], value);
        for (i = 0u; i < dev->queues; ++i) {
            ethsim_ring_rx_rearm(&dev->rx_ring[i]);
        }
        break;
    case ETH_REG_TXCKSUM:
        ethsim_reg_write32(&dev->regs[index],
                           value & (ETH_TXCKSUM_IPV4 | ETH_TXCKSUM_TCP |
                                    ETH_TXCKSUM_UDP));
        break;
    case ETH_REG_VLAN:
        ethsim_reg_write32(&dev->regs[index], value);
        break;
    case ETH_REG_RSS:
        queues = ethsim_field_get(value, ETH_RSS_QUEUES_MASK);
        if (queues == 0u || queues > ETHSIM_MAX_QUEUES) {
            queues = 1u;
        }
        dev->queues = queues;
        ethsim_reg_write32(&dev->regs[index], queues);
        for (i = 0u; i < queues; ++i) {
            ethsim_ring_rx_rearm(&dev->rx_ring[i]);
        }
        break;
    case ETH_REG_MDIO:
        phy_addr = ethsim_field_get(value, ETH_MDIO_PHY_MASK);
        reg_addr = (uint32_t)(uint8_t)(value & ETH_MDIO_REG_MASK);
        if ((value & ETH_MDIO_WRITE) != 0u) {
            uint16_t data = (uint16_t)ethsim_field_get(value, ETH_MDIO_DATA_MASK);
            ethsim_phy_mdio_write(&dev->phy, (uint8_t)reg_addr, data);
        }
        if ((value & ETH_MDIO_READ) != 0u) {
            uint16_t data = ethsim_phy_mdio_read(&dev->phy, (uint8_t)reg_addr);
            dev->regs[index] = ethsim_field_set(value, ETH_MDIO_DATA_MASK, data);
            (void)phy_addr; /* one PHY is populated; address is informational */
        }
        ethsim_reg_write32(&dev->regs[index], dev->regs[index] & ~ETH_MDIO_BUSY);
        break;
    case ETH_REG_IRQ_CFG:
        dev->coalesce_us = value & ETH_IRQ_CFG_US_MASK;
        dev->coalesce_pkts = ethsim_field_get(value, ETH_IRQ_CFG_PKTS_MASK);
        if (dev->coalesce_pkts == 0u) {
            dev->coalesce_pkts = 1u;
        }
        ethsim_reg_write32(&dev->regs[index], value);
        break;
    case ETH_REG_IRQ_STATE: /* read-only */
        break;
    default:
        break;
    }
}

/* Apply TX offloads in place. Returns an updated status bitmask. */
static uint32_t apply_tx_offloads(ethsim_device *dev, uint8_t *buf,
                                  uint32_t *len)
{
    const uint32_t txck = dev->regs[ETH_REG_TXCKSUM >> 2];
    const uint32_t vlan = dev->regs[ETH_REG_VLAN >> 2];
    uint32_t status = ETHSIM_STS_DONE;
    uint32_t ether_off = 12u;
    uint32_t ip_off;
    uint32_t ihl;
    uint32_t l4_len;
    uint32_t l4_off;
    uint16_t ether_type;

    if ((vlan & ETH_VLAN_INSERT_EN) != 0u && *len >= 14u) {
        uint16_t tci = (uint16_t)((vlan & ETH_VLAN_TCI_MASK) >> ETH_VLAN_TCI_SHIFT);
        if (ethsim_vlan_insert(buf, len, tci, dev->buffer_size) == 0) {
            ether_off = 16u;
        } else {
            status |= ETHSIM_STS_ERR;
        }
    }

    if (*len < ether_off + 20u) {
        return status;
    }
    ether_type = ethsim_read_be16(buf + ether_off);
    if (ether_type != UINT16_C(0x0800)) {
        return status; /* only IPv4 offloads are modelled */
    }

    ip_off = ether_off + 2u;
    ihl = (uint32_t)(buf[ip_off] & 0x0Fu) * 4u;
    if (ihl < 20u || ip_off + ihl > *len) {
        status |= ETHSIM_STS_ERR;
        return status;
    }

    if ((txck & ETH_TXCKSUM_IPV4) != 0u) {
        ethsim_write_be16(buf + ip_off + 10u,
                          ethsim_ipv4_checksum(buf + ip_off, ihl));
    }

    l4_off = ip_off + ihl;
    l4_len = *len - l4_off;
    if (l4_len < 8u) {
        return status;
    }
    if ((buf[ip_off + 9u] == 6u && (txck & ETH_TXCKSUM_TCP) != 0u) ||
        (buf[ip_off + 9u] == 17u && (txck & ETH_TXCKSUM_UDP) != 0u)) {
        const uint32_t cksum_off = buf[ip_off + 9u] == 6u ? 16u : 6u;
        if (l4_off + cksum_off + 2u <= *len) {
            ethsim_write_be16(buf + l4_off + cksum_off,
                              ethsim_l4_checksum(buf + ip_off,
                                                 buf + l4_off, l4_len));
        }
    }
    return status;
}

int ethsim_tx_send(ethsim_device *dev, const uint8_t *frame, uint32_t len)
{
    uint32_t ctrl;
    uint32_t flags = 0u;

    if (dev == NULL || frame == NULL) {
        return -1;
    }
    ctrl = dev->regs[ETH_REG_CTRL >> 2];
    if ((ctrl & ETH_CTRL_EN) == 0u || (ctrl & ETH_CTRL_TX_EN) == 0u) {
        return -1;
    }
    if ((dev->regs[ETH_REG_TXCKSUM >> 2] & (ETH_TXCKSUM_IPV4 |
        ETH_TXCKSUM_TCP | ETH_TXCKSUM_UDP)) != 0u) {
        flags |= ETHSIM_DESC_CKSUM;
    }
    if ((dev->regs[ETH_REG_VLAN >> 2] & ETH_VLAN_INSERT_EN) != 0u) {
        flags |= ETHSIM_DESC_VLAN;
    }
    return ethsim_ring_tx_submit(&dev->tx_ring, frame, len, flags);
}

int ethsim_tx_complete(ethsim_device *dev)
{
    uint32_t processed = 0u;
    uint32_t len = 0u;
    uint32_t status = 0u;
    uint32_t ctrl;
    uint32_t vlan;

    if (dev == NULL) {
        return 0;
    }
    ctrl = dev->regs[ETH_REG_CTRL >> 2];
    vlan = dev->regs[ETH_REG_VLAN >> 2];

    while (ethsim_ring_tx_reap(&dev->tx_ring, &len, &status) != 0) {
        const uint32_t idx = (dev->tx_ring.head - 1u) & (dev->tx_ring.size - 1u);
        uint8_t *buf = dev->tx_buffers + idx * dev->tx_ring.buf_size;
        uint8_t tmp[ETHSIM_BUFFER_MAX];
        uint32_t out_len = len;
        uint32_t rx_status = ETHSIM_STS_DONE;
        uint32_t queue = 0u;

        status |= apply_tx_offloads(dev, buf, &out_len);
        dev->tx_packets++;
        dev->tx_bytes += out_len;

        if ((ctrl & ETH_CTRL_LOOPBACK) != 0u) {
            if (out_len > sizeof(tmp)) {
                out_len = sizeof(tmp);
            }
            memcpy(tmp, buf, out_len);
            if ((vlan & ETH_VLAN_STRIP_EN) != 0u) {
                uint16_t tci;
                if (ethsim_vlan_strip(tmp, &out_len, &tci) == 0) {
                    rx_status |= ETHSIM_STS_VLAN_STRIPPED;
                }
            }
            if ((ctrl & ETH_CTRL_RSS_EN) != 0u && dev->queues > 1u) {
                queue = ethsim_rss_queue(tmp, out_len, dev->queues);
            }
            if (rx_inject_internal(dev, tmp, out_len, queue, rx_status) == 0) {
                ethsim_irq_raise(dev, ETH_IRQ_RX_READY);
            } else {
                dev->rx_errors++;
                ethsim_irq_raise(dev, ETH_IRQ_ERR);
            }
        }
        ethsim_irq_raise(dev, ETH_IRQ_TX_DONE);
        ++processed;
    }
    return (int)processed;
}

static int rx_inject_internal(ethsim_device *dev, const uint8_t *frame,
                              uint32_t len, uint32_t queue, uint32_t status)
{
    uint32_t ctrl;

    if (dev == NULL || frame == NULL) {
        return -1;
    }
    ctrl = dev->regs[ETH_REG_CTRL >> 2];
    if ((ctrl & ETH_CTRL_EN) == 0u || (ctrl & ETH_CTRL_RX_EN) == 0u) {
        return -1;
    }
    queue %= dev->queues;
    if (ethsim_ring_rx_inject(&dev->rx_ring[queue], frame, len, status) != 0) {
        dev->rx_errors++;
        return -1;
    }
    dev->rx_packets++;
    dev->rx_bytes += len;
    ethsim_irq_raise(dev, ETH_IRQ_RX_READY);
    return 0;
}

int ethsim_rx_inject(ethsim_device *dev, const uint8_t *frame, uint32_t len,
                     uint32_t queue)
{
    return rx_inject_internal(dev, frame, len, queue, ETHSIM_STS_DONE);
}

int ethsim_rx_poll(ethsim_device *dev, uint32_t queue, uint8_t *out,
                   uint32_t out_cap, uint32_t *len_out, uint32_t *status_out)
{
    int result;

    if (dev == NULL || out == NULL) {
        return -1;
    }
    queue %= dev->queues;
    result = ethsim_ring_rx_poll(&dev->rx_ring[queue], out, out_cap,
                                 len_out, status_out);
    return result;
}

void ethsim_tick(ethsim_device *dev, uint64_t now_us)
{
    if (dev == NULL) {
        return;
    }
    dev->now_us = now_us;
    ethsim_irq_tick(dev, now_us);
    ethsim_phy_tick(&dev->phy);
}

int ethsim_link_up(const ethsim_device *dev)
{
    return dev != NULL && dev->phy.link_up;
}

int ethsim_loopback_enabled(const ethsim_device *dev)
{
    return dev != NULL &&
           (dev->regs[ETH_REG_CTRL >> 2] & ETH_CTRL_LOOPBACK) != 0u;
}
