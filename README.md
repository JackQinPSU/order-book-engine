# Order Book Engine

A C++17 limit order book and matching engine that simulates the core logic used in electronic trading systems. The engine supports multi-symbol order routing, price-time priority matching, order cancellation, trade generation, and unit testing with GoogleTest.

This project is designed to demonstrate low-level systems programming, data structure design, and event-driven order processing.

## Features

- Limit order book implementation in C++17
- Price-time priority matching
- Multi-symbol matching engine
- Bid and ask side book management
- FIFO order queues at each price level
- Fixed-point price representation to avoid floating-point precision errors
- O(1) order cancellation by order ID
- Trade generation after successful matches
- Nasdaq ITCH 5.0 binary file decoding and replay (`replay` tool)
- Feed-driven updates from ITCH: adds (`A`, `F`), executions (`E`, `C`), partial cancels (`X`), deletes (`D`) and replaces (`U`)
- Feed errors handled with return codes and a reject counter, not exceptions
- Callback support for trade events
- Unit tests with GoogleTest
- CMake-based build system

## Architecture

```
      EngineEvent (flat 48-byte struct)
            |
            v
    MatchingEngine::process()
            |
            v
      OrderBook per symbol (indexed by SymbolId)
            |
     -----------------
     |               |
   BidSide         AskSide
     |               |
 price levels    price levels
 FIFO queues     FIFO queues
```

Every command is one `EngineEvent`: a plain, trivially copyable struct built with factory functions such as `makeNewOrder`, `makeCancel` and `makeExecute`. Fields an event type doesn't use stay zero. Plain data means events can later be `memcpy`'d through a lock-free ring buffer between threads.

The matching engine routes each event to the correct OrderBook. Symbols are registered up front with `registerSymbol`, which returns a dense `SymbolId`, so routing is a vector index rather than a string lookup. Each OrderBook owns a bid side and an ask side. Incoming orders are matched against the opposite side of the book using price-time priority.

## Core Components

### Order

Represents an individual order in the system.

Stores:

- Order ID
- Symbol
- Side: buy or sell
- Price
- Quantity
- Filled quantity
- Timestamp
- Order type

### BookSide

Represents one side of the order book.

For example:

- Bid side for buy orders
- Ask side for sell orders

Orders are stored by price level, and each price level contains a FIFO queue of orders.

```cpp
std::map<Price, std::list<std::shared_ptr<Order>>>        // price levels
std::unordered_map<OrderId, {level iterator, list iterator}>  // handle per order
```

The queue is a `std::list` rather than a `std::deque` because list iterators stay valid when other elements are inserted or erased. Each resting order keeps a handle (its level and its node in the list), so a cancel from the middle of a queue is O(1).

The best price is selected differently depending on the side:

- Best bid: highest buy price
- Best ask: lowest sell price

### OrderBook

Represents the full order book for a single trading symbol.

Responsibilities:

- Add new orders
- Match incoming orders against the opposite side
- Generate trades
- Cancel resting orders
- Apply exchange-reported updates without re-matching: `restOrder`, `executeOrder`, `reduceOrder`, `replaceOrder`
- Track order IDs within the book

### MatchingEngine

Top-level engine that handles incoming events.

Responsibilities:

- Route events to the correct symbol book
- Create books for registered symbols
- Track order ID to symbol mappings
- Return generated trades
- Trigger trade callbacks
- Count rejected feed events (`rejectedEvents()`)

### Trade

Represents an executed trade between an incoming aggressor order and a resting maker order.

Stores:

- Trade ID
- Symbol
- Taker (aggressor) order ID, and the taker's side
- Maker (resting) order ID
- Execution price
- Execution quantity
- Timestamp

For executions reported by a feed, the taker is unknown, so `taker_order_id` is 0.

## Order Lookup: Three Index Tables

Cancels and executions arrive with only an order ID. The engine finds the order through three O(1) hash lookups, one per layer:

