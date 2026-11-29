# EthSDK-Lab design notes

This document is filled in milestone by milestone; each section explains why a
choice was made so every file can be defended in an interview.

## Global choices (M0)

- **C11 with `-Wall -Wextra -Werror`**: forces explicit, portable code. C++ is
  restricted to one RAII demo binding in Part 2.
- **CMake + Makefile wrapper**: CMake owns targets and sanitizer options; the
  Makefile gives a stable, memorable developer interface (`make test`, `make san`).
- **Vendored Unity**: a single-file MIT-licensed C test framework, so tests need
  no system package and behave identically in CI and locally.
- **Separate build trees** (`build`, `build-san`, `build-buggy`): sanitizer and
  bug-injection builds never contaminate the normal build.

## Part 1: simulated silicon (M1)

### `include/hw_regs.h` + `src/silicon/regs.c`

A flat, 16-entry array of 32-bit registers is the closest userspace analogue of
a BAR0 MMIO window. Every register has a named byte offset and a named mask, so
a register dump can be decoded without magic numbers. The accessors take
`volatile uint32_t *`: without `volatile`, the compiler could legally cache a
status read or delete a doorbell write, which is exactly the class of bug seen
in real driver bring-up. `ethsim_field_get/set` are written with a shift loop
instead of `__builtin_ctz` so the code stays C11 and compiler-agnostic.

STATUS is intentionally *computed* on read (link state, ring idle, IRQ pending)
because real hardware status registers also reflect live state rather than a
value the driver wrote.

### `include/hw_ring.h` + `src/silicon/ring.c`

Descriptors are four 32-bit words (`addr`, `len`, `ctrl`, `status`) - a common
shape for NIC rings. Ownership is explicit: `OWN=1` means the device owns the
slot, `OWN=0` means the host does. TX therefore goes host -> device -> host, and
RX goes device -> host -> device (re-arm).

Head/tail wrap with `index & (size - 1)`, which is why sizes must be powers of
two. The full-ring condition is subtle: `head == tail` is empty *only* when the
descriptor at that index is host-owned; if it is device-owned the ring is full.
That distinction is covered by `test_tx_full_and_wraparound` and is also one of
the deliberate bugs in Part 4.

Buffer addresses are offsets into a contiguous simulated DMA pool rather than
real pointers. This makes descriptor dumps readable (`addr = index * buf_size`)
and keeps all memory accesses inside the device object, which keeps ASan happy.

### `src/silicon/intr.c`

The interrupt controller has three layers: an event latch (ICR), a mask (IMR),
and a coalescer. Events accumulate in `armed_mask`/`armed_events` until either
the packet threshold or the microsecond timer expires; only then is ICR set.
This models the interrupt-moderation knobs a customer actually tunes, and it
gives Part 5 something meaningful to benchmark. ICR is write-one-to-clear, so
the SDK handler must acknowledge exactly the bits it serviced - forgetting to
do so is another Part 4 case.

### `include/hw_phy.h` + `src/silicon/phy.c`

MDIO is modelled as one command register (register address, PHY address, write
data, read/write command, busy bit). The bus transaction completes when the
register is read back, which keeps the API synchronous and testable. BMCR/BMSR
follow the spirit of IEEE 802.3 clause 22. The *advertisement* encoding is
deliberately simplified (`ETH_ADV_10/100/1000`, `ETH_ADV_DUPLEX`) so autoneg
resolution is deterministic in tests instead of depending on clause-28 bit
combinations. Link up/down drives the `LINK_DETECT -> AUTONEG -> LINK_UP` state
machine and raises `ETH_IRQ_LINK_CHG`.

### `include/hw_offload.h` + `src/silicon/offload.c`

Checksums use RFC 1071 one's-complement accumulation. Network-order reads and
writes are centralised in `ethsim_read_be16/32` and `ethsim_write_be16/32`;
this is both good practice and the seam used by the endianness bug in Part 4.
IPv4 header checksum zeroes its own field before summing. L4 checksums include
the 12-byte IPv4 pseudo-header (src/dst, protocol, length).

