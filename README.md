# Orderbook-engine

[![CI](https://github.com/DattDixit/Orderbook-engine/actions/workflows/ci.yml/badge.svg)](https://github.com/DattDixit/Orderbook-engine/actions/workflows/ci.yml)

A limit order book and matching engine in C++20 with price-time priority, written as the core of a tick-to-trade simulator.

**Status: v0 (correctness first).** v0 is a deliberately simple `std::map` + `std::list` design with a full test suite.
v1 will replace it with a cache-friendly, allocation-free design, benchmarked against v0 using the same tests.

## Features

| | |
|---|---|
| Order types | GTC (rests), FAK/IOC (fill what you can, discard rest), FOK (all or nothing, book untouched if killed), Market |
| Operations | `add`, `cancel` (O(1) lookup by id), `modify`, `best_bid`/`best_ask`, `volume_at`, `depth(n)` |
| Priority | Best price first, then arrival time. Trades execute at the resting order's price |
| Modify rules | Reducing quantity at the same price keeps queue position. Changing the price or increasing quantity loses priority (and may trade) |
| Prices | Integer ticks (`int64_t`), so no floating-point comparisons |
| Output | `add`/`modify` return a `Result{status, trades}`. Nothing is printed in the matching path |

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
- **Differential test:** 5 seeds × 5,000 random add/cancel/modify operations, each checked against a naive O(n) reference book (identical trades, statuses and depth after every step).
- CI runs both suites with GCC and Clang under ASan/UBSan, using `-Wall -Wextra -Wconversion -Werror`.

## Design (v0)

| Structure | Choice | Cost |
|---|---|---|
| Price levels | `std::map<Price, std::list<Order>>` per side | best price O(1), new level O(log L) |
| Id index | `std::unordered_map<OrderId, {side, price, list iterator}>` | cancel O(log L) |
| Matching | walk levels from the top of the opposite side | O(fills) |

Known v0 weaknesses (addressed in v1): a heap allocation for each order and each level, pointer-chasing through `std::map` and `std::list`, and `volume_at`/`depth` summing each level's queue.

## Roadmap

- [x] v0: correct matching, all order types, tests, CI
- [ ] v1: preallocated order pool, intrusive FIFO, flat price-level array, no allocation on the hot path
- [ ] Google Benchmark: add / cancel / mixed workload, v0 vs v1, p50/p99 with machine specs
- [ ] NASDAQ ITCH 5.0 replay feeding the book
