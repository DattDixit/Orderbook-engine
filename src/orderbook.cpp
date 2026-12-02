#include "orderbook/orderbook.hpp"

#include <algorithm>
#include <limits>
#include <type_traits>

namespace ob {

namespace {

// Does a resting level at `level` cross an incoming order on `taker` side with `limit`?
// Market orders use the most aggressive possible limit, so they cross every level.
bool crosses(Side taker, Price level, Price limit) {
    return taker == Side::Buy ? level <= limit : level >= limit;
}

}  // namespace

template <class Book>
void OrderBook::match(Book& book, OrderId id, Side side, Price limit, Qty& remaining,
                      std::vector<Trade>& trades) {
    while (remaining > 0 && !book.empty()) {
        auto level = book.begin();
        if (!crosses(side, level->first, limit)) break;

        Queue& queue = level->second;
        while (remaining > 0 && !queue.empty()) {
            Order& maker = queue.front();
            const Qty q = std::min(remaining, maker.qty);
            trades.push_back(side == Side::Buy ? Trade{id, maker.id, level->first, q}
                                               : Trade{maker.id, id, level->first, q});
            maker.qty -= q;
            remaining -= q;
            if (maker.qty == 0) {
                index_.erase(maker.id);
                queue.pop_front();
            }
        }
        if (queue.empty()) book.erase(level);
    }
}

template <class Book>
Qty OrderBook::fillable(const Book& book, Price limit, Qty wanted) {
    // The opposite book is passed in, so the taker side is the reverse of its resting side.
    constexpr Side taker = std::is_same_v<Book, Asks> ? Side::Buy : Side::Sell;
    std::uint64_t total = 0;
    for (const auto& [price, queue] : book) {
        if (!crosses(taker, price, limit)) break;
        for (const Order& o : queue) {
            total += o.qty;
            if (total >= wanted) return wanted;
        }
    }
    return static_cast<Qty>(total);
}

void OrderBook::rest(OrderId id, Side side, Price price, Qty qty) {
    Queue& queue = side == Side::Buy ? bids_[price] : asks_[price];
    queue.push_back(Order{id, qty});
    index_.emplace(id, Locator{side, price, std::prev(queue.end())});
}

Result OrderBook::add(OrderId id, Side side, Price price, Qty qty, OrderType type) {
    Result result{Status::Accepted, {}};
    if (qty == 0 || index_.contains(id)) {
        result.status = Status::Rejected;
        return result;
    }

    const Price limit = type != OrderType::Market ? price
                        : side == Side::Buy       ? std::numeric_limits<Price>::max()
                                                  : std::numeric_limits<Price>::min();

    if (type == OrderType::FOK) {
        const Qty available = side == Side::Buy ? fillable(asks_, limit, qty) : fillable(bids_, limit, qty);
        if (available < qty) {
            result.status = Status::Killed;
            return result;
        }
    }

    Qty remaining = qty;
    if (side == Side::Buy) {
        match(asks_, id, side, limit, remaining, result.trades);
    } else {
        match(bids_, id, side, limit, remaining, result.trades);
    }

    if (remaining > 0 && type == OrderType::GTC) rest(id, side, price, remaining);
    return result;
}

bool OrderBook::cancel(OrderId id) {
    const auto found = index_.find(id);
    if (found == index_.end()) return false;
    const Locator loc = found->second;
    index_.erase(found);

    auto erase_from = [&](auto& book) {
        const auto level = book.find(loc.price);
        level->second.erase(loc.it);
        if (level->second.empty()) book.erase(level);
    };
    if (loc.side == Side::Buy) {
        erase_from(bids_);
    } else {
        erase_from(asks_);
    }
    return true;
}

Result OrderBook::modify(OrderId id, Price new_price, Qty new_qty) {
    const auto found = index_.find(id);
    if (found == index_.end()) return {Status::Rejected, {}};
    if (new_qty == 0) {
        cancel(id);
        return {Status::Accepted, {}};
    }

    const Locator loc = found->second;
    if (new_price == loc.price && new_qty <= loc.it->qty) {
        loc.it->qty = new_qty;  // reducing size keeps time priority
        return {Status::Accepted, {}};
    }

    cancel(id);
    return add(id, loc.side, new_price, new_qty, OrderType::GTC);
}

std::optional<Price> OrderBook::best_bid() const {
    if (bids_.empty()) return std::nullopt;
    return bids_.begin()->first;
}

std::optional<Price> OrderBook::best_ask() const {
    if (asks_.empty()) return std::nullopt;
    return asks_.begin()->first;
}

namespace {

template <class Queue>
Qty level_qty(const Queue& queue) {
    std::uint64_t total = 0;
    for (const auto& o : queue) total += o.qty;
    return static_cast<Qty>(total);
}

template <class Book>
std::vector<Level> levels_of(const Book& book, std::size_t n) {
    std::vector<Level> out;
    for (auto it = book.begin(); it != book.end() && out.size() < n; ++it) {
        out.push_back(Level{it->first, level_qty(it->second)});
    }
    return out;
}

}  // namespace

Qty OrderBook::volume_at(Side side, Price price) const {
    if (side == Side::Buy) {
        const auto it = bids_.find(price);
        return it == bids_.end() ? 0 : level_qty(it->second);
    }
    const auto it = asks_.find(price);
    return it == asks_.end() ? 0 : level_qty(it->second);
}

std::vector<Level> OrderBook::depth(Side side, std::size_t levels) const {
    return side == Side::Buy ? levels_of(bids_, levels) : levels_of(asks_, levels);
}

}  // namespace ob
