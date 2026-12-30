#include "matching_engine.h"
#include <iostream>
#include <stdexcept>

SymbolId MatchingEngine::registerSymbol(const std::string& symbol) {
    auto it = symbol_ids_.find(symbol);
    if (it != symbol_ids_.end()) return it->second;

    const auto id = static_cast<SymbolId>(books_.size());
    books_.push_back(std::make_unique<OrderBook>(symbol));
    symbol_ids_.emplace(symbol, id);
    return id;
}

std::vector<Trade> MatchingEngine::process(const EngineEvent& e) {
    switch (e.type) {
        case EventType::NEW_ORDER:     return handleNew(e);
        case EventType::CANCEL_ORDER:  return handleCancel(e);
        case EventType::MODIFY_ORDER:  return handleModify(e);
        case EventType::EXECUTE_ORDER: return handleExecute(e);
        case EventType::PARTIAL_CANCEL: return handlePartialCancel(e);
        case EventType::EXECUTE_WITH_PRICE: return handleExecute(e);  // same path, price override
        case EventType::REPLACE_ORDER: return handleReplace(e);
        case EventType::ADD_ORDER:     return handleAdd(e);
    }
    throw std::runtime_error("Unhandled event type in MatchingEngine::process");
}

std::vector<Trade> MatchingEngine::handleNew(const EngineEvent& e) {
    OrderBook* book = getBook(e.symbol_id);

    // Reject invalid orders here, before addOrder can trade or change the book.
    // the book could not be found
    if (!book) {
        ++rejected_events_;
        return {};
    }

    // the order quantity is 0
    if (e.qty == 0) {
        ++rejected_events_;
        return {};
    }

    // LIMIT and IOC need a positive price; MARKET ignores its price
    if (e.order_type != OrderType::MARKET && e.price <= 0) {
        ++rejected_events_;
        return {};
    }

    // the id is already resting, in this book or another one
    if (order_to_symbol_.count(e.order_id)) {
        ++rejected_events_;
        return {};
    }

    auto order = std::make_shared<Order>(
        e.order_id, book->getSymbol(), e.side, e.price, e.qty, e.timestamp, e.order_type);

    auto trades = book->addOrder(order);

    // Makers this order filled completely have left the book: drop their ids too.
    for (const auto& t : trades) {
        if (!book->hasOrder(t.maker_order_id)) {
            order_to_symbol_.erase(t.maker_order_id);
        }
    }

    // Track resting orders so cancel can find the right book in O(1).
    // Orders that were fully matched immediately are never rested, so skip them.
    if (!order->isFilled() && order->getOrderType() == OrderType::LIMIT) {
        order_to_symbol_[e.order_id] = e.symbol_id;
    }

    publish(trades);
    return trades;
}

std::vector<Trade> MatchingEngine::handleAdd(const EngineEvent& e) {
    // Feed-driven, so bad input is counted, not thrown. The id must be new in every book.
    OrderBook* book = getBook(e.symbol_id);
    if (!book || order_to_symbol_.count(e.order_id) ||
        book->restOrder(e.order_id, e.side, e.price, e.qty, e.timestamp) != ExecResult::OK) {
        ++rejected_events_;
        return {};
    }

    order_to_symbol_[e.order_id] = e.symbol_id;
    return {};
}

std::vector<Trade> MatchingEngine::handleCancel(const EngineEvent& e) {
    auto it = order_to_symbol_.find(e.order_id);
    if (it == order_to_symbol_.end()) {  // unknown or already gone
        ++rejected_events_;
        return {};
    }

    const SymbolId sym = it->second;
    order_to_symbol_.erase(it);  // remove regardless — order is leaving the book

    OrderBook* book = getBook(sym);
    if (!book || !book->cancelOrder(e.order_id)) {
        ++rejected_events_;
    }
    return {};
}