VLAN insert/strip operates at Ethernet offset 12: a 4-byte 802.1Q tag is
inserted before the original EtherType, and stripping reverses it. Length
checks against `max_len` model an MTU check and create the length-mismatch bug
case later.

RSS uses FNV-1a over the L3/L4 flow tuple (source/destination IP plus ports)
and maps the hash onto 1-4 queues with a modulo. It is intentionally simple but
has the right property: one TCP flow always lands on one queue, while different
flows spread across queues.

### `src/silicon/device.c`

This file wires the pieces together: MMIO writes have side effects (RESET, TX
doorbell, RX buffer post, MDIO transaction, IRQ configuration), TX completion
applies offloads and optionally loops frames back into the RX ring, and RX
injection updates per-queue statistics and raises interrupts. Keeping side
effects in one decode switch means a register dump and a debugger breakpoint on
`ethsim_mmio_write` are enough to explain almost any device behaviour.

### Tests (`tests/test_*.c`)

One binary per module, so a failure names the subsystem immediately. Tests
cover bit fields, volatile accessors, descriptor ownership and wraparound,
interrupt masking/coalescing/timer expiry, PHY state transitions, checksum
vectors, VLAN round-trips, RSS determinism, and device-level loopback with
offloads. Unit tests never sleep and never need real time: `ethsim_tick` takes
an explicit timestamp, making coalescing deterministic.

## Part 2: customer SDK and bindings (M2)

### `include/ethsdk.h` + `src/sdk/sdk.c`

The SDK is a facade over the simulator. Customers see an opaque handle, a
small config struct with fixed-width fields, and status enums; they never see
MMIO offsets or descriptor formats. That separation is the point: the silicon
simulator can change while the customer API stays stable.

`ethsdk_init` translates config into register writes (CTRL, TXCKSUM, VLAN,
IRQ_CFG), `ethsdk_tx` submits a descriptor and rings the TDT doorbell, and
`ethsdk_rx_poll` maps the ring's 1/0/-1 result onto a documented contract.
`ethsdk_irq_handler` reads ICR, invokes an optional synchronous callback and
then performs the W1C acknowledge. Keeping the acknowledge in one place makes
the "missed interrupt" regression in Part 4 a single-line mutation.

Semantic versioning is reported both at compile time (macros) and runtime
(`ethsdk_version`); `ETHSDK_ABI_VERSION` is deliberately separate because
additive features do not break a customer's compiled struct layout.

### Sample apps and bindings

`apps/l2_echo_poll.c` is the shortest possible polling integration: config,
init, TX, poll, compare, shutdown. `apps/irq_counter.c` uses the callback and
configurable coalescing so the same binary can demonstrate moderation changes.
Both are deterministic and run as CTest smoke tests.

The Python binding uses `ctypes.Structure` layouts that mirror the C structs
field-for-field and exposes an `EthDevice` context manager. The C++ demo is the
only `.cpp` file and exists to show RAII ownership of the opaque handle; it is
deliberately small so it cannot become a second implementation of the SDK.

## Part 3: pcap/live analyzer (M3)

### `include/packet.h` + `src/analyzer/parser.c`

The parser decodes Ethernet, one or two 802.1Q tags, ARP, IPv4, ICMP, UDP and
TCP. Every layer is guarded by the same `available(len, offset, needed)` helper,
so a capture that stops mid-header produces `PKT_ERR_TRUNCATED` with whatever
fields were already decoded instead of an out-of-bounds read. That matters for
`.pcap` files taken with a small snaplen, where `incl_len < orig_len` is normal.

`packet_info` is a plain, zero-initialised struct: the caller always gets a
consistent snapshot, even on an error. Checksums reuse `ethsim_cksum16` and
`ethsim_l4_checksum` from the silicon layer on purpose - the analyzer and the
TX offload engine then agree on what a "valid" checksum is. Two deliberate
exceptions are documented in code: UDP checksum zero is legal over IPv4, and
ICMP has no IPv4 pseudo-header (so its checksum is not verified here). L4
checksums are skipped for truncated frames because a partial segment cannot be
verified meaningfully.

### `include/pcap_reader.h` + `src/analyzer/pcap.c`

