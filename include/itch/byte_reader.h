#pragma once
#include <cstdint>

// Big-endian ("network byte order") readers for ITCH 5.0 fields.
// `p` points at the first (most significant) byte of the field. No alignment is assumed:
// ITCH fields sit at odd offsets, so read byte by byte rather than casting the pointer.

namespace itch {

// Each byte is cast to the result type BEFORE shifting. A uint8_t otherwise promotes to
// (signed, 32-bit) int: `p[0] << 24` can overflow into the sign bit, and a shift of 32 or
// more is undefined behaviour.

// 2-byte unsigned big-endian (stock locate, tracking number, frame length)
inline uint16_t readBE16(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint32_t>(p[0]) << 8) | p[1]);
}

// 4-byte unsigned big-endian (shares, price)
inline uint32_t readBE32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8)  |
            static_cast<uint32_t>(p[3]);
}

// 6-byte unsigned big-endian (timestamp: nanoseconds since midnight).
// Built from 2 + 4 bytes: an 8-byte load here would read past the field.
inline uint64_t readBE48(const uint8_t* p) {
    return (static_cast<uint64_t>(readBE16(p)) << 32) | readBE32(p + 2);
}

// 8-byte unsigned big-endian (order reference number, match number)
inline uint64_t readBE64(const uint8_t* p) {
    return (static_cast<uint64_t>(readBE32(p)) << 32) | readBE32(p + 4);
}

} // namespace itch
