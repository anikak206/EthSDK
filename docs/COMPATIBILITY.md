# Compatibility

## Public SDK

| Item | Value |
| ---- | ----- |
| Public API version | 0.2.0 (`ETHSDK_VERSION_*`) |
| ABI version | 1 (`ETHSDK_ABI_VERSION`) |
| Project version | 0.5.0 |
| Language | C11 (`-std=c11 -Wall -Wextra -Werror`) |
| C++ usage | One optional RAII demo (`raii_demo.cpp`, C++11) |

Parts 3–5 are additive: the customer-facing `ethsdk.h` struct layouts and
function signatures have not changed since 0.2.0. Debug-only accessors live in
the internal `sdk_debug.h` and are not exported to customers.

## Build and test

- CMake 3.16+; Makefile wrapper uses MinGW Makefiles on Windows and Unix
  Makefiles elsewhere.
- Vendored Unity under `tests/unity/`; no system test package is required.
- Local verification: MinGW-W64 GCC 16.1.0 on Windows 11.
- CI: Ubuntu GCC with unit tests, ASan+UBSan, valgrind memcheck and the
  injected-bug replay.
- MinGW-W64 in this environment does not ship ASan/UBSan runtimes, and valgrind
  is not installed locally; `make san` / `make valgrind` therefore rely on the
  CI jobs. This is a toolchain limitation, not a disabled test.

## Performance tooling

- `perf_bench` uses `QueryPerformanceCounter` on Windows and
  `clock_gettime(CLOCK_MONOTONIC)` on POSIX. C11's `timespec_get` is not
  available in the local MinGW headers, so it is deliberately not used.
- `tools/perf_harness.py` needs Python 3.8+ (stdlib only).
- `tools/perf_plot.py` needs matplotlib; it uses the headless `Agg` backend.
  Measured locally with Python 3.14.3 and matplotlib 3.11.2.
- `scripts/perf_run.sh` needs a POSIX shell. Verified with MSYS2 Bash
  (`C:\msys64\usr\bin\bash.exe`); the WindowsApps `bash.exe` stub without an
  installed distribution is not usable.
- Linux AF_PACKET live capture requires `CAP_NET_RAW` or root. File-based pcap
  analysis works on every platform.

## Measured artifacts

`docs/perf/raw_runs.json`, `results.csv`, `results.md` and the four PNGs were
generated on the Windows 11 / MinGW GCC 16.1.0 host documented in
`docs/PERFORMANCE.md`. They describe the userspace simulator, not a physical
NIC, and should be regenerated on the target host before being quoted as
platform performance.
