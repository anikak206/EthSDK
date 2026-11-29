# CASE-03 - checksums and VLAN TCI emitted in little-endian order

**Status:** fixed on `main`; reproducible only with `-DETHSDK_INJECT_BUGS=ON`
**Severity:** high (wire protocol corruption) **Reported by:** protocol Validation lab
**Build:** EthSDK 0.2.0 / ABI 1, any offload configuration

## Symptom

Packets emitted with checksum or VLAN offload were rejected by the receiver. The
analyzer reported far more bad L4 checksums than the fixture intentionally
contains, and the VLAN EtherType decoded as `0x0081` instead of `0x8100`.

## Reproduction

```sh
ctest --test-dir build-buggy -R sample_pcap --output-on-failure
./build-buggy/test_cases.exe
```

## Observed vs expected

Buggy end-to-end analyzer line:

```text
frames=13 bytes=665 flows=5 truncated=1 bad_ip_cksum=1 bad_l4_cksum=10 arp=1 icmp=1 vlan=1 overflow=0
```

The fixture deliberately contains exactly **one** bad L4 checksum; the normal
build reports `bad_l4_cksum=1`. Unit-level evidence from the same buggy run:

```text
tests/test_cases.c:113:test_case_03_be16_write_uses_network_order:FAIL: Expected 0x12 Was 0x34
tests/test_offload.c:48:test_be_helpers:FAIL: Expected 18 Was 52          # write_be16(0x1234)
tests/test_offload.c:93:test_vlan_insert_strip_and_limits:FAIL: Expected 0x8100 Was 0x0081
```

`0x1234` was stored as `34 12`, and the 802.1Q EtherType `0x8100` as `00 81`.

## Root cause

`src/silicon/offload.c::ethsim_write_be16` wrote the low byte first in the
injected build. Every multi-byte network-order field produced by the offload
engine goes through this helper, so one bad primitive corrupted IPv4 checksums,
UDP/TCP checksums, the pseudo-header length and VLAN TCIs/EtherTypes at once.

## Fix

Restore big-endian serialization:

```c
p[0] = (uint8_t)(value >> 8);
p[1] = (uint8_t)value;
```

## Regression test

`tests/test_cases.c::test_case_03_be16_write_uses_network_order` checks the exact
byte pair and a round-trip through `ethsim_read_be16`. The existing
`tests/test_offload.c` checksum vectors and the `sample_pcap` CTest provide
coverage at the algorithm and full-pipeline levels. This is why CASE-04's fixture
writes its VLAN tag bytes directly - otherwise CASE-03 would mask the length
bug being tested there.
