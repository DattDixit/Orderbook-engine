#pragma once

// Deterministic synthetic order flow shared by the benchmarks and the latency tool.

#include <cstdint>
#include <random>
#include <vector>

#include "orderbook/fast_orderbook.hpp"
#include "orderbook/orderbook.hpp"

namespace ob::bench {

constexpr Price kMid = 10000;
constexpr Price kMinPrice = kMid - 2000;
constexpr Price kMaxPrice = kMid + 2000;
constexpr std::uint32_t kMaxOrders = 1u << 18;  // 262k resting orders: pool + index ~= 12 MB

enum class OpKind : std::uint8_t { Add, Cancel, Modify };

struct Op {
    OpKind kind;
    Side side;
    OrderType type;
    OrderId id;
    Price price;
    Qty qty;
};

// Resting orders never cross: bids at mid-1-k, asks at mid+1+k, k ~ geometric (dense near the top).
inline std::vector<Op> passive_adds(std::size_t n, unsigned seed = 1) {
    std::mt19937_64 rng(seed);
    std::geometric_distribution<int> dist(0.1);
    std::vector<Op> ops;
    ops.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const Side side = (rng() & 1) ? Side::Buy : Side::Sell;
        const Price off = 1 + std::min(dist(rng), 1500);
        ops.push_back({OpKind::Add, side, OrderType::GTC, i + 1, side == Side::Buy ? kMid - off : kMid + off,
                       static_cast<Qty>(1 + rng() % 100)});
    }
    return ops;
}

// Mixed flow: ~55% passive adds, ~10% aggressive limit adds that cross the spread,
// ~25% cancels, ~7% modifies, ~3% market/FAK. Cancels/modifies target ids that were
// added earlier (some may already be filled, which both books handle identically).
inline std::vector<Op> mixed(std::size_t n, unsigned seed = 2) {
    std::mt19937_64 rng(seed);
    std::geometric_distribution<int> dist(0.15);
    std::vector<OrderId> live;
    std::vector<Op> ops;
    ops.reserve(n);
    OrderId next = 1;
    for (std::size_t i = 0; i < n; ++i) {
        const unsigned r = static_cast<unsigned>(rng() % 100);
        const Side side = (rng() & 1) ? Side::Buy : Side::Sell;
        const Price off = 1 + std::min(dist(rng), 1500);
        const Qty qty = static_cast<Qty>(1 + rng() % 100);
        if (r < 65 || live.empty()) {
            const bool aggressive = r >= 55 && r < 65;
            const Price px = aggressive ? (side == Side::Buy ? kMid + off : kMid - off)
                                        : (side == Side::Buy ? kMid - off : kMid + off);
            ops.push_back({OpKind::Add, side, OrderType::GTC, next, px, qty});
            live.push_back(next++);
        } else if (r < 90) {
            const std::size_t k = rng() % live.size();
            ops.push_back({OpKind::Cancel, side, OrderType::GTC, live[k], 0, 0});
            live[k] = live.back();
            live.pop_back();
        } else if (r < 97) {
            const std::size_t k = rng() % live.size();
            ops.push_back(
                {OpKind::Modify, side, OrderType::GTC, live[k], side == Side::Buy ? kMid - off : kMid + off, qty});
        } else {
            ops.push_back({OpKind::Add, side, (r & 1) ? OrderType::Market : OrderType::FAK, next++,
                           side == Side::Buy ? kMid + off : kMid - off, qty});
        }
    }
    return ops;
}

inline OrderBook make_v0() {
    return OrderBook{};
}
inline FastOrderBook make_v1() {
    return FastOrderBook(kMinPrice, kMaxPrice, kMaxOrders);
}

// Applies one op; returns a value derived from the result so the compiler cannot drop the work.
inline std::uint64_t apply(OrderBook& b, const Op& op) {
    switch (op.kind) {
        case OpKind::Add: return b.add(op.id, op.side, op.price, op.qty, op.type).trades.size();
        case OpKind::Cancel: return b.cancel(op.id);
        case OpKind::Modify: return b.modify(op.id, op.price, op.qty).trades.size();
    }
    return 0;
}

inline std::uint64_t apply(FastOrderBook& b, const Op& op) {
    std::uint64_t traded = 0;
    switch (op.kind) {
        case OpKind::Add:
            b.add_with(op.id, op.side, op.price, op.qty, op.type, [&](const Trade&) { ++traded; });
            return traded;
        case OpKind::Cancel: return b.cancel(op.id);
        case OpKind::Modify: b.modify_with(op.id, op.price, op.qty, [&](const Trade&) { ++traded; }); return traded;
    }
    return 0;
}

}  // namespace ob::bench
