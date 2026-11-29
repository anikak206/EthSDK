# CASE-05 - coalescing timer fires one microsecond late

**Status:** fixed on `main`; reproducible only with `-DETHSDK_INJECT_BUGS=ON`
**Severity:** low-medium (latency, deadline misses) **Reported by:** performance tuning team
**Build:** EthSDK 0.2.0 / ABI 1, `coalesce_us=100`, `coalesce_pkts=16`

## Symptom

An event armed at `t=0` with a 100 us moderation window was not visible to the
handler at exactly `t=100`. Tests that check the deadline boundary failed, and
the first interrupt arrived at `t=101` instead.

## Reproduction

```sh
./build-buggy/test_cases.exe
./build-buggy/test_intr.exe
```

Equivalent sequence:

```c
ethsim_mmio_write(hw, ETH_REG_IRQ_CFG, (16u << ETH_IRQ_CFG_PKTS_SHIFT) | 100u);
ethsim_irq_raise(hw, ETH_IRQ_LINK_CHG); /* armed at t=0 */
ethsim_tick(hw, 99u);                   /* still coalesced */
ethsim_tick(hw, 100u);                  /* must fire */
```

## Observed vs expected

Buggy output:

```text
tests/test_cases.c:157:test_case_05_coalescing_timer_expires_at_deadline:FAIL: Expected 0x00000004 Was 0x00000000
tests/test_intr.c:62:test_timer_coalescing:FAIL: Expected 0x00000004 Was 0x00000000
tests/test_sdk.c:175:test_coalescing_through_sdk_tick:FAIL: Expected 1 Was 0
```

At `t=100` the pending mask is still zero. Expected is `ETH_IRQ_LINK_CHG`
(`0x00000004`) and `irq_fired == 1`.

## Root cause

`src/silicon/intr.c::ethsim_irq_tick` compared `elapsed > dev->coalesce_us`.
A timer budget is inclusive: when elapsed equals the configured delay the event
is due. The strict comparison postponed it to the next tick.

## Fix

```c
if (elapsed >= dev->coalesce_us) {
    fire_interrupt(dev);
}
```

## Regression test

`tests/test_cases.c::test_case_05_coalescing_timer_expires_at_deadline` checks
both sides of the boundary (`t=99` quiet, `t=100` fired). The existing
`tests/test_intr.c::test_timer_coalescing` and
`tests/test_sdk.c::test_coalescing_through_sdk_tick` also fail in the buggy tree,
so the fix is guarded at the silicon, SDK and named-ticket levels.
