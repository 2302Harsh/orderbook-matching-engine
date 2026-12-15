#include <gtest/gtest.h>

#include <lob/order_book.hpp>

using namespace lob;

namespace {

Order limit(OrderId id, Side side, Price price, Quantity qty,
            TimeInForce tif = TimeInForce::GTC) {
    return Order{id, price, qty, side, OrderType::Limit, tif};
}

Order market(OrderId id, Side side, Quantity qty) {
    return Order{id, 0, qty, side, OrderType::Market, TimeInForce::GTC};
}

}  // namespace

TEST(OrderBook, EmptyBook) {
    OrderBook book;
    EXPECT_FALSE(book.best_bid().has_value());
    EXPECT_FALSE(book.best_ask().has_value());
    EXPECT_FALSE(book.spread().has_value());
    EXPECT_EQ(book.quantity_at(Side::Buy, 100), 0u);
    EXPECT_EQ(book.order_count(), 0u);
    EXPECT_TRUE(book.check_invariants());
}

TEST(OrderBook, NonCrossingOrdersRest) {
    OrderBook book;
    auto a = book.add(limit(1, Side::Buy, 99, 10));
    auto b = book.add(limit(2, Side::Sell, 101, 10));
    EXPECT_EQ(a.status, AddStatus::Rested);
    EXPECT_EQ(b.status, AddStatus::Rested);
    EXPECT_TRUE(a.trades.empty());
    EXPECT_EQ(book.best_bid(), 99);
    EXPECT_EQ(book.best_ask(), 101);
    EXPECT_EQ(book.spread(), 2);
    EXPECT_TRUE(book.check_invariants());
}

TEST(Matching, TradeHappensAtRestingPrice) {
    OrderBook book;
    book.add(limit(1, Side::Sell, 100, 10));
    auto r = book.add(limit(2, Side::Buy, 105, 10));   // willing to pay 105
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0], (Trade{2, 1, 100, 10}));    // but trades at 100
    EXPECT_EQ(r.status, AddStatus::Filled);
    EXPECT_EQ(book.order_count(), 0u);
    EXPECT_TRUE(book.check_invariants());
}

TEST(Matching, PartialFillRestsTheRemainder) {
    OrderBook book;
    book.add(limit(1, Side::Sell, 100, 5));
    auto r = book.add(limit(2, Side::Buy, 100, 8));
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0].quantity, 5u);
    EXPECT_EQ(r.status, AddStatus::Rested);
    EXPECT_EQ(r.remaining, 3u);
    EXPECT_EQ(book.quantity_at(Side::Buy, 100), 3u);
    EXPECT_FALSE(book.best_ask().has_value());
    EXPECT_TRUE(book.check_invariants());
}

TEST(Matching, TimePriorityWithinALevel) {
    OrderBook book;
    book.add(limit(1, Side::Sell, 100, 5));
    book.add(limit(2, Side::Sell, 100, 5));
    auto r = book.add(limit(3, Side::Buy, 100, 5));
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0].sell_id, 1u);                // oldest first
    EXPECT_TRUE(book.contains(2));
}

TEST(Matching, PricePriorityAcrossLevels) {
    OrderBook book;
    book.add(limit(1, Side::Sell, 101, 5));
    book.add(limit(2, Side::Sell, 100, 5));
    auto r = book.add(limit(3, Side::Buy, 101, 5));
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0].sell_id, 2u);                // cheaper ask first
    EXPECT_EQ(r.trades[0].price, 100);
}

TEST(Matching, SweepsMultipleLevels) {
    OrderBook book;
    book.add(limit(1, Side::Sell, 100, 5));
    book.add(limit(2, Side::Sell, 101, 5));
    book.add(limit(3, Side::Sell, 102, 5));
    auto r = book.add(limit(4, Side::Buy, 102, 12));
    ASSERT_EQ(r.trades.size(), 3u);
    EXPECT_EQ(r.trades[0], (Trade{4, 1, 100, 5}));
    EXPECT_EQ(r.trades[1], (Trade{4, 2, 101, 5}));
    EXPECT_EQ(r.trades[2], (Trade{4, 3, 102, 2}));
    EXPECT_EQ(r.status, AddStatus::Filled);
    EXPECT_EQ(book.quantity_at(Side::Sell, 102), 3u);
    EXPECT_TRUE(book.check_invariants());
}

