#pragma once

// v1 order book: same behaviour as OrderBook (v0), but with all memory allocated up front.
//
//  - Orders live in a preallocated pool, linked into per-level FIFO queues by 32-bit indices
//    (an intrusive doubly linked list, so cancel is O(1)).
//  - Price levels are a flat array indexed by (price - min_price), one per side, each holding
//    head/tail/total quantity. A bitmap of non-empty levels finds the next best price with
//    one count-leading/trailing-zeros instruction per 64 levels.
//  - Order id -> pool slot uses a preallocated open-addressing hash table (linear probing,
//    backward-shift deletion), so there are no allocations and no tombstones.
//
// add_with()/modify_with() report trades through a callback and never allocate. add()/modify()
// return a Result like v0 (whose vector allocates only when trades occur) so both books share one
// test suite.
//
// Limits (fixed at construction): prices must be in [min_price, max_price] and at most
// max_orders orders may rest at once. Anything outside those limits is Rejected.

#include <bit>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include "orderbook/orderbook.hpp"

namespace ob {

class FastOrderBook {
public:
    FastOrderBook(Price min_price, Price max_price, std::uint32_t max_orders);

    template <class OnTrade>
    Status add_with(OrderId id, Side side, Price price, Qty qty, OrderType type, OnTrade&& on_trade);

    Result add(OrderId id, Side side, Price price, Qty qty, OrderType type = OrderType::GTC) {
        Result r{Status::Accepted, {}};
        r.status = add_with(id, side, price, qty, type, [&](const Trade& t) { r.trades.push_back(t); });
        return r;
    }

    bool cancel(OrderId id);
    // Price change or quantity increase loses time priority (and may trade); a decrease keeps it.
    template <class OnTrade>
    Status modify_with(OrderId id, Price new_price, Qty new_qty, OnTrade&& on_trade);

    Result modify(OrderId id, Price new_price, Qty new_qty) {
        Result r{Status::Accepted, {}};
        r.status = modify_with(id, new_price, new_qty, [&](const Trade& t) { r.trades.push_back(t); });
        return r;
    }

    std::optional<Price> best_bid() const;
    std::optional<Price> best_ask() const;
    Qty volume_at(Side side, Price price) const;
    std::vector<Level> depth(Side side, std::size_t levels) const;
    std::size_t order_count() const { return live_; }

private:
    static constexpr std::uint32_t kNil = std::numeric_limits<std::uint32_t>::max();

    struct Node {
        OrderId id;
        Qty qty;
        std::uint32_t prev;
        std::uint32_t next;  // also the free-list link
        std::uint32_t level;
        Side side;
    };
    struct LevelQueue {
        std::uint32_t head = kNil;
        std::uint32_t tail = kNil;
        std::uint64_t total = 0;
    };
    struct BookSide {
        std::vector<LevelQueue> levels;
        std::vector<std::uint64_t> nonempty;  // bit i set <=> levels[i] has orders
        void mark(std::uint32_t i) { nonempty[i >> 6] |= std::uint64_t{1} << (i & 63); }
        void unmark(std::uint32_t i) { nonempty[i >> 6] &= ~(std::uint64_t{1} << (i & 63)); }
        std::uint32_t highest() const;                    // kNil if empty
        std::uint32_t lowest() const;                     // kNil if empty
        std::uint32_t next_below(std::uint32_t i) const;  // highest set bit < i, or kNil
        std::uint32_t next_above(std::uint32_t i) const;  // lowest set bit > i, or kNil
    };

    // id -> pool slot
    std::uint32_t find_slot(OrderId id) const;
    void index_insert(OrderId id, std::uint32_t slot);
    void index_erase(OrderId id);
    std::size_t hash(OrderId id) const { return static_cast<std::size_t>((id * 0x9E3779B97F4A7C15ULL) >> shift_); }

    BookSide& side_of(Side s) { return s == Side::Buy ? bids_ : asks_; }
    const BookSide& side_of(Side s) const { return s == Side::Buy ? bids_ : asks_; }
    std::uint32_t best_level(Side s) const { return s == Side::Buy ? bids_.highest() : asks_.lowest(); }

    void unlink(std::uint32_t slot);
    void rest(OrderId id, Side side, std::uint32_t level, Qty qty);
    std::uint64_t fillable(Side taker, std::uint32_t limit_level, bool market, Qty wanted) const;
    bool in_range(Price price) const {
        return price >= min_price_ && price < min_price_ + static_cast<Price>(num_levels_);
    }
    Price price_of(std::uint32_t level) const { return min_price_ + static_cast<Price>(level); }

    Price min_price_;
    std::uint32_t num_levels_;
    BookSide bids_;
    BookSide asks_;

    std::vector<Node> pool_;
    std::uint32_t free_head_ = kNil;
    std::size_t live_ = 0;

    struct Entry {
        OrderId id;
        std::uint32_t slot;  // kNil = empty
    };
    std::vector<Entry> table_;
    std::size_t mask_;
    int shift_;
};

template <class OnTrade>
Status FastOrderBook::add_with(OrderId id, Side side, Price price, Qty qty, OrderType type, OnTrade&& on_trade) {
    const bool market = type == OrderType::Market;
    if (qty == 0 || find_slot(id) != kNil) return Status::Rejected;
    if (!market && !in_range(price)) return Status::Rejected;
    if (type == OrderType::GTC && free_head_ == kNil) return Status::Rejected;  // pool full

    const auto limit_level = market ? 0u : static_cast<std::uint32_t>(price - min_price_);
    const Side maker_side = side == Side::Buy ? Side::Sell : Side::Buy;
    BookSide& book = side_of(maker_side);

    if (type == OrderType::FOK && fillable(side, limit_level, market, qty) < qty) return Status::Killed;

    Qty remaining = qty;
    std::uint32_t lvl = best_level(maker_side);
    while (remaining > 0 && lvl != kNil) {
        if (!market && (side == Side::Buy ? lvl > limit_level : lvl < limit_level)) break;
        LevelQueue& q = book.levels[lvl];
        const Price px = price_of(lvl);
        while (remaining > 0 && q.head != kNil) {
            const std::uint32_t slot = q.head;
            Node& maker = pool_[slot];
            const Qty fill = remaining < maker.qty ? remaining : maker.qty;
            on_trade(side == Side::Buy ? Trade{id, maker.id, px, fill} : Trade{maker.id, id, px, fill});
            remaining -= fill;
            maker.qty -= fill;
            q.total -= fill;
            if (maker.qty == 0) {
                index_erase(maker.id);
                unlink(slot);
            }
        }
        lvl = side == Side::Buy ? book.next_above(lvl) : book.next_below(lvl);
    }

    if (remaining > 0 && type == OrderType::GTC) rest(id, side, limit_level, remaining);
    return Status::Accepted;
}

template <class OnTrade>
Status FastOrderBook::modify_with(OrderId id, Price new_price, Qty new_qty, OnTrade&& on_trade) {
    const std::uint32_t slot = find_slot(id);
    if (slot == kNil) return Status::Rejected;
    if (new_qty == 0) {
        cancel(id);
        return Status::Accepted;
    }
    Node& n = pool_[slot];
    if (new_price == price_of(n.level) && new_qty <= n.qty) {
        side_of(n.side).levels[n.level].total -= n.qty - new_qty;  // keeps time priority
        n.qty = new_qty;
        return Status::Accepted;
    }
    if (!in_range(new_price)) return Status::Rejected;  // the order is left untouched
    const Side side = n.side;
    cancel(id);
    return add_with(id, side, new_price, new_qty, OrderType::GTC, std::forward<OnTrade>(on_trade));
}

}  // namespace ob
