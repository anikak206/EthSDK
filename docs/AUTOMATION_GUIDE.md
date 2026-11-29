# Automation guide (Part 6)

Three Bash entry points turn the manual verification steps into repeatable
commands. They use only Bash built-ins plus tools the project already needs
(`cmake`, `ctest`, Python); no GNU coreutils dependency is assumed, so they
work when MSYS2 Bash is launched directly from Windows.

```sh
scripts/bringup.sh
scripts/compat_check.sh
scripts/collect_logs.sh --level debug
```

All generated bundles live under `artifacts/`, which is git-ignored. The
performance artifacts in `docs/perf/` remain committed measured evidence.

## `scripts/bringup.sh`

Configures and builds the normal tree, runs the full CTest suite, then exercises
the two sample apps, `fae_debug --state` and both `perf_bench` modes. It writes
the complete console transcript to `artifacts/bringup/bringup.log`.

```sh
scripts/bringup.sh                    # full gate
scripts/bringup.sh --skip-tests       # rebuild + smoke commands only
scripts/bringup.sh --build-dir build # explicit build tree
```

Observed locally:

```text
=== EthSDK bring-up ===
generator: MinGW Makefiles
...
100% tests passed, 0 tests failed out of 25
l2_echo_poll: frames=8 matched=8 size=128
irq_counter: frames=6 rx=6 bad=0 irq_callbacks=6 irq_count=6 coalesced=6
fae_debug: log_level=INFO frames=4 queues=1
link: state=up speed=1000 full_duplex=1
BRINGUP PASS
```

The generator is selected from `OSTYPE`: `msys*|mingw*|cygwin*` uses MinGW
Makefiles, everything else uses Unix Makefiles. This avoids accidentally
reconfiguring an existing Windows build tree with Visual Studio.

## `scripts/compat_check.sh`

Checks the commitments in `docs/COMPATIBILITY.md`: CMake >= 3.16, a C compiler,
Python >= 3.8, a working `test_sdk` (which asserts SDK 0.2.0 / ABI 1), the FAE
CLI, `perf_bench`'s JSON contract, committed performance artifacts and optional
matplotlib. `--strict` turns a missing matplotlib into a failure.

```sh
scripts/compat_check.sh
scripts/compat_check.sh --strict
scripts/compat_check.sh --build-dir build-buggy
```

Observed locally:

```text
PASS  CMake >= 3.16                  cmake version 4.3.3
PASS  C compiler                     gcc.exe (MinGW-W64 ... ) 16.1.0
PASS  Python >= 3.8                  Python 3.14.3
PASS  SDK version/ABI tests          .../build/test_sdk.exe
PASS  perf_bench JSON contract       counters and callbacks valid
PASS  matplotlib                     import succeeded

COMPAT CHECK PASS
```

The JSON contract check runs a real IRQ batch and asserts `frames=64`,
`tx_packets=rx_packets=64`, zero error counters and at least one callback.

## `scripts/collect_logs.sh`

Creates a timestamped support bundle with logs, dumps, replay evidence and
checksums. It prefers the buggy build when present, so the same bundle shows the
normal and injected full-ring replays side by side.

```sh
scripts/collect_logs.sh
scripts/collect_logs.sh --level trace --out-dir artifacts/support/manual-check
```

Observed locally:

```text
Support bundle: .../artifacts/support/20261129T094110Z
  SHA256SUMS
  fae_debug_buggy.txt
  fae_debug_state.txt
  full_ring_replay.txt
  manifest.txt
  perf_bench_irq.json
  perf_bench_poll.json
  queue0_rings.txt
  raw_runs.json
  results.csv
  results.md
  vlan_state.txt
```

`manifest.txt` records UTC time, git commit, host, build directory, log level,
CMake/compiler/Python versions. Copies of `docs/cases/*.md` and the
compatibility/performance docs go into `docs/` inside the bundle. `SHA256SUMS`
is generated with Python's `hashlib` when a usable interpreter is available.

A support engineer can therefore hand over one directory that contains the
commands, the captured output, the case definitions and a checksum manifest
without exporting any hardware state or secrets.
