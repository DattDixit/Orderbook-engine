# Orderbook-engine

[![CI](https://github.com/DattDixit/Orderbook-engine/actions/workflows/ci.yml/badge.svg)](https://github.com/DattDixit/Orderbook-engine/actions/workflows/ci.yml)

A limit order book and matching engine in C++20 with price-time priority, written as the core of a tick-to-trade simulator.

Two implementations share one API and one test suite:

- **v0 `ob::OrderBook`**: a simple `std::map` + `std::list` reference design.
- **v1 `ob::FastOrderBook`**: preallocated, cache-friendly, and no allocation on the hot path. Compared with v0 it is **2.7–5.6× faster on adds and cancels**, **1.6× faster on mixed flow**, and has **2.1–2.4× lower p99/p99.9 latency** (results below).

## Results

Machine: Intel i5-11300H laptop, `performance` governor, GCC 13.1, Linux 6.2, `-O3 -march=native`, pinned with `taskset -c 2`. No core isolation, and a browser and minikube were running (load average about 3), so expect some noise.
Each benchmark runs 200k operations; the table shows the median of 10 repetitions, with run-to-run variation (CV) of 2–12%. Both books process the identical order stream and produce the same trades (checksums match).

| Benchmark (200k ops) | v0 | v1 | Speed-up |
|---|---|---|---|
| Add passive orders | 2.9 M ops/s | 7.9 M ops/s | 2.7× |
| Cancel all (random order) | 2.0 M ops/s | 11.0 M ops/s | 5.6× |
| Mixed flow (adds, crosses, cancels, modifies, market/FAK) | 5.6 M ops/s | 8.7 M ops/s | 1.6× |

Per-operation latency on 1M mixed operations, in ns, timed with `rdtscp` (the numbers include the timer's own overhead). The middle of 3 runs is shown:

| Book | p50 | p90 | p99 | p99.9 | max |
|---|---|---|---|---|---|
| v0 | 151 | 536 | 1309 | 3251 | 15,956,237 |
| v1 | 129 | 263 | 633 | 1345 | 99,112 |

**Where v0's 16 ms spike comes from:** v0's five slowest operations are all adds that push the live-order count to a new high: about 10k, 21k, 42k, 85k and 173k orders, each roughly double the last. That is the signature of `std::unordered_map` rehashing its whole index. Each spike is about 2–3× the previous one, up to ~16 ms (about 50M cycles). v1's index is sized once at construction, so it never rehashes. Its max (~100 µs) has not been traced; it is most likely OS noise on a non-isolated laptop core.

**A lesson in sizing:** with capacity set to 2M orders, v1's pool plus index used about 128 MB and v1 was *slower* than v0 on the mixed flow, because every id lookup missed cache. At 262k orders (about 12 MB) it is faster than v0. Capacity is a latency parameter, not just a limit.

## Features

| | |
|---|---|
| Order types | GTC (rests), FAK/IOC (fill what you can, discard rest), FOK (all or nothing, book untouched if killed), Market |
| Operations | `add`, `cancel` (O(1) lookup by id), `modify`, `best_bid`/`best_ask`, `volume_at`, `depth(n)` |
| Priority | Best price first, then arrival time. Trades execute at the resting order's price |
| Modify rules | Reducing quantity at the same price keeps queue position. Changing the price or increasing quantity loses priority (and may trade) |
| Prices | Integer ticks (`int64_t`), so no floating-point comparisons |
| Output | `add`/`modify` return a `Result{status, trades}`. v1's `add_with`/`modify_with(..., on_trade)` report trades through a callback, with zero allocations (a test enforces this) |
| v1 limits | Price range and max resting orders are fixed at construction. Orders outside them are `Rejected` |

```cpp
ob::OrderBook book;
book.add(1, ob::Side::Buy, 10000, 10);                       // 100.00 with a 0.01 tick
auto r = book.add(2, ob::Side::Sell, 9950, 4, ob::OrderType::FAK);
// r.trades == { {buy_id=1, sell_id=2, price=10000, qty=4} }
```

## Build and test

```bash
cmake --preset debug      # Debug + AddressSanitizer + UBSan, fetches GoogleTest
cmake --build --preset debug -j
ctest --preset debug
./build/debug/demo
```

`cmake --preset release` builds with `-O3 -march=native`.

## Testing

- **Unit tests** cover priority, partial fills, every order type, cancel/modify on both sides, rejects, and depth.
- Every unit test runs against **both** books (GoogleTest typed tests).
- **Differential test:** 5 seeds × 5,000 random add/cancel/modify operations, checked after every step against a naive O(n) reference book (identical trades, statuses and depth). It runs for v0, for v1, and for v1 over a wide 5,000-tick range that exercises the bitmap search.
- v1-only tests cover out-of-range prices, a full pool, and hash-index churn (60k scattered ids inserted and erased).
- **No-allocation test:** replaces the global `operator new` and drives 200k mixed operations through v1's `add_with`/`modify_with`/`cancel`. It fails on any heap allocation. Swapping in the allocating `modify()` makes it fail with 1,446 allocations, so the test does detect them.
- CI runs both suites with GCC and Clang under ASan/UBSan, using `-Wall -Wextra -Wconversion -Werror`.
- **Lint:** `clang-format` and `clang-tidy` (bugprone, performance, clang-analyzer) run in CI as errors, pinned to version 16.
- **Benchmark regression gate:** on every PR, CI builds the PR and its base branch on the same runner, alternates 3 benchmark runs of each, and fails if any v1 benchmark's best median is more than 15% slower (`tools/compare_bench.py`). On this laptop, back-to-back runs of identical code differed by about 5%.

## Benchmarks

```bash
cmake --preset release && cmake --build --preset release -j
taskset -c 2 ./build/release/bench_orderbook --benchmark_repetitions=5 --benchmark_report_aggregates_only=true
taskset -c 2 ./build/release/latency 1000000
```

## Design: v1 (`FastOrderBook`)

| Structure | Choice | Why |
|---|---|---|
| Orders | Preallocated pool of 32-byte nodes, free list | no `new`/`delete` per order |
| Queue per price | Intrusive doubly linked list through 32-bit pool indices | O(1) append, O(1) cancel from the middle |
| Price levels | Flat array per side indexed by `price - min_price`, with head/tail/total qty | O(1) level access, O(1) `volume_at` |
| Best price | Bitmap of non-empty levels, searched with `std::countl_zero`/`countr_zero` | next level in one instruction per 64 ticks |
| Id → order | Open-addressing hash table (Fibonacci hash, linear probing, backward-shift delete), preallocated at 2× capacity | no allocation, no tombstones |

## Design: v0 (`OrderBook`)

| Structure | Choice | Cost |
|---|---|---|
| Price levels | `std::map<Price, std::list<Order>>` per side | best price O(1), new level O(log L) |
| Id index | `std::unordered_map<OrderId, {side, price, list iterator}>` | cancel O(log L) |
| Matching | walk levels from the top of the opposite side | O(fills) |

v0 weaknesses (fixed in v1): a heap allocation for each order and each level, pointer-chasing through `std::map` and `std::list`, and `volume_at`/`depth` summing each level's queue.

## Roadmap

- [x] v0: correct matching, all order types, tests, CI
- [x] v1: preallocated order pool, intrusive FIFO, flat price-level array, no allocation on the hot path
- [x] Google Benchmark plus per-op latency percentiles, v0 vs v1
- [x] Allocation-free `modify`, enforced by a test
- [x] CI benchmark regression gate, clang-format and clang-tidy
- [x] Re-run with the `performance` governor
- [ ] Optional: a fully isolated box (`isolcpus`, huge pages, nothing else running)

The NASDAQ ITCH 5.0 feed handler and the tick-to-trade pipeline live in a separate repo that uses this library.