std::vector<Trade> MatchingEngine::handleModify(const EngineEvent& e) {
    auto it = order_to_symbol_.find(e.order_id);
    if (it == order_to_symbol_.end()) return {};

    OrderBook* book = getBook(it->second);
    if (!book) {
        order_to_symbol_.erase(it);
        return {};
    }

    auto trades = book->modifyOrder(e.order_id, e.price, e.qty, e.timestamp);

    // A modify can cross the spread and fill makers too.
    for (const auto& t : trades) {
        if (!book->hasOrder(t.maker_order_id)) {
            order_to_symbol_.erase(t.maker_order_id);
        }
    }

    if (!book->hasOrder(e.order_id)) {
        order_to_symbol_.erase(e.order_id);
    }

    publish(trades);
    return trades;
}

std::vector<Trade> MatchingEngine::handleExecute(const EngineEvent& e) {
    auto it = order_to_symbol_.find(e.order_id);
    if (it == order_to_symbol_.end()) {             // If we cannot find the order
        ++rejected_events_;                         // We add to rejected_events count 
        return {};                                  // And return empty trade 
    };

    const SymbolId sym = it->second;
    OrderBook* book = getBook(sym);

    if (!book) {                                    // null check 
        ++rejected_events_;
        return {};      
    };

    Trade t;

    auto res = book->executeOrder(e.order_id, e.qty, e.timestamp, t);

    if (res != ExecResult::OK) {
        ++rejected_events_;
        return {};
    };

    if (!book->hasOrder(e.order_id)) {              // If we cannot find the order_id in book,
        order_to_symbol_.erase(it);                 // Order was filled, remove on order_to_symbol.
    };

    if (e.type == EventType::EXECUTE_WITH_PRICE) {  // ITCH 'C': trade printed at the
        t.price = to_double(e.price);               // exchange's price, not the order's
    }

    std::vector<Trade> trade{t};                    // Put trade inside a vector, since some events produce many trades. 
    publish(trade);     

    return trade;
}

std::vector<Trade> MatchingEngine::handlePartialCancel(const EngineEvent& e) {
    // ITCH 'X'. Same shape as handleExecute, but no trade:
    auto it = order_to_symbol_.find(e.order_id);
    if (it == order_to_symbol_.end())  {
        ++rejected_events_;                         // reject (++rejected_events_) on unknown order or non-OK reduceOrder,
        return {};
    };
    
    const SymbolId sym = it->second;
    OrderBook* book = getBook(sym);

    if (!book) {
        rejected_events_++;
        return {};
    };

    auto res = book->reduceOrder(e.order_id, e.qty);    // get result from reduceOrder

    if (res != ExecResult::OK) {
        ++rejected_events_;
        return {};
    }

    if (!book->hasOrder(e.order_id)) {
        order_to_symbol_.erase(it);
        return {};
    }
    // drop from order_to_symbol_ if the order left the book, always return {}.

    return {};
}

std::vector<Trade> MatchingEngine::handleReplace(const EngineEvent& e) {
    auto it = order_to_symbol_.find(e.order_id);
    if (it == order_to_symbol_.end()) {
        ++rejected_events_;
        return {};
    }

    // The new id must not already be resting anywhere, in this book or another one.
    if (e.new_order_id != e.order_id && order_to_symbol_.count(e.new_order_id)) {
        ++rejected_events_;
        return {};
    }

    const SymbolId sym = it->second;
    OrderBook* book = getBook(sym);
    if (!book) {
        ++rejected_events_;
        return {};
    }

    auto res = book->replaceOrder(e.order_id, e.new_order_id, e.price, e.qty, e.timestamp);
    if (res != ExecResult::OK) {
        ++rejected_events_;
        return {};
    }

    order_to_symbol_.erase(it);
    order_to_symbol_[e.new_order_id] = sym;
    return {};
}

void MatchingEngine::publish(const std::vector<Trade>& trades) {
    for (const auto& t : trades) {
        ++total_trades_;
        if (trade_cb_) trade_cb_(t);
    }
}

OrderBook* MatchingEngine::getBook(SymbolId id) {
    return (id < books_.size()) ? books_[id].get() : nullptr;
}

OrderBook* MatchingEngine::getBook(const std::string& symbol) {
    auto it = symbol_ids_.find(symbol);
    return (it != symbol_ids_.end()) ? getBook(it->second) : nullptr;
}

void MatchingEngine::printAll(int levels) const {
    for (const auto& book : books_) {
        book->print(levels);
        std::cout << "\n";
    }
}
