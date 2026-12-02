#include <gtest/gtest.h>

#include "book_factory.hpp"

using namespace ob;

// Every test runs against both v0 (OrderBook) and v1 (FastOrderBook).
template <class Book>
class BookTest : public ::testing::Test {
protected:
    Book make() { return test::make_book<Book>(); }
};
using Books = ::testing::Types<OrderBook, FastOrderBook>;
TYPED_TEST_SUITE(BookTest, Books);

TYPED_TEST(BookTest, EmptyBook) {
    auto b = this->make();
    EXPECT_FALSE(b.best_bid());
    EXPECT_FALSE(b.best_ask());
    EXPECT_EQ(b.order_count(), 0u);
}

TYPED_TEST(BookTest, NonCrossingOrdersRest) {
    auto b = this->make();
    EXPECT_TRUE(b.add(1, Side::Buy, 100, 10).trades.empty());
    EXPECT_TRUE(b.add(2, Side::Sell, 101, 5).trades.empty());
    EXPECT_EQ(b.best_bid(), 100);
    EXPECT_EQ(b.best_ask(), 101);
    EXPECT_EQ(b.order_count(), 2u);
}

TYPED_TEST(BookTest, TradesAtRestingPrice) {
    auto b = this->make();
    b.add(1, Side::Sell, 100, 10);
    const auto r = b.add(2, Side::Buy, 105, 4);
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0], (Trade{2, 1, 100, 4}));
    EXPECT_EQ(b.volume_at(Side::Sell, 100), 6u);
    EXPECT_FALSE(b.best_bid());
}

TYPED_TEST(BookTest, PriceThenTimePriority) {
    auto b = this->make();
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

TYPED_TEST(BookTest, PartialFillRestsRemainder) {
    auto b = this->make();
    b.add(1, Side::Buy, 100, 3);
    const auto r = b.add(2, Side::Sell, 99, 10);
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_FALSE(b.best_bid());
    EXPECT_EQ(b.best_ask(), 99);
    EXPECT_EQ(b.volume_at(Side::Sell, 99), 7u);
}

TYPED_TEST(BookTest, RejectsZeroQtyAndDuplicateId) {
    auto b = this->make();
    EXPECT_EQ(b.add(1, Side::Buy, 100, 0).status, Status::Rejected);
    b.add(1, Side::Buy, 100, 5);
    EXPECT_EQ(b.add(1, Side::Sell, 200, 5).status, Status::Rejected);
    EXPECT_EQ(b.order_count(), 1u);
}

TYPED_TEST(BookTest, MarketOrderSweepsAndNeverRests) {
    auto b = this->make();
    b.add(1, Side::Sell, 100, 5);
    b.add(2, Side::Sell, 200, 5);
    const auto r = b.add(3, Side::Buy, 0, 20, OrderType::Market);
    EXPECT_EQ(r.status, Status::Accepted);
    ASSERT_EQ(r.trades.size(), 2u);
    EXPECT_EQ(r.trades[1], (Trade{3, 2, 200, 5}));
    EXPECT_FALSE(b.best_bid());
    EXPECT_FALSE(b.best_ask());
}

TYPED_TEST(BookTest, MarketOrderOnEmptyBookDoesNothing) {
    auto b = this->make();
    EXPECT_TRUE(b.add(1, Side::Sell, 0, 5, OrderType::Market).trades.empty());
    EXPECT_EQ(b.order_count(), 0u);
}

TYPED_TEST(BookTest, FakFillsWhatItCanAndDiscardsRest) {
    auto b = this->make();
    b.add(1, Side::Sell, 100, 5);
    b.add(2, Side::Sell, 102, 5);
    const auto r = b.add(3, Side::Buy, 101, 8, OrderType::FAK);
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0].qty, 5u);
    EXPECT_FALSE(b.best_bid());
    EXPECT_EQ(b.best_ask(), 102);
}

TYPED_TEST(BookTest, FokKilledWhenNotFullyFillable) {
    auto b = this->make();
    b.add(1, Side::Sell, 100, 5);
    b.add(2, Side::Sell, 102, 5);
    const auto r = b.add(3, Side::Buy, 101, 8, OrderType::FOK);
    EXPECT_EQ(r.status, Status::Killed);
    EXPECT_TRUE(r.trades.empty());
    EXPECT_EQ(b.volume_at(Side::Sell, 100), 5u);  // book untouched
}

