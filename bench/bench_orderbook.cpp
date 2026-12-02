// Throughput benchmarks: v0 (OrderBook) vs v1 (FastOrderBook) on identical order flow.
#include <benchmark/benchmark.h>

#include <algorithm>

#include "workload.hpp"

using namespace ob;
using namespace ob::bench;

namespace {

constexpr std::size_t kOps = 200'000;

template <class Book>
Book fresh() {
    if constexpr (std::is_same_v<Book, OrderBook>)
        return make_v0();
    else
        return make_v1();
}

template <class Book>
void BM_AddPassive(benchmark::State& state) {
    const auto ops = passive_adds(kOps);
    for (auto _ : state) {
        state.PauseTiming();
        auto book = fresh<Book>();
        state.ResumeTiming();
        std::uint64_t sink = 0;
        for (const Op& op : ops) sink += apply(book, op);
        benchmark::DoNotOptimize(sink);
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations() * kOps));
}

template <class Book>
void BM_CancelAll(benchmark::State& state) {
    const auto adds = passive_adds(kOps);
    std::vector<OrderId> ids;
    for (const Op& op : adds) ids.push_back(op.id);
    std::shuffle(ids.begin(), ids.end(), std::mt19937_64(3));
    for (auto _ : state) {
        state.PauseTiming();
        auto book = fresh<Book>();
        for (const Op& op : adds) apply(book, op);
        state.ResumeTiming();
        std::uint64_t sink = 0;
        for (OrderId id : ids) sink += book.cancel(id);
        benchmark::DoNotOptimize(sink);
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations() * kOps));
}

template <class Book>
void BM_Mixed(benchmark::State& state) {
    const auto ops = mixed(kOps);
    for (auto _ : state) {
        state.PauseTiming();
        auto book = fresh<Book>();
        state.ResumeTiming();
        std::uint64_t sink = 0;
        for (const Op& op : ops) sink += apply(book, op);
        benchmark::DoNotOptimize(sink);
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations() * kOps));
}

}  // namespace

BENCHMARK(BM_AddPassive<OrderBook>)->Name("AddPassive/v0")->Unit(benchmark::kMillisecond);
BENCHMARK(BM_AddPassive<FastOrderBook>)->Name("AddPassive/v1")->Unit(benchmark::kMillisecond);
BENCHMARK(BM_CancelAll<OrderBook>)->Name("CancelAll/v0")->Unit(benchmark::kMillisecond);
BENCHMARK(BM_CancelAll<FastOrderBook>)->Name("CancelAll/v1")->Unit(benchmark::kMillisecond);
BENCHMARK(BM_Mixed<OrderBook>)->Name("Mixed/v0")->Unit(benchmark::kMillisecond);
BENCHMARK(BM_Mixed<FastOrderBook>)->Name("Mixed/v1")->Unit(benchmark::kMillisecond);

BENCHMARK_MAIN();
