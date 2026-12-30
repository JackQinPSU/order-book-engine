#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "event.h"
#include "itch/byte_reader.h"
#include "itch/file_reader.h"
#include "itch/messages.h"
#include "itch/parser.h"
#include "matching_engine.h"

// Spec for Phase 1: big-endian readers, ITCH message decoding, BinaryFILE framing.

// ---- readBE* (fixed byte arrays, no encoder) ----

TEST(ByteReaderTest, BE16) {
    const uint8_t b[] = {0x12, 0x34};
    EXPECT_EQ(itch::readBE16(b), 0x1234u);
}

TEST(ByteReaderTest, BE16HighBitIsNotSignExtended) {
    const uint8_t b[] = {0xFF, 0xFE};
    EXPECT_EQ(itch::readBE16(b), 0xFFFEu);
}

TEST(ByteReaderTest, BE32) {
    const uint8_t b[] = {0xDE, 0xAD, 0xBE, 0xEF};
    EXPECT_EQ(itch::readBE32(b), 0xDEADBEEFu);
}

TEST(ByteReaderTest, BE48) {
    const uint8_t b[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB};
    EXPECT_EQ(itch::readBE48(b), 0x0123456789ABull);
}

TEST(ByteReaderTest, BE48LargestTimestamp) {
    // 23:59:59.999999999 = 86'399'999'999'999 ns, needs all 6 bytes.
    const uint8_t b[] = {0x4E, 0x94, 0x91, 0x4E, 0xFF, 0xFF};
    EXPECT_EQ(itch::readBE48(b), 0x4E94914EFFFFull);
}

TEST(ByteReaderTest, BE64) {
    const uint8_t b[] = {0x80, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07};
    EXPECT_EQ(itch::readBE64(b), 0x8001020304050607ull);
}

TEST(ByteReaderTest, UnalignedPointer) {
    const uint8_t b[] = {0x00, 0xAA, 0xBB, 0xCC, 0xDD};
    EXPECT_EQ(itch::readBE32(b + 1), 0xAABBCCDDu);
}

// ---- Message builder for the parser tests ----
// Writes fields big-endian, the way Nasdaq puts them on the wire.

namespace {

class Msg {
public:
    Msg& u8(uint8_t v) { b_.push_back(v); return *this; }
    Msg& be(uint64_t v, int bytes) {
        for (int i = bytes - 1; i >= 0; --i) b_.push_back(static_cast<uint8_t>(v >> (8 * i)));
        return *this;
    }
    Msg& str(const std::string& s, size_t width) {
        for (size_t i = 0; i < width; ++i) b_.push_back(i < s.size() ? s[i] : ' ');
        return *this;
    }
    Msg& header(char type, uint16_t locate, uint64_t ts) {
        return u8(static_cast<uint8_t>(type)).be(locate, 2).be(0, 2).be(ts, 6);
    }
    const std::vector<uint8_t>& bytes() const { return b_; }

private:
    std::vector<uint8_t> b_;
};

std::vector<uint8_t> stockDirectory(uint16_t locate, const std::string& sym) {
    Msg m;
    m.header('R', locate, 0).str(sym, 8);
    while (m.bytes().size() < 39) m.u8(0);
    return m.bytes();
}

std::vector<uint8_t> addOrder(uint16_t locate, uint64_t ts, uint64_t ref, char side,
                              uint32_t shares, const std::string& sym, uint32_t price) {
    return Msg().header('A', locate, ts).be(ref, 8).u8(side).be(shares, 4).str(sym, 8)
                .be(price, 4).bytes();
}

std::vector<uint8_t> addOrderMpid(uint16_t locate, uint64_t ts, uint64_t ref, char side,
                                  uint32_t shares, const std::string& sym, uint32_t price) {
    return Msg().header('F', locate, ts).be(ref, 8).u8(side).be(shares, 4).str(sym, 8)
                .be(price, 4).str("GSCO", 4).bytes();
}

std::vector<uint8_t> executed(uint16_t locate, uint64_t ts, uint64_t ref, uint32_t shares) {
    return Msg().header('E', locate, ts).be(ref, 8).be(shares, 4).be(777, 8).bytes();
}

std::vector<uint8_t> executedPx(uint16_t locate, uint64_t ts, uint64_t ref, uint32_t shares,
                                uint32_t price) {
    return Msg().header('C', locate, ts).be(ref, 8).be(shares, 4).be(778, 8).u8('Y')
                .be(price, 4).bytes();
}

std::vector<uint8_t> cancel(uint16_t locate, uint64_t ts, uint64_t ref, uint32_t shares) {
    return Msg().header('X', locate, ts).be(ref, 8).be(shares, 4).bytes();
}

std::vector<uint8_t> del(uint16_t locate, uint64_t ts, uint64_t ref) {
    return Msg().header('D', locate, ts).be(ref, 8).bytes();
}

std::vector<uint8_t> replace(uint16_t locate, uint64_t ts, uint64_t old_ref, uint64_t new_ref,
                             uint32_t shares, uint32_t price) {
    return Msg().header('U', locate, ts).be(old_ref, 8).be(new_ref, 8).be(shares, 4)
                .be(price, 4).bytes();
}

} // namespace