```
order_id
   │  MatchingEngine::order_to_symbol_   → which book?  (AAPL, MSFT, ...)
   ▼
OrderBook
   │  OrderBook::order_side_             → which side?  (bids_ / asks_)
   ▼
BookSide
   │  BookSide::orders_                  → exact node in the price-level queue
   ▼
Order
```

An order is registered in all three tables only when it actually rests on the book (a LIMIT order with quantity left after matching). Every path that removes a resting order (cancel, full fill by an incoming order, full execution reported by the feed) must remove it from all three. If one table is missed, the layers disagree about which orders exist.

### Why three tables instead of one

**Why it is split:** each class is self-contained. `BookSide` and `OrderBook` can be used and unit-tested on their own, without a `MatchingEngine` above them.

**What it costs:**

- **Speed:** three hash lookups (and potential cache misses) per cancel or execution.
- **Memory:** each resting order's ID is stored three times.
- **Correctness risk:** three pieces of state must stay in sync on every add and remove.

**What production engines often do instead:** a single map `order_id → Order*`, where the order itself carries its symbol, side, price and its links in the price-level queue, so one lookup finds everything. Nasdaq ITCH order reference numbers are mostly increasing, so the map can even be a `std::vector` indexed by ID, with no hashing at all.

**Decision:** keep the layered design while correctness is the priority. Revisit it when replaying a full day of ITCH data. If benchmarks show the lookups are a bottleneck, merge them into a single table. Measure first, then optimize.

## Two Modes: Exchange and Mirror

The engine plays two roles, and they are kept separate on purpose.

**Exchange mode:** orders come to us and we decide what happens. `NEW_ORDER` and `MODIFY_ORDER` run the matching loop and can produce trades.

**Mirror mode:** an exchange has already decided, and we copy the result into our book from its market-data feed. These events never run the matching loop, because the exchange already did the matching. If our book thinks a replaced order now crosses the spread, our copy is the one that's wrong; inventing trades would make it worse.

| ITCH 5.0 message | EventType | Book method | Effect |
|---|---|---|---|
| `A` / `F` Add Order | `ADD_ORDER` | `restOrder` | rest a new order, even if it crosses the book |
| `E` Order Executed | `EXECUTE_ORDER` | `executeOrder` | resting order traded at its own price |
| `C` Executed With Price | `EXECUTE_WITH_PRICE` | `executeOrder` | as `E`, but the trade prints at the exchange's price (e.g. opening/closing cross) |
| `X` Order Cancel | `PARTIAL_CANCEL` | `reduceOrder` | shrink by N shares in place, keeps queue priority; removes the order if N = remaining |
| `D` Order Delete | `CANCEL_ORDER` | `cancelOrder` | remove the whole order |
| `U` Order Replace | `REPLACE_ORDER` | `replaceOrder` | old ID removed, new ID rests at the new price/size at the back of the queue |

Why `X` is not just a modify: the feed reports a *change* ("N shares cancelled") with no price, and a modify takes a new price and total. A modify can also re-match and throws on bad input; a feed update must never trade and must never crash the engine.

### Feed errors

A feed event that doesn't fit our book (unknown order ID, cancelling more shares than remain, an add or replace whose new ID already exists) means our copy has drifted from the exchange's. Mirror-mode book methods return an `ExecResult` (`OK`, `UNKNOWN_ORDER`, `BAD_QTY`, `DUPLICATE_ID`) instead of throwing, and leave the book unchanged on any non-OK result. The engine counts these in `rejectedEvents()`; a non-zero count is the signal to resynchronize. The book reports the problem (mechanism), and the engine decides what to do about it (policy).

## Findings From Real Data

Replaying real Nasdaq data (2019-12-30) exposed two bugs that the hand-written tests had missed.

**Full day, after the fixes** (268,744,780 messages, 8.25 GB):

| Check | Result |
|---|---|
| Malformed / unknown messages | 0 |
| Phantom trades (trades the exchange did not report) | 0 |
| Rejected events | 0 |
| Trades in our engine vs. `E` + `C` messages in the feed | 5,822,741 vs. 5,822,741 |
| Throughput (single thread, including file reading) | about 591,000 messages/s (455 s) |
| Peak memory | about 1 GB |

