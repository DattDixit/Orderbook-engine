// Randomised differential test: OrderBook must behave exactly like a naive O(n) reference book.
#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <random>

#include "orderbook/orderbook.hpp"

using namespace ob;

namespace {

class ReferenceBook {
public:
    Result add(OrderId id, Side side, Price price, Qty qty, OrderType type) {
        if (qty == 0 || find(id) != orders_.end()) return {Status::Rejected, {}};
        const bool market = type == OrderType::Market;
        auto crosses = [&](const Ord& o) {
            if (o.side == side) return false;
            if (market) return true;
            return side == Side::Buy ? o.price <= price : o.price >= price;
        };
        if (type == OrderType::FOK) {
            std::uint64_t avail = 0;
            for (const auto& o : orders_)
                if (crosses(o)) avail += o.qty;
            if (avail < qty) return {Status::Killed, {}};
        }
        Result r{Status::Accepted, {}};
        Qty remaining = qty;
        while (remaining > 0) {
            auto best = orders_.end();
            for (auto it = orders_.begin(); it != orders_.end(); ++it) {
                if (!crosses(*it)) continue;
                if (best == orders_.end() || better(*it, *best)) best = it;
            }
            if (best == orders_.end()) break;
            const Qty q = std::min(remaining, best->qty);
            r.trades.push_back(side == Side::Buy ? Trade{id, best->id, best->price, q}
                                                 : Trade{best->id, id, best->price, q});
            remaining -= q;
            best->qty -= q;
            if (best->qty == 0) orders_.erase(best);
        }
        if (remaining > 0 && type == OrderType::GTC) orders_.push_back({id, side, price, remaining, seq_++});
        return r;
    }

    bool cancel(OrderId id) {
        auto it = find(id);
        if (it == orders_.end()) return false;
        orders_.erase(it);
        return true;
    }

    Result modify(OrderId id, Price price, Qty qty) {
        auto it = find(id);
        if (it == orders_.end()) return {Status::Rejected, {}};
        if (qty == 0) {
            orders_.erase(it);
            return {Status::Accepted, {}};
        }
        if (price == it->price && qty <= it->qty) {
            it->qty = qty;
            return {Status::Accepted, {}};
        }
        const Side side = it->side;
        orders_.erase(it);
        return add(id, side, price, qty, OrderType::GTC);
    }

    std::vector<Level> depth(Side side, std::size_t n) const {
        std::map<Price, Qty> agg;
        for (const auto& o : orders_)
            if (o.side == side) agg[o.price] += o.qty;
        std::vector<Level> out;
        if (side == Side::Buy) {
            for (auto it = agg.rbegin(); it != agg.rend() && out.size() < n; ++it) out.push_back({it->first, it->second});
        } else {
            for (auto it = agg.begin(); it != agg.end() && out.size() < n; ++it) out.push_back({it->first, it->second});
        }
        return out;
    }

    std::vector<OrderId> live_ids() const {
        std::vector<OrderId> ids;
        for (const auto& o : orders_) ids.push_back(o.id);
        return ids;
    }

    std::size_t size() const { return orders_.size(); }

private:
    struct Ord {
        OrderId id;
        Side side;
        Price price;
        Qty qty;
        std::uint64_t seq;
    };
    // For resting orders on the same side: better price first, then earlier arrival.
    static bool better(const Ord& a, const Ord& b) {
        if (a.price != b.price) return a.side == Side::Buy ? a.price > b.price : a.price < b.price;
        return a.seq < b.seq;
    }
    std::vector<Ord>::iterator find(OrderId id) {
        return std::find_if(orders_.begin(), orders_.end(), [&](const Ord& o) { return o.id == id; });
    }

    std::vector<Ord> orders_;
    std::uint64_t seq_ = 0;
};

void expect_same(const Result& a, const Result& b, int step) {
    ASSERT_EQ(a.status, b.status) << "step " << step;
    ASSERT_EQ(a.trades, b.trades) << "step " << step;
}

}  // namespace

class Differential : public ::testing::TestWithParam<unsigned> {};

TEST_P(Differential, MatchesReferenceBook) {
    std::mt19937 rng(GetParam());
    auto pick = [&](int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(rng); };

    OrderBook book;
    ReferenceBook ref;
    OrderId next_id = 1;

    for (int step = 0; step < 5000; ++step) {
        const int op = pick(0, 9);
        const auto live = ref.live_ids();

        if (op < 6 || live.empty()) {
            const OrderId id = (pick(0, 49) == 0 && !live.empty()) ? live[0] : next_id++;  // sometimes a duplicate
            const Side side = pick(0, 1) ? Side::Buy : Side::Sell;
            const Price price = pick(95, 105);
            const Qty qty = static_cast<Qty>(pick(0, 20));
            const auto type = static_cast<OrderType>(pick(0, 9) < 6 ? 0 : pick(1, 3));
            expect_same(book.add(id, side, price, qty, type), ref.add(id, side, price, qty, type), step);
        } else if (op < 8) {
            const OrderId id = pick(0, 9) == 0 ? next_id + 1000 : live[static_cast<std::size_t>(pick(0, static_cast<int>(live.size()) - 1))];
            ASSERT_EQ(book.cancel(id), ref.cancel(id)) << "step " << step;
        } else {
            const OrderId id = live[static_cast<std::size_t>(pick(0, static_cast<int>(live.size()) - 1))];
            const Price price = pick(95, 105);
            const Qty qty = static_cast<Qty>(pick(0, 20));
            expect_same(book.modify(id, price, qty), ref.modify(id, price, qty), step);
        }

        ASSERT_EQ(book.order_count(), ref.size()) << "step " << step;
        ASSERT_EQ(book.depth(Side::Buy, 3), ref.depth(Side::Buy, 3)) << "step " << step;
        ASSERT_EQ(book.depth(Side::Sell, 3), ref.depth(Side::Sell, 3)) << "step " << step;
    }
}

INSTANTIATE_TEST_SUITE_P(Seeds, Differential, ::testing::Values(1u, 2u, 3u, 42u, 1337u));
