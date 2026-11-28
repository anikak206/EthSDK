# EthSDK-Lab

A miniature Ethernet NIC SDK written in C11: simulated silicon, a customer-facing
SDK, network tooling, and a Field Application Engineer-style debugging layer.
No hardware is required; everything runs in userspace.

> Status: Parts 1–3 complete (silicon simulator, public SDK with bindings, and
> a pcap/live packet analyzer). See `docs/DESIGN.md` for design rationale and
> `docs/INTEGRATION_GUIDE.md` / `docs/ANALYZER_GUIDE.md` for usage.

## Quickstart

```sh
make test          # normal build + unit tests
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
