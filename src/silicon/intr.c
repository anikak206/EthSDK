/* intr.c - interrupt latch, mask and configurable coalescing.
 *
 * Raise events are accumulated in `armed_mask` until either `coalesce_pkts`
 * events have happened or `coalesce_us` microseconds have elapsed. Only then
 * is the ICR latch set, which is what the driver sees as an interrupt.
 */
#include "ethsim.h"
#include "debug_log.h"

void ethsim_irq_configure(ethsim_device *dev, uint32_t us, uint32_t pkts)
{
    if (dev == NULL) {
        return;
    }
    dev->coalesce_us = us;
    dev->coalesce_pkts = pkts == 0u ? 1u : pkts;
}

static void fire_interrupt(ethsim_device *dev)
{
    const uint32_t imr = dev->regs[ETH_REG_IMR >> 2];

    dev->regs[ETH_REG_ICR >> 2] |= dev->armed_mask & imr;
    ETH_LOG_DEBUG("intr", "fire: mask=0x%X events=%u us=%u",
                  (unsigned)(dev->armed_mask & imr),
                  (unsigned)dev->armed_events,
                  (unsigned)(dev->now_us - (uint64_t)dev->armed_since_us));
    dev->armed_mask = 0u;
    dev->armed_events = 0u;
    ++dev->irq_fired;
}

void ethsim_irq_raise(ethsim_device *dev, uint32_t mask)
{
    uint64_t elapsed;

    if (dev == NULL || (mask & ETH_IRQ_ALL) == 0u) {
        return;
    }
    mask &= ETH_IRQ_ALL;

    if (dev->armed_events == 0u) {
        dev->armed_since_us = (uint32_t)dev->now_us;
    }
    ++dev->armed_events;
    dev->armed_mask |= mask;

    elapsed = dev->now_us - (uint64_t)dev->armed_since_us;
    if (dev->armed_events >= dev->coalesce_pkts || elapsed >= dev->coalesce_us) {
        fire_interrupt(dev);
    } else {
        ETH_LOG_TRACE("intr", "coalesce: events=%u/%u elapsed=%llu/%u us",
                      (unsigned)dev->armed_events,
                      (unsigned)dev->coalesce_pkts,
                      (unsigned long long)elapsed,
                      (unsigned)dev->coalesce_us);
        ++dev->irq_coalesced;
    }
}

void ethsim_irq_tick(ethsim_device *dev, uint64_t now_us)
{
    uint64_t elapsed;

    if (dev == NULL) {
        return;
    }
    dev->now_us = now_us;
    if (dev->armed_events == 0u) {
        return;
    }
    elapsed = dev->now_us - (uint64_t)dev->armed_since_us;
#if defined(ETHSDK_INJECT_BUGS)
    /* BUG CASE-05: strict '>' delays the timer by one microsecond, so an
     * event armed at t=0 with coalesce_us=100 fires at t=101 instead of 100
     * (see docs/cases/CASE-05). */
    if (elapsed > dev->coalesce_us) {
#else
    if (elapsed >= dev->coalesce_us) {
#endif
        fire_interrupt(dev);
    }
}

uint32_t ethsim_irq_pending(const ethsim_device *dev)
{
    if (dev == NULL) {
        return 0u;
    }
    return dev->regs[ETH_REG_ICR >> 2] & dev->regs[ETH_REG_IMR >> 2];
}

void ethsim_irq_ack(ethsim_device *dev, uint32_t mask)
{
    if (dev == NULL) {
        return;
    }
    mask &= ETH_IRQ_ALL;
    dev->regs[ETH_REG_ICR >> 2] &= ~mask; /* W1C latch */
    dev->armed_mask &= ~mask;             /* do not fire stale events later */
}
