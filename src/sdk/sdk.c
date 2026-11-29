/* sdk.c - implementation of the customer-facing API over the silicon layer.
 *
 * The SDK owns one ethsim_device and translates friendly API calls into MMIO
 * writes and descriptor-ring operations. Integrators never see hw_regs.h.
 */
#include <stdlib.h>
#include <string.h>
#include "ethsdk.h"
#include "ethsim.h"
#include "debug_log.h"
#include "sdk_debug.h"

struct ethsdk_device {
    ethsim_device *hw;
    ethsdk_config config;
    ethsdk_irq_callback callback;
    void *callback_ctx;
    uint64_t irq_count;
};

static int is_power_of_two(uint32_t value)
{
    return value != 0u && (value & (value - 1u)) == 0u;
}

static int config_valid(const ethsdk_config *cfg)
{
    if (!is_power_of_two(cfg->tx_ring_entries) ||
        cfg->tx_ring_entries > ETHSIM_RING_MAX ||
        !is_power_of_two(cfg->rx_ring_entries) ||
        cfg->rx_ring_entries > ETHSIM_RING_MAX ||
        cfg->buffer_size == 0u || cfg->buffer_size > ETHSIM_BUFFER_MAX ||
        cfg->rx_queues == 0u || cfg->rx_queues > ETHSIM_MAX_QUEUES ||
        cfg->coalesce_us > ETH_IRQ_CFG_US_MASK ||
        cfg->coalesce_pkts > (ETH_IRQ_CFG_PKTS_MASK >> ETH_IRQ_CFG_PKTS_SHIFT)) {
        return 0;
    }
    return 1;
}

void ethsdk_version(uint32_t *major, uint32_t *minor, uint32_t *patch,
                    uint32_t *abi)
{
    if (major != NULL) {
        *major = ETHSDK_VERSION_MAJOR;
    }
    if (minor != NULL) {
        *minor = ETHSDK_VERSION_MINOR;
    }
    if (patch != NULL) {
        *patch = ETHSDK_VERSION_PATCH;
    }
    if (abi != NULL) {
        *abi = ETHSDK_ABI_VERSION;
    }
}

const char *ethsdk_status_string(ethsdk_status status)
{
    switch (status) {
    case ETHSDK_OK:              return "OK";
    case ETHSDK_ERR_INVALID:     return "invalid argument";
    case ETHSDK_ERR_NOT_READY:   return "device not ready";
    case ETHSDK_ERR_NO_RESOURCES: return "no resources";
    case ETHSDK_ERR_TIMEOUT:     return "timeout";
    default:                     return "unknown error";
    }
}

ethsdk_status ethsdk_default_config(ethsdk_config *config)
{
    if (config == NULL) {
        return ETHSDK_ERR_INVALID;
    }
    memset(config, 0, sizeof(*config));
    config->tx_ring_entries = 16u;
    config->rx_ring_entries = 16u;
    config->buffer_size = ETHSIM_BUFFER_MAX;
    config->rx_queues = 1u;
    config->coalesce_us = 0u;
    config->coalesce_pkts = 1u; /* immediate interrupts by default */
    return ETHSDK_OK;
}