TEST(OrderTypes, MarketLeftoverIsDiscarded) {
    OrderBook book;
    book.add(limit(1, Side::Sell, 100, 5));
    auto r = book.add(market(2, Side::Buy, 20));
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.status, AddStatus::Cancelled);
    EXPECT_EQ(r.remaining, 15u);
    EXPECT_EQ(book.order_count(), 0u);
}

TEST(OrderTypes, IocNeverRests) {
    OrderBook book;
    book.add(limit(1, Side::Sell, 100, 5));
    auto r = book.add(limit(2, Side::Buy, 100, 20, TimeInForce::IOC));
    EXPECT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.status, AddStatus::Cancelled);
    EXPECT_EQ(r.remaining, 15u);
    EXPECT_FALSE(book.best_bid().has_value());
}

TEST(OrderTypes, FokThatCannotFillLeavesBookUntouched) {
    OrderBook book;
    book.add(limit(1, Side::Sell, 100, 5));
    auto r = book.add(limit(2, Side::Buy, 100, 6, TimeInForce::FOK));
    EXPECT_TRUE(r.trades.empty());
    EXPECT_EQ(r.status, AddStatus::Cancelled);
    EXPECT_EQ(book.quantity_at(Side::Sell, 100), 5u);
}

TEST(OrderTypes, FokFillsAcrossLevels) {
    OrderBook book;
    book.add(limit(1, Side::Sell, 100, 5));
    book.add(limit(2, Side::Sell, 101, 5));
    auto r = book.add(limit(3, Side::Buy, 101, 10, TimeInForce::FOK));
    EXPECT_EQ(r.trades.size(), 2u);
    EXPECT_EQ(r.status, AddStatus::Filled);
    EXPECT_EQ(book.order_count(), 0u);
}

TEST(Validation, RejectsZeroQuantityAndDuplicateIds) {
    OrderBook book;
    EXPECT_EQ(book.add(limit(1, Side::Buy, 100, 0)).status, AddStatus::Rejected);
    book.add(limit(2, Side::Buy, 100, 5));
    EXPECT_EQ(book.add(limit(2, Side::Buy, 99, 5)).status, AddStatus::Rejected);
    EXPECT_EQ(book.order_count(), 1u);
}

TEST(Cancel, RemovesOrderAndEmptyLevel) {
    OrderBook book;
    book.add(limit(1, Side::Buy, 100, 5));
    EXPECT_TRUE(book.cancel(1));
    EXPECT_FALSE(book.best_bid().has_value());   // the empty level is gone
    EXPECT_FALSE(book.cancel(1));                // second cancel finds nothing
    EXPECT_FALSE(book.cancel(999));
    EXPECT_TRUE(book.check_invariants());
}

TEST(Cancel, FilledOrderIsNoLongerCancellable) {
    OrderBook book;
    book.add(limit(1, Side::Sell, 100, 5));
    book.add(limit(2, Side::Buy, 100, 5));
    EXPECT_FALSE(book.contains(1));
    EXPECT_FALSE(book.cancel(1));
    EXPECT_TRUE(book.check_invariants());
}

TEST(Modify, DecreaseKeepsQueuePriority) {
    OrderBook book;
    book.add(limit(1, Side::Buy, 100, 10));
    book.add(limit(2, Side::Buy, 100, 10));
    book.modify(1, 100, 5);
    auto r = book.add(limit(3, Side::Sell, 100, 5));
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0].buy_id, 1u);
}

TEST(Modify, IncreaseLosesQueuePriority) {
    OrderBook book;
    book.add(limit(1, Side::Buy, 100, 10));
    book.add(limit(2, Side::Buy, 100, 10));
    book.modify(1, 100, 15);
    auto r = book.add(limit(3, Side::Sell, 100, 5));
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0].buy_id, 2u);
}

