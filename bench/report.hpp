#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace bench {

struct Series {
    const char*                name;
    std::vector<std::uint64_t> ticks;
};

inline void report(Series& s, double ticks_per_ns, std::uint64_t overhead) {
    if (s.ticks.empty()) {
        return;
    }
    std::sort(s.ticks.begin(), s.ticks.end());

    auto ns_at = [&](double p) {
        std::size_t i = static_cast<std::size_t>(
            p / 100.0 * static_cast<double>(s.ticks.size()));
        if (i >= s.ticks.size()) {
            i = s.ticks.size() - 1;
        }
        const std::uint64_t t = s.ticks[i];
        return static_cast<double>(t > overhead ? t - overhead : 0) / ticks_per_ns;
    };

    std::printf("%-7s n=%-9zu p50=%6.0f  p90=%6.0f  p99=%7.0f  p99.9=%8.0f  max=%10.0f  (ns)\n",
                s.name, s.ticks.size(), ns_at(50), ns_at(90), ns_at(99),
                ns_at(99.9), ns_at(100));
}

}  // namespace bench