// ---- Builder sanity: sizes must match the spec, independent of your code ----

TEST(ItchBuilderTest, SizesMatchSpec) {
    EXPECT_EQ(stockDirectory(1, "AAPL").size(), itch::messageSize('R'));
    EXPECT_EQ(addOrder(1, 0, 1, 'B', 1, "AAPL", 1).size(), itch::messageSize('A'));
    EXPECT_EQ(addOrderMpid(1, 0, 1, 'B', 1, "AAPL", 1).size(), itch::messageSize('F'));
    EXPECT_EQ(executed(1, 0, 1, 1).size(), itch::messageSize('E'));
    EXPECT_EQ(executedPx(1, 0, 1, 1, 1).size(), itch::messageSize('C'));
    EXPECT_EQ(cancel(1, 0, 1, 1).size(), itch::messageSize('X'));
    EXPECT_EQ(del(1, 0, 1).size(), itch::messageSize('D'));
    EXPECT_EQ(replace(1, 0, 1, 2, 1, 1).size(), itch::messageSize('U'));
}

// ---- Parser: one decoded event per message ----

class ItchParserTest : public ::testing::Test {
protected:
    ItchParserTest()
        : parser([this](std::string_view s) {
                     symbols.emplace_back(s);
                     return static_cast<SymbolId>(100 + symbols.size() - 1);
                 },
                 [this](const EngineEvent& e) { events.push_back(e); }) {}

    void feed(const std::vector<uint8_t>& m) { parser.onMessage(m.data(), m.size()); }

    // The single event the last message produced. Returns a zeroed event (so the field
    // checks fail instead of crashing) if there wasn't exactly one.
    const EngineEvent& only() {
        static const EngineEvent none{};
        EXPECT_EQ(events.size(), 1u) << "expected exactly one event";
        return events.size() == 1 ? events.back() : none;
    }

    std::vector<std::string> symbols;
    std::vector<EngineEvent> events;
    itch::Parser parser;
};

TEST_F(ItchParserTest, StockDirectoryTrimsPadding) {
    feed(stockDirectory(7, "AAPL"));
    ASSERT_EQ(symbols.size(), 1u);
    EXPECT_EQ(symbols[0], "AAPL");
    EXPECT_EQ(parser.stats().symbols, 1u);
    EXPECT_TRUE(events.empty());
}

TEST_F(ItchParserTest, AddOrderBuy) {
    feed(stockDirectory(7, "AAPL"));
    // 1'502'500 with 4 implied decimals = $150.25
    feed(addOrder(7, 34'200'000'000'000ull, 9001, 'B', 300, "AAPL", 1'502'500));

    const EngineEvent& e = only();
    EXPECT_EQ(e.type, EventType::ADD_ORDER);
    EXPECT_EQ(e.symbol_id, 100u);                 // the id our SymbolSink returned for locate 7
    EXPECT_EQ(e.order_id, 9001);
    EXPECT_EQ(e.side, Side::BUY);
    EXPECT_EQ(e.qty, 300u);
    EXPECT_EQ(e.price, to_fixed(150.25));         // ITCH and PRICE_SCALE are both 4 decimals
    EXPECT_EQ(e.timestamp, 34'200'000'000'000);   // 09:30:00 in ns since midnight
    EXPECT_EQ(e.order_type, OrderType::LIMIT);
}

TEST_F(ItchParserTest, AddOrderSell) {
    feed(stockDirectory(7, "AAPL"));
    feed(addOrder(7, 1, 9002, 'S', 10, "AAPL", 1'000'000));
    EXPECT_EQ(only().side, Side::SELL);
}

