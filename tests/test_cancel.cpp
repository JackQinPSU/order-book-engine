#include <gtest/gtest.h>

#include "event.h"
#include "matching_engine.h"
#include "types.h"

// Spec for the CANCEL_ORDER path (ITCH 'D') in MatchingEngine.
class CancelTest : public ::testing::Test {
protected:
    void SetUp() override { sym = engine.registerSymbol("AAPL"); }

    MatchingEngine engine;
    SymbolId sym = 0;
    int64_t ts = 1;
};

TEST_F(CancelTest, KnownOrderIsRemovedWithoutReject) {
    engine.process(makeNewOrder(1, sym, Side::BUY, to_fixed(100.0), 50, ts++));
    EXPECT_TRUE(engine.process(makeCancel(1, ts++)).empty());
    EXPECT_FALSE(engine.getBook(sym)->hasOrder(1));
    EXPECT_EQ(engine.rejectedEvents(), 0);
}

TEST_F(CancelTest, UnknownOrderIsRejected) {
    EXPECT_TRUE(engine.process(makeCancel(999, ts++)).empty());
    EXPECT_EQ(engine.rejectedEvents(), 1);
}

TEST_F(CancelTest, SecondCancelOfSameOrderIsRejected) {
    engine.process(makeNewOrder(1, sym, Side::BUY, to_fixed(100.0), 50, ts++));
    engine.process(makeCancel(1, ts++));
    engine.process(makeCancel(1, ts++));
    EXPECT_EQ(engine.rejectedEvents(), 1);
}

// The engine still routes the id, but the book no longer has the order.
TEST_F(CancelTest, OrderMissingFromBookIsRejected) {
    engine.process(makeNewOrder(1, sym, Side::BUY, to_fixed(100.0), 50, ts++));
    ASSERT_TRUE(engine.getBook(sym)->cancelOrder(1));   // behind the engine's back
    engine.process(makeCancel(1, ts++));
    EXPECT_EQ(engine.rejectedEvents(), 1);
}
