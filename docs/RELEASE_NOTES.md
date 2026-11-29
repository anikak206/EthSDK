# Release notes

## 0.6.0 (Part 6)

- Added `scripts/bringup.sh`: configures, builds, runs all 25 CTests and
  exercises the sample apps, `fae_debug --state` and both `perf_bench` modes.
  The full console transcript is written to `artifacts/bringup/bringup.log`.
- Added `scripts/compat_check.sh`: verifies CMake >= 3.16, a C compiler, Python
  >= 3.8, SDK 0.2.0 / ABI 1, the FAE CLI, `perf_bench`'s JSON contract and the
  committed performance artifacts. `--strict` requires importable matplotlib.
- Added `scripts/collect_logs.sh`: creates a timestamped support bundle with
  normal/buggy FAE dumps, per-case replays, both perf JSONs, copied docs and a
  Python-generated `SHA256SUMS` manifest.
- Added `docs/AUTOMATION_GUIDE.md` with observed outputs and links from
  `README.md`, `docs/DEBUG_GUIDE.md`, `docs/DESIGN.md` and
  `docs/COMPATIBILITY.md`. Generated bundles stay under git-ignored
  `artifacts/`.
- Added an `automation` CI job that runs the three scripts on Ubuntu and checks
  the bundle manifest/checksums.
- Fixed the Linux strict-C11 build: `_POSIX_C_SOURCE 200809L` is now defined
  before any header in `live_linux.c` and `timer.c`, exposing `sigaction`,
  `sigemptyset`, `clock_gettime` and `CLOCK_MONOTONIC` under `-std=c11 -Werror`.
  The missing declarations were reproduced with GCC 13/14 and corrected.
- Fixed a GCC 14 `-Wuse-after-free` diagnostic in `tests/test_pcap.c`: the
  NULL-reader check now runs while the temporary stream is still open.
- Fixed the two remaining CI gates. The ASan job now preloads the compiler's
  `libasan.so` for the Python ctypes test (with leak checking off for CPython's
  teardown), instead of failing with "ASan runtime does not come first". The
  valgrind job now invokes valgrind directly on every C/C++ test binary and app
  with `--error-exitcode=99` instead of relying on `ctest -T memcheck`, whose
  `MemoryCheckCommand` discovery failed on the runner. Python-based tests are
  excluded from memcheck because CPython's allocator noise is not SDK code; they
  still run in the normal job.
- Valgrind then found 42 uses of uninitialised IPv4/TCP header bytes in
  `tests/test_parser.c`: the fixture builders wrote individual fields into a
  stack buffer without clearing TOS/ID/flags or TCP option bytes. Both builders
  now zero the headers first, and all 21 memcheck-checked binaries report zero
  errors.
- Verified locally with MSYS2 Bash: bring-up **25/25 passed**, compatibility
  check **PASS**, support bundle created and checksummed. Public SDK remains
  0.2.0 / ABI 1; the project version is now 0.6.0.

## 0.5.0 (Part 5)

- Added `perfsupport`: nearest-rank percentiles and a monotonic nanosecond
  clock (`QueryPerformanceCounter` on Windows, `CLOCK_MONOTONIC` elsewhere).
- Added `perf_bench`, which times batches of loopback TX + RX and services the
  latched ICR only when the simulator's threshold/timer coalescer fires.
  Counters are baseline-subtracted so reported TX/RX packets match `frames`.
- Added `tools/perf_harness.py`: validates every JSON run, sweeps polling vs
  IRQ, ring sizes 16/32/64, packet thresholds 1/4/16/64 and RSS queues 1/2/4,
  then writes `docs/perf/raw_runs.json`, `results.csv` and `results.md`.
- Added `tools/perf_plot.py` (matplotlib, Agg backend) for four PNGs generated
  from the measured CSV, plus the `scripts/perf_run.sh` Bash wrapper and the
  `make perf` target.
- Added `docs/PERFORMANCE.md` with the method, environment, measured table,
  plots and caveats. No estimated benchmark numbers are published.
- Added `test_perf` and two `perf_bench` CTests. Normal build: **25/25 passed**.
  Buggy build: **9/25 failed** (expected), including all five named case tests
  and `perf_bench_irq` due to the missing W1C ICR acknowledge.
- Public SDK remains 0.2.0 / ABI 1; the project version is now 0.5.0.

## 0.4.0 (Part 4)

- Added `dbglog`: level-filtered logging (`ETHSDK_LOG_LEVEL`, `ERROR`..`TRACE`,
  `OFF`) with module tags and capturable output for tests.
- Added `ethdump`: read-only MMIO, descriptor-ring and full-state dumps.
- Added an internal `sdk_debug.h` accessor so FAE tools can inspect the simulator
  behind the opaque SDK handle; the public SDK stays 0.2.0 / ABI 1.
- Added the `fae_debug` CLI with `--level`, `--frames`, `--burst`, `--vlan`,
  `--link`, `--regs`, `--rings`, `--queue` and `--state`.
- Added five realistic customer tickets in `docs/cases/CASE-01.md` .. `CASE-05.md`
  and `tests/test_cases.c` with one named regression per ticket.
- Added `debug`, `dump` and `cases` Unity binaries; normal build: 22/22 CTests
  passed. Buggy replay: 8/22 CTests failed, including all five named case tests.
- Added a CI job that verifies the named case test fails under bug injection.
- Made the `make bugs` wrapper portable to Windows (`cmake -E true` instead of
  the non-existent `true` command in `cmd.exe`).

## 0.3.0 (Part 3)

- Added `ethanalyzer`: bounded Ethernet/VLAN/ARP/IPv4/ICMP/UDP/TCP parser.
- Added a classic-pcap reader with both byte orders and nanosecond magic.
- Added per-flow statistics and duplicate-ACK, out-of-order, bad-checksum and
  truncated-frame anomaly detection.
- Added `pcap_analyzer` CLI for pcap files and Linux AF_PACKET live capture.
- Added a deterministic Python pcap fixture generator with an end-to-end check.
- Added four Unity test binaries (parser, pcap, flow, live).
- The public SDK remains version 0.2.0 / ABI 1; Part 3 is purely additive.

## 0.2.0 (Part 2)

- Added the versioned public C API `include/ethsdk.h` (ABI version 1).
- Added `ethsdk` (static) and `ethsdk_shared` (shared) libraries.
- Added polling L2 echo app and interrupt-driven packet counter app.
- Added Python ctypes binding and a single-file C++ RAII demo.
- Added SDK unit tests and CTest smoke tests for both apps.
- Documented integration steps in `docs/INTEGRATION_GUIDE.md`.

## 0.1.0 (Part 1)

- Simulated MMIO register file, descriptor rings, interrupt controller with
  coalescing, PHY/MDIO state machine, checksum/VLAN/RSS offloads.
- Six Unity test binaries and Linux CI with ASan/UBSan and valgrind jobs.
