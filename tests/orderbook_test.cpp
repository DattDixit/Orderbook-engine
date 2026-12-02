#include <gtest/gtest.h>

#include "orderbook/orderbook.hpp"

using namespace ob;

TEST(OrderBook, EmptyBook) {
    OrderBook b;
    EXPECT_FALSE(b.best_bid());
    EXPECT_FALSE(b.best_ask());
    EXPECT_EQ(b.order_count(), 0u);
}

TEST(OrderBook, NonCrossingOrdersRest) {
    OrderBook b;
    EXPECT_TRUE(b.add(1, Side::Buy, 100, 10).trades.empty());
    EXPECT_TRUE(b.add(2, Side::Sell, 101, 5).trades.empty());
    EXPECT_EQ(b.best_bid(), 100);
    EXPECT_EQ(b.best_ask(), 101);
    EXPECT_EQ(b.order_count(), 2u);
}

TEST(OrderBook, TradesAtRestingPrice) {
    OrderBook b;
    b.add(1, Side::Sell, 100, 10);
    const auto r = b.add(2, Side::Buy, 105, 4);
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0], (Trade{2, 1, 100, 4}));
    EXPECT_EQ(b.volume_at(Side::Sell, 100), 6u);
    EXPECT_FALSE(b.best_bid());
}

TEST(OrderBook, PriceThenTimePriority) {
    OrderBook b;
    b.add(1, Side::Sell, 101, 5);
    b.add(2, Side::Sell, 100, 5);
    b.add(3, Side::Sell, 100, 5);
    const auto r = b.add(4, Side::Buy, 101, 12);
    ASSERT_EQ(r.trades.size(), 3u);
    EXPECT_EQ(r.trades[0], (Trade{4, 2, 100, 5}));
    EXPECT_EQ(r.trades[1], (Trade{4, 3, 100, 5}));
    EXPECT_EQ(r.trades[2], (Trade{4, 1, 101, 2}));
    EXPECT_EQ(b.volume_at(Side::Sell, 101), 3u);
}

TEST(OrderBook, PartialFillRestsRemainder) {
    OrderBook b;
    b.add(1, Side::Buy, 100, 3);
    const auto r = b.add(2, Side::Sell, 99, 10);
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_FALSE(b.best_bid());
    EXPECT_EQ(b.best_ask(), 99);
    EXPECT_EQ(b.volume_at(Side::Sell, 99), 7u);
}

TEST(OrderBook, RejectsZeroQtyAndDuplicateId) {
    OrderBook b;
    EXPECT_EQ(b.add(1, Side::Buy, 100, 0).status, Status::Rejected);
    b.add(1, Side::Buy, 100, 5);
    EXPECT_EQ(b.add(1, Side::Sell, 200, 5).status, Status::Rejected);
    EXPECT_EQ(b.order_count(), 1u);
}

TEST(OrderBook, MarketOrderSweepsAndNeverRests) {
    OrderBook b;
    b.add(1, Side::Sell, 100, 5);
    b.add(2, Side::Sell, 200, 5);
    const auto r = b.add(3, Side::Buy, 0, 20, OrderType::Market);
    EXPECT_EQ(r.status, Status::Accepted);
    ASSERT_EQ(r.trades.size(), 2u);
    EXPECT_EQ(r.trades[1], (Trade{3, 2, 200, 5}));
    EXPECT_FALSE(b.best_bid());
    EXPECT_FALSE(b.best_ask());
}

TEST(OrderBook, MarketOrderOnEmptyBookDoesNothing) {
    OrderBook b;
    EXPECT_TRUE(b.add(1, Side::Sell, 0, 5, OrderType::Market).trades.empty());
    EXPECT_EQ(b.order_count(), 0u);
}

TEST(OrderBook, FakFillsWhatItCanAndDiscardsRest) {
    OrderBook b;
    b.add(1, Side::Sell, 100, 5);
    b.add(2, Side::Sell, 102, 5);
    const auto r = b.add(3, Side::Buy, 101, 8, OrderType::FAK);
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0].qty, 5u);
    EXPECT_FALSE(b.best_bid());
    EXPECT_EQ(b.best_ask(), 102);
}

