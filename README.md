# EthSDK-Lab

A miniature Ethernet NIC SDK written in C11: simulated silicon, a customer-facing
SDK, network tooling, and a Field Application Engineer-style debugging layer.
No hardware is required; everything runs in userspace.

> Status: Parts 1–6 complete (silicon simulator, public SDK with bindings, a
> pcap/live packet analyzer, FAE debugging/case replay, a measured performance
> harness, and FAE automation scripts). See `docs/DESIGN.md` for design
> rationale, `docs/INTEGRATION_GUIDE.md` / `docs/ANALYZER_GUIDE.md` for usage,
> `docs/DEBUG_GUIDE.md` for support workflows, `docs/AUTOMATION_GUIDE.md` for
> the Bash entry points, `docs/DIAGRAMS.md` for pictorial overviews,
> `docs/PERFORMANCE.md` for measured pps/Mbps/p50/p99 results, and
> `docs/COMPATIBILITY.md` for platform limits.

## Architecture

![EthSDK-Lab architecture](docs/images/architecture.svg)

The full pictorial gallery (architecture, packet/IRQ path and automation/CI
flow) is in [docs/DIAGRAMS.md](docs/DIAGRAMS.md). The editable Mermaid source of
this diagram is kept below.

<details>
<summary>Editable Mermaid source</summary>

```mermaid
flowchart TB
    subgraph Apps["Apps & tools"]
        A1[eth_l2_echo / eth_irq_counter]
        A2[pcap_analyzer]
        A3[fae_debug]
        A4[perf_bench]
        A5[Python ctypes + C++ RAII demo]
        A6[FAE automation scripts]
    end

    subgraph Libs["C11 libraries"]
        S[ethsdk public API]
        N[ethsim simulated NIC]
        AN[ethanalyzer parser / pcap / flow]
        D[ethdump + dbglog]
        P[perfsupport stats + timer]
    end

    A1 --> S
    A5 --> S
    A2 --> AN
    A3 --> D
    A3 --> S
    A4 --> S
    A4 --> P
    A6 --> A3
    A6 --> A4
    S --> N
    AN --> N
    D --> N
    N --> HW[Registers · rings · IRQ · PHY · offloads · RSS]
```

</details>

## Quickstart

```sh
make test          # normal build + 25 CTests
make bugs          # separate build with the five customer bugs injected
make san           # ASan + UBSan build + unit tests
make valgrind      # memcheck (Linux, valgrind required)
make perf          # measured pps/Mbps/p50/p99 matrix + matplotlib PNGs
```

FAE automation (Bash; see `docs/AUTOMATION_GUIDE.md`):

```sh
scripts/bringup.sh                 # build + full gate + smoke commands
scripts/compat_check.sh --strict   # verify toolchain, SDK ABI and artifacts
scripts/collect_logs.sh            # timestamped support bundle in artifacts/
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
./build/perf_bench --frames 4096 --batch 8 --mode poll --json
```

The Bash entry point runs the same measured matrix and regenerates the plots:

```sh
scripts/perf_run.sh --repeats 5 --frames 4096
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
| Normal build | `make test` | 25/25 CTests passed |
| Injected bugs | `make bugs` | 9/25 CTests failed (expected): all five `cases` tests plus `perf_bench_irq`, which cannot ack ICR with CASE-02 injected |
| ASan + UBSan | `make san` | blocked locally: MinGW-W64 ships no sanitizer runtimes; CI runs it on Ubuntu |
| valgrind | `make valgrind` | not installed locally; CI runs memcheck on Ubuntu |
| Analyzer fixture | `sample_pcap` CTest | `frames=13 bytes=665 flows=5 truncated=1 bad_ip_cksum=1 bad_l4_cksum=1 arp=1 icmp=1 vlan=1 overflow=0` |

### Measured performance (userspace simulator, no hardware)

Five repeats per case, 4096 frames of 64 bytes, batch 8; medians from
`docs/perf/results.csv`. Full method, raw runs and plots are in
`docs/PERFORMANCE.md`.

| Case | pps | Mbps | p50 ns | p99 ns | IRQ callbacks |
| ---- | --- | ---- | ------ | ------ | ------------- |
| Poll, ring 64 | 4,906,564 | 2,512.161 | 1,400 | 3,600 | 0 |
| IRQ, immediate, ring 64 | 4,311,579 | 2,207.528 | 1,500 | 3,500 | 4,096 |
| IRQ, 4 events / 100us, ring 64 | 5,433,802 | 2,782.107 | 1,300 | 3,100 | 2,048 |
| IRQ, 4 events / 100us, 4 RSS queues | 2,420,232 | 1,239.159 | 3,000 | 6,000 | 2,048 |

These numbers characterise the SDK/simulator code path on the host CPU; they
are not wire-rate NIC measurements.
