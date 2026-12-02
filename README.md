# Orderbook-engine

[![CI](https://github.com/DattDixit/Orderbook-engine/actions/workflows/ci.yml/badge.svg)](https://github.com/DattDixit/Orderbook-engine/actions/workflows/ci.yml)

A limit order book and matching engine in C++20 with price-time priority, written as the core of a tick-to-trade simulator.

Two implementations share one API and one test suite:

- **v0 `ob::OrderBook`**: a simple `std::map` + `std::list` reference design.
- **v1 `ob::FastOrderBook`**: preallocated, cache-friendly, and no allocation on the hot path. Compared with v0 it is **3–6× faster on adds and cancels**, **1.3× faster on mixed flow**, and has **2–2.6× lower p99/p99.9 latency** (results below).

## Results

Machine: Intel i5-11300H (laptop, `powersave` governor, no core isolation), GCC 13.1, Linux 6.2, `-O3 -march=native`, pinned with `taskset -c 2`.
Each benchmark runs 200k operations; the table shows the median of 5 repetitions. Both books process the identical order stream and produce the same trades (checksums match).

| Benchmark (200k ops) | v0 | v1 | Speed-up |
|---|---|---|---|
| Add passive orders | 3.1 M ops/s | 9.5 M ops/s | 3.0× |
| Cancel all (random order) | 2.2 M ops/s | 12.4 M ops/s | 5.7× |
| Mixed flow (adds, crosses, cancels, modifies, market/FAK) | 6.2 M ops/s | 8.0 M ops/s | 1.3× |

Per-operation latency on 1M mixed operations, in ns, timed with `rdtscp` (the numbers include the timer's own overhead):

| Book | p50 | p90 | p99 | p99.9 | max |
|---|---|---|---|---|---|
| v0 | 133 | 477 | 1153 | 2793 | 17,555,119 |
| v1 | 133 | 255 | 563 | 1059 | 73,132 |

The v0 worst case (about 17 ms) is most likely a `std::unordered_map` rehash once the index has grown large. v1 never reallocates, so its max most likely comes from OS noise (interrupts, preemption) on a non-isolated laptop core. Neither cause has been profiled yet.

**A lesson in sizing:** with capacity set to 2M orders, v1's pool plus index used about 128 MB and v1 was *slower* than v0 on the mixed flow, because every id lookup missed cache. At 262k orders (about 12 MB) it is 1.3× faster. Capacity is a latency parameter, not just a limit.

## Features

| | |
|---|---|
| Order types | GTC (rests), FAK/IOC (fill what you can, discard rest), FOK (all or nothing, book untouched if killed), Market |
| Operations | `add`, `cancel` (O(1) lookup by id), `modify`, `best_bid`/`best_ask`, `volume_at`, `depth(n)` |
| Priority | Best price first, then arrival time. Trades execute at the resting order's price |
| Modify rules | Reducing quantity at the same price keeps queue position. Changing the price or increasing quantity loses priority (and may trade) |
| Prices | Integer ticks (`int64_t`), so no floating-point comparisons |
| Output | `add`/`modify` return a `Result{status, trades}`. v1's `add_with(..., on_trade)` reports trades through a callback, with zero allocations |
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
- CI runs both suites with GCC and Clang under ASan/UBSan, using `-Wall -Wextra -Wconversion -Werror`.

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
- [ ] Tuned bench box (isolcpus, `performance` governor, huge pages) and a CI latency-regression gate
- [ ] Allocation-free `modify` and depth snapshots
- [ ] NASDAQ ITCH 5.0 replay feeding the book
