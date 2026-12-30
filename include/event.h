#ifndef EVENT_H
#define EVENT_H

#include <chrono>
#include <cstdint>
#include <type_traits>
#include "types.h"

enum class EventType : uint8_t {
    NEW_ORDER,           // client order: match first, rest the remainder (not ITCH)
    CANCEL_ORDER,        // ITCH 'D': remove the whole order
    MODIFY_ORDER,        // client-side change (engine acting as the exchange, not ITCH)
    EXECUTE_ORDER,       // ITCH 'E': resting order traded at its own price
    PARTIAL_CANCEL,      // ITCH 'X': reduce a resting order by qty, keeps queue priority
    EXECUTE_WITH_PRICE,  // ITCH 'C': resting order traded at a price other than its own
    REPLACE_ORDER,       // ITCH 'U': old order gone, new order id rests at new price/qty
    ADD_ORDER            // ITCH 'A' / 'F': already resting at the exchange, never matched here
};

// One flat event type for every command the engine accepts.
struct EngineEvent {
    EventType type;
    Side side;
    OrderType order_type;
    SymbolId symbol_id;
    OrderId order_id;
    Price price;
    Quantity qty;
    Timestamp timestamp;
    OrderId new_order_id;   // REPLACE_ORDER only: the id the order continues under
};

static_assert(std::is_trivially_copyable_v<EngineEvent>,
              "EngineEvent must be memcpy-able so it can go through a ring buffer");
static_assert(std::is_standard_layout_v<EngineEvent>, "EngineEvent must be plain data");
static_assert(sizeof(EngineEvent) == 48, "EngineEvent layout changed: check padding");
static_assert(sizeof(EngineEvent) <= 64, "EngineEvent should fit in one cache line");

// ---- Factories: fields an event type doesn't use stay zero ----

inline EngineEvent makeNewOrder(OrderId order_id, SymbolId symbol_id, Side side, Price price,
                                Quantity qty, Timestamp timestamp,
                                OrderType order_type = OrderType::LIMIT) {
    EngineEvent e{};
    e.type       = EventType::NEW_ORDER;
    e.order_id   = order_id;
    e.symbol_id  = symbol_id;
    e.side       = side;
    e.price      = price;
    e.qty        = qty;
    e.timestamp  = timestamp;
    e.order_type = order_type;
    return e;
}

// Exchange reported a new resting order (ITCH 'A' / 'F').
inline EngineEvent makeAddOrder(OrderId order_id, SymbolId symbol_id, Side side, Price price,
                                Quantity qty, Timestamp timestamp) {
    EngineEvent e = makeNewOrder(order_id, symbol_id, side, price, qty, timestamp);
    e.type = EventType::ADD_ORDER;
    return e;
}

inline EngineEvent makeCancel(OrderId order_id, Timestamp timestamp) {
    EngineEvent e{};
    e.type      = EventType::CANCEL_ORDER;
    e.order_id  = order_id;
    e.timestamp = timestamp;
    return e;
}

inline EngineEvent makeModify(OrderId order_id, Price new_price, Quantity new_qty,
                              Timestamp timestamp) {
    EngineEvent e{};
    e.type      = EventType::MODIFY_ORDER;
    e.order_id  = order_id;
    e.price     = new_price;
    e.qty       = new_qty;
    e.timestamp = timestamp;
    return e;
}

// Exchange reported that resting order `order_id` traded `qty` (ITCH 'E').
inline EngineEvent makeExecute(OrderId order_id, Quantity qty, Timestamp timestamp) {
    EngineEvent e{};
    e.type      = EventType::EXECUTE_ORDER;
    e.order_id  = order_id;
    e.qty       = qty;
    e.timestamp = timestamp;
    return e;
}

// Exchange reported that resting order `order_id` cancelled `qty` of its shares (ITCH 'X').
inline EngineEvent makePartialCancel(OrderId order_id, Quantity qty, Timestamp timestamp) {
    EngineEvent e{};
    e.type      = EventType::PARTIAL_CANCEL;
    e.order_id  = order_id;
    e.qty       = qty;
    e.timestamp = timestamp;
    return e;
}

// Exchange reported that resting order `order_id` traded `qty` at `exec_price`, which can
// differ from the order's own price, e.g. in an opening/closing cross (ITCH 'C').
inline EngineEvent makeExecuteWithPrice(OrderId order_id, Quantity qty, Price exec_price,
                                        Timestamp timestamp) {
    EngineEvent e{};
    e.type      = EventType::EXECUTE_WITH_PRICE;
    e.order_id  = order_id;
    e.qty       = qty;
    e.price     = exec_price;
    e.timestamp = timestamp;
    return e;
}

// Exchange reported that `old_id` was replaced by `new_id` resting at new_price/new_qty
// (ITCH 'U'). Same side and symbol; the new order goes to the back of the queue.
inline EngineEvent makeReplace(OrderId old_id, OrderId new_id, Price new_price,
                               Quantity new_qty, Timestamp timestamp) {
    EngineEvent e{};
    e.type         = EventType::REPLACE_ORDER;
    e.order_id     = old_id;
    e.new_order_id = new_id;
    e.price        = new_price;
    e.qty          = new_qty;
    e.timestamp    = timestamp;
    return e;
}

inline int64_t getCurrentTimestamp() {
    using namespace std::chrono;
    return duration_cast<microseconds>(system_clock::now().time_since_epoch()).count();
}

#endif // EVENT_H