Throughput is one run on a desktop PC. The first 5.1 million messages alone ran at about 1.75 million messages/s, so the engine slows down over the day; the cause has not been profiled yet.

**Before and after**, on the first 5.1 million messages, where the bugs were found:

| Check | Before | After |
|---|---|---|
| Malformed / unknown messages | 0 | 0 |
| Phantom trades (trades the exchange did not report) | 51 | 0 |
| Rejected events | 2 | 0 |
| Trades in our engine vs. `E` messages in the feed | 25,768 vs. 25,717 | 25,717 vs. 25,717 |

### 1. A halted stock can have a crossed book

**Symptom:** our engine produced 51 trades that Nasdaq never reported.

**Cause:** all 51 were in two stocks, PNRL and MKD, while they were halted (ITCH `H` message, state `H`). During a halt Nasdaq accepts orders but does not match them, so a bid can sit above an ask. For example, at 08:43:44 a sell order in MKD was added at $5.38 while a buy order was resting at $8.01. Adds were going through `NEW_ORDER`, which matches first, so we invented trades and removed orders that were still live at the exchange.

**Fix:** ITCH adds now use a separate `ADD_ORDER` event and `OrderBook::restOrder`, which never matches. The feed reports real trades with `E` and `C`; a mirror book must not work them out for itself. `NEW_ORDER` still matches, for exchange mode.

### 2. Missed deletes were silent

**Symptom:** none, which was the problem. A delete for an unknown order was ignored and not counted, so a book that had drifted could still report 0 rejects.

**Fix:** `handleCancel` now counts these in `rejectedEvents()`. This was fixed just before the replay, and both rejects in the "Before" column are deletes of orders that bug 1 had wrongly removed. Without this fix they would not have shown up.

**Takeaway:** the unit tests only covered cases we had thought of. The regression test for bug 1 is `ItchEndToEndTest.CrossedAddsDuringHaltRestWithoutTrading`.

## Matching Logic

The engine uses price-time priority.

A buy order matches against the best available ask when:

buy price >= best ask price

A sell order matches against the best available bid when:

sell price <= best bid price

The trade price is the price of the resting order already in the book.

Example:

Resting sell order:
SELL 100 shares of AAPL @ 150.00

Incoming buy order:
BUY 50 shares of AAPL @ 151.00

Result:
Trade executes for 50 shares @ 150.00

The resting order's price is used because it was already available in the book.

## Example

```cpp
#include "matching_engine.h"
#include "event.h"
#include "types.h"

#include <iostream>

int main() {
    MatchingEngine engine;
    const SymbolId aapl = engine.registerSymbol("AAPL");

    engine.onTrade([](const Trade& trade) {
        trade.print();
    });

    //                    id  symbol  side        price             qty  timestamp
    engine.process(makeNewOrder(1, aapl, Side::SELL, to_fixed(150.00), 100, 1000));
    auto trades = engine.process(
                   makeNewOrder(2, aapl, Side::BUY,  to_fixed(151.00), 50,  1001));

    std::cout << "Trades generated: " << trades.size() << std::endl;

    return 0;
}
```

Expected result:

Trades generated: 1

The buy order crosses the resting sell order, producing a trade for 50 shares at 150.00.

## Fixed-Point Prices

Prices are represented as fixed-point integers instead of floating-point numbers.

For example:

Price price = to_fixed(150.25);

This avoids precision issues like:

0.1 + 0.2 != 0.3

which can happen with floating-point arithmetic.

Use:

to_fixed(150.25)

to convert a decimal price into the internal format.

Use:

to_double(price)

to convert an internal price back to a readable decimal value.

## Build Instructions

### Prerequisites

- C++17-compatible compiler
- CMake
- GoogleTest

GoogleTest is downloaded automatically by CMake (`FetchContent`), so it doesn't need to be installed.

### Build

```
cmake -S . -B build
cmake --build build --config Release
```

