# EthSDK-Lab

A miniature Ethernet NIC SDK written in C11: simulated silicon, a customer-facing
SDK, network tooling, and a Field Application Engineer-style debugging layer.
No hardware is required; everything runs in userspace.

> Status: Parts 1–4 complete (silicon simulator, public SDK with bindings, a
> pcap/live packet analyzer, and an FAE debugging/case-replay layer). See
> `docs/DESIGN.md` for design rationale, `docs/INTEGRATION_GUIDE.md` /
> `docs/ANALYZER_GUIDE.md` for usage, and `docs/DEBUG_GUIDE.md` for support
> workflows.

## Quickstart

```sh
make test          # normal build + unit tests
make bugs          # separate build with the five customer bugs injected
make san           # ASan + UBSan build + unit tests
make valgrind      # memcheck (Linux, valgrind required)
```

Run the two sample apps and the bindings:

```sh
./build/eth_l2_echo --frames 8 --size 128
./build/eth_irq_counter --frames 6 --coalesce-pkts 2 --coalesce-us 1000
cmake --build build --target ethsdk_shared
python bindings/python/ethsdk_ctypes.py
cmake --build build --target cpp_raii_demo && ./build/cpp_raii_demo
python tools/make_sample_pcap.py build/sample.pcap
./build/pcap_analyzer --verbose build/sample.pcap
```

Live capture needs Linux and `CAP_NET_RAW`:

```sh
sudo ./build/pcap_analyzer --live eth0 --max 100
```

The facade above wraps CMake directly:

```sh
cmake -S . -B build -DETHSDK_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

## FAE debugging

Collect a support bundle and replay a customer trace without touching hardware:

```sh
./build/fae_debug --level info --frames 4 --link up --state
./build/fae_debug --burst 16 --rings          # full-ring batched TX replay
./build-buggy/fae_debug --burst 16 --rings    # buggy build (make bugs)
```

`--level error|warn|info|debug|trace|off` controls the log filter (also honouring
`ETHSDK_LOG_LEVEL`); `--vlan TCI` enables VLAN insert/strip, and `--queue N`
restricts the RX ring dump. Every case ticket links a dump command to a named
regression test in `docs/cases/`.

## Verified results

Measured locally with MinGW GCC 16.1.0 and `-Wall -Wextra -Werror`; no numbers
below are estimated.

| Gate | Command | Result |
| ---- | ------- | ------ |
| Normal build | `make test` | 22/22 CTests passed |
| Injected bugs | `make bugs` | 8/22 CTests failed (expected), including all five `cases` tests |
| ASan + UBSan | `make san` | blocked locally: MinGW-W64 ships no sanitizer runtimes; CI runs it on Ubuntu |
| valgrind | `make valgrind` | not installed locally; CI runs memcheck on Ubuntu |
| Analyzer fixture | `sample_pcap` CTest | `frames=13 bytes=665 flows=5 truncated=1 bad_ip_cksum=1 bad_l4_cksum=1 arp=1 icmp=1 vlan=1 overflow=0` |

Performance numbers (pps/Mbps/p50/p99) are intentionally absent until Part 5
produces them with the measured harness.
