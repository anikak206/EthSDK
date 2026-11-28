# Release notes

## 0.2.0 (unreleased, Part 2)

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
