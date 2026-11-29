# FAE debug guide

This guide is for engineers supporting an integration, not for SDK customers.
It uses an internal header (`include/sdk_debug.h`) and an internal dump library;
the public ABI in `include/ethsdk.h` is unchanged at 0.2.0 / ABI 1. For the
repeatable, scripted version of this workflow, see
[AUTOMATION_GUIDE.md](AUTOMATION_GUIDE.md).

## 1. Build both trees

```sh
make test   # build/ : clean SDK
make bugs   # build-buggy/ : same sources with -DETHSDK_INJECT_BUGS=ON
```

The buggy tree is expected to fail tests. Its purpose is to make a customer
trace reproducible before touching the clean tree.

## 2. Log levels

| Level | Typical content |
| ----- | --------------- |
| `ERROR` | invalid config, unrecoverable condition |
| `WARN`  | TX ring full, descriptor still device-owned (default) |
| `INFO`  | link change, SDK shutdown statistics |
| `DEBUG` | IRQ service mask, coalescer fire, VLAN insert/strip |
| `TRACE` | per-descriptor submit, coalescing decisions, empty IRQ poll |
| `OFF`   | no output |

Set the filter with `ETHSDK_LOG_LEVEL=debug` in the environment or with
`fae_debug --level debug`. An explicit `--level` wins over the environment.
Real excerpt from a clean device with VLAN and link changes:

```text
[INFO ] sdk: sim link change: up=1
[DEBUG] offload: vlan insert: tci=0x64 len=64->68
[DEBUG] intr: fire: mask=0x2 events=1 us=0
[DEBUG] intr: fire: mask=0x1 events=1 us=0
[INFO ] sdk: shutdown: tx=1 rx=1
```

Log output goes to stderr so it never corrupts a machine-readable dump on
stdout. Unit tests capture it with `dbg_set_output(tmpfile())`.

## 3. `fae_debug` options

| Flag | Meaning |
| ---- | ------- |
| `--level LEVEL` | set the log filter |
| `--frames N` | send N frames via `ethsdk_tx` (doorbell per frame) |
| `--burst N` | submit N frames, then write TDT once (batched TX) |
| `--vlan TCI` | enable VLAN insert on TX and strip on RX |
| `--link up\|down` | force the simulated PHY state and show link info |
| `--regs` | dump all 16 MMIO registers plus decoded bits |
| `--rings` | dump TX and RX descriptors, including OWN/EOP/status |
| `--queue N` | limit the RX dump to one queue (implies `--rings`) |
| `--state` | registers + rings + statistics; default when no section is given |
| `--help` | usage |

Example support bundle:

```sh
./build/fae_debug --level info --frames 4 --link up --state
```

## 4. Reading a dump

A register dump shows raw hex and a decoded summary:

```text
0x00 CTRL       = 0x0000001D
0x2C VLAN       = 0x00640003
decode: CTRL[EN=1 TX=1 RX=1 RSS=0 LOOP=1] ICR=0x7 IMR=0xF IRQ_CFG[us=0 pkts=1] armed=0 fired=3 coalesced=0
```

- `EN/TX/RX/LOOP` are CTRL feature gates; `ICR` is the write-one-to-clear cause.
- `IRQ_CFG[us=.. pkts=..]` is the moderation budget; `armed/fired/coalesced` show
  where events currently sit.
- `VLAN = 0x00640003` means insert+strip enabled with TCI `0x0064` (VLAN 100).

A ring dump lists head, tail, size and every descriptor:

```text
== TX ring ==
head=0 tail=0 size=16 buf_size=2048 busy=0
  desc[00] addr=0x00000000 len=   64 ctrl=0x00000002 OWN=0 EOP=1 status=0x00000000
```

- `OWN=1` means the device still owns the slot. For TX that means outstanding
  work; for RX it means the buffer is posted and available.
- `head == tail` with `OWN=0` is empty; `head == tail` with `OWN=1` on every slot
  is full. That distinction is CASE-01.
- `status` low 16 bits are the frame length, high bits are `DONE/ERR/
  VLAN_STRIPPED/CKSUM_BAD` from `include/hw_ring.h`.

## 5. Reproducing the five cases

Normal baseline (clean tree):

```text
$ ./build/fae_debug --burst 16 --rings
fae_debug: burst=16 tail=0 busy_after_kick=0 tx_packets=16
== TX ring ==
head=0 tail=0 size=16 buf_size=2048 busy=0
```

Buggy replay:

```text
$ ./build-buggy/fae_debug --burst 16 --rings
fae_debug: burst=16 tail=0 busy_after_kick=16 tx_packets=0
== TX ring ==
head=0 tail=0 size=16 buf_size=2048 busy=16
  desc[00] addr=0x00000000 len=   64 ctrl=0x00000003 OWN=1 EOP=1 status=0x00000000
  ...
```

Then run the named regressions:

```text
$ ./build-buggy/test_cases.exe
tests/test_cases.c:83:test_case_01_full_tx_ring_is_known_to_be_full:FAIL: Expected 0 Was 16
tests/test_cases.c:100:test_case_02_irq_latch_is_acked_after_service:FAIL: Expected 0x00000000 Was 0x00000003
tests/test_cases.c:113:test_case_03_be16_write_uses_network_order:FAIL: Expected 0x12 Was 0x34
tests/test_cases.c:140:test_case_04_vlan_strip_shrinks_reported_length:FAIL: Expected 64 Was 68
tests/test_cases.c:157:test_case_05_coalescing_timer_expires_at_deadline:FAIL: Expected 0x00000004 Was 0x00000000

-----------------------
5 Tests 5 Failures 0 Ignored
FAIL
```

| Ticket | One-line symptom | Primary evidence |
| ------ | ---------------- | ---------------- |
| [CASE-01](cases/CASE-01.md) | full TX ring read as empty | `busy_after_kick=16`, all `OWN=1` |
| [CASE-02](cases/CASE-02.md) | ICR not cleared, callback re-entered | `ICR=0x3` after service |
| [CASE-03](cases/CASE-03.md) | network fields byte-swapped | `bad_l4_cksum=10` instead of 1 |
| [CASE-04](cases/CASE-04.md) | VLAN strip length off by four | `Expected 64 Was 68` |
| [CASE-05](cases/CASE-05.md) | timer fires 1 us late | `ICR=0` at `t=100` |

## 6. Escalation checklist

1. Capture `fae_debug --level debug --state` from the affected build.
2. Note the exact SDK version/ABI with `ethsdk_version()`.
3. Record ring head/tail and OWN bits before and after the doorbell write.
4. If checksums look wrong, compare against the `sample_pcap` fixture counts in
   the table above before suspecting the analyzer.
5. Attach the matching `docs/cases/CASE-0N.md` ticket with observed vs expected.

## 7. Automated handoff

The manual commands above have three Bash equivalents:

```sh
scripts/bringup.sh                 # clean build, full gate and smoke commands
scripts/compat_check.sh --strict   # toolchain, SDK ABI and artifact checks
scripts/collect_logs.sh --level debug  # timestamped bundle in artifacts/
```

The bundle contains these FAE dumps plus `SHA256SUMS`, so it can be attached to
a ticket as one directory. See [AUTOMATION_GUIDE.md](AUTOMATION_GUIDE.md) for
observed output and options.
