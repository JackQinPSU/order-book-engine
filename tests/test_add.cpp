#include <gtest/gtest.h>

#include "event.h"
#include "matching_engine.h"
#include "types.h"

// Spec for OrderBook::restOrder and the ADD_ORDER path (ITCH 'A' / 'F') in MatchingEngine.
class AddTest : public ::testing::Test {
protected:
    void SetUp() override { sym = engine.registerSymbol("AAPL"); }

    void add(int64_t id, Side side, double px, Quantity qty) {
        EXPECT_TRUE(engine.process(makeAddOrder(id, sym, side, to_fixed(px), qty, ts++)).empty());
    }
    OrderBook& book() { return *engine.getBook(sym); }

    MatchingEngine engine;
    SymbolId sym = 0;
    int64_t ts = 1;
};

TEST_F(AddTest, CrossingAddRestsAndBookStaysCrossed) {
    add(1, Side::BUY, 101.0, 50);
    add(2, Side::SELL, 100.0, 30);
    EXPECT_EQ(engine.totalTrades(), 0);
    EXPECT_EQ(engine.rejectedEvents(), 0);
    EXPECT_EQ(book().getBestBid()->getRemaining(), 50u);
    EXPECT_EQ(book().getBestAsk()->getRemaining(), 30u);
}

TEST_F(AddTest, SamePriceKeepsArrivalOrder) {
    add(1, Side::BUY, 100.0, 10);
    add(2, Side::BUY, 100.0, 10);
    EXPECT_EQ(book().getBestBid()->getOrderId(), 1);
}

TEST_F(AddTest, DuplicateIdIsRejectedAndOriginalStays) {
    add(1, Side::BUY, 100.0, 50);
    add(1, Side::SELL, 105.0, 10);
    EXPECT_EQ(engine.rejectedEvents(), 1);
    EXPECT_EQ(book().getBestBid()->getRemaining(), 50u);
    EXPECT_EQ(book().getBestAsk(), nullptr);
}

TEST_F(AddTest, DuplicateIdInAnotherSymbolIsRejected) {
    const SymbolId other = engine.registerSymbol("MSFT");
    add(1, Side::BUY, 100.0, 50);
    engine.process(makeAddOrder(1, other, Side::BUY, to_fixed(100.0), 50, ts++));
    EXPECT_EQ(engine.rejectedEvents(), 1);
    EXPECT_FALSE(engine.getBook(other)->hasOrder(1));
}

TEST_F(AddTest, ZeroQtyIsRejected) {
    add(1, Side::BUY, 100.0, 0);
    EXPECT_EQ(engine.rejectedEvents(), 1);
    EXPECT_FALSE(book().hasOrder(1));
}

TEST_F(AddTest, UnregisteredSymbolIsRejectedNotThrown) {
    EXPECT_NO_THROW(engine.process(makeAddOrder(1, 99, Side::BUY, to_fixed(100.0), 10, ts++)));
    EXPECT_EQ(engine.rejectedEvents(), 1);
}

// Exchange mode is unchanged: a client order still matches.
TEST_F(AddTest, NewOrderStillMatchesAgainstAddedOrder) {
    add(1, Side::SELL, 100.0, 50);
    auto trades = engine.process(makeNewOrder(2, sym, Side::BUY, to_fixed(100.0), 50, ts++));
    EXPECT_EQ(trades.size(), 1u);
}
