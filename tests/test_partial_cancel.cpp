#include <gtest/gtest.h>

#include <vector>

#include "event.h"
#include "matching_engine.h"
#include "types.h"

// Spec for OrderBook::reduceOrder and the PARTIAL_CANCEL path (ITCH 'X') in MatchingEngine.
class PartialCancelTest : public ::testing::Test {
protected:
    void SetUp() override { sym = engine.registerSymbol("AAPL"); }

    void rest(int64_t id, Side side, double px, Quantity qty) {
        auto trades = engine.process(makeNewOrder(id, sym, side, to_fixed(px), qty, ts++));
        ASSERT_TRUE(trades.empty()) << "setup order unexpectedly crossed";
    }
    OrderBook& book() { return *engine.getBook(sym); }

    MatchingEngine engine;
    SymbolId sym = 0;
    int64_t ts = 1;
};

// ---- OrderBook::reduceOrder ----

TEST_F(PartialCancelTest, BookReduceReturnsOkAndShrinksOrder) {
    rest(1, Side::BUY, 100.0, 50);
    EXPECT_EQ(book().reduceOrder(1, 20), ExecResult::OK);
    EXPECT_EQ(book().getBestBid()->getRemaining(), 30u);
}

TEST_F(PartialCancelTest, BookReduceUnknownOrder) {
    EXPECT_EQ(book().reduceOrder(999, 10), ExecResult::UNKNOWN_ORDER);
}

TEST_F(PartialCancelTest, BookReduceBadQtyLeavesOrderUnchanged) {
    rest(1, Side::SELL, 101.0, 10);
    EXPECT_EQ(book().reduceOrder(1, 0), ExecResult::BAD_QTY);
    EXPECT_EQ(book().reduceOrder(1, 11), ExecResult::BAD_QTY);
    EXPECT_EQ(book().getBestAsk()->getRemaining(), 10u);
}

TEST_F(PartialCancelTest, BookReduceAfterPartialFillUsesRemainingNotOriginal) {
    rest(1, Side::BUY, 100.0, 50);
    engine.process(makeExecute(1, 30, ts++));               // 20 left
    EXPECT_EQ(book().reduceOrder(1, 21), ExecResult::BAD_QTY);
    EXPECT_EQ(book().reduceOrder(1, 15), ExecResult::OK);
    EXPECT_EQ(book().getBestBid()->getRemaining(), 5u);
}

// ---- Engine path ----

TEST_F(PartialCancelTest, PartialCancelKeepsQueuePriority) {
    rest(1, Side::BUY, 100.0, 50);
    rest(2, Side::BUY, 100.0, 50);

    auto trades = engine.process(makePartialCancel(1, 40, ts++));

    EXPECT_TRUE(trades.empty());
    ASSERT_NE(book().getBestBid(), nullptr);
    EXPECT_EQ(book().getBestBid()->getOrderId(), 1);        // still first, unlike modify
    EXPECT_EQ(book().getBestBid()->getRemaining(), 10u);
}

TEST_F(PartialCancelTest, CancellingAllRemainingRemovesOrder) {
    rest(1, Side::SELL, 101.0, 40);
    rest(2, Side::SELL, 102.0, 40);

    engine.process(makePartialCancel(1, 40, ts++));

    EXPECT_FALSE(book().hasOrder(1));
    ASSERT_NE(book().getBestAsk(), nullptr);
    EXPECT_EQ(book().getBestAsk()->getOrderId(), 2);
    EXPECT_EQ(engine.rejectedEvents(), 0);
}

TEST_F(PartialCancelTest, FullyCancelledOrderIsForgottenByEngine) {
    rest(1, Side::BUY, 100.0, 10);
    engine.process(makePartialCancel(1, 10, ts++));

    // Engine must have dropped it from order_to_symbol_, so these are rejects, not crashes.
    engine.process(makePartialCancel(1, 1, ts++));
    engine.process(makeExecute(1, 1, ts++));
    EXPECT_EQ(engine.rejectedEvents(), 2);
}

TEST_F(PartialCancelTest, ProducesNoTradesAndNoCallback) {
    int callbacks = 0;
    engine.onTrade([&](const Trade&) { ++callbacks; });
    rest(1, Side::BUY, 100.0, 10);

    engine.process(makePartialCancel(1, 4, ts++));

    EXPECT_EQ(engine.totalTrades(), 0);
    EXPECT_EQ(callbacks, 0);
}

TEST_F(PartialCancelTest, UnknownOrderIsRejected) {
    EXPECT_TRUE(engine.process(makePartialCancel(999, 10, ts++)).empty());
    EXPECT_EQ(engine.rejectedEvents(), 1);
}

TEST_F(PartialCancelTest, BadQtyIsRejectedAndOrderStays) {
    rest(1, Side::BUY, 100.0, 10);

    engine.process(makePartialCancel(1, 11, ts++));

    EXPECT_EQ(engine.rejectedEvents(), 1);
    EXPECT_TRUE(book().hasOrder(1));
    EXPECT_EQ(book().getBestBid()->getRemaining(), 10u);
}
