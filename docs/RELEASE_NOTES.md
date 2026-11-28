# Release notes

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