TEST(Modify, NewPriceCanCrossAndTrade) {
    OrderBook book;
    book.add(limit(1, Side::Sell, 101, 5));
    book.add(limit(2, Side::Buy, 100, 5));
    auto r = book.modify(2, 101, 5);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r->trades.size(), 1u);
    EXPECT_EQ(r->status, AddStatus::Filled);
    EXPECT_EQ(book.order_count(), 0u);
}

TEST(Modify, UnknownIdReturnsNullopt) {
    OrderBook book;
    EXPECT_FALSE(book.modify(42, 100, 5).has_value());
}

TEST(Limits, RejectsPriceOutsideConfiguredRange) {
    OrderBook book(BookConfig{.min_price = 90, .max_price = 110});
    EXPECT_EQ(book.add(limit(1, Side::Buy, 89, 5)).status,  AddStatus::Rejected);
    EXPECT_EQ(book.add(limit(2, Side::Buy, 111, 5)).status, AddStatus::Rejected);
    EXPECT_EQ(book.add(limit(3, Side::Buy, 90, 5)).status,  AddStatus::Rested);
    EXPECT_EQ(book.add(limit(4, Side::Sell, 110, 5)).status, AddStatus::Rested);
    EXPECT_EQ(book.order_count(), 2u);
    EXPECT_TRUE(book.check_invariants());
}

TEST(Limits, RejectsWhenPoolIsFullAndReusesFreedSlots) {
    OrderBook book(BookConfig{.min_price = 90, .max_price = 110, .max_orders = 2});
    book.add(limit(1, Side::Buy, 100, 5));
    book.add(limit(2, Side::Buy, 100, 5));
    EXPECT_EQ(book.add(limit(3, Side::Buy, 100, 5)).status, AddStatus::Rejected);
    EXPECT_TRUE(book.cancel(1));
    EXPECT_EQ(book.add(limit(3, Side::Buy, 100, 5)).status, AddStatus::Rested);
    EXPECT_TRUE(book.check_invariants());
}

TEST(Limits, IdsOutsideTheTableAreRejected) {
    OrderBook book(BookConfig{.min_price = 90, .max_price = 110,
                              .max_orders = 16, .max_order_id = 100});
    EXPECT_EQ(book.add(limit(100, Side::Buy, 100, 5)).status, AddStatus::Rejected);
    EXPECT_FALSE(book.cancel(100));
    EXPECT_FALSE(book.contains(100));
    EXPECT_FALSE(book.modify(100, 100, 5).has_value());
}

TEST(TradeBuffer, AppendsToCallerVectorWithoutClearing) {
    OrderBook book;
    book.add(limit(1, Side::Sell, 100, 5));
    book.add(limit(2, Side::Sell, 101, 5));

    std::vector<Trade> buf;
    const AddOutcome a = book.add(limit(3, Side::Buy, 100, 5), buf);
    EXPECT_EQ(a.status, AddStatus::Filled);
    ASSERT_EQ(buf.size(), 1u);

    const AddOutcome b = book.add(limit(4, Side::Buy, 101, 5), buf);
    EXPECT_EQ(b.status, AddStatus::Filled);
    ASSERT_EQ(buf.size(), 2u);                        // appended, not replaced
    EXPECT_EQ(buf[1], (Trade{4, 2, 101, 5}));
}

TEST(Bitmap, BestPriceJumpsAcrossLargeEmptyGaps) {
    OrderBook book;                                   // default: 65,536 levels
    book.add(limit(1, Side::Buy, 100, 5));
    book.add(limit(2, Side::Buy, 60000, 5));
    book.add(limit(3, Side::Sell, 65000, 5));
    book.add(limit(4, Side::Sell, 61000, 5));
    EXPECT_EQ(book.best_bid(), 60000);
    EXPECT_EQ(book.best_ask(), 61000);

    book.cancel(2);
    book.cancel(4);
    EXPECT_EQ(book.best_bid(), 100);                  // jumped 59,900 levels
    EXPECT_EQ(book.best_ask(), 65000);

    book.cancel(1);
    book.cancel(3);
    EXPECT_FALSE(book.best_bid().has_value());
    EXPECT_FALSE(book.best_ask().has_value());
    EXPECT_TRUE(book.check_invariants());
}