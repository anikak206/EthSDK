# EthSDK-Lab

A miniature Ethernet NIC SDK written in C11: simulated silicon, a customer-facing
SDK, network tooling, and a Field Application Engineer-style debugging layer.
No hardware is required; everything runs in userspace.

> Status: building milestone-by-milestone. Part 1 (silicon simulator) is the
> first complete module. See `docs/DESIGN.md` for design rationale.

## Quickstart

```sh
make test          # normal build + unit tests
make san           # ASan + UBSan build + unit tests
make valgrind      # memcheck (Linux, valgrind required)
```

The facade above wraps CMake directly:

```sh
cmake -S . -B build -DETHSDK_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```