A small classic-pcap reader avoids a libpcap dependency and keeps the project
portable to the local MinGW toolchain. All multi-byte fields are decoded through
explicit byte-order helpers after matching the four magic values (microsecond
and nanosecond, little and big endian). The reader rejects non-Ethernet link
types because no other link-layer decoder exists. Buffer capacity is checked
before every `fread`, and partial record headers are errors rather than being
mistaken for EOF.

### `include/flow_stats.h` + `src/analyzer/flow.c`

Flows are directional tuples `(src IP, src port, dst IP, dst port, proto)`.
Keeping direction is what makes duplicate-ACK and sequence analysis possible:
each direction has its own last-ACK and last-seq baseline. A duplicate ACK is
an ACK-only, zero-payload segment repeating the previous ACK number; an
out-of-order segment has a sequence number below the last one seen on that flow.
A SYN resets the sequence baseline so a reconnect is not reported as reordering.
The table is fixed at 64 entries with linear lookup: an overflow increments a
counter but never drops aggregate statistics, which is the behaviour a support
engineer wants from a diagnostic tool.

### `include/live_capture.h` + `src/analyzer/live_linux.c`

The live API exists on every platform so the CLI compiles everywhere; only the
Linux implementation is real. It uses `AF_PACKET`/`SOCK_RAW`, binds to an
optional interface, and stops on a packet limit or SIGINT/SIGTERM. There is no
promiscuous-mode change and no packet injection - the demo stays read-only.
Root or `CAP_NET_RAW` is required, which the CLI reports plainly.

### `tools/pcap_analyzer.c` and `tools/make_sample_pcap.py`

The CLI shares one `analyze_frame()` callback between file and live capture, so
both paths have exactly the same parsing and accounting. The Python fixture
generator builds every frame (including checksums) from scratch, making the
demo reproducible without external packet libraries. Its `--check` mode runs the
compiled analyzer and asserts the expected anomaly counts, which turns the
fixture into an end-to-end CTest.

## Part 4: FAE debugging and customer cases (M4)

### `include/debug_log.h` + `src/common/debug_log.c`

Support work needs a timeline, but normal tests must stay quiet. The logger is a
single global level filter (`ERROR < WARN < INFO < DEBUG < TRACE < OFF`) with a
`module` tag on every line. Default is `WARN`; `ETHSDK_LOG_LEVEL=debug` or the
`fae_debug --level` flag raises it. It is deliberately global and single-threaded
because the simulator is deterministic: adding thread-local storage would buy
nothing here and would make support bundles harder to compare. `dbg_set_output()`
redirects the sink so unit tests can capture and assert exact log lines without
touching the process stderr.

`dbglog` is a separate static library (built PIC) rather than code compiled into
every translation unit: `ethsim`, `ethsdk` and `fae_debug` share one logger, and
the shared SDK library still links without duplicating state.

### `include/dump.h` + `src/debug/dump.c` + `include/sdk_debug.h`

`ethsim_dump_regs`, `ethsim_dump_ring` and `ethsim_dump_state` are read-only and
format state as text a support engineer can paste into a ticket. They never poke
hardware; the one cast in `ethsim_dump_regs` exists because `ethsim_mmio_read` is
non-const (real MMIO reads can have side effects), while a dump only visits
side-effect-free offsets. Decoded bits (`CTRL[EN=1 ...]`, `IRQ_CFG[us=...]`) sit
next to raw hex, so a dump is useful even before the reader knows the register
map by heart.

`ethsdk_debug_hw()` lives in an internal header and is deliberately *not* in the
public `ethsdk.h`: the customer ABI stays at 0.2.0 / ABI 1. Tools can reach the
simulated MMIO window behind the opaque handle, but customer code cannot
accidentally depend on it.

### `tools/fae_debug.c`

The FAE CLI creates a real SDK device, optionally drives traffic
(`--frames` = doorbell per frame, `--burst` = batched TDT kick), and then prints
only the sections requested (`--regs`, `--rings`, `--queue`, `--state`,
`--link`). A bare invocation defaults to `--state`, so a support bundle is one
command. `--burst N` was added specifically to replay the full-ring customer
trace: it makes `head == tail` while every TX descriptor is still owned by the
device.

