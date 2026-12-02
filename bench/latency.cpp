// Per-operation latency distribution on the mixed workload, timed with the TSC.
// Usage: ./latency [ops]   (pin it for stable numbers: taskset -c 2 ./latency)
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "workload.hpp"

#if defined(__x86_64__)
#include <x86intrin.h>
static inline std::uint64_t ticks() {
    unsigned aux;
    return __rdtscp(&aux);
}
#else
static inline std::uint64_t ticks() {
    return static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
}
#endif

using namespace ob;
using namespace ob::bench;

namespace {

double ns_per_tick() {
#if defined(__x86_64__)
    const auto t0 = std::chrono::steady_clock::now();
    const std::uint64_t c0 = ticks();
    while (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(200)) {
    }
    const std::uint64_t c1 = ticks();
    const auto ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    return ns / static_cast<double>(c1 - c0);
#else
    return 1.0;
#endif
}

template <class Book>
std::uint64_t run(const char* name, Book book, const std::vector<Op>& ops, double scale) {
    std::vector<std::uint64_t> samples(ops.size());
    std::uint64_t sink = 0;
    for (std::size_t i = 0; i < ops.size(); ++i) {
        const std::uint64_t t0 = ticks();
        sink += apply(book, ops[i]);
        samples[i] = ticks() - t0;
    }
    std::sort(samples.begin(), samples.end());
    auto pct = [&](double p) {
        const auto idx =
            std::min(samples.size() - 1, static_cast<std::size_t>(p * static_cast<double>(samples.size())));
        return static_cast<double>(samples[idx]) * scale;
    };
    std::printf("%-4s %8.0f %8.0f %8.0f %8.0f %10.0f   (checksum %llu)\n", name, pct(0.50), pct(0.90), pct(0.99),
                pct(0.999), static_cast<double>(samples.back()) * scale, static_cast<unsigned long long>(sink));
    return sink;
}

}  // namespace

int main(int argc, char** argv) {
    const std::size_t n = argc > 1 ? std::stoul(argv[1]) : 1'000'000;
    const auto ops = mixed(n);
    const double scale = ns_per_tick();
    std::printf("mixed workload, %zu ops, latency per op in ns (includes timer overhead)\n", n);
    std::printf("book  p50      p90      p99      p99.9    max\n");
    const auto v0 = run("v0", make_v0(), ops, scale);
    const auto v1 = run("v1", make_v1(), ops, scale);
    if (v0 != v1) {
        std::fprintf(stderr, "checksum mismatch: v1 probably hit its %u-order capacity; use fewer ops\n", kMaxOrders);
        return 1;
    }
}
