cmake_minimum_required(VERSION 3.20)
project(orderbook VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ORDERBOOK_BUILD_TESTS "Build unit tests" ON)
option(ORDERBOOK_BUILD_BENCH "Build benchmarks (fetches Google Benchmark)" OFF)
option(ORDERBOOK_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

if(ORDERBOOK_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

add_library(orderbook src/orderbook.cpp src/fast_orderbook.cpp)
target_include_directories(orderbook PUBLIC include)
target_compile_options(orderbook PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Werror)

add_executable(demo src/demo.cpp)
target_link_libraries(demo PRIVATE orderbook)

if(ORDERBOOK_BUILD_TESTS)
  include(FetchContent)
  FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(googletest)

  enable_testing()
  add_executable(orderbook_tests tests/orderbook_test.cpp tests/reference_test.cpp)
  target_link_libraries(orderbook_tests PRIVATE orderbook GTest::gtest_main)
  include(GoogleTest)
  gtest_discover_tests(orderbook_tests)

  # Separate binary: it replaces the global operator new to count allocations.
  add_executable(no_alloc_tests tests/no_alloc_test.cpp)
  target_link_libraries(no_alloc_tests PRIVATE orderbook GTest::gtest_main)
  gtest_discover_tests(no_alloc_tests)
endif()

if(ORDERBOOK_BUILD_BENCH)
  include(FetchContent)
  FetchContent_Declare(
    benchmark
    URL https://github.com/google/benchmark/archive/refs/tags/v1.8.3.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(benchmark)

  add_executable(bench_orderbook bench/bench_orderbook.cpp)
  target_link_libraries(bench_orderbook PRIVATE orderbook benchmark::benchmark)
  add_executable(latency bench/latency.cpp)
  target_link_libraries(latency PRIVATE orderbook)
endif()
