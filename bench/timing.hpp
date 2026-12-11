#pragma once

#include <sched.h>
#include <x86intrin.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace bench {

// Start of a measured region: fences keep earlier work from leaking in
// and later work from starting early.
inline std::uint64_t now_begin() {
    _mm_lfence();
    const std::uint64_t t = __rdtsc();
    _mm_lfence();
    return t;
}

// End of a measured region: rdtscp waits for earlier instructions to finish.
inline std::uint64_t now_end() {
    unsigned aux;
    const std::uint64_t t = __rdtscp(&aux);
    _mm_lfence();
    return t;
}

// Tell the compiler "this value is used", so it can't delete the work.
template <typename T>
inline void do_not_optimize(const T& value) {
    asm volatile("" : : "r,m"(value) : "memory");
}

// TSC ticks per nanosecond, measured against the OS clock for 200 ms.
inline double ticks_per_ns() {
    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    const std::uint64_t c0 = now_begin();
    while (clock::now() - t0 < std::chrono::milliseconds(200)) {
    }
    const std::uint64_t c1 = now_end();
    const auto t1 = clock::now();
    const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
    return static_cast<double>(c1 - c0) / ns;
}

// Cost of an empty measured region (the timer's own overhead), in ticks.
inline std::uint64_t timer_overhead_ticks() {
    std::vector<std::uint64_t> samples(10000);
    for (auto& s : samples) {
        const std::uint64_t a = now_begin();
        const std::uint64_t b = now_end();
        s = b - a;
    }
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2];   // median
}

// Pin this thread to one CPU core. Returns false if it failed.
inline bool pin_to_core(int core) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(core, &set);
    return sched_setaffinity(0, sizeof(set), &set) == 0;
}

}  // namespace bench