TEST_F(ItchParserTest, AddOrderMpidDecodesLikeAdd) {
    feed(stockDirectory(7, "AAPL"));
    feed(addOrderMpid(7, 5, 42, 'S', 75, "AAPL", 990'000));

    const EngineEvent& e = only();
    EXPECT_EQ(e.type, EventType::ADD_ORDER);
    EXPECT_EQ(e.order_id, 42);
    EXPECT_EQ(e.side, Side::SELL);
    EXPECT_EQ(e.qty, 75u);
    EXPECT_EQ(e.price, to_fixed(99.0));
    EXPECT_EQ(e.timestamp, 5);
}

TEST_F(ItchParserTest, AddOrderForUnknownLocateIsDropped) {
    feed(addOrder(3, 1, 1, 'B', 10, "MSFT", 1'000'000));   // no 'R' for locate 3
    EXPECT_TRUE(events.empty());
    EXPECT_EQ(parser.stats().unknown_locate, 1u);
}

TEST_F(ItchParserTest, LargeOrderReference) {
    feed(stockDirectory(7, "AAPL"));
    feed(addOrder(7, 1, 0x0000'0123'4567'89ABull, 'B', 1, "AAPL", 10'000));
    EXPECT_EQ(only().order_id, 0x0000'0123'4567'89ABll);
}

TEST_F(ItchParserTest, Executed) {
    feed(executed(7, 123, 9001, 40));
    const EngineEvent& e = only();
    EXPECT_EQ(e.type, EventType::EXECUTE_ORDER);
    EXPECT_EQ(e.order_id, 9001);
    EXPECT_EQ(e.qty, 40u);
    EXPECT_EQ(e.timestamp, 123);
}

TEST_F(ItchParserTest, ExecutedWithPrice) {
    feed(executedPx(7, 124, 9001, 25, 1'499'900));
    const EngineEvent& e = only();
    EXPECT_EQ(e.type, EventType::EXECUTE_WITH_PRICE);
    EXPECT_EQ(e.order_id, 9001);
    EXPECT_EQ(e.qty, 25u);
    EXPECT_EQ(e.price, to_fixed(149.99));
    EXPECT_EQ(e.timestamp, 124);
}

TEST_F(ItchParserTest, PartialCancel) {
    feed(cancel(7, 125, 9001, 60));
    const EngineEvent& e = only();
    EXPECT_EQ(e.type, EventType::PARTIAL_CANCEL);
    EXPECT_EQ(e.order_id, 9001);
    EXPECT_EQ(e.qty, 60u);
    EXPECT_EQ(e.timestamp, 125);
}

TEST_F(ItchParserTest, Delete) {
    feed(del(7, 126, 9001));
    const EngineEvent& e = only();
    EXPECT_EQ(e.type, EventType::CANCEL_ORDER);
    EXPECT_EQ(e.order_id, 9001);
    EXPECT_EQ(e.timestamp, 126);
}

TEST_F(ItchParserTest, Replace) {
    feed(replace(7, 127, 9001, 9100, 500, 1'510'000));
    const EngineEvent& e = only();
    EXPECT_EQ(e.type, EventType::REPLACE_ORDER);
    EXPECT_EQ(e.order_id, 9001);
    EXPECT_EQ(e.new_order_id, 9100);
    EXPECT_EQ(e.qty, 500u);
    EXPECT_EQ(e.price, to_fixed(151.0));
    EXPECT_EQ(e.timestamp, 127);
}

// ---- Parser: things that must not produce events (these pass before your code) ----

TEST_F(ItchParserTest, WrongLengthIsMalformed) {
    auto m = del(7, 1, 1);
    m.push_back(0);
    feed(m);
    EXPECT_TRUE(events.empty());
    EXPECT_EQ(parser.stats().malformed, 1u);
}

TEST_F(ItchParserTest, NonBookMessagesAreCountedNotEmitted) {
    std::vector<uint8_t> sys(itch::messageSize('S'), 0);
    sys[0] = 'S';
    feed(sys);
    std::vector<uint8_t> unknown = {'Z', 0, 0};
    feed(unknown);

    EXPECT_TRUE(events.empty());
    EXPECT_EQ(parser.stats().messages, 2u);
    EXPECT_EQ(parser.stats().by_type['S'], 1u);
    EXPECT_EQ(parser.stats().unknown_type, 1u);
}

// ---- Parser -> engine: a small session, end to end ----

TEST(ItchEndToEndTest, SessionLeavesExpectedBook) {
    MatchingEngine engine;
    int64_t phantom = 0;
    itch::Parser parser(
        [&](std::string_view s) { return engine.registerSymbol(std::string(s)); },
        [&](const EngineEvent& e) {
            auto t = engine.process(e);
            if (e.type == EventType::ADD_ORDER) phantom += static_cast<int64_t>(t.size());
        });
    auto feed = [&](const std::vector<uint8_t>& m) { parser.onMessage(m.data(), m.size()); };

    feed(stockDirectory(1, "AAPL"));
    feed(addOrder(1, 1, 10, 'B', 100, "AAPL", 1'000'000));   // bid 100 @ 100.00
    feed(addOrder(1, 2, 11, 'S', 50, "AAPL", 1'010'000));    // ask 50 @ 101.00
    feed(executed(1, 3, 10, 30));                            // bid -> 70
    feed(cancel(1, 4, 10, 20));                              // bid -> 50
    feed(replace(1, 5, 11, 12, 40, 1'005'000));              // ask is now id 12, 40 @ 100.50
    feed(del(1, 6, 999));                                    // unknown id: rejected, book unchanged

    OrderBook* book = engine.getBook("AAPL");
    ASSERT_NE(book, nullptr);
    ASSERT_NE(book->getBestBid(), nullptr);
    ASSERT_NE(book->getBestAsk(), nullptr);
    EXPECT_EQ(book->getBestBid()->getRemaining(), 50u);
    EXPECT_EQ(book->getBestAsk()->getOrderId(), 12);
    EXPECT_EQ(book->getBestAsk()->getPrice(), to_fixed(100.50));
    EXPECT_EQ(engine.totalTrades(), 1);                      // only the 'E'
    EXPECT_EQ(engine.rejectedEvents(), 1);                   // only the unknown delete
    EXPECT_EQ(phantom, 0);
}

// Seen in real data (MKD, 2019-12-30): while a stock is halted Nasdaq accepts orders but does
// not match, so the book may be crossed. The add must rest and both orders must stay deletable.
TEST(ItchEndToEndTest, CrossedAddsDuringHaltRestWithoutTrading) {
    MatchingEngine engine;
    itch::Parser parser(
        [&](std::string_view s) { return engine.registerSymbol(std::string(s)); },
        [&](const EngineEvent& e) { engine.process(e); });
    auto feed = [&](const std::vector<uint8_t>& m) { parser.onMessage(m.data(), m.size()); };

    feed(stockDirectory(1, "MKD"));
    feed(addOrder(1, 1, 10, 'B', 100, "MKD", 80'100));       // bid 100 @ 8.01
    feed(addOrder(1, 2, 11, 'S', 100, "MKD", 53'800));       // ask 100 @ 5.38: crosses

    OrderBook* book = engine.getBook("MKD");
    ASSERT_NE(book, nullptr);
    EXPECT_EQ(engine.totalTrades(), 0);
    EXPECT_TRUE(book->hasOrder(10));
    EXPECT_TRUE(book->hasOrder(11));

    feed(del(1, 3, 10));
    feed(del(1, 4, 11));
    EXPECT_EQ(engine.rejectedEvents(), 0);
    EXPECT_FALSE(book->hasOrder(10));
    EXPECT_FALSE(book->hasOrder(11));
}

// ---- FileReader: BinaryFILE framing ----

namespace {

std::string tempPath(const char* name) {
    return ::testing::TempDir() + name;
}

void writeFramed(const std::string& path, const std::vector<std::vector<uint8_t>>& msgs,
                 size_t drop_tail_bytes = 0) {
    std::vector<uint8_t> out;
    for (const auto& m : msgs) {
        out.push_back(static_cast<uint8_t>(m.size() >> 8));
        out.push_back(static_cast<uint8_t>(m.size()));
        out.insert(out.end(), m.begin(), m.end());
    }
    out.resize(out.size() - drop_tail_bytes);
    std::FILE* f = std::fopen(path.c_str(), "wb");
    ASSERT_NE(f, nullptr);
    std::fwrite(out.data(), 1, out.size(), f);
    std::fclose(f);
}

} // namespace

TEST(ItchFileReaderTest, MissingFileIsNotOk) {
    itch::FileReader r(tempPath("does_not_exist.itch"));
    EXPECT_FALSE(r.ok());
}

TEST(ItchFileReaderTest, ReadsEveryMessageAcrossBufferRefills) {
    // ~210 KB of 19-byte deletes with the smallest buffer: frames straddle the buffer end
    // many times. Each message carries its index as the order ref so order can be checked.
    std::vector<std::vector<uint8_t>> msgs;
    for (uint64_t i = 0; i < 10'000; ++i) msgs.push_back(del(1, i, i));
    const std::string path = tempPath("framing.itch");
    writeFramed(path, msgs);

    itch::FileReader r(path, itch::FileReader::kMinBuffer);
    ASSERT_TRUE(r.ok());
    itch::RawMessage m;
    uint64_t n = 0;
    while (r.next(m)) {
        ASSERT_EQ(m.len, 19u);
        ASSERT_EQ(m.data[0], 'D');
        ASSERT_EQ(itch::readBE64(m.data + 11), n);
        ++n;
    }
    EXPECT_EQ(n, 10'000u);
    EXPECT_FALSE(r.truncated());
    EXPECT_EQ(r.bytesConsumed(), 10'000u * 21u);
    std::remove(path.c_str());
}

TEST(ItchFileReaderTest, TruncatedFinalFrame) {
    const std::string path = tempPath("truncated.itch");
    writeFramed(path, {del(1, 0, 1), del(1, 0, 2)}, /*drop_tail_bytes=*/5);

    itch::FileReader r(path);
    itch::RawMessage m;
    EXPECT_TRUE(r.next(m));
    EXPECT_FALSE(r.next(m));
    EXPECT_TRUE(r.truncated());
    std::remove(path.c_str());
}
