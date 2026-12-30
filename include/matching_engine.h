#ifndef MATCHING_ENGINE_H
#define MATCHING_ENGINE_H

#include "order_book.h"
#include "event.h"
#include "trade.h"

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class MatchingEngine {
public:
    MatchingEngine() = default;

    // Create the book for `symbol` (if new) and return its id. Idempotent.
    // Call this for every symbol before processing events.
    SymbolId registerSymbol(const std::string& symbol);

    // Process a single event. Returns any trades produced.
    std::vector<Trade> process(const EngineEvent& event);

    // Register a callback fired for every trade (e.g. for logging/market data)
    using TradeCallback = std::function<void(const Trade&)>;
    void onTrade(TradeCallback cb) { trade_cb_ = std::move(cb); }

    // Access a specific book (returns nullptr if not registered)
    OrderBook* getBook(SymbolId id);
    OrderBook* getBook(const std::string& symbol);

    // Print all books
    void printAll(int levels = 5) const;

    // Stats
    size_t numSymbols() const { return books_.size(); }
    int64_t totalTrades() const { return total_trades_; }
    // Events our book could not apply (e.g. ExecResult != OK). Non-zero means we may be out of sync.
    int64_t rejectedEvents() const { return rejected_events_; }

private:
    std::vector<Trade> handleNew(const EngineEvent& e);
    std::vector<Trade> handleAdd(const EngineEvent& e);
    std::vector<Trade> handleCancel(const EngineEvent& e);
    std::vector<Trade> handleModify(const EngineEvent& e);
    std::vector<Trade> handleExecute(const EngineEvent& e);
    std::vector<Trade> handlePartialCancel(const EngineEvent& e);
    std::vector<Trade> handleReplace(const EngineEvent& e);

    // Count trades and fire the callback for each.
    void publish(const std::vector<Trade>& trades);

    std::vector<std::unique_ptr<OrderBook>> books_;              // index = SymbolId
    std::unordered_map<std::string, SymbolId> symbol_ids_;       // name -> id
    std::unordered_map<int64_t, SymbolId> order_to_symbol_;      // O(1) cancel routing
    TradeCallback trade_cb_;
    int64_t total_trades_ = 0;
    int64_t rejected_events_ = 0;
};

#endif // MATCHING_ENGINE_H
