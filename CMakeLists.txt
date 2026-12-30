cmake_minimum_required(VERSION 3.15)
project(OrderBookEngine)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)
FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG release-1.12.1
)
FetchContent_MakeAvailable(googletest)

set(ENGINE_SOURCES
    src/order.cpp
    src/book_side.cpp
    src/order_book.cpp
    src/trade.cpp
    src/matching_engine.cpp
)

# ITCH 5.0 decoding (depends only on event.h, not on the engine)
set(ITCH_SOURCES
    src/itch/parser.cpp
    src/itch/file_reader.cpp
)

# Main engine
add_executable(engine
    src/main.cpp
    ${ENGINE_SOURCES}
)
target_include_directories(engine PRIVATE include)

# Tests
enable_testing()

add_executable(tests
    tests/test_order.cpp
    tests/test_event.cpp
    tests/book_side_tests.cpp
    tests/test_execute.cpp
    tests/test_new_order.cpp
    tests/test_add.cpp
    tests/test_cancel.cpp
    tests/test_partial_cancel.cpp
    tests/test_replace.cpp
    tests/test_itch.cpp
    ${ENGINE_SOURCES}
    ${ITCH_SOURCES}
)
target_include_directories(tests PRIVATE include)
target_link_libraries(tests PRIVATE gtest_main)

add_test(NAME AllTests COMMAND $<TARGET_FILE:tests>)

# ITCH file replay: replay <file> [--max N] [--symbol SYM]
add_executable(replay
    tools/replay.cpp
    ${ENGINE_SOURCES}
    ${ITCH_SOURCES}
)
target_include_directories(replay PRIVATE include)

# Benchmark
add_executable(benchmark
    benchmarks/benchmark.cpp
    ${ENGINE_SOURCES}
)

target_include_directories(benchmark PRIVATE
    ${CMAKE_SOURCE_DIR}/include
)

# Benchmark writes its results here, regardless of which folder you run it from
target_compile_definitions(benchmark PRIVATE
    RESULTS_PATH="${CMAKE_SOURCE_DIR}/result.md"
    SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)