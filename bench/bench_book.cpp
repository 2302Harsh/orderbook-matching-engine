#include <array>
#include <chrono>
#include <cstdio>
#include <vector>

#include <lob/order_book.hpp>

#include "timing.hpp"
#include "workload.hpp"

namespace {

struct Series {
    const char*                name;
    std::vector<std::uint64_t> ticks;
};

void report(Series& s, double ticks_per_ns, std::uint64_t overhead) {
    if (s.ticks.empty()) {
        return;
    }
    std::sort(s.ticks.begin(), s.ticks.end());

    auto ns_at = [&](double p) {
        std::size_t i = static_cast<std::size_t>(p / 100.0 * static_cast<double>(s.ticks.size()));
        if (i >= s.ticks.size()) {
            i = s.ticks.size() - 1;
        }
        const std::uint64_t t = s.ticks[i];
        return static_cast<double>(t > overhead ? t - overhead : 0) / ticks_per_ns;
    };

    std::printf("%-7s n=%-8zu p50=%6.0f  p90=%6.0f  p99=%7.0f  p99.9=%8.0f  max=%9.0f  (ns)\n",
                s.name, s.ticks.size(), ns_at(50), ns_at(90), ns_at(99),
                ns_at(99.9), ns_at(100));
}

}  // namespace

int main() {
    constexpr std::size_t kWarmup   = 200'000;
    constexpr std::size_t kMeasured = 1'000'000;
    constexpr std::uint64_t kSeed   = 42;

#ifndef NDEBUG
    std::printf("WARNING: this is not a Release build. Numbers are meaningless.\n");
#endif

    if (!bench::pin_to_core(1)) {
        std::printf("WARNING: could not pin to core 1\n");
    }

    const double        tpn      = bench::ticks_per_ns();
    const std::uint64_t overhead = bench::timer_overhead_ticks();
    std::printf("timer: %.3f ticks/ns, overhead %llu ticks (%.1f ns)\n\n", tpn,
                static_cast<unsigned long long>(overhead),
                static_cast<double>(overhead) / tpn);

    const std::vector<bench::Op> ops = bench::generate(kWarmup + kMeasured, kSeed);

    // ---------------- Run 1: per-operation latency ----------------
    {
        std::array<Series, 3> series{{{"add", {}}, {"cancel", {}}, {"modify", {}}}};
        for (auto& s : series) {
            s.ticks.reserve(kMeasured);
        }

        lob::OrderBook book;
        std::vector<lob::Trade> trades;
        trades.reserve(1024);
        std::size_t    sink = 0;

        for (std::size_t i = 0; i < kWarmup; ++i) {
            sink += bench::apply(book, ops[i], trades);
        }

        for (std::size_t i = kWarmup; i < kWarmup + kMeasured; ++i) {
            const bench::Op& op = ops[i];

            const std::uint64_t t0 = bench::now_begin();
            const std::size_t   r  = bench::apply(book, op, trades);
            const std::uint64_t t1 = bench::now_end();

            bench::do_not_optimize(r);
            series[static_cast<std::size_t>(op.kind)].ticks.push_back(t1 - t0);
            sink += r;
        }
        bench::do_not_optimize(sink);

        std::printf("LATENCY (after %zu warmup ops)\n", kWarmup);
        for (auto& s : series) {
            report(s, tpn, overhead);
        }
        std::printf("\nresting orders at end: %zu\n\n", book.order_count());
    }

    // ---------------- Run 2: throughput (no per-op timing) ----------------
    std::printf("THROUGHPUT (%zu ops, no per-op timing)\n", ops.size());
    for (int round = 1; round <= 3; ++round) {
        lob::OrderBook book;
        std::vector<lob::Trade> trades;
        trades.reserve(1024);
        std::size_t    sink = 0;

        const auto t0 = std::chrono::steady_clock::now();
        for (const bench::Op& op : ops) {
            sink += bench::apply(book, op, trades);
        }
        const auto t1 = std::chrono::steady_clock::now();
        bench::do_not_optimize(sink);

        const double secs = std::chrono::duration<double>(t1 - t0).count();
        std::printf("  run %d: %.3f s  ->  %.2f M ops/s\n", round, secs,
                    static_cast<double>(ops.size()) / secs / 1e6);
    }
    return 0;
}