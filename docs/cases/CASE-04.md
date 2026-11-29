# CASE-04 - VLAN strip removes bytes but not the reported length

**Status:** fixed on `main`; reproducible only with `-DETHSDK_INJECT_BUGS=ON`
**Severity:** medium (stale trailer bytes) **Reported by:** packet analyzer integration team
**Build:** EthSDK 0.2.0 / ABI 1, `vlan_insert=1`, `vlan_strip=1`

## Symptom

A tagged frame came back from RX with `ETHSIM_STS_VLAN_STRIPPED` set, but its
length still included the 4 bytes that had been removed. Downstream parsers read
four bytes of stale data past the real payload.

## Reproduction

```sh
./build-buggy/test_cases.exe
./build-buggy/fae_debug --level debug --frames 1 --vlan 100 --state
```

The named regression builds a valid 802.1Q frame by hand, so this ticket is not
masked by the CASE-03 byte-order fault.

## Observed vs expected

Buggy output:

```text
tests/test_cases.c:140:test_case_04_vlan_strip_shrinks_reported_length:FAIL: Expected 64 Was 68
tests/test_device.c:113:test_tx_offloads_checksum_and_vlan:FAIL: Expected 46 Was 50
tests/test_sdk.c:220:test_vlan_and_checksum_config:FAIL: Expected 46 Was 50
```

The offload log at `DEBUG` shows a 64-byte frame growing to 68 on insert:

```text
[DEBUG] offload: vlan insert: tci=0x64 len=64->68
```

In the buggy tree the normal loopback path never reaches the strip log because
CASE-03 has already swapped the EtherType bytes; that is why the named test uses
a hand-built tagged frame. Expected: `ethsim_vlan_strip()` returns the untagged
length (64 in the unit test, 46 in the device/SDK tests) and sets `tci=100`.

## Root cause

`src/silicon/offload.c::ethsim_vlan_strip` performed the `memmove` that removes
the tag but, in the injected build, skipped `*len -= 4u`. Bytes and length
therefore disagreed while the status word still claimed a successful strip.

## Fix

Update the length on the same successful path as the `memmove`:

```c
memmove(frame + 12, frame + 16, (size_t)*len - 16u);
*len -= 4u;
```

## Regression test

`tests/test_cases.c::test_case_04_vlan_strip_shrinks_reported_length` asserts the
length, TCI and byte-for-byte payload. The device-level and SDK-level VLAN
round-trip tests are kept as higher-level guards; all three fail in the buggy
tree and pass on `main`.