`--config` matters for multi-config generators such as Visual Studio; single-config generators (Make, Ninja) use `-DCMAKE_BUILD_TYPE=Release` at configure time instead.

### Run Tests

Run the test binary directly to see each test:

```
build/Debug/tests          # Visual Studio: build\Debug\tests.exe
build/Debug/tests --gtest_filter=ReplaceTest.*
```

or through CTest (reports the whole suite as one result):

```
ctest --test-dir build -C Debug
```

### Replay an ITCH File

Download a sample day from https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/ and decompress it (several GB), then:

```
build/Release/replay <file> [--max N] [--symbol AAPL] [--levels 5]
```

It prints message counts, throughput, phantom trades and rejected events. The last two should be 0.

### Run the Benchmark

```
build/Release/benchmark
```

Always benchmark a Release build. Each run appends a row to `result.md`, tagged with the commit hash.

## Project Structure

order-book-engine/
├── include/
│   ├── book_side.h
│   ├── event.h
│   ├── itch/                     # byte reader, message sizes, parser, file reader
│   ├── matching_engine.h
│   ├── order.h
│   ├── order_book.h
│   ├── trade.h
│   └── types.h
│
├── src/
│   ├── book_side.cpp
│   ├── itch/                     # parser.cpp, file_reader.cpp
│   ├── matching_engine.cpp
│   ├── order.cpp
│   ├── order_book.cpp
│   └── trade.cpp
│
├── tests/
│   ├── book_side_tests.cpp
│   ├── test_add.cpp              # ITCH A and F
│   ├── test_cancel.cpp           # ITCH D
│   ├── test_event.cpp
│   ├── test_execute.cpp          # ITCH E and C
│   ├── test_itch.cpp             # decoder, file reader, end to end
│   ├── test_order.cpp
│   ├── test_partial_cancel.cpp   # ITCH X
│   └── test_replace.cpp          # ITCH U
│
├── benchmarks/
│   └── benchmark.cpp
│
├── tools/
│   └── replay.cpp                # ITCH file replay
│
├── CMakeLists.txt
├── result.md                     # benchmark history
└── README.md

## Current Limitations

Known limitations:

- Single-threaded: events are processed one at a time on the calling thread
- Feed input is ITCH files only, not a live feed; one full day has been replayed so far
- `modifyOrder` (exchange mode) throws on invalid input instead of returning a code, and has no dedicated tests
- ITCH's "printable" flag on `C` messages is ignored, so non-printable executions still count as trades
- Orders are heap-allocated `shared_ptr`s; full-day replay throughput drops to about a third of its early rate, and allocation is one suspect

## Roadmap

1. **ITCH file replay (done):** a full trading day replays with no rejects. Next: profile the full-day slowdown.
2. **SPSC ring buffer:** a lock-free single-producer single-consumer queue to pass events between threads.
3. **Three-thread pipeline:** feed decoder → engine → output, with cross-thread latency measurement and gap detection (missed messages mark the book stale).
4. **Live feed (optional):** a crypto exchange's L3 feed, since live ITCH isn't available to individuals.
5. **Symbol sharding:** split symbols across engine threads.

## Benchmarks

`benchmarks/benchmark.cpp` measures throughput and per-operation latency percentiles (p50 / p99 / p99.9 / max) for two workloads: a mixed add/match/cancel workload with prices spread over 1-1000, and a deep-queue workload with thousands of orders per price level. Results are recorded in `result.md`.

## Why This Project Matters

Matching engines are the core infrastructure behind electronic exchanges. They must process orders quickly, maintain correct price-time priority, generate executions, and keep the order book in a consistent state.

This project demonstrates:

- Data structure design
- Event-driven architecture
- Systems programming in C++
- Financial market mechanics
- Unit testing
- Careful handling of price precision
- Separation of engine, book, event, and trade logic

## Technologies Used

- C++17
- CMake
- GoogleTest
- STL containers including std::map, std::list, and std::unordered_map

## License

This project is for educational and portfolio purposes.