# EthSDK integration guide

Audience: a customer firmware/application engineer integrating the SDK into
their own build. Everything below is testable on Linux userspace with no NIC
hardware.

## 1. What you link

| Target | Use |
|---|---|
| `ethsdk` (static, `libethsdk_static.a`) | C apps and unit tests |
| `ethsdk_shared` (`libethsdk.so` / `ethsdk.dll`) | Python ctypes binding |
| `ethsim` (static) | internal dependency; not a customer API |

Public header: `include/ethsdk.h`. Do not include `ethsim.h` or `hw_regs.h` in
customer code; those are simulator internals.

```sh
cmake -S . -B build -DETHSDK_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

## 2. Minimal integration (polling)

```c
#include "ethsdk.h"

ethsdk_device *dev = NULL;
ethsdk_config cfg;

ethsdk_default_config(&cfg);
cfg.loopback = 1;                 /* simulator-only: TX frames return to RX */
if (ethsdk_init(&dev, &cfg) != ETHSDK_OK) { /* handle error */ }

ethsdk_tx(dev, frame, frame_len);
uint8_t rx[2048];
uint32_t len = 0;
if (ethsdk_rx_poll(dev, 0, rx, sizeof(rx), &len, NULL) > 0) {
    /* one frame was copied into rx, len bytes long */
}

ethsdk_shutdown(dev);             /* always release the opaque handle */
```

`ethsdk_rx_poll` returns `1` (frame copied), `0` (none ready), or a negative
`ethsdk_status`. Queue indices are `0 .. rx_queues - 1`.

## 3. Interrupt-driven integration

```c
static void on_irq(void *ctx, uint32_t mask) {
    /* The callback is synchronous; drain rings here, do not call shutdown. */
    ethsdk_device *dev = ctx;
    uint8_t rx[2048];
    uint32_t len;
    while (ethsdk_rx_poll(dev, 0, rx, sizeof(rx), &len, NULL) > 0) {
        consume(rx, len);
    }
}

cfg.coalesce_pkts = 2;            /* fire after 2 events */
cfg.coalesce_us = 1000;           /* or after 1 ms, whichever comes first */
ethsdk_set_irq_callback(dev, on_irq, dev);

/* Called from your event loop / simulated interrupt: */
ethsdk_tick(dev, now_us);         /* advances coalescing + PHY timers */
ethsdk_irq_handler(dev);          /* reads ICR, calls callback, acks ICR */
```

The handler acknowledges exactly the ICR bits it serviced (W1C). Calling it
when no interrupt is pending is a safe no-op. Coalescing trades latency for
fewer interrupts - see `docs/perf/` once Part 5 has real measurements.

## 4. Configuration reference

| Field | Default | Valid range | Meaning |
|---|---|---|---|
| `tx_ring_entries` | 16 | power of two, 1–64 | TX descriptor count |
| `rx_ring_entries` | 16 | power of two, 1–64 | RX descriptors per queue |
| `buffer_size` | 2048 | 1–2048 | bytes per DMA buffer (frame cap) |
| `rx_queues` | 1 | 1–4 | RSS queues |
| `coalesce_us` | 0 | 0–65535 | moderation delay |
| `coalesce_pkts` | 1 | 1–65535 | moderation event threshold |
| `checksum_offload` | 0 | bits 0–2 | IPv4 header / TCP / UDP |
| `vlan_insert`, `vlan_strip` | 0 | 0/1 | TX insert / RX strip |
| `vlan_tci` | 0 | 0–65535 | tag control information |
| `loopback` | 0 | 0/1 | simulator-only TX→RX path |

`set_loopback()` may be called after init. Link state is down by default;
`ethsdk_sim_set_link(dev, 1)` simulates a cable plug event and completes
autoneg to 1000 Mbps full duplex. A real SDK would expose PHY reads only.

## 5. Error codes

`ETHSDK_OK`, `ETHSDK_ERR_INVALID`, `ETHSDK_ERR_NOT_READY`,
`ETHSDK_ERR_NO_RESOURCES`, `ETHSDK_ERR_TIMEOUT`. Use
`ethsdk_status_string()` for logging. A full TX ring returns
`ETHSDK_ERR_NO_RESOURCES`; retry after `ethsdk_tick()` / servicing TX-done.

## 6. Bindings

```sh
cmake --build build --target ethsdk_shared
python bindings/python/ethsdk_ctypes.py     # needs ETHSDK_LIB if path differs
cmake --build build --target cpp_raii_demo && ./build/cpp_raii_demo
```

`bindings/python/ethsdk_ctypes.py` mirrors the ABI structs with `ctypes` and
provides an `EthDevice` context manager. `bindings/cpp/raii_demo.cpp` is the
only C++ file in the repository and demonstrates handle ownership via RAII.

## 7. ABI stability rules

- `ethsdk_device` is opaque; its size is never part of the ABI.
- Struct fields are fixed-width and appended only; `reserved` is reserved.
- Enum values are appended, never renumbered.
- `ETHSDK_ABI_VERSION` bumps on any struct layout or calling-contract change.
- Version is reported at runtime via `ethsdk_version()`; log it in every
  customer support bundle (see `scripts/collect_logs.sh`, Part 6).
