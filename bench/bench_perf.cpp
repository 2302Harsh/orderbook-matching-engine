#include <cstdio>
#include <cstdlib>
#include <vector>

#include <lob/order_book.hpp>

#include "timing.hpp"
#include "workload.hpp"

// Runs the workload repeatedly with no timing code inside the loop, so
// hardware counters mostly reflect the order book itself.
int main(int argc, char** argv) {
    const int rounds = argc > 1 ? std::atoi(argv[1]) : 10;

    const auto ops = bench::generate(1'000'000, 42);
    bench::pin_to_core(1);

    std::vector<lob::Trade> trades;
    trades.reserve(1024);
    std::size_t sink = 0;

    for (int r = 0; r < rounds; ++r) {
        lob::OrderBook book;
        for (const bench::Op& op : ops) {
            sink += bench::apply(book, op, trades);
        }
    }
    bench::do_not_optimize(sink);
    std::printf("checksum %zu\n", sink);
    return 0;
}