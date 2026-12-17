cmake_minimum_required(VERSION 3.16)
cmake_policy(SET CMP0135 NEW)
project(orderbook LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(LOB_SANITIZE "Build with AddressSanitizer + UBSan" OFF)
if(LOB_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

option(LOB_TSAN "Build with ThreadSanitizer (not combinable with LOB_SANITIZE)" OFF)
if(LOB_TSAN)
  add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
  add_link_options(-fsanitize=thread)
endif()

add_library(lob src/order_book.cpp)
target_include_directories(lob PUBLIC include)
target_compile_options(lob PUBLIC -Wall -Wextra -Wpedantic)

add_executable(demo src/main.cpp)
target_link_libraries(demo PRIVATE lob)

# ---- tests ----
include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz
)
FetchContent_MakeAvailable(googletest)

enable_testing()
add_executable(tests tests/test_order_book.cpp tests/test_fuzz.cpp tests/test_bitmap.cpp tests/test_itch.cpp tests/test_spsc.cpp)
target_link_libraries(tests PRIVATE lob GTest::gtest_main Threads::Threads)
target_include_directories(tests PRIVATE bench tests)

include(GoogleTest)
gtest_discover_tests(tests)

# ---- benchmarks ----
add_executable(bench_book bench/bench_book.cpp)
target_link_libraries(bench_book PRIVATE lob)

add_executable(bench_perf bench/bench_perf.cpp)
target_link_libraries(bench_perf PRIVATE lob)

add_executable(replay bench/replay.cpp)
target_link_libraries(replay PRIVATE lob)

add_executable(gen_itch tools/gen_itch.cpp)
target_include_directories(gen_itch PRIVATE tests)

add_executable(bench_spsc bench/bench_spsc.cpp)
target_link_libraries(bench_spsc PRIVATE lob Threads::Threads)

add_executable(bench_pipeline bench/pipeline.cpp)
target_link_libraries(bench_pipeline PRIVATE lob Threads::Threads)