#ifndef ORDER_BOOK_H
#define ORDER_BOOK_H

#include "book_side.h"
#include "order.h"
#include "trade.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

// Outcome of applying an exchange-reported execution to our copy of the book.
enum class ExecResult : uint8_t {
    OK,             // applied; `out` holds the trade
    UNKNOWN_ORDER,  // order_id not resting here (missed its add, or joined the feed late)
    BAD_QTY,        // qty == 0 or qty > remaining: our book disagrees with the exchange
    DUPLICATE_ID    // the new order id is already resting: our book disagrees
};

class OrderBook {
public:
    explicit OrderBook(std::string symbol);

    // Add a new order to this symbol's book. Matches first, rests remainder.
    std::vector<Trade> addOrder(const std::shared_ptr<Order>& order);

    // Cancel by id (only works for orders currently resting in this book)
    bool cancelOrder(int64_t order_id);

    const std::string& getSymbol() const { return symbol_; }

    // Best orders (may be nullptr if that side is empty, or needs cleaning)
    std::shared_ptr<Order> getBestBid();
    std::shared_ptr<Order> getBestAsk();

    // Spread (returns 0.0 if one side missing)
    double getSpread();

    // Check if order_id exists on this side
    bool hasOrder(int64_t order_id) const;

    // Print both sides
    void print(int levels = 5) const;

    std::vector<Trade> modifyOrder(
    int64_t order_id,
    Price new_price,
    Quantity new_qty,
    int64_t timestamp
    );

    // Apply an add reported by an exchange feed (ITCH 'A' / 'F'): rest the order as is.
    // Does NOT run matchIncoming, even if the book becomes crossed: that is legal while a
    // stock is halted. On any non-OK result the book is unchanged.
    ExecResult restOrder(OrderId order_id, Side side, Price price, Quantity qty,
                         Timestamp timestamp);

    // Apply an execution reported by an exchange feed (e.g. ITCH 'E') to one specific
    // resting order. The exchange already matched it, so this does NOT run matchIncoming.
    // On OK, writes the trade to `out`. On any other result the book and `out` are unchanged.
    ExecResult executeOrder(int64_t order_id, Quantity qty, int64_t timestamp, Trade& out);

    // Apply a partial cancel reported by an exchange feed (ITCH 'X'): shrink a resting order
    // by `qty` shares IN PLACE, so it keeps its queue position. No trade is produced.
    // qty == remaining removes the order. qty == 0 or qty > remaining -> BAD_QTY, book unchanged.
    ExecResult reduceOrder(int64_t order_id, Quantity qty);

    // Apply a replace reported by an exchange feed (ITCH 'U'): remove `old_id` and rest
    // `new_id` on the same side at new_price/new_qty, at the back of its level's queue.
    // Like executeOrder, this mirrors what the exchange already did, so it does NOT run
    // matchIncoming. Checks everything before changing anything: on any non-OK result
    // the book is unchanged.
    ExecResult replaceOrder(OrderId old_id, OrderId new_id, Price new_price,
                            Quantity new_qty, Timestamp timestamp);

private:
    std::string symbol_;
    BookSide bids_;
    BookSide asks_;

    // For cancel routing inside this symbol book
    std::unordered_map<int64_t, Side> order_side_; // order_id -> Side::BUY or Side::SELL

    // Per-book trade counter (optional; you can also move this to MatchingEngine)
    int64_t trade_counter_;

    // Core matching loop: incoming vs opposite
    std::vector<Trade> matchIncoming(const std::shared_ptr<Order>& incoming, BookSide& opposite);

    // Trade record helper
    Trade makeTrade(const std::shared_ptr<Order>& buy,
                    const std::shared_ptr<Order>& sell,
                    Price price,
                    Quantity qty);
};

#endif