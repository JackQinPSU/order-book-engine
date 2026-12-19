#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

#include "event.h"
#include "types.h"

namespace itch {

struct ParserStats {
    uint64_t messages = 0;                  // every message seen, any type
    std::array<uint64_t, 256> by_type{};    // count per type byte
    uint64_t events = 0;                    // EngineEvents emitted
    uint64_t symbols = 0;                   // 'R' messages registered
    uint64_t unknown_locate = 0;            // order message for a locate with no 'R' before it
    uint64_t malformed = 0;                 // known type with the wrong length, or empty
    uint64_t unknown_type = 0;              // type byte not in ITCH 5.0
};

// Turns raw ITCH 5.0 messages into EngineEvents. Knows nothing about the engine:
// it hands events to `on_event` and new symbols to `on_symbol`, so later phases can
// point those at a ring buffer instead of calling the engine directly.
class Parser {
public:
    // Called once per 'R' message. Returns the SymbolId to use for that stock locate.
    using SymbolSink = std::function<SymbolId(std::string_view symbol)>;
    // Called once per book-changing message.
    using EventSink  = std::function<void(const EngineEvent&)>;

    Parser(SymbolSink on_symbol, EventSink on_event);

    // One framed message: msg[0] is the type byte, len is the whole message length.
    void onMessage(const uint8_t* msg, size_t len);

    const ParserStats& stats() const { return stats_; }

private:
    // 'R': record stock_locate -> SymbolId.
    void handleStockDirectory(const uint8_t* msg);

    // A/F/E/C/X/D/U -> one EngineEvent. Length is already checked against messageSize().
    // Returns false if no event should be emitted (e.g. unknown stock locate).
    bool decodeOrderMessage(const uint8_t* msg, EngineEvent& out);

    // Look up the SymbolId for a stock locate. Counts unknown_locate and returns false
    // if no 'R' message has mapped it.
    bool symbolFor(uint16_t locate, SymbolId& out);

    static constexpr SymbolId kNoSymbol = UINT32_MAX;

    SymbolSink on_symbol_;
    EventSink on_event_;
    std::vector<SymbolId> locate_to_symbol_;   // index = stock locate (max 65535)
    ParserStats stats_;
};

} // namespace itch
