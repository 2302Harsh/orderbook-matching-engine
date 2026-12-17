# Limit Order Book (C++20)

![CI](https://github.com/2302Harsh/orderbook-matching-engine/actions/workflows/ci.yml/badge.svg)

A single-instrument limit order book and matching engine, built correctness-first and then
optimised. Every optimisation is checked against an independent reference implementation, and
every number below comes from raw output saved in `bench/` and `bench/results/`.

- Price-time priority matching, limit and market orders, GTC / IOC / FOK
- O(1) cancel and modify by id, with exchange-style queue priority
- Pre-allocated node pool, intrusive lists, direct-indexed price ladder, hierarchical bitmap
  (designed to be allocation-free on the hot path)
- NASDAQ ITCH 5.0 decoder, replayed on a real trading day
- Lock-free SPSC queue and a pinned three-thread pipeline with open-loop latency measurement

## Results

**Environment:** Intel Core i5-12450H (12 logical CPUs), WSL2 (kernel 6.18.58.1), g++ 15.2.0,
`-O3` (Release), threads pinned, December 2026. Timer: `rdtsc` with fences; ~15 ns of timer
overhead is subtracted. `max` latency is not reported (dominated by host scheduling noise).

### Optimisation stages (synthetic workload)

Seeded workload, identical for every version: 200,000 warmup ops, then 1,000,000 measured ops
(52% add / 40% cancel / 8% modify). About **201,770 orders are resting** at the end of the run;
prices cluster around the mid and cancels target recent orders, so the hot working set is small.

| Version | Op | p50 (ns) | p99 (ns) | p99.9 (ns) |
|---|---|---|---|---|
| v1 `std::map` + `std::list` + `unordered_map` ¹ | add | 89 | 779 | 2,486 |
| | cancel | 82 | 506 | 888 |
| | modify | 149 | 728 | 1,408 |
| v2 pool + intrusive lists + price ladder | | not benchmarked on its own ⟲ | | |
| v3 + caller-owned trade buffer ² | add | 18 | 111 | 994 |
| | cancel | 16 | 104 | 245 |
| | modify | 36 | 155 | 370 |
| v4 + hierarchical bitmap ² | add | 20 | 73 | 1,109 |
| | cancel | 17 | 82 | 214 |
| | modify | 37 | 132 | 307 |

| Version | Throughput (M ops/s, no per-op timing) |
|---|---|
| v1 | 9.3 (median of 9 rounds; range 5.4 to 10.2) |
| v3 ² | 50.8 (median of 3 rounds) |
| v4 ² | 49.7 (median of 3 rounds) |

¹ Median of 3 runs, measured on one day. ² Single run (v3: Dec 14, v4: Dec 15), so the
comparison with v1 mixes days. ⟲ Replace these rows with the median of 3 same-session runs.

**Reading the table**
- v1 to v4 is roughly **4 to 5x faster at p50** and about **5x higher throughput**.
- Run-to-run variation on this machine is **11 to 17% at p50**, but **up to ~80% at p99.9**, so
  tail improvements are indicative, not claimed precisely.
- **The bitmap (v3 to v4) made no measurable difference** on this dense workload: differences are
  within noise. It targets sparse books, where the old linear scan for the next best price is slow.
- The v1 to v3 gain mixes two changes (pool/ladder and trade buffer) because v2 was not measured
  separately.

### Real data: NASDAQ ITCH 5.0 (AAPL)

Source: `01302019.NASDAQ_ITCH50.gz` (30 Jan 2019, from the file name), streamed through `gzip -dc`.

- **Parsing:** 368,366,634 messages (all symbols) in 47.8 s, 0 malformed, not truncated.
- **Message mix (all symbols):** adds 164.7M (A+F), deletes 158.3M, replaces 27.2M,
  executions 8.26M (E+C), partial cancels 4.67M. That is about **20 adds per execution**, and
  96% of adds are eventually deleted.
- **AAPL:** 1,656,597 order events, turned into 1,779,502 engine operations (875,909 adds,
  875,909 cancels, 27,684 in-place quantity reductions). Peak 42,749 resting orders. The busiest
  millisecond contained 1,427 events (1.43 M events/s).
- **Validation (a clean run is all zeros): all zero.** 0 trades produced by feed adds, 0 rejected
  adds, 0 failed cancels, 0 failed modifies, 0 unknown or duplicate references; engine invariants
  hold, and the book is empty at the end, as it is in the feed.
- **Dropped:** 19 orders priced outside the 65,536-tick window ($0 to $655.35) and 10 sub-penny
  orders (29 later messages about them ignored).
- **Latency** (closed loop, after 177,950 warmup ops, 1,601,552 measured ops):

| Op | p50 (ns) | p99 (ns) | p99.9 (ns) |
|---|---|---|---|
| add | 16 | 46 | 209 |
| cancel | 11 | 75 | 338 |
| modify | 16 | 64 | 226 |

- **Throughput:** 61.4 to 64.0 M ops/s, about **45x** AAPL's busiest-millisecond feed rate. This is
  the engine only; it excludes parsing, network, and publishing.

### SPSC queue and pipeline

- **Queue:** 217.6 M messages/s (4.6 ns each), 0 out-of-order. Core-to-core one-way latency
  (round trip / 2): p50 101 ns, p99 139 ns, p99.9 276 ns.
- **Pipeline:** gateway (core 1) to engine (core 2) to publisher (core 3). The gateway stamps each
  message with its *intended* send time (open loop), so queueing delay is counted. Output matched
  the single-thread run in every case, and clock skew across cores was 0.

| Offered rate | add p50 | add p99 | add p99.9 |
|---|---|---|---|
| 200,000 ops/s | 466 ns | 0.91 ms | 37.9 ms |
| 1,000,000 ops/s | 378 ns | 0.17 ms | 8.1 ms |
| 3,000,000 ops/s | 441 ns | 3.15 ms | 6.9 ms |

- Typical end-to-end latency is about **0.4 to 0.5 µs**: two queue hops of roughly 0.15 to 0.2 µs
  each plus a 26 to 46 ns engine service time.
- **The ms-scale tails are not engine latency:** the engine's own service time has p99.9 of
  1.0 to 2.6 µs. The same ~46 ms maximum appears at both queue hops, which is consistent with
  host scheduling stalls under WSL2. [Add the `jitter` result here once measured.]
- Saturated (closed loop), the pipeline sustains **7.0 M ops/s versus 39.1 M ops/s** for the same
  operations on one thread. Concurrency here decouples parsing, matching, and publishing; it does
  not make the engine faster. The closed-loop latency (≈9.5 ms) is queueing delay, not a latency figure.

### Branch behaviour (simulated)

Cachegrind's branch model reports 9.3% mispredicts (3.64 M of 39.15 M branches) for the final
engine on the synthetic workload. This is a simulation of a generic predictor, not a measurement of
the CPU: WSL2 does not expose hardware counters.

## Correctness

- Unit tests (GoogleTest): matching, price/time priority, partial fills, sweeps, order types,
  cancel, modify, engine limits, bitmap, SPSC queue, ITCH decoding.
- **Differential fuzzing:** 20 seeds x 20,000 random operations against a deliberately simple
  reference book, comparing every result and the full book state after every operation.
- **Invariants** checked after every fuzz step: no empty levels, index and bitmap consistent with
  the book, free list consistent with the pool, book never crossed.
- **ITCH replay** is checked order by order, including queue priority, against an independent
  model of the exchange.
- AddressSanitizer + UBSan on all tests and ThreadSanitizer on the queue tests, via
  `./scripts/check_all.sh`.

## Design in one paragraph

Prices are integer ticks, so a price is an array index into a ladder of levels. Each level is an
intrusive doubly linked list of 32-byte order nodes in a pre-allocated pool, linked by 32-bit
indices. Order ids index a flat table, so cancel is two array reads plus pointer surgery. A
three-level 64-ary bitmap finds the best price with three `tzcnt`/`lzcnt` instructions. The engine
is single-threaded by design; concurrency lives in the queues around it. See
[docs/DESIGN.md](docs/DESIGN.md).

## Build and run

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/tests                       # unit tests + fuzzing
./build/bench_book                  # latency percentiles + throughput
./build/bench_pipeline 1000000      # pipeline at 1M ops/s offered
./scripts/check_all.sh              # Release + ASan/UBSan + TSan
```

Real-data replay (NASDAQ's public ITCH sample files; not stored in this repo):
`gzip -dc 01302019.NASDAQ_ITCH50.gz | ./build/replay - AAPL`

Requires Linux or WSL2, a C++20 compiler, CMake 3.16+, and x86-64 (benchmarks use `rdtsc`).

## Known limitations

- One instrument, one engine thread. No auctions, halts, stop/iceberg/pegged orders, or self-trade prevention.
- Fixed-size price window (65,536 ticks by default), order pool, and id table. Out-of-range
  orders are rejected; production systems use price bands or re-centring.
- Synthetic benchmark: cancel latency blends hits and misses (some cancels target filled orders).
  The depth (~200k resting) and price clustering favour the cache; results depend on the workload.
- Measured on WSL2: tails include host scheduling stalls, and hardware counters are unavailable.
- `bench_book` and `replay` are closed loop (no coordinated-omission correction); `bench_pipeline`
  is open loop.
- The ITCH replay covers one symbol on one day; the engine throughput figure excludes parsing,
  network, and publishing.
- The convenience `add(order)` overload allocates a vector for trades; the hot path
  `add(order, trades)` does not.

## Layout

```
include/lob/   engine, types, bitmap, SPSC queue, ITCH decoder
src/           engine implementation
tests/         unit tests, reference book, fuzzing, ITCH + queue tests
bench/         rdtsc harness, workloads, benchmarks, ITCH replay, pipeline, saved results
tools/         synthetic ITCH generator
scripts/       check_all.sh, collect_results.sh, make_report.py, plot_results.py
docs/          design document
```