ethsdk_status ethsdk_init(ethsdk_device **out, const ethsdk_config *config)
{
    ethsdk_config defaults;
    ethsdk_device *dev;
    uint32_t ctrl;
    uint32_t txck;
    uint32_t vlan;

    if (out == NULL) {
        return ETHSDK_ERR_INVALID;
    }
    *out = NULL;
    if (config == NULL) {
        if (ethsdk_default_config(&defaults) != ETHSDK_OK) {
            return ETHSDK_ERR_INVALID;
        }
        config = &defaults;
    }
    if (!config_valid(config)) {
        ETH_LOG_ERROR("sdk", "invalid config: tx_ring=%u rx_ring=%u "
                      "buf=%u queues=%u coalesce=%u/%u",
                      config->tx_ring_entries, config->rx_ring_entries,
                      config->buffer_size, config->rx_queues,
                      config->coalesce_us, config->coalesce_pkts);
        return ETHSDK_ERR_INVALID;
    }

    dev = (ethsdk_device *)calloc(1, sizeof(*dev));
    if (dev == NULL) {
        return ETHSDK_ERR_NO_RESOURCES;
    }
    dev->config = *config;
    dev->config.reserved = 0u;

    dev->hw = ethsim_create(config->tx_ring_entries, config->buffer_size,
                            config->rx_queues);
    if (dev->hw == NULL) {
        free(dev);
        return ETHSDK_ERR_INVALID;
    }

    /* The SDK always brings the device up; loopback is a config choice. */
    ctrl = ETH_CTRL_EN | ETH_CTRL_TX_EN | ETH_CTRL_RX_EN;
    if (config->rx_queues > 1u) {
        ctrl |= ETH_CTRL_RSS_EN;
    }
    if (config->loopback != 0u) {
        ctrl |= ETH_CTRL_LOOPBACK;
    }
    ethsim_mmio_write(dev->hw, ETH_REG_CTRL, ctrl);

    txck = (config->checksum_offload & 0x1u) != 0u ? ETH_TXCKSUM_IPV4 : 0u;
    if ((config->checksum_offload & 0x2u) != 0u) {
        txck |= ETH_TXCKSUM_TCP;
    }
    if ((config->checksum_offload & 0x4u) != 0u) {
        txck |= ETH_TXCKSUM_UDP;
    }
    ethsim_mmio_write(dev->hw, ETH_REG_TXCKSUM, txck);

    vlan = (uint32_t)config->vlan_tci << ETH_VLAN_TCI_SHIFT;
    if (config->vlan_insert != 0u) {
        vlan |= ETH_VLAN_INSERT_EN;
    }
    if (config->vlan_strip != 0u) {
        vlan |= ETH_VLAN_STRIP_EN;
    }
    ethsim_mmio_write(dev->hw, ETH_REG_VLAN, vlan);

    ethsim_mmio_write(dev->hw, ETH_REG_IRQ_CFG,
                      (config->coalesce_pkts << ETH_IRQ_CFG_PKTS_SHIFT) |
                      config->coalesce_us);

    *out = dev;
    return ETHSDK_OK;
}

void ethsdk_shutdown(ethsdk_device *dev)
{
    if (dev == NULL) {
        return;
    }
    ETH_LOG_INFO("sdk", "shutdown: tx=%llu rx=%llu",
                 (unsigned long long)dev->hw->tx_packets,
                 (unsigned long long)dev->hw->rx_packets);
    ethsim_destroy(dev->hw);
    free(dev);
}

ethsim_device *ethsdk_debug_hw(const ethsdk_device *dev)
{
    return dev == NULL ? NULL : dev->hw;
}

ethsdk_status ethsdk_get_config(const ethsdk_device *dev, ethsdk_config *config)
{
    if (dev == NULL || config == NULL) {
        return ETHSDK_ERR_INVALID;
    }
    *config = dev->config;
    return ETHSDK_OK;
}

ethsdk_status ethsdk_set_loopback(ethsdk_device *dev, int enabled)
{
    uint32_t ctrl;

    if (dev == NULL) {
        return ETHSDK_ERR_INVALID;
    }
    ctrl = ethsim_mmio_read(dev->hw, ETH_REG_CTRL);
    if (enabled) {
        ctrl |= ETH_CTRL_LOOPBACK;
    } else {
        ctrl &= ~ETH_CTRL_LOOPBACK;
    }
    ethsim_mmio_write(dev->hw, ETH_REG_CTRL, ctrl);
    dev->config.loopback = (uint8_t)(enabled ? 1u : 0u);
    return ETHSDK_OK;
}

ethsdk_status ethsdk_get_link(const ethsdk_device *dev, ethsdk_link_info *info)
{
    if (dev == NULL || info == NULL) {
        return ETHSDK_ERR_INVALID;
    }
    info->state = ethsim_link_up(dev->hw) ? ETHSDK_LINK_UP : ETHSDK_LINK_DOWN;
    info->speed_mbps = info->state == ETHSDK_LINK_UP ? dev->hw->phy.speed_mbps : 0u;
    info->full_duplex = info->state == ETHSDK_LINK_UP ? dev->hw->phy.full_duplex : 0;
    return ETHSDK_OK;
}

