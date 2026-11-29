# Performance results (Part 5)

All numbers below were produced by `tools/perf_harness.py` from the compiled
`perf_bench` backend. They are medians of five independent runs, not estimates.
The run artifacts are committed in `docs/perf/`:

- `raw_runs.json` - every command, JSON line and stderr from all runs
- `results.csv` - aggregated medians consumed by the plots
- `results.md` - generated version of the table below
- `mode_pps.png`, `ring_size.png`, `coalescing.png`, `rss_queues.png`

## Environment

| Item | Measured value |
| ---- | -------------- |
| Generated | 2026-11-29T09:33:27+00:00 |
| Python | 3.14.3 |
| Platform | Windows-11-10.0.26200-SP0 |
| Compiler | MinGW-W64 GCC 16.1.0 (`-Wall -Wextra -Werror`) |
| Frame size | 64 bytes |
| Frames / batch / warm-up | 4096 / 8 / 2 batches |
| Repeats | 5 per case |

## Method

One timed batch means **submit 8 loopback frames, then drain 8 RX frames**.
The clock is monotonic (`QueryPerformanceCounter` on this Windows host,
`clock_gettime(CLOCK_MONOTONIC)` elsewhere). Percentiles are nearest-rank
within a run (`p50`/`p99` of 512 batch timings); the table reports the median
of those per-run values. Counters are baseline-subtracted after warm-up, so
`tx_packets = rx_packets = 4096` for every measured run.

IRQ mode services the pending ICR as soon as the simulator's coalescer fires.
The `coalesce_pkts` field counts simulated IRQ events, not wire packets: a
loopback frame raises both `TX_DONE` and `RX_READY`, so a threshold of 4 fires
after two frames. The `coalesce_us` budget is advanced with `ethsdk_tick`
(simulated time); the process does **not** sleep. These numbers therefore
characterise the SDK/simulator code path on the host CPU, **not** wire-rate
throughput or real interrupt latency on a NIC.

## Measured results

| Case | Mode | Ring | Coalesce | Queues | pps | Mbps | p50 ns | p99 ns | IRQs |
| ---- | ---- | ---- | -------- | ------ | --- | ---- | ------ | ------ | ---- |
| poll_ring64 | poll | 64 | 1pkts/0us | 1 | 4,906,564.447 | 2,512.161 | 1,400 | 3,600 | 0 |
| irq_immediate | irq | 64 | 1pkts/0us | 1 | 4,311,578.947 | 2,207.528 | 1,500 | 3,500 | 4,096 |
| poll_ring16 | poll | 16 | 1pkts/0us | 1 | 5,544,125.609 | 2,838.592 | 1,200 | 4,200 | 0 |
| poll_ring32 | poll | 32 | 1pkts/0us | 1 | 6,267,788.829 | 3,209.108 | 1,200 | 3,000 | 0 |
| irq_pkts1 | irq | 64 | 1pkts/100us | 1 | 3,063,575.168 | 1,568.550 | 2,100 | 5,800 | 4,096 |
| irq_pkts4 | irq | 64 | 4pkts/100us | 1 | 5,433,802.070 | 2,782.107 | 1,300 | 3,100 | 2,048 |
| irq_pkts16 | irq | 64 | 16pkts/100us | 1 | 3,550,008.667 | 1,817.604 | 2,100 | 4,500 | 512 |
| irq_timer100 | irq | 64 | 64pkts/100us | 1 | 3,194,260.313 | 1,635.461 | 2,400 | 5,000 | 512 |
| rss_q2 | irq | 64 | 4pkts/100us | 2 | 3,104,441.413 | 1,589.474 | 2,400 | 4,900 | 2,048 |
| rss_q4 | irq | 64 | 4pkts/100us | 4 | 2,420,231.624 | 1,239.159 | 3,000 | 6,000 | 2,048 |

### What the measured sweep shows

- **Poll vs IRQ (ring 64, immediate events):** polling reached 4.91 Mpps and
  IRQ 4.31 Mpps; p99 was 3.6 us vs 3.5 us. This host has no real interrupt
  cost, so the difference is callback/handler work, not wakeup latency.
- **Coalescing:** the threshold visibly changes callback count: 1 event ->
  4,096 IRQs, 4 events -> 2,048, and 16/64 events -> 512 for the same 4,096
  frames. Throughput is not monotonic across those settings because the
  workload is tiny and host scheduling noise dominates some runs; the raw
  runs are committed so this is auditable rather than smoothed away.
- **Ring size:** 32 entries was fastest in this run (6.27 Mpps), 16 entries
  5.54 Mpps and 64 entries 4.91 Mpps. That ordering is a measurement of this
  host/build, not a hardware rule.
- **RSS:** with 4pkts/100us coalescing, 1 queue (`irq_pkts4`) reached
  5.43 Mpps, 2 queues 3.10 Mpps and 4 queues 2.42 Mpps. Extra queues add
  hash/dispatch work without parallelism here because the benchmark is
  single-threaded.

## Plots

![Polling vs interrupt](perf/mode_pps.png)

![Ring size sweep](perf/ring_size.png)

![Coalescing sweep](perf/coalescing.png)

![RSS queue sweep](perf/rss_queues.png)

## Reproduce

```sh
make perf PERF_ARGS="--repeats 5 --frames 4096"
# or, from a Bash shell:
scripts/perf_run.sh --repeats 5 --frames 4096
# regenerate only the PNGs:
python tools/perf_plot.py
```

Pass `--no-plot` to skip matplotlib, or set `PYTHON` to select the interpreter.
Every regenerated artifact contains only values read from `perf_bench`.
