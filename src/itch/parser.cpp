#include "itch/parser.h"

#include <utility>

#include "itch/byte_reader.h"
#include "itch/messages.h"

namespace itch {

Parser::Parser(SymbolSink on_symbol, EventSink on_event)
    : on_symbol_(std::move(on_symbol)),
      on_event_(std::move(on_event)),
      locate_to_symbol_(65536, kNoSymbol) {}

void Parser::onMessage(const uint8_t* msg, size_t len) {
    ++stats_.messages;
    if (len == 0) {
        ++stats_.malformed;
        return;
    }

    const uint8_t type = msg[kOffType];
    ++stats_.by_type[type];

    const size_t expected = messageSize(type);
    if (expected == 0) {
        ++stats_.unknown_type;
        return;
    }
    if (len != expected) {
        ++stats_.malformed;
        return;
    }

    switch (type) {
        case kStockDirectory:
            handleStockDirectory(msg);
            return;

        case kAddOrder:
        case kAddOrderMpid:
        case kOrderExecuted:
        case kOrderExecutedPx:
        case kOrderCancel:
        case kOrderDelete:
        case kOrderReplace: {
            EngineEvent e{};
            if (decodeOrderMessage(msg, e)) {
                ++stats_.events;
                on_event_(e);
            }
            return;
        }

        default:
            return;  // valid ITCH, but doesn't change the order book
    }
}

void Parser::handleStockDirectory(const uint8_t* msg) {
    const uint16_t locate = readBE16(msg + kOffLocate);

    // Stock: 8 ASCII bytes at offset 11, right-padded with spaces.
    const char* name = reinterpret_cast<const char*>(msg + kHeaderSize);
    size_t n = 8;
    while (n > 0 && name[n - 1] == ' ') --n;

    locate_to_symbol_[locate] = on_symbol_(std::string_view(name, n));
    ++stats_.symbols;
}

bool Parser::symbolFor(uint16_t locate, SymbolId& out) {
    out = locate_to_symbol_[locate];
    if (out == kNoSymbol) {
        ++stats_.unknown_locate;
        return false;
    }
    return true;
}

bool Parser::decodeOrderMessage(const uint8_t* msg, EngineEvent& out) {
    // Common to all seven types: header timestamp, then the order reference at offset 11.
    const auto ts  = static_cast<Timestamp>(readBE48(msg + kOffTimestamp));
    const auto ref = static_cast<OrderId>(readBE64(msg + kHeaderSize));

    switch (msg[kOffType]) {
        // ref 11 | side 19 | shares 20 | stock 24 | price 32 | ('F' only: MPID 36, ignored)
        case kAddOrder:
        case kAddOrderMpid: {
            SymbolId sym;
            if (!symbolFor(readBE16(msg + kOffLocate), sym)) return false;

            Side side;
            if (msg[19] == 'B')      side = Side::BUY;
            else if (msg[19] == 'S') side = Side::SELL;
            else {                          // never guess a side from a corrupt byte
                ++stats_.malformed;
                return false;
            }
            // ITCH prices have 4 implied decimals, same as PRICE_SCALE: no conversion.
            out = makeNewOrder(ref, sym, side, readBE32(msg + 32), readBE32(msg + 20), ts);
            return true;
        }

        // The rest carry no side or symbol name: the engine finds the order by its ref.

        // ref 11 | shares 19 | match number 23
        case kOrderExecuted:
            out = makeExecute(ref, readBE32(msg + 19), ts);
            return true;

        // ref 11 | shares 19 | match number 23 | printable 31 | price 32
        // `printable` is ignored: 'N' still reduces the book, it only must not be counted
        // in traded volume (the shares are reported again in a bulk print).
        case kOrderExecutedPx:
            out = makeExecuteWithPrice(ref, readBE32(msg + 19), readBE32(msg + 32), ts);
            return true;

        // ref 11 | shares 19 (the amount REMOVED, not the amount left)
        case kOrderCancel:
            out = makePartialCancel(ref, readBE32(msg + 19), ts);
            return true;

        // ref 11
        case kOrderDelete:
            out = makeCancel(ref, ts);
            return true;

        // old ref 11 | new ref 19 | shares 27 (new total) | price 31
        case kOrderReplace:
            out = makeReplace(ref, static_cast<OrderId>(readBE64(msg + 19)),
                              readBE32(msg + 31), readBE32(msg + 27), ts);
            return true;

        default:
            return false;
    }
}

} // namespace itch