TEST(OrderBook, FokKilledWhenNotFullyFillable) {
    OrderBook b;
    b.add(1, Side::Sell, 100, 5);
    b.add(2, Side::Sell, 102, 5);
    const auto r = b.add(3, Side::Buy, 101, 8, OrderType::FOK);
    EXPECT_EQ(r.status, Status::Killed);
    EXPECT_TRUE(r.trades.empty());
    EXPECT_EQ(b.volume_at(Side::Sell, 100), 5u);  // book untouched
}

TEST(OrderBook, FokFillsAcrossLevels) {
    OrderBook b;
    b.add(1, Side::Buy, 100, 5);
    b.add(2, Side::Buy, 99, 5);
    const auto r = b.add(3, Side::Sell, 99, 10, OrderType::FOK);
    EXPECT_EQ(r.status, Status::Accepted);
    EXPECT_EQ(r.trades.size(), 2u);
    EXPECT_EQ(b.order_count(), 0u);
}

TEST(OrderBook, CancelBothSides) {
    OrderBook b;
    b.add(1, Side::Buy, 100, 5);
    b.add(2, Side::Sell, 101, 5);
    EXPECT_TRUE(b.cancel(1));
    EXPECT_TRUE(b.cancel(2));
    EXPECT_FALSE(b.cancel(2));
    EXPECT_FALSE(b.cancel(99));
    EXPECT_FALSE(b.best_bid());
    EXPECT_FALSE(b.best_ask());
}

TEST(OrderBook, CancelMiddleOfQueueKeepsOthersInOrder) {
    OrderBook b;
    b.add(1, Side::Buy, 100, 1);
    b.add(2, Side::Buy, 100, 1);
    b.add(3, Side::Buy, 100, 1);
    b.cancel(2);
    const auto r = b.add(4, Side::Sell, 100, 2);
    ASSERT_EQ(r.trades.size(), 2u);
    EXPECT_EQ(r.trades[0].buy_id, 1u);
    EXPECT_EQ(r.trades[1].buy_id, 3u);
}

TEST(OrderBook, FilledOrderCannotBeCancelled) {
    OrderBook b;
    b.add(1, Side::Sell, 100, 5);
    b.add(2, Side::Buy, 100, 5);
    EXPECT_FALSE(b.cancel(1));
}

TEST(OrderBook, ModifyDownKeepsPriority) {
    OrderBook b;
    b.add(1, Side::Sell, 100, 10);
    b.add(2, Side::Sell, 100, 10);
    b.modify(1, 100, 4);
    const auto r = b.add(3, Side::Buy, 100, 4);
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0].sell_id, 1u);
}

TEST(OrderBook, ModifyUpLosesPriority) {
    OrderBook b;
    b.add(1, Side::Sell, 100, 5);
    b.add(2, Side::Sell, 100, 5);
    b.modify(1, 100, 6);
    const auto r = b.add(3, Side::Buy, 100, 1);
    EXPECT_EQ(r.trades[0].sell_id, 2u);
}

TEST(OrderBook, ModifyPriceOnAskSideCanTrade) {
    OrderBook b;
    b.add(1, Side::Buy, 100, 5);
    b.add(2, Side::Sell, 105, 5);
    const auto r = b.modify(2, 100, 5);
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0], (Trade{1, 2, 100, 5}));
    EXPECT_EQ(b.order_count(), 0u);
}

TEST(OrderBook, ModifyToZeroCancelsAndUnknownIsRejected) {
    OrderBook b;
    b.add(1, Side::Buy, 100, 5);
    EXPECT_EQ(b.modify(1, 100, 0).status, Status::Accepted);
    EXPECT_EQ(b.order_count(), 0u);
    EXPECT_EQ(b.modify(1, 100, 5).status, Status::Rejected);
}

TEST(OrderBook, DepthAggregatesLevels) {
    OrderBook b;
    b.add(1, Side::Buy, 100, 5);
    b.add(2, Side::Buy, 100, 3);
    b.add(3, Side::Buy, 98, 1);
    b.add(4, Side::Buy, 99, 2);
    EXPECT_EQ(b.depth(Side::Buy, 2), (std::vector<Level>{{100, 8}, {99, 2}}));
    EXPECT_EQ(b.depth(Side::Sell, 5), std::vector<Level>{});
}
