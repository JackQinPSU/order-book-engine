#include <gtest/gtest.h>

#include "event.h"
#include "matching_engine.h"
#include "types.h"

// Spec for OrderBook::replaceOrder and the REPLACE_ORDER path (ITCH 'U') in MatchingEngine.
class ReplaceTest : public ::testing::Test {
protected:
    void SetUp() override { sym = engine.registerSymbol("AAPL"); }

    void rest(OrderId id, Side side, double px, Quantity qty) {
        auto trades = engine.process(makeNewOrder(id, sym, side, to_fixed(px), qty, ts++));
        ASSERT_TRUE(trades.empty()) << "setup order unexpectedly crossed";
    }
    OrderBook& book() { return *engine.getBook(sym); }

    MatchingEngine engine;
    SymbolId sym = 0;
    Timestamp ts = 1;
};

TEST_F(ReplaceTest, OldIdGoneNewIdRestsAtNewPriceAndQty) {
    rest(1, Side::BUY, 100.0, 50);

    auto trades = engine.process(makeReplace(1, 2, to_fixed(100.5), 70, ts++));

    EXPECT_TRUE(trades.empty());
    EXPECT_FALSE(book().hasOrder(1));
    EXPECT_TRUE(book().hasOrder(2));
    ASSERT_NE(book().getBestBid(), nullptr);
    EXPECT_EQ(book().getBestBid()->getOrderId(), 2);
    EXPECT_EQ(book().getBestBid()->getPrice(), to_fixed(100.5));
    EXPECT_EQ(book().getBestBid()->getRemaining(), 70u);
    EXPECT_EQ(book().getBestBid()->getSide(), Side::BUY);   // side carried over
    EXPECT_EQ(engine.rejectedEvents(), 0);
}

TEST_F(ReplaceTest, ReplaceLosesPriorityEvenAtSamePrice) {
    rest(1, Side::SELL, 101.0, 10);
    rest(2, Side::SELL, 101.0, 10);

    engine.process(makeReplace(1, 3, to_fixed(101.0), 5, ts++));   // smaller, same price

    ASSERT_NE(book().getBestAsk(), nullptr);
    EXPECT_EQ(book().getBestAsk()->getOrderId(), 2);   // 3 went to the back, behind 2
}

TEST_F(ReplaceTest, ReplaceDoesNotMatchEvenIfItCrosses) {
    // Mirror mode: the exchange already decided. If our book says it crosses, our book is
    // the one that's off; we copy the exchange, we don't invent trades.
    rest(1, Side::BUY, 100.0, 10);
    rest(2, Side::SELL, 101.0, 10);

    auto trades = engine.process(makeReplace(1, 3, to_fixed(102.0), 10, ts++));

    EXPECT_TRUE(trades.empty());
    EXPECT_EQ(engine.totalTrades(), 0);
    EXPECT_TRUE(book().hasOrder(2));
    EXPECT_TRUE(book().hasOrder(3));
}

TEST_F(ReplaceTest, NewIdWorksWithLaterEvents) {
    rest(1, Side::BUY, 100.0, 50);
    engine.process(makeReplace(1, 2, to_fixed(100.0), 50, ts++));

    auto trades = engine.process(makeExecute(2, 20, ts++));
    ASSERT_EQ(trades.size(), 1u);
    EXPECT_EQ(trades[0].maker_order_id, 2);

    engine.process(makeCancel(2, ts++));
    EXPECT_FALSE(book().hasOrder(2));

    // Old id is dead: events for it are rejects.
    engine.process(makeExecute(1, 1, ts++));
    EXPECT_EQ(engine.rejectedEvents(), 1);
}

TEST_F(ReplaceTest, PartiallyFilledOrderReplacedFresh) {
    // ITCH 'U' shares = the new order's full displayed size; old fills don't carry over.
    rest(1, Side::BUY, 100.0, 50);
    engine.process(makeExecute(1, 30, ts++));

    engine.process(makeReplace(1, 2, to_fixed(100.0), 40, ts++));

    EXPECT_EQ(book().getBestBid()->getRemaining(), 40u);
    EXPECT_EQ(book().getBestBid()->getFilled(), 0u);
}

TEST_F(ReplaceTest, UnknownOldIdIsRejected) {
    EXPECT_EQ(book().replaceOrder(999, 2, to_fixed(100.0), 10, ts++), ExecResult::UNKNOWN_ORDER);

    engine.process(makeReplace(999, 2, to_fixed(100.0), 10, ts++));
    EXPECT_EQ(engine.rejectedEvents(), 1);
    EXPECT_FALSE(book().hasOrder(2));
}

TEST_F(ReplaceTest, ZeroQtyIsRejectedAndBookUnchanged) {
    rest(1, Side::BUY, 100.0, 10);

    EXPECT_EQ(book().replaceOrder(1, 2, to_fixed(100.0), 0, ts++), ExecResult::BAD_QTY);
    engine.process(makeReplace(1, 2, to_fixed(100.0), 0, ts++));

    EXPECT_EQ(engine.rejectedEvents(), 1);
    EXPECT_TRUE(book().hasOrder(1));
    EXPECT_FALSE(book().hasOrder(2));
}

TEST_F(ReplaceTest, NewIdAlreadyRestingIsRejectedAndBookUnchanged) {
    rest(1, Side::BUY, 100.0, 10);
    rest(2, Side::BUY, 99.0, 10);

    EXPECT_EQ(book().replaceOrder(1, 2, to_fixed(100.5), 10, ts++), ExecResult::DUPLICATE_ID);
    engine.process(makeReplace(1, 2, to_fixed(100.5), 10, ts++));

    EXPECT_EQ(engine.rejectedEvents(), 1);
    EXPECT_TRUE(book().hasOrder(1));
    EXPECT_EQ(book().getBestBid()->getOrderId(), 1);
    EXPECT_EQ(book().getBestBid()->getPrice(), to_fixed(100.0));
}

TEST_F(ReplaceTest, NewIdRestingInAnotherSymbolIsRejected) {
    SymbolId msft = engine.registerSymbol("MSFT");
    rest(1, Side::BUY, 100.0, 10);
    engine.process(makeNewOrder(2, msft, Side::BUY, to_fixed(300.0), 10, ts++));

    engine.process(makeReplace(1, 2, to_fixed(100.5), 10, ts++));

    EXPECT_EQ(engine.rejectedEvents(), 1);
    EXPECT_TRUE(book().hasOrder(1));
    EXPECT_TRUE(engine.getBook(msft)->hasOrder(2));
}