### Five injected cases and test strategy

Each bug is behind `#if defined(ETHSDK_INJECT_BUGS)` at the exact primitive that
caused it, not in a parallel implementation:

| Case | Seam | Effect |
| ---- | ---- | ------ |
| CASE-01 | `ethsim_ring_tx_reap` | full TX ring read as empty |
| CASE-02 | `ethsdk_irq_handler` | W1C ICR acknowledge omitted |
| CASE-03 | `ethsim_write_be16` | network fields written little-endian |
| CASE-04 | `ethsim_vlan_strip` | tag bytes removed, length not reduced |
| CASE-05 | `ethsim_irq_tick` | `>` instead of `>=` at timer deadline |

`make bugs` builds a separate `build-buggy` tree and runs the same CTest suite;
failures are expected and are summarised by the normal build being green.
`tests/test_cases.c` contains one named test per ticket so the replay output maps
directly to `docs/cases/CASE-0N.md`. The Makefile uses `cmake -E true` after the
buggy CTest run because `true` is not a built-in command in `cmd.exe`. See
`docs/DEBUG_GUIDE.md` for the support workflow and real dump excerpts.

## Part 5: measured performance harness (0.5.0)

### `include/perf_stats.h` + `src/perf/stats.c`

Percentiles use the nearest-rank definition (`ceil(count * pct / 100)`, clamped
to `[1, count]`), so p50 of 512 batch samples is the 256th slowest batch and p99
is the 507th. The helper copies before `qsort` so callers' sample arrays are
never mutated. Tests pin exact values for 4- and 5-sample vectors, including
the out-of-range clamp, instead of relying on a statistics package.

### `include/perf_timer.h` + `src/perf/timer.c`

C11 has no monotonic clock that MinGW actually implements (`timespec_get` is
absent from this toolchain), so the timer is the one deliberately
platform-specific file: `QueryPerformanceCounter` on Windows and
`clock_gettime(CLOCK_MONOTONIC)` elsewhere. It returns a relative nanosecond
count; only differences are used. Keeping it behind a two-function API means
`perf_bench` and its tests do not care about the platform.

### `tools/perf_bench.c`

The C backend measures a batch - submit N frames and drain N RX frames - rather
than a single frame. A batch is the smallest unit that makes coalescing
observable: with `coalesce_us=100` and `coalesce_pkts=4`, the simulator fires
after two loopback frames (each frame raises `TX_DONE` and `RX_READY`), so the
same 4,096 frames produce 4,096 / 2,048 / 512 callbacks depending on the
threshold. Poll mode never registers an interrupt callback; IRQ mode calls
`ethsdk_irq_handler` only when `ethsim_irq_pending()` reports a latched ICR.
`ethsim_tick()` advances *simulated* device time for timer expiry; no wall-clock
sleep is involved, and that limit is stated in the published results.

Counters are read before and after the measured loop and subtracted, so the
JSON reports exactly `frames` TX and RX packets. The process emits one JSON
line with timings, rates and counters; it never guesses a number.

### `tools/perf_harness.py` + `tools/perf_plot.py`

The Python harness discovers the compiled binary, validates every JSON line
(configuration matches the requested case, packet counters match, error
counters are zero, IRQ callbacks exist only in IRQ mode), and writes
`docs/perf/raw_runs.json`, `results.csv` and `results.md`. Medians across
repeats are computed with the standard library; `matplotlib` is used only for
the four PNGs and is optional (`--no-plot`). A failed run aborts before any
artifact is written, so committed results always correspond to successful
commands. `scripts/perf_run.sh` and the Makefile `perf` target are thin
wrappers around the same harness.

### Known environment limitation

The local development machine has MinGW-W64 GCC, whose distribution does not
ship `libasan`/`libubsan`; CMake reports this explicitly instead of producing a
broken binary. The `.github/workflows/ci.yml` jobs run the same tests on
`ubuntu-latest` with ASan+UBSan and valgrind, which is the platform the project
targets.

## Part 6: FAE automation (0.6.0)

### Thin Bash entry points

