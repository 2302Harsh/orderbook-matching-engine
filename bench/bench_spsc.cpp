
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

#include <lob/spsc_queue.hpp>

#include "timing.hpp"

int main(int argc, char** argv) {
    const int core_a = argc > 1 ? std::atoi(argv[1]) : 1;
    const int core_b = argc > 2 ? std::atoi(argv[2]) : 2;

#ifndef NDEBUG
    std::printf("WARNING: this is not a Release build. Numbers are meaningless.\n");
#endif

    // ---------------- throughput: one-way stream of 8-byte messages ----------
    {
        constexpr std::uint64_t kN = 50'000'000;
        auto          q   = std::make_unique<lob::SpscQueue<std::uint64_t, (1u << 16)>>();
        std::uint64_t bad = 0;

        std::thread consumer([&] {
            bench::pin_to_core(core_b);
            std::uint64_t v = 0;
            for (std::uint64_t i = 0; i < kN; ++i) {
                while (!q->try_pop(v)) _mm_pause();
                if (v != i) ++bad;
            }
        });

        bench::pin_to_core(core_a);
        const auto t0 = std::chrono::steady_clock::now();
        for (std::uint64_t i = 0; i < kN; ++i) {
            while (!q->try_push(i)) _mm_pause();
        }
        consumer.join();
        const double secs =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

        std::printf("THROUGHPUT  %.1f M msgs/s  (%.1f ns per message)  out-of-order: %llu\n",
                    static_cast<double>(kN) / secs / 1e6,
                    secs * 1e9 / static_cast<double>(kN),
                    static_cast<unsigned long long>(bad));
    }

    // ---------------- ping-pong: round-trip latency between two cores -------
    {
        constexpr std::uint64_t kN = 1'000'000;
        auto ping = std::make_unique<lob::SpscQueue<std::uint64_t, 1024>>();
        auto pong = std::make_unique<lob::SpscQueue<std::uint64_t, 1024>>();

        const double        tpn      = bench::ticks_per_ns();
        const std::uint64_t overhead = bench::timer_overhead_ticks();

        std::thread echo([&] {
            bench::pin_to_core(core_b);
            std::uint64_t v = 0;
            for (std::uint64_t i = 0; i < kN; ++i) {
                while (!ping->try_pop(v)) _mm_pause();
                while (!pong->try_push(v)) _mm_pause();
            }
        });

        std::vector<std::uint64_t> rtt;
        rtt.reserve(kN);
        std::uint64_t v = 0;
        for (std::uint64_t i = 0; i < kN; ++i) {
            const std::uint64_t a = bench::now_begin();
            while (!ping->try_push(i)) _mm_pause();
            while (!pong->try_pop(v)) _mm_pause();
            const std::uint64_t b = bench::now_end();
            rtt.push_back(b - a);
        }
        echo.join();

        std::sort(rtt.begin(), rtt.end());
        auto one_way_ns = [&](double p) {
            std::size_t i = static_cast<std::size_t>(p / 100.0 * static_cast<double>(rtt.size()));
            if (i >= rtt.size()) i = rtt.size() - 1;
            const std::uint64_t t = rtt[i] > overhead ? rtt[i] - overhead : 0;
            return static_cast<double>(t) / tpn / 2.0;     // half the round trip
        };
        std::printf("ONE-WAY LATENCY (round trip / 2)  p50=%.0f  p99=%.0f  p99.9=%.0f  (ns)\n",
                    one_way_ns(50), one_way_ns(99), one_way_ns(99.9));
    }
    return 0;
}