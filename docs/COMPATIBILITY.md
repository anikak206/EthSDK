# Compatibility

## Public SDK

| Item | Value |
| ---- | ----- |
| Public API version | 0.2.0 (`ETHSDK_VERSION_*`) |
| ABI version | 1 (`ETHSDK_ABI_VERSION`) |
| Project version | 0.6.0 |
| Language | C11 (`-std=c11 -Wall -Wextra -Werror`) |
| C++ usage | One optional RAII demo (`raii_demo.cpp`, C++11) |

Parts 3–6 are additive: the customer-facing `ethsdk.h` struct layouts and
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
- `CMAKE_C_EXTENSIONS OFF` means GCC sees `-std=c11`, so POSIX declarations are
  hidden unless a feature macro is set before the first system header. Both
  `src/analyzer/live_linux.c` and `src/perf/timer.c` define
  `_POSIX_C_SOURCE 200809L` at file scope. This was verified with GCC 13/14
  after CI exposed the missing `sigaction`/`clock_gettime` declarations.
- GCC 14's `-Wuse-after-free` also caught a test helper that called
  `pcap_open_stream(NULL, fp)` after `fclose(fp)`; the call now happens before
  the stream is closed, so the test remains valid under `-Werror`.
- The ASan job preloads the compiler's `libasan.so` for `py_ctypes`: CPython is
  not instrumented, so without the preload the instrumented shared library is
  rejected with "ASan runtime does not come first". Leak detection is disabled
  for that single test to avoid reporting CPython's interpreter teardown.
- `include(CTest)` generates the standard Dart configuration, but CI does not
  rely on `ctest -T memcheck`: that mode still reported `MemoryCheckCommand not
  set` on the runner. The valgrind job invokes valgrind directly with
  `--leak-check=full --show-leak-kinds=definite --errors-for-leak-kinds=definite
  --error-exitcode=99` on every C/C++ test binary and app. Python-based tests are
  excluded from memcheck and remain covered by the normal build-test job.
- The first real valgrind report was a test-fixture bug, not a library bug:
  `tests/test_parser.c` left IPv4 TOS/ID/flags and TCP option bytes
  uninitialised in stack buffers, which were then folded into checksums and
  read as `ip_id`. The fixture builders now `memset` the headers before writing
  named fields; all 21 checked binaries report zero errors.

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

## FAE automation scripts

- `scripts/bringup.sh`, `scripts/compat_check.sh` and `scripts/collect_logs.sh`
  need Bash (tested with MSYS2 Bash 5.x on Windows and Ubuntu Bash in CI). They
  call only `cmake`, `ctest`, Python and the built tools; no coreutils such as
  `tee`, `dirname` or `sha256sum` is required on Windows.
- The generator is chosen from `OSTYPE`: MinGW Makefiles for
  `msys*|mingw*|cygwin*`, Unix Makefiles elsewhere. Windows CI/local runs
  therefore cannot accidentally reconfigure `build/` for Visual Studio.
- Python 3.8+ is used for UTC timestamps and `SHA256SUMS` generation. The
  compatibility check additionally requires a working `perf_bench` JSON
  contract; `scripts/compat_check.sh --strict` also requires matplotlib.
- Generated bundles live in `artifacts/`, which is git-ignored. Only the
  measured performance artifacts under `docs/perf/` are committed.
- The `automation` CI job runs all three scripts on `ubuntu-latest` and verifies
  the bundle manifest and checksum file.

## Measured artifacts

`docs/perf/raw_runs.json`, `results.csv`, `results.md` and the four PNGs were
generated on the Windows 11 / MinGW GCC 16.1.0 host documented in
`docs/PERFORMANCE.md`. They describe the userspace simulator, not a physical
NIC, and should be regenerated on the target host before being quoted as
platform performance.
