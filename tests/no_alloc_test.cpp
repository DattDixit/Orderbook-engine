// Proves the v1 hot path never touches the heap: counts every operator new while a
// realistic order stream runs through add_with / modify_with / cancel.
#include <gtest/gtest.h>

#include <atomic>
#include <cstdlib>
#include <new>
#include <random>

#include "orderbook/fast_orderbook.hpp"

namespace {
std::atomic<bool> counting{false};
std::atomic<std::size_t> allocations{0};
}  // namespace

// Every replaceable form goes through malloc/free, so news and deletes always pair up
// (this also keeps AddressSanitizer's mismatch checks happy).
namespace {
void* counted_alloc(std::size_t n) noexcept {
    if (counting.load(std::memory_order_relaxed)) allocations.fetch_add(1, std::memory_order_relaxed);
    return std::malloc(n ? n : 1);
}
void* counted_alloc_or_throw(std::size_t n) {
    if (void* p = counted_alloc(n)) return p;
    throw std::bad_alloc();
}
}  // namespace

void* operator new(std::size_t n) {
    return counted_alloc_or_throw(n);
}
void* operator new[](std::size_t n) {
    return counted_alloc_or_throw(n);
}
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    return counted_alloc(n);
}
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept {
    return counted_alloc(n);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete(void* p, const std::nothrow_t&) noexcept {
    std::free(p);
}
void operator delete[](void* p, const std::nothrow_t&) noexcept {
    std::free(p);
}

using namespace ob;

TEST(FastOrderBookNoAlloc, HotPathDoesNotAllocate) {
    FastOrderBook book(0, 2000, 1u << 14);
    std::mt19937_64 rng(11);
    std::uint64_t trades = 0;
    auto on_trade = [&](const Trade&) { ++trades; };

    counting = true;
    for (OrderId id = 1; id <= 200'000; ++id) {
        const Side side = (rng() & 1) ? Side::Buy : Side::Sell;
        const auto price = static_cast<Price>(900 + rng() % 200);
        const auto qty = static_cast<Qty>(1 + rng() % 50);
        switch (rng() % 10) {
            case 0: book.cancel(id - 1 - rng() % 50); break;
            case 1: book.modify_with(id - 1 - rng() % 50, price, qty, on_trade); break;
            case 2: book.add_with(id, side, price, qty, OrderType::FAK, on_trade); break;
            case 3: book.add_with(id, side, price, qty, OrderType::FOK, on_trade); break;
            case 4: book.add_with(id, side, 0, qty, OrderType::Market, on_trade); break;
            default: book.add_with(id, side, price, qty, OrderType::GTC, on_trade); break;
        }
        (void)book.best_bid();
        (void)book.best_ask();
        (void)book.volume_at(side, price);
    }
    counting = false;

    EXPECT_EQ(allocations.load(), 0u);
    EXPECT_GT(trades, 10'000u);  // the stream really did trade
}