ethsdk_status ethsdk_sim_set_link(ethsdk_device *dev, int up)
{
    uint64_t now;
    uint32_t i;

    if (dev == NULL) {
        return ETHSDK_ERR_INVALID;
    }
    ETH_LOG_INFO("sdk", "sim link change: up=%d", up);
    ethsim_phy_set_link(&dev->hw->phy, up);
    ethsim_irq_raise(dev->hw, ETH_IRQ_LINK_CHG);
    now = dev->hw->now_us;
    /* The PHY advances one state per tick: link-detect, autoneg, resolve. */
    for (i = 1u; i <= 6u; ++i) {
        ethsim_tick(dev->hw, now + i);
    }
    return ETHSDK_OK;
}

ethsdk_status ethsdk_tx(ethsdk_device *dev, const uint8_t *frame, uint32_t len)
{
    if (dev == NULL || frame == NULL || len == 0u) {
        return ETHSDK_ERR_INVALID;
    }
    if (ethsim_tx_send(dev->hw, frame, len) != 0) {
        ETH_LOG_WARN("sdk", "TX ring full: tail=%u busy=%u",
                     (unsigned)dev->hw->tx_ring.tail,
                     (unsigned)ethsim_ring_tx_busy_count(&dev->hw->tx_ring));
        return ETHSDK_ERR_NO_RESOURCES;
    }
    /* Tail write is the TX doorbell; it also runs the simulated engine. */
    ethsim_mmio_write(dev->hw, ETH_REG_TDT, dev->hw->tx_ring.tail);
    return ETHSDK_OK;
}

int ethsdk_rx_poll(ethsdk_device *dev, uint32_t queue, uint8_t *out,
                   uint32_t cap, uint32_t *len_out, uint32_t *status_out)
{
    int result;

    if (dev == NULL || out == NULL || cap == 0u) {
        return (int)ETHSDK_ERR_INVALID;
    }
    result = ethsim_rx_poll(dev->hw, queue, out, cap, len_out, status_out);
    if (result < 0) {
        return (int)ETHSDK_ERR_INVALID;
    }
    return result;
}

ethsdk_status ethsdk_set_irq_callback(ethsdk_device *dev,
                                      ethsdk_irq_callback cb, void *ctx)
{
    if (dev == NULL) {
        return ETHSDK_ERR_INVALID;
    }
    dev->callback = cb;
    dev->callback_ctx = ctx;
    return ETHSDK_OK;
}

ethsdk_status ethsdk_irq_handler(ethsdk_device *dev)
{
    uint32_t mask;

    if (dev == NULL) {
        return ETHSDK_ERR_INVALID;
    }
    mask = ethsim_irq_pending(dev->hw);
    if (mask == 0u) {
        ETH_LOG_TRACE("sdk", "IRQ handler: nothing pending");
        return ETHSDK_OK;
    }
    ETH_LOG_DEBUG("sdk", "IRQ handler: servicing ICR=0x%X", (unsigned)mask);
    if (dev->callback != NULL) {
        dev->callback(dev->callback_ctx, mask);
    }
    ++dev->irq_count;
#if defined(ETHSDK_INJECT_BUGS)
    /* BUG CASE-02: ICR is write-one-to-clear; skipping the ack leaves the
     * cause latched and the next handler call re-enters the callback
     * (see docs/cases/CASE-02). */
#else
    ethsim_irq_ack(dev->hw, mask); /* W1C: ack exactly the serviced bits */
#endif
    return ETHSDK_OK;
}

ethsdk_status ethsdk_tick(ethsdk_device *dev, uint64_t now_us)
{
    if (dev == NULL) {
        return ETHSDK_ERR_INVALID;
    }
    ethsim_tick(dev->hw, now_us);
    return ETHSDK_OK;
}

ethsdk_status ethsdk_get_stats(const ethsdk_device *dev, ethsdk_stats *stats)
{
    if (dev == NULL || stats == NULL) {
        return ETHSDK_ERR_INVALID;
    }
    memset(stats, 0, sizeof(*stats));
    stats->tx_packets = dev->hw->tx_packets;
    stats->tx_bytes = dev->hw->tx_bytes;
    stats->rx_packets = dev->hw->rx_packets;
    stats->rx_bytes = dev->hw->rx_bytes;
    stats->tx_errors = dev->hw->tx_errors;
    stats->rx_errors = dev->hw->rx_errors;
    stats->irq_count = dev->irq_count;
    stats->irq_coalesced = dev->hw->irq_coalesced;
    return ETHSDK_OK;
}