`scripts/bringup.sh`, `scripts/compat_check.sh` and `scripts/collect_logs.sh`
wrap commands that already existed in the README. They add no second build
system and no new runtime dependency: CMake/CTest build and test, Python handles
timestamps/JSON/checksums, and the project's own tools produce the evidence.
Keeping them as Bash scripts means an FAE can read the whole workflow without
learning another framework, and CI can run exactly the same entry points as a
support engineer.

`bringup.sh` derives the repo root from `BASH_SOURCE[0]` so it works from any
current directory, chooses the CMake generator from `OSTYPE`, tees every
command and its output into `artifacts/bringup/bringup.log`, and stops on the
first failure via `set -euo pipefail`. The log is evidence that the gate ran;
it is not committed because it contains host-specific paths.

`compat_check.sh` turns `docs/COMPATIBILITY.md` into executable assertions. It
checks tool versions, runs `test_sdk` (which pins SDK 0.2.0 / ABI 1), exercises
the FAE CLI, and runs a real IRQ batch whose JSON must report 64 in/64 out, zero
errors and at least one callback. `--strict` makes optional matplotlib a hard
requirement for CI. This fails early when a host looks superficially usable but
cannot reproduce the documented results.

`collect_logs.sh` assembles one handoff directory: a manifest (UTC time, git
commit, host, build directory, log level and tool versions), normal and buggy
full-ring replays, per-case FAE dumps, both perf JSONs, copied case/compatibility
docs and `SHA256SUMS`. Including the buggy build *when present* lets a reviewer
compare expected and actual state without rebuilding. Hashes are generated with
Python `hashlib` instead of `sha256sum` because the latter is not available in
the minimal MSYS2 Bash used locally.

### CI and documentation

The `automation` job runs the three scripts on Ubuntu and checks that the
bundle manifest and checksum file are non-empty, so a broken script cannot be
merged silently. The first CI run did its job: all six jobs failed at build
because strict `-std=c11` hides POSIX declarations. `live_linux.c` needed
`sigaction`/`sigemptyset` and `timer.c` needed `clock_gettime`/`CLOCK_MONOTONIC`,
so both now define `_POSIX_C_SOURCE 200809L` *before* any header - in
`timer.c`, even before its own `perf_timer.h`, which includes `<stdint.h>` and
would otherwise lock the feature set. The same rerun surfaced GCC 14's
`-Wuse-after-free` in `test_pcap.c`, where a defensive NULL-reader call was made
after `fclose()`; moving it before the close preserves the assertion without
silencing the warning. MinGW did not expose either class of bug, which is
exactly why Linux CI is part of the project. `docs/AUTOMATION_GUIDE.md`
records the observed commands and outputs; README, DEBUG_GUIDE, COMPATIBILITY
and RELEASE_NOTES link to it. The project version is 0.6.0 while the public SDK
remains 0.2.0 / ABI 1, matching the additive-only rule used since Part 2.

With the build green, two runtime gates still failed and their logs made the
causes explicit. `py_ctypes` failed under ASan because Python is not
instrumented and ASan refuses to load second; CMake now discovers the versioned
`libasan.so.N` with `-print-file-name`, preloads it for that one test, and turns
off leak checking there so CPython teardown is not reported as an SDK leak. The
valgrind job first failed because `enable_testing()` alone does not generate
`DartConfiguration.tcl`; adding `include(CTest)` fixed that, but `ctest -T
memcheck` still reported `MemoryCheckCommand not set` because command discovery
is runner-dependent. The job therefore invokes valgrind directly on every C/C++
binary with `--error-exitcode=99`, which makes definite leaks fail the step
without relying on that discovery. Python-based tests are excluded from memcheck
because their allocator noise belongs to the interpreter; the normal job still
runs them. These are CI harness fixes, not changes to the public SDK.

Once valgrind actually ran, it found a genuine test-fixture defect: the parser
tests built IPv4 and TCP headers field by field in uninitialised stack buffers,
so checksum calculation and the parser's `ip_id` read touched undefined bytes
(42 errors across 19 contexts). The builders now clear the whole header before
writing named fields, which preserves every assertion and makes the fixtures
deterministic under memcheck. The library code itself needed no change.
