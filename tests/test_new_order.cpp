#include <gtest/gtest.h>

#include "event.h"
#include "matching_engine.h"
#include "types.h"

// Spec for order validation on the NEW_ORDER path (exchange mode) in MatchingEngine.
class NewOrderTest : public ::testing::Test {
protected:
    void SetUp() override { sym = engine.registerSymbol("AAPL"); }

    std::vector<Trade> send(int64_t id, Side side, double px, Quantity qty,
                            OrderType type = OrderType::LIMIT) {
        return engine.process(makeNewOrder(id, sym, side, to_fixed(px), qty, ts++, type));
    }
    OrderBook& book() { return *engine.getBook(sym); }

    MatchingEngine engine;
    SymbolId sym = 0;
    int64_t ts = 1;
};

// ---- Step 1: filled makers must be forgotten by the engine ----

TEST_F(NewOrderTest, IdOfFilledMakerCanBeUsedAgain) {
    send(1, Side::SELL, 100.0, 50);
    ASSERT_EQ(send(2, Side::BUY, 100.0, 50).size(), 1u);    // fills order 1 completely

    engine.process(makeAddOrder(1, sym, Side::SELL, to_fixed(101.0), 10, ts++));
    EXPECT_EQ(engine.rejectedEvents(), 0);
    EXPECT_TRUE(book().hasOrder(1));
}

TEST_F(NewOrderTest, IdOfMakerFilledByModifyCanBeUsedAgain) {
    send(1, Side::SELL, 100.0, 50);
    send(2, Side::BUY, 99.0, 50);
    ASSERT_EQ(engine.process(makeModify(2, to_fixed(100.0), 50, ts++)).size(), 1u);

    engine.process(makeAddOrder(1, sym, Side::SELL, to_fixed(101.0), 10, ts++));
    EXPECT_EQ(engine.rejectedEvents(), 0);
    EXPECT_TRUE(book().hasOrder(1));
}

TEST_F(NewOrderTest, PartiallyFilledMakerCanStillBeCancelled) {
    send(1, Side::SELL, 100.0, 50);
    send(2, Side::BUY, 100.0, 20);
    engine.process(makeCancel(1, ts++));
    EXPECT_EQ(engine.rejectedEvents(), 0);
    EXPECT_FALSE(book().hasOrder(1));
}

// ---- Step 2: validation ----

TEST_F(NewOrderTest, UnregisteredSymbolIsRejectedNotThrown) {
    EXPECT_NO_THROW(engine.process(makeNewOrder(1, 99, Side::BUY, to_fixed(100.0), 10, ts++)));
    EXPECT_EQ(engine.rejectedEvents(), 1);
}

TEST_F(NewOrderTest, ZeroQtyIsRejected) {
    EXPECT_TRUE(send(1, Side::BUY, 100.0, 0).empty());
    EXPECT_EQ(engine.rejectedEvents(), 1);
    EXPECT_FALSE(book().hasOrder(1));
}

TEST_F(NewOrderTest, LimitPriceMustBePositive) {
    send(1, Side::BUY, 0.0, 10);
    send(2, Side::BUY, -5.0, 10);
    EXPECT_EQ(engine.rejectedEvents(), 2);
    EXPECT_FALSE(book().hasOrder(1));
    EXPECT_FALSE(book().hasOrder(2));
}

// IOC has a limit price too, so a bad price must not trade against a resting order.
TEST_F(NewOrderTest, IocPriceMustBePositive) {
    send(1, Side::BUY, 100.0, 50);
    EXPECT_TRUE(send(2, Side::SELL, 0.0, 50, OrderType::IOC).empty());
    EXPECT_EQ(engine.rejectedEvents(), 1);
    EXPECT_TRUE(book().hasOrder(1));
}

TEST_F(NewOrderTest, MarketOrderWithZeroPriceIsAccepted) {
    send(1, Side::SELL, 100.0, 50);
    EXPECT_EQ(send(2, Side::BUY, 0.0, 50, OrderType::MARKET).size(), 1u);
    EXPECT_EQ(engine.rejectedEvents(), 0);
}

TEST_F(NewOrderTest, DuplicateIdIsRejectedAndOriginalStays) {
    send(1, Side::BUY, 100.0, 50);
    send(1, Side::BUY, 100.0, 10);
    EXPECT_EQ(engine.rejectedEvents(), 1);
    EXPECT_EQ(book().getBestBid()->getRemaining(), 50u);

    engine.process(makeCancel(1, ts++));
    EXPECT_EQ(book().getBestBid(), nullptr);                // nothing left behind
}

TEST_F(NewOrderTest, DuplicateIdDoesNotTradeBeforeBeingRejected) {
    send(1, Side::BUY, 99.0, 50);
    send(2, Side::SELL, 100.0, 50);
    EXPECT_TRUE(send(1, Side::BUY, 100.0, 50).empty());     // would cross order 2
    EXPECT_EQ(engine.rejectedEvents(), 1);
    EXPECT_EQ(engine.totalTrades(), 0);
    ASSERT_NE(book().getBestAsk(), nullptr);
    EXPECT_EQ(book().getBestAsk()->getRemaining(), 50u);
}

TEST_F(NewOrderTest, DuplicateIdInAnotherSymbolIsRejected) {
    const SymbolId other = engine.registerSymbol("MSFT");
    send(1, Side::BUY, 100.0, 50);
    engine.process(makeNewOrder(1, other, Side::BUY, to_fixed(100.0), 50, ts++));
    EXPECT_EQ(engine.rejectedEvents(), 1);
    EXPECT_FALSE(engine.getBook(other)->hasOrder(1));
}
