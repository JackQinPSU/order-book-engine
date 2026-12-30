// Replays a Nasdaq ITCH 5.0 BinaryFILE through the matching engine in mirror mode.
//
//   replay <file> [--max N] [--symbol AAPL] [--levels 5]
//
// Path of one message:
//   FileReader::next  ->  Parser::onMessage  ->  EngineEvent  ->  MatchingEngine::process
//   (framing)             (decode)                                (apply to book)

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>

#include "event.h"
#include "itch/file_reader.h"
#include "itch/parser.h"
#include "matching_engine.h"

namespace {

const char* eventName(EventType t) {
    switch (t) {
        case EventType::NEW_ORDER:          return "NEW_ORDER";
        case EventType::CANCEL_ORDER:       return "CANCEL_ORDER";
        case EventType::MODIFY_ORDER:       return "MODIFY_ORDER";
        case EventType::EXECUTE_ORDER:      return "EXECUTE_ORDER";
        case EventType::PARTIAL_CANCEL:     return "PARTIAL_CANCEL";
        case EventType::EXECUTE_WITH_PRICE: return "EXECUTE_WITH_PRICE";
        case EventType::REPLACE_ORDER:      return "REPLACE_ORDER";
        case EventType::ADD_ORDER:          return "ADD_ORDER";
    }
    return "?";
}

void usage() {
    std::cerr << "usage: replay <itch-file> [--max N] [--symbol SYM] [--levels N]\n"
                 "  The file must be uncompressed (gzip -dk file.gz).\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        usage();
        return 1;
    }

    const std::string path = argv[1];
    uint64_t max_messages = UINT64_MAX;
    std::string show_symbol;
    int levels = 5;

    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--max" && i + 1 < argc)         max_messages = std::strtoull(argv[++i], nullptr, 10);
        else if (arg == "--symbol" && i + 1 < argc) show_symbol = argv[++i];
        else if (arg == "--levels" && i + 1 < argc) levels = std::atoi(argv[++i]);
        else {
            usage();
            return 1;
        }
    }

    itch::FileReader reader(path);
    if (!reader.ok()) {
        std::cerr << "cannot open " << path << "\n";
        return 1;
    }

    MatchingEngine engine;

    std::array<uint64_t, 8> events_by_type{};
    uint64_t phantom_trades = 0;   // trades from anything but 'E'/'C': should be 0 in mirror mode

    itch::Parser parser(
        [&](std::string_view sym) { return engine.registerSymbol(std::string(sym)); },
        [&](const EngineEvent& e) {
            ++events_by_type[static_cast<size_t>(e.type)];
            auto trades = engine.process(e);
            if (e.type != EventType::EXECUTE_ORDER && e.type != EventType::EXECUTE_WITH_PRICE) {
                phantom_trades += trades.size();
            }
        });

    const auto start = std::chrono::steady_clock::now();

    itch::RawMessage m;
    uint64_t n = 0;
    while (n < max_messages && reader.next(m)) {
        parser.onMessage(m.data, m.len);
        if (++n % 50'000'000 == 0) {
            std::cerr << "  " << n / 1'000'000 << "M messages...\n";
        }
    }

    const auto end = std::chrono::steady_clock::now();
    const double secs = std::chrono::duration<double>(end - start).count();
    const auto& st = parser.stats();

    std::cout << "=== ITCH replay: " << path << " ===\n";
    std::cout << "messages        " << st.messages << "\n";
    std::cout << "bytes           " << reader.bytesConsumed() << "\n";
    std::cout << "seconds         " << secs << "\n";
    std::cout << "messages/sec    " << (secs > 0 ? st.messages / secs : 0) << "\n";
    if (reader.truncated()) std::cout << "WARNING: file ends mid-message\n";

    std::cout << "\n-- messages by type --\n";
    for (int t = 0; t < 256; ++t) {
        if (st.by_type[t]) std::cout << "  " << static_cast<char>(t) << "  " << st.by_type[t] << "\n";
    }

    std::cout << "\n-- parser --\n";
    std::cout << "symbols         " << st.symbols << "\n";
    std::cout << "events emitted  " << st.events << "\n";
    std::cout << "unknown locate  " << st.unknown_locate << "\n";
    std::cout << "malformed       " << st.malformed << "\n";
    std::cout << "unknown type    " << st.unknown_type << "\n";

    std::cout << "\n-- engine --\n";
    for (size_t t = 0; t < events_by_type.size(); ++t) {
        if (events_by_type[t]) {
            std::cout << "  " << eventName(static_cast<EventType>(t)) << "  " << events_by_type[t] << "\n";
        }
    }
    std::cout << "books           " << engine.numSymbols() << "\n";
    std::cout << "trades          " << engine.totalTrades() << "\n";
    std::cout << "phantom trades  " << phantom_trades << "   (trades the exchange did not report; should be 0)\n";
    std::cout << "rejected events " << engine.rejectedEvents() << "   (our book disagreed with the feed; should be 0)\n";

    if (!show_symbol.empty()) {
        std::cout << "\n";
        if (OrderBook* book = engine.getBook(show_symbol)) book->print(levels);
        else std::cout << "symbol " << show_symbol << " not in the directory\n";
    }
    return 0;
}
