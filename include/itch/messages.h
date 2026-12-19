#pragma once
#include <cstddef>
#include <cstdint>

// Nasdaq TotalView-ITCH 5.0: message type codes and total sizes (type byte included).
// Every message starts with the same 11-byte header:
//
//   offset 0  type            1 byte   ASCII letter
//   offset 1  stock_locate    2 bytes  per-day symbol index, assigned by 'R' messages
//   offset 3  tracking_number 2 bytes  Nasdaq internal, unused here
//   offset 5  timestamp       6 bytes  nanoseconds since midnight
//
// Field layouts after the header are in the spec; the decoder in parser.cpp works out
// the offsets.

namespace itch {

constexpr size_t kOffType      = 0;
constexpr size_t kOffLocate    = 1;
constexpr size_t kOffTracking  = 3;
constexpr size_t kOffTimestamp = 5;
constexpr size_t kHeaderSize   = 11;

// Messages that change our book.
constexpr uint8_t kAddOrder          = 'A';  // 36
constexpr uint8_t kAddOrderMpid      = 'F';  // 40: 'A' + 4-byte attribution
constexpr uint8_t kOrderExecuted     = 'E';  // 31
constexpr uint8_t kOrderExecutedPx   = 'C';  // 36
constexpr uint8_t kOrderCancel       = 'X';  // 23
constexpr uint8_t kOrderDelete       = 'D';  // 19
constexpr uint8_t kOrderReplace      = 'U';  // 35

// Setup: maps stock_locate -> symbol name.
constexpr uint8_t kStockDirectory    = 'R';  // 39

// Expected total length for a type, or 0 for types we don't know.
// Lengths are fixed per type in ITCH 5.0, so a mismatch means the framing is broken.
constexpr size_t messageSize(uint8_t type) {
    switch (type) {
        case 'S': return 12;   // system event
        case 'R': return 39;   // stock directory
        case 'H': return 25;   // stock trading action (halt / resume)
        case 'Y': return 20;   // Reg SHO restriction
        case 'L': return 26;   // market participant position
        case 'V': return 35;   // MWCB decline level
        case 'W': return 12;   // MWCB status
        case 'K': return 28;   // IPO quoting period update
        case 'J': return 35;   // LULD auction collar
        case 'h': return 21;   // operational halt
        case 'A': return 36;   // add order
        case 'F': return 40;   // add order with MPID
        case 'E': return 31;   // order executed
        case 'C': return 36;   // order executed with price
        case 'X': return 23;   // order cancel (partial)
        case 'D': return 19;   // order delete
        case 'U': return 35;   // order replace
        case 'P': return 44;   // trade, non-cross (hidden order executed; no book change)
        case 'Q': return 40;   // cross trade
        case 'B': return 19;   // broken trade
        case 'I': return 50;   // NOII (imbalance)
        case 'N': return 20;   // retail price improvement indicator
        case 'O': return 48;   // direct listing with capital raise
        default:  return 0;
    }
}

} // namespace itch
