#pragma once

#include "orderbook/fast_orderbook.hpp"
#include "orderbook/orderbook.hpp"

namespace ob::test {

// Default FastOrderBook limits for tests: prices 0..20000, up to 4096 resting orders.
template <class Book>
Book make_book(Price min_price = 0, Price max_price = 20000, std::uint32_t max_orders = 4096) {
    if constexpr (std::is_same_v<Book, FastOrderBook>) {
        return FastOrderBook(min_price, max_price, max_orders);
    } else {
        (void)min_price, (void)max_price, (void)max_orders;
        return OrderBook{};
    }
}

}  // namespace ob::test
