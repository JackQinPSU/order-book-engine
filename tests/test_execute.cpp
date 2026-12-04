#include <gtest/gtest.h>

#include <vector>

#include "event.h"
#include "matching_engine.h"
#include "types.h"

// Spec for OrderBook::executeOrder and the EXECUTE_ORDER path in MatchingEngine.
class ExecuteTest : public ::testing::Test {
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

TEST_F(ExecuteTest, PartialExecutionReducesRemainingAndKeepsPriority) {
    rest(1, Side::BUY, 100.0, 50);
    rest(2, Side::BUY, 100.0, 50);

    auto trades = engine.process(makeExecute(1, 20, ts++));

    ASSERT_EQ(trades.size(), 1u);
    ASSERT_NE(book().getBestBid(), nullptr);
    EXPECT_EQ(book().getBestBid()->getOrderId(), 1);   // still first in the queue
    EXPECT_EQ(book().getBestBid()->getRemaining(), 30);
    EXPECT_TRUE(book().hasOrder(1));
}

TEST_F(ExecuteTest, FullExecutionRemovesOrderAndMovesBestPrice) {
    rest(1, Side::SELL, 101.0, 40);
    rest(2, Side::SELL, 102.0, 40);

    auto trades = engine.process(makeExecute(1, 40, ts++));

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_FALSE(book().hasOrder(1));
    ASSERT_NE(book().getBestAsk(), nullptr);
    EXPECT_EQ(book().getBestAsk()->getOrderId(), 2);
}

TEST_F(ExecuteTest, TradeDescribesTheExecution) {
    rest(1, Side::BUY, 99.5, 100);

    auto trades = engine.process(makeExecute(1, 25, 777));

    ASSERT_EQ(trades.size(), 1u);
    const Trade& t = trades[0];
    EXPECT_EQ(t.symbol, "AAPL");
    EXPECT_EQ(t.maker_order_id, 1);
    EXPECT_EQ(t.taker_side, Side::SELL);       // someone sold into the resting bid
    EXPECT_DOUBLE_EQ(t.price, 99.5);           // resting order's price
    EXPECT_EQ(t.quantity, 25);
    EXPECT_EQ(t.timestamp, 777);               // feed time, not local clock
}

TEST_F(ExecuteTest, ExecutionDoesNotRematchTheBook) {
    rest(1, Side::BUY, 100.0, 10);
    rest(2, Side::SELL, 101.0, 10);

    engine.process(makeExecute(1, 5, ts++));

    EXPECT_TRUE(book().hasOrder(2));            // the ask was not touched
    EXPECT_EQ(book().getBestAsk()->getRemaining(), 10);
}

TEST_F(ExecuteTest, BookReturnsOkAndFillsTrade) {
    rest(1, Side::SELL, 101.0, 10);
    Trade t{};
    EXPECT_EQ(book().executeOrder(1, 3, 55, t), ExecResult::OK);
    EXPECT_EQ(t.maker_order_id, 1);
    EXPECT_EQ(t.quantity, 3u);
    EXPECT_EQ(t.taker_side, Side::BUY);
}

TEST_F(ExecuteTest, UnknownOrderReturnsUnknownOrder) {
    Trade t{};
    EXPECT_EQ(book().executeOrder(999, 10, ts++, t), ExecResult::UNKNOWN_ORDER);

    EXPECT_TRUE(engine.process(makeExecute(999, 10, ts++)).empty());
    EXPECT_EQ(engine.rejectedEvents(), 1);
}

TEST_F(ExecuteTest, BadQuantityReturnsBadQtyAndLeavesBookUnchanged) {
    rest(1, Side::BUY, 100.0, 10);
    Trade t{};
    EXPECT_EQ(book().executeOrder(1, 0, ts++, t), ExecResult::BAD_QTY);
    EXPECT_EQ(book().executeOrder(1, 11, ts++, t), ExecResult::BAD_QTY);
    EXPECT_EQ(book().getBestBid()->getRemaining(), 10u);

    EXPECT_TRUE(engine.process(makeExecute(1, 11, ts++)).empty());
    EXPECT_EQ(engine.rejectedEvents(), 1);
    EXPECT_EQ(engine.totalTrades(), 0);
    EXPECT_TRUE(book().hasOrder(1));
}

TEST_F(ExecuteTest, EngineCountsTradesAndFiresCallback) {
    std::vector<Trade> seen;
    engine.onTrade([&](const Trade& t) { seen.push_back(t); });
    rest(1, Side::BUY, 100.0, 10);

    engine.process(makeExecute(1, 4, ts++));

    EXPECT_EQ(engine.totalTrades(), 1);
    ASSERT_EQ(seen.size(), 1u);
    EXPECT_EQ(seen[0].quantity, 4);
}

TEST_F(ExecuteTest, FullyExecutedOrderCannotBeCancelledOrExecutedAgain) {
    rest(1, Side::BUY, 100.0, 10);
    engine.process(makeExecute(1, 10, ts++));

    EXPECT_TRUE(engine.process(makeCancel(1, ts++)).empty());
    EXPECT_TRUE(engine.process(makeExecute(1, 1, ts++)).empty());
}

// ---- ITCH 'C': execute at a price other than the resting order's own ----

TEST_F(ExecuteTest, ExecuteWithPriceUsesExchangePrice) {
    rest(1, Side::BUY, 100.0, 50);

    auto trades = engine.process(makeExecuteWithPrice(1, 20, to_fixed(99.75), 888));

    ASSERT_EQ(trades.size(), 1u);
    EXPECT_DOUBLE_EQ(trades[0].price, 99.75);      // printed price, not the order's 100.0
    EXPECT_EQ(trades[0].quantity, 20u);
    EXPECT_EQ(trades[0].maker_order_id, 1);
    EXPECT_EQ(trades[0].timestamp, 888);
    EXPECT_EQ(book().getBestBid()->getRemaining(), 30u);
    EXPECT_EQ(book().getBestBid()->getPrice(), to_fixed(100.0));   // order itself unchanged
}

TEST_F(ExecuteTest, ExecuteWithPriceFullFillRemovesOrder) {
    rest(1, Side::SELL, 101.0, 10);

    engine.process(makeExecuteWithPrice(1, 10, to_fixed(101.5), ts++));

    EXPECT_FALSE(book().hasOrder(1));
    EXPECT_EQ(engine.totalTrades(), 1);
    EXPECT_TRUE(engine.process(makeCancel(1, ts++)).empty());
}

TEST_F(ExecuteTest, ExecuteWithPriceRejectsLikeExecute) {
    rest(1, Side::BUY, 100.0, 10);

    EXPECT_TRUE(engine.process(makeExecuteWithPrice(999, 1, to_fixed(100.0), ts++)).empty());
    EXPECT_TRUE(engine.process(makeExecuteWithPrice(1, 11, to_fixed(100.0), ts++)).empty());

    EXPECT_EQ(engine.rejectedEvents(), 2);
    EXPECT_EQ(engine.totalTrades(), 0);
    EXPECT_EQ(book().getBestBid()->getRemaining(), 10u);
}
