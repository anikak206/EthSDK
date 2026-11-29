# CASE-02 - interrupt callback re-entered for one hardware event

**Status:** fixed on `main`; reproducible only with `-DETHSDK_INJECT_BUGS=ON`
**Severity:** high (double-counted packets) **Reported by:** counters application owner
**Build:** EthSDK 0.2.0 / ABI 1, `coalesce_pkts=1` (default)

## Symptom

One transmitted loopback frame produced two IRQ callbacks. Customers using the
callback to drain the RX ring saw the same packet counted twice because ICR
never cleared.

## Reproduction

```sh
./build-buggy/test_cases.exe      # CASE-02 test
./build-buggy/test_sdk.exe        # IRQ handler regression
```

Equivalent SDK sequence:

```c
ethsdk_set_irq_callback(dev, on_irq, ctx);
ethsdk_tx(dev, frame, len);
ethsdk_irq_handler(dev);          // first callback
ethsdk_irq_handler(dev);          // must be a no-op
```

## Observed vs expected

Buggy output:

```text
tests/test_cases.c:100:test_case_02_irq_latch_is_acked_after_service:FAIL: Expected 0x00000000 Was 0x00000003
tests/test_sdk.c:144:test_irq_handler_acks_and_callback:FAIL: Expected 1 Was 2
```

`0x00000003` is `ETH_IRQ_TX_DONE | ETH_IRQ_RX_READY`: the causes from the single
TX are still latched after the handler ran. Expected behaviour is `ICR == 0` and
a callback count that stays at 1 after the second `ethsdk_irq_handler()` call.

## Root cause

ICR is write-one-to-clear. In the injected build, `ethsdk_irq_handler` invoked
the callback and incremented `irq_count` but skipped
`ethsim_irq_ack(dev->hw, mask)`. The next handler call read the same bits and
serviced them again.

## Fix

Acknowledge exactly the mask that was passed to the callback, after the callback
returns:

```c
ethsim_irq_ack(dev->hw, mask); /* W1C: ack exactly the serviced bits */
```

Keeping this in one place means no callback implementation can accidentally
clear (or fail to clear) hardware state.

## Regression test

`tests/test_cases.c::test_case_02_irq_latch_is_acked_after_service` asserts
`ethsim_irq_pending() == 0` and that a second handler call does not invoke the
callback. The pre-existing
`tests/test_sdk.c::test_irq_handler_acks_and_callback` independently caught the
same regression. With `--level debug`, `fae_debug` shows the servicing mask via
`[DEBUG] sdk: IRQ handler: servicing ICR=0x3`, which is useful when confirming
the fix on a customer bundle.
