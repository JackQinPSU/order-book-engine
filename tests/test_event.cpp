#include <gtest/gtest.h>
#include "event.h"
#include "types.h"

TEST(EventTest, CreateNewOrderEvent) {
    int64_t ts = getCurrentTimestamp();
    EngineEvent e = makeNewOrder(1, 7, Side::BUY, to_fixed(150.50), 100, ts);

    EXPECT_EQ(e.type, EventType::NEW_ORDER);
    EXPECT_EQ(e.order_id, 1);
    EXPECT_EQ(e.symbol_id, 7u);
    EXPECT_EQ(e.side, Side::BUY);
    EXPECT_DOUBLE_EQ(to_double(e.price), 150.50);
    EXPECT_EQ(e.qty, 100);
    EXPECT_EQ(e.timestamp, ts);
    EXPECT_EQ(e.order_type, OrderType::LIMIT);
}

TEST(EventTest, CreateCancelEvent) {
    int64_t ts = getCurrentTimestamp();
    EngineEvent e = makeCancel(42, ts);

    EXPECT_EQ(e.type, EventType::CANCEL_ORDER);
    EXPECT_EQ(e.order_id, 42);
    EXPECT_EQ(e.timestamp, ts);
}

TEST(EventTest, CreateExecuteEvent) {
    EngineEvent e = makeExecute(9, 30, 123);

    EXPECT_EQ(e.type, EventType::EXECUTE_ORDER);
    EXPECT_EQ(e.order_id, 9);
    EXPECT_EQ(e.qty, 30);
    EXPECT_EQ(e.timestamp, 123);
}

TEST(EventTest, QuantityHoldsFullItchShareRange) {
    const Quantity max_shares = UINT32_MAX;  // largest value an ITCH 4-byte share field can carry
    EngineEvent e = makeNewOrder(1, 0, Side::SELL, to_fixed(1.0), max_shares, 0);
    EXPECT_EQ(e.qty, max_shares);
}

TEST(EventTest, CreateExecuteWithPriceEvent) {
    EngineEvent e = makeExecuteWithPrice(9, 30, to_fixed(12.34), 123);

    EXPECT_EQ(e.type, EventType::EXECUTE_WITH_PRICE);
    EXPECT_EQ(e.order_id, 9);
    EXPECT_EQ(e.qty, 30u);
    EXPECT_EQ(e.price, to_fixed(12.34));
    EXPECT_EQ(e.timestamp, 123);
}

TEST(EventTest, CreateReplaceEvent) {
    EngineEvent e = makeReplace(5, 6, to_fixed(50.0), 200, 77);

    EXPECT_EQ(e.type, EventType::REPLACE_ORDER);
    EXPECT_EQ(e.order_id, 5);
    EXPECT_EQ(e.new_order_id, 6);
    EXPECT_EQ(e.price, to_fixed(50.0));
    EXPECT_EQ(e.qty, 200u);
    EXPECT_EQ(e.timestamp, 77);
}

TEST(EventTest, UnusedFieldsAreZero) {
    EngineEvent e = makeExecute(1, 1, 1);
    EXPECT_EQ(e.new_order_id, 0);
    EXPECT_EQ(e.price, 0);
}
