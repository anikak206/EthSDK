# Measured performance results

- Generated: 2026-11-29T09:33:27+00:00
- Backend: `build\perf_bench.exe`
- Python: 3.14.3 / Windows-11-10.0.26200-SP0
- Compiler: `gcc.EXE (MinGW-W64 x86_64-msvcrt-posix-seh, built by Brecht Sanders, r3) 16.1.0`
- Frames: 4096, batch: 8, warm-up batches: 2, frame size: 64 bytes
- Repeats per case: 5; values below are medians

Each batch submits N loopback frames and drains N RX frames. Wall-clock time
comes from a monotonic timer; interrupt coalescing advances simulated device
time with `ethsdk_tick`, and each latched ICR is serviced when it fires.
No sleep, no hardware, no estimates.

| Case | Mode | Ring | Coalesce | Queues | pps | Mbps | p50 ns | p99 ns | IRQs |
| ---- | ---- | ---- | -------- | ------ | --- | ---- | ------ | ------ | ---- |
| poll_ring64 | poll | 64 | 1pkts/0us | 1 | 4906564.447 | 2512.161 | 1400 | 3600 | 0 |
| irq_immediate | irq | 64 | 1pkts/0us | 1 | 4311578.947 | 2207.528 | 1500 | 3500 | 4096 |
| poll_ring16 | poll | 16 | 1pkts/0us | 1 | 5544125.609 | 2838.592 | 1200 | 4200 | 0 |
| poll_ring32 | poll | 32 | 1pkts/0us | 1 | 6267788.829 | 3209.108 | 1200 | 3000 | 0 |
| irq_pkts1 | irq | 64 | 1pkts/100us | 1 | 3063575.168 | 1568.550 | 2100 | 5800 | 4096 |
| irq_pkts4 | irq | 64 | 4pkts/100us | 1 | 5433802.070 | 2782.107 | 1300 | 3100 | 2048 |
| irq_pkts16 | irq | 64 | 16pkts/100us | 1 | 3550008.667 | 1817.604 | 2100 | 4500 | 512 |
| irq_timer100 | irq | 64 | 64pkts/100us | 1 | 3194260.313 | 1635.461 | 2400 | 5000 | 512 |
| rss_q2 | irq | 64 | 4pkts/100us | 2 | 3104441.413 | 1589.474 | 2400 | 4900 | 2048 |
| rss_q4 | irq | 64 | 4pkts/100us | 4 | 2420231.624 | 1239.159 | 3000 | 6000 | 2048 |

Per-run commands, JSON and stderr are in `raw_runs.json`. Plots are rendered
from `results.csv` by `tools/perf_plot.py`.
