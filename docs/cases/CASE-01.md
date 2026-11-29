# CASE-01 - TX ring stalls after a full-ring batched doorbell

**Status:** fixed on `main`; reproducible only with `-DETHSDK_INJECT_BUGS=ON`
**Severity:** high (permanent TX stall) **Reported by:** customer bring-up team
**Build:** EthSDK 0.2.0 / ABI 1, default `tx_ring_entries=16`

## Symptom

A customer that batches descriptors and writes the tail register once stopped
transmitting as soon as the ring was exactly full. No error was returned by the
submit path and no completion interrupt arrived.

## Reproduction

```sh
./build-buggy/fae_debug --burst 16 --rings
```

This submits 16 frames (a full ring) and then rings TDT once, as a batched driver
would.

## Observed vs expected

Observed (buggy build):

```text
fae_debug: burst=16 tail=0 busy_after_kick=16 tx_packets=0
fae_debug: log_level=WARN frames=0 queues=1
== TX ring ==
head=0 tail=0 size=16 buf_size=2048 busy=16
  desc[00] addr=0x00000000 len=   64 ctrl=0x00000003 OWN=1 EOP=1 status=0x00000000
  ...
  desc[15] addr=0x00007800 len=   64 ctrl=0x00000003 OWN=1 EOP=1 status=0x00000000
```

Expected (normal build, same command):

```text
fae_debug: burst=16 tail=0 busy_after_kick=0 tx_packets=16
== TX ring ==
head=0 tail=0 size=16 buf_size=2048 busy=0
  desc[00] addr=0x00000000 len=   64 ctrl=0x00000002 OWN=0 EOP=1 status=0x00000000
  ...
```

`head == tail` plus `OWN=1` on every descriptor means *full*, not *empty*. The
ring dump is the decisive evidence: the tail wrapped back to the head, yet all
slots are still device-owned and no status word has been written.

## Root cause

`src/silicon/ring.c::ethsim_ring_tx_reap` used `head == tail` alone as its
empty-ring test. On a wrapped, completely full ring that condition is also true,
so the completion loop exited before reaping the first descriptor.

## Fix

The empty test now also requires the descriptor at `head` to be host-owned:

```c
if (ring->head == ring->tail && (desc->ctrl & ETHSIM_DESC_OWN) == 0u) {
    return 0;
}
```

## Regression test

`tests/test_cases.c::test_case_01_full_tx_ring_is_known_to_be_full` fills every
slot, rings TDT once and asserts `busy_after_kick == 0`. In the buggy tree it
fails with `Expected 0 Was 16`. The older
`tests/test_ring.c::test_tx_full_and_wraparound` also caught it
(`Expected 1 Was 0`), confirming the fault is in the ring primitive rather than
the device wrapper.
