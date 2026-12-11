# Limit Order Book (C++20)

A single-instrument limit order book and matching engine built for
correctness first, then speed. It implements price-time priority matching
and is verified against an independent reference implementation before any
performance claim is made.

## Features

- **Matching engine:** price-time priority, partial fills, multi-level sweeps,
  trades execute at the resting order's price
- **Order types:** limit, market, GTC, IOC, FOK
- **Order management:** O(1) lookup by ID, cancel, and modify with correct
  queue-priority rules (decrease keeps priority, increase or price change
  loses it)
- **Explicit outcomes:** every `add` reports status, trades, and remaining quantity
- **Integer tick prices:** no floating-point in the book

## Correctness

- Unit tests (GoogleTest) covering matching, order types, cancel, and modify
- **Differential fuzzing:** 400,000 seeded random operations compared against
  a deliberately simple reference book, with full book state checked after
  every operation
- Internal invariant checker (no empty levels, index consistent with book,
  book never crossed)
- AddressSanitizer and UBSan build option (`-DLOB_SANITIZE=ON`)

## Performance

### Baseline: `std::map` + `std::list` implementation

Measured with `rdtsc` (fenced), pre-generated seeded workload, core pinning,
and a 200,000-operation warmup. 1,000,000 measured operations
(52% add, 40% cancel, 8% modify). Release build (`-O3`).

| Operation | p50 | p90 | p99 | p99.9 |
|---|---|---|---|---|
| add | 78 ns | 269 ns | 696 ns | 1,749 ns |
| cancel | 71 ns | 167 ns | 386 ns | 669 ns |
| modify | 128 ns | 279 ns | 565 ns | 995 ns |

- Resting orders at end of run: _TBD_
- Throughput: _TBD_ M ops/s (no per-operation timing)
- Max latency is excluded: it is dominated by OS scheduling noise on WSL2.

_Optimized-version results and a before/after comparison will be added as
the project progresses._

## Build and run

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/tests        # unit tests + fuzz
./build/bench_book   # benchmarks
```

Requires a C++20 compiler, CMake 3.16+, and Linux (or WSL2).

## Project layout

```
include/lob/   core types, order, trade, order book
src/           engine implementation
tests/         unit tests, reference book, fuzz test
bench/         rdtsc timing, workload generator, benchmark
```

## Known limitations

- Single instrument, single thread (so far)
- The benchmark replays operations in a closed loop, so it does not capture
  coordinated omission
- Cancel latency blends hits and misses: some cancels target orders that
  already traded and return early, which flatters the cancel numbers
- Benchmarked on WSL2, so tail latencies include some virtualization noise