TYPED_TEST(BookTest, FokFillsAcrossLevels) {
    auto b = this->make();
    b.add(1, Side::Buy, 100, 5);
    b.add(2, Side::Buy, 99, 5);
    const auto r = b.add(3, Side::Sell, 99, 10, OrderType::FOK);
    EXPECT_EQ(r.status, Status::Accepted);
    EXPECT_EQ(r.trades.size(), 2u);
    EXPECT_EQ(b.order_count(), 0u);
}

TYPED_TEST(BookTest, CancelBothSides) {
    auto b = this->make();
    b.add(1, Side::Buy, 100, 5);
    b.add(2, Side::Sell, 101, 5);
    EXPECT_TRUE(b.cancel(1));
    EXPECT_TRUE(b.cancel(2));
    EXPECT_FALSE(b.cancel(2));
    EXPECT_FALSE(b.cancel(99));
    EXPECT_FALSE(b.best_bid());
    EXPECT_FALSE(b.best_ask());
}

TYPED_TEST(BookTest, CancelMiddleOfQueueKeepsOthersInOrder) {
    auto b = this->make();
    b.add(1, Side::Buy, 100, 1);
    b.add(2, Side::Buy, 100, 1);
    b.add(3, Side::Buy, 100, 1);
    b.cancel(2);
    const auto r = b.add(4, Side::Sell, 100, 2);
    ASSERT_EQ(r.trades.size(), 2u);
    EXPECT_EQ(r.trades[0].buy_id, 1u);
    EXPECT_EQ(r.trades[1].buy_id, 3u);
}

TYPED_TEST(BookTest, FilledOrderCannotBeCancelled) {
    auto b = this->make();
    b.add(1, Side::Sell, 100, 5);
    b.add(2, Side::Buy, 100, 5);
    EXPECT_FALSE(b.cancel(1));
}

TYPED_TEST(BookTest, ModifyDownKeepsPriority) {
    auto b = this->make();
    b.add(1, Side::Sell, 100, 10);
    b.add(2, Side::Sell, 100, 10);
    b.modify(1, 100, 4);
    const auto r = b.add(3, Side::Buy, 100, 4);
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0].sell_id, 1u);
}

TYPED_TEST(BookTest, ModifyUpLosesPriority) {
    auto b = this->make();
    b.add(1, Side::Sell, 100, 5);
    b.add(2, Side::Sell, 100, 5);
    b.modify(1, 100, 6);
    const auto r = b.add(3, Side::Buy, 100, 1);
    EXPECT_EQ(r.trades[0].sell_id, 2u);
}

TYPED_TEST(BookTest, ModifyPriceOnAskSideCanTrade) {
    auto b = this->make();
    b.add(1, Side::Buy, 100, 5);
    b.add(2, Side::Sell, 105, 5);
    const auto r = b.modify(2, 100, 5);
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0], (Trade{1, 2, 100, 5}));
    EXPECT_EQ(b.order_count(), 0u);
}

TYPED_TEST(BookTest, ModifyToZeroCancelsAndUnknownIsRejected) {
    auto b = this->make();
    b.add(1, Side::Buy, 100, 5);
    EXPECT_EQ(b.modify(1, 100, 0).status, Status::Accepted);
    EXPECT_EQ(b.order_count(), 0u);
    EXPECT_EQ(b.modify(1, 100, 5).status, Status::Rejected);
}

TYPED_TEST(BookTest, DepthAggregatesLevels) {
    auto b = this->make();
    b.add(1, Side::Buy, 100, 5);
    b.add(2, Side::Buy, 100, 3);
    b.add(3, Side::Buy, 98, 1);
    b.add(4, Side::Buy, 99, 2);
    EXPECT_EQ(b.depth(Side::Buy, 2), (std::vector<Level>{{100, 8}, {99, 2}}));
    EXPECT_EQ(b.depth(Side::Sell, 5), std::vector<Level>{});
}
