#pragma once

#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

namespace ob {

// Prices are integer ticks: no floating-point comparisons in the book.
using Price = std::int64_t;
using Qty = std::uint32_t;
using OrderId = std::uint64_t;

enum class Side : std::uint8_t { Buy, Sell };

enum class OrderType : std::uint8_t {
    GTC,     // rests until filled or cancelled
    FAK,     // fill-and-kill (IOC): match what is possible, discard the rest
    FOK,     // fill-or-kill: fill completely right now, or do nothing
    Market,  // match at any price, discard the rest
};

struct Trade {
    OrderId buy_id;
    OrderId sell_id;
    Price price;  // always the resting order's price
    Qty qty;
    friend bool operator==(const Trade&, const Trade&) = default;
};

struct Level {
    Price price;
    Qty qty;
    friend bool operator==(const Level&, const Level&) = default;
};

enum class Status : std::uint8_t {
    Accepted,      // order processed (it may have traded, rested, or both)
    Rejected,      // zero quantity, duplicate or unknown id
    Killed,        // FOK that could not be filled completely
};

struct Result {
    Status status;
    std::vector<Trade> trades;
};

class OrderBook {
public:
    // `price` is ignored for Market orders. `id` must be unique among live orders.
    Result add(OrderId id, Side side, Price price, Qty qty, OrderType type = OrderType::GTC);

    bool cancel(OrderId id);

    // Price change or quantity increase: the order loses time priority (and may trade).
    // Quantity decrease at the same price keeps priority. new_qty == 0 cancels.
    Result modify(OrderId id, Price new_price, Qty new_qty);

    std::optional<Price> best_bid() const;
    std::optional<Price> best_ask() const;
    Qty volume_at(Side side, Price price) const;
    std::vector<Level> depth(Side side, std::size_t levels) const;
    std::size_t order_count() const { return index_.size(); }

private:
    struct Order {
        OrderId id;
        Qty qty;
    };
    using Queue = std::list<Order>;
    using Bids = std::map<Price, Queue, std::greater<>>;
    using Asks = std::map<Price, Queue, std::less<>>;

    struct Locator {
        Side side;
        Price price;
        Queue::iterator it;
    };

    template <class Book>
    void match(Book& book, OrderId id, Side side, Price limit, Qty& remaining,
               std::vector<Trade>& trades);
    template <class Book>
    static Qty fillable(const Book& book, Price limit, Qty wanted);
    void rest(OrderId id, Side side, Price price, Qty qty);

    Bids bids_;
    Asks asks_;
    std::unordered_map<OrderId, Locator> index_;
};

}  // namespace ob
