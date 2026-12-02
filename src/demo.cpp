#include <iostream>

#include "orderbook/orderbook.hpp"

int main() {
    ob::OrderBook book;
    book.add(1, ob::Side::Buy, 10000, 10);  // prices in ticks, e.g. 100.00 with 0.01 tick
    book.add(2, ob::Side::Sell, 10050, 5);
    const auto r = book.add(3, ob::Side::Sell, 9950, 15);  // crosses the bid of 10 @ 10000

    for (const auto& t : r.trades) {
        std::cout << "Trade " << t.qty << " @ " << t.price << " (buy " << t.buy_id << ", sell " << t.sell_id << ")\n";
    }
    const auto bid = book.best_bid();
    const auto ask = book.best_ask();
    std::cout << "best bid: " << (bid ? std::to_string(*bid) : "-")
              << "  best ask: " << (ask ? std::to_string(*ask) : "-") << '\n';
}
