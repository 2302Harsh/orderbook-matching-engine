#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <lob/itch.hpp>
#include <lob/order_book.hpp>

#include "itch_translate.hpp"
#include "report.hpp"
#include "timing.hpp"

namespace {

using ull = unsigned long long;

// Largest number of feed events inside any 1 ms window.
std::size_t peak_events_per_ms(const std::vector<itch::Event>& ev) {
    std::size_t j = 0, best = 0;
    for (std::size_t i = 0; i < ev.size(); ++i) {
        while (ev[i].timestamp - ev[j].timestamp > 1'000'000) {
            ++j;
        }
        best = std::max(best, i - j + 1);
    }
    return best;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr,
                     "usage: %s <itch file | -> <SYMBOL> [max_events]\n"
                     "  e.g. gzip -dc day.gz | %s - AAPL 5000000\n",
                     argv[0], argv[0]);
        return 1;
    }
    const std::string path   = argv[1];
    const std::string symbol = argv[2];
    const std::size_t max_events =
        argc > 3 ? static_cast<std::size_t>(std::strtoull(argv[3], nullptr, 10)) : 0;

#ifndef NDEBUG
    std::printf("WARNING: this is not a Release build. Numbers are meaningless.\n");
#endif
    bench::pin_to_core(1);

    // ------------------------------------------------------------- load
    std::FILE* f = (path == "-") ? stdin : std::fopen(path.c_str(), "rb");
    if (f == nullptr) {
        std::perror("open");
        return 1;
    }
    std::setvbuf(f, nullptr, _IOFBF, 1 << 20);

    const auto t0 = std::chrono::steady_clock::now();
    itch::LoadResult loaded = itch::load(f, symbol, max_events);
    const double load_s =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (f != stdin) {
        std::fclose(f);
    }

    std::printf("FEED\n");
    std::printf("  messages read: %llu in %.1f s   malformed: %llu   truncated: %s\n",
                static_cast<ull>(loaded.total), load_s,
                static_cast<ull>(loaded.malformed), loaded.truncated ? "yes" : "no");
    std::printf("  by type:");
    for (const char c : std::string("AFECXDUP")) {
        std::printf("  %c=%llu", c,
                    static_cast<ull>(loaded.type_counts[static_cast<unsigned char>(c)]));
    }
    std::printf("\n");

    if (!loaded.found) {
        std::fprintf(stderr, "symbol '%s' not found in the stock directory\n",
                     symbol.c_str());
        return 1;
    }
    if (loaded.events.empty()) {
        std::fprintf(stderr, "no order events for '%s'\n", symbol.c_str());
        return 1;
    }
    const std::size_t peak_ms = peak_events_per_ms(loaded.events);
    std::printf("  %s: locate %u, %zu order events, peak %zu events in one millisecond (%.2f M/s)\n",
                symbol.c_str(), static_cast<unsigned>(loaded.locate),
                loaded.events.size(), peak_ms, static_cast<double>(peak_ms) / 1e3);

    // ----------------------------------------------- choose the price window
    std::vector<lob::Price> prices;
    for (const itch::Event& e : loaded.events) {
        if ((e.type == 'A' || e.type == 'F' || e.type == 'U') && e.price4 % 100 == 0) {
            prices.push_back(e.price4 / 100);
        }
    }
    if (prices.empty()) {
        std::fprintf(stderr, "no usable prices\n");
        return 1;
    }
    std::nth_element(prices.begin(), prices.begin() + prices.size() / 2, prices.end());
    const lob::Price median = prices[prices.size() / 2];
    const lob::Price lo     = std::max<lob::Price>(0, median - 32767);
    const lob::Price hi     = lo + 65535;                 // 65,536 levels
    prices.clear();
    prices.shrink_to_fit();

    // -------------------------------------------------------- translate
    bench::TranslateStats st;
    const std::vector<bench::Op> ops = bench::translate(loaded.events, lo, hi, st);
    loaded.events.clear();
    loaded.events.shrink_to_fit();

    std::array<std::size_t, 3> kind_count{};
    for (const bench::Op& op : ops) {
        ++kind_count[static_cast<std::size_t>(op.kind)];
    }

    std::printf("\nTRANSLATION\n");
    std::printf("  price window: %lld .. %lld cents (median %lld)\n",
                static_cast<long long>(lo), static_cast<long long>(hi),
                static_cast<long long>(median));
    std::printf("  ops: %zu  (add %zu, cancel %zu, modify %zu)\n", ops.size(),
                kind_count[0], kind_count[1], kind_count[2]);
    std::printf("  peak resting orders: %llu   internal ids used: %llu   resting at end: %llu\n",
                static_cast<ull>(st.peak_live), static_cast<ull>(st.max_id),
                static_cast<ull>(st.live_at_end));
    std::printf("  dropped: out-of-window %llu, sub-penny %llu   ignored (refs of dropped): %llu\n",
                static_cast<ull>(st.dropped_out_of_band),
                static_cast<ull>(st.dropped_subpenny),
                static_cast<ull>(st.ignored_dropped));
    std::printf("  anomalies: unknown refs %llu, duplicate refs %llu, overfills %llu\n",
                static_cast<ull>(st.unknown_refs), static_cast<ull>(st.duplicate_refs),
                static_cast<ull>(st.overfills));

    const lob::BookConfig cfg{.min_price    = lo,
                              .max_price    = hi,
                              .max_orders   = static_cast<std::uint32_t>(st.peak_live + 1024),
                              .max_order_id = st.max_id + 1};

    // ------------------------------------- validation pass (not timed)
    {
        lob::OrderBook          book(cfg);
        std::vector<lob::Trade> trades;
        trades.reserve(1024);
        std::uint64_t crossing = 0, rejected = 0, bad_cancel = 0, bad_modify = 0;

        for (const bench::Op& op : ops) {
            trades.clear();
            switch (op.kind) {
                case bench::OpKind::Add: {
                    const auto r = book.add(op.order, trades);
                    if (r.status == lob::AddStatus::Rejected) ++rejected;
                    crossing += trades.size();
                    break;
                }
                case bench::OpKind::Cancel:
                    if (!book.cancel(op.order.id)) ++bad_cancel;
                    break;
                case bench::OpKind::Modify: {
                    const auto r = book.modify(op.order.id, op.order.price,
                                               op.order.quantity, trades);
                    if (!r || r->status == lob::AddStatus::Rejected) ++bad_modify;
                    crossing += trades.size();
                    break;
                }
            }
        }

        std::printf("\nVALIDATION (every number below should be 0, except the last two lines)\n");
        std::printf("  trades produced by adds (feed adds never cross): %llu\n", static_cast<ull>(crossing));
        std::printf("  rejected adds: %llu   failed cancels: %llu   failed modifies: %llu\n",
                    static_cast<ull>(rejected), static_cast<ull>(bad_cancel),
                    static_cast<ull>(bad_modify));
        std::printf("  engine invariants hold: %s\n", book.check_invariants() ? "yes" : "NO");
        std::printf("  resting orders at end: engine %zu, translator %llu\n",
                    book.order_count(), static_cast<ull>(st.live_at_end));
        if (book.best_bid() && book.best_ask()) {
            std::printf("  final best bid/ask: %lld / %lld cents\n",
                        static_cast<long long>(*book.best_bid()),
                        static_cast<long long>(*book.best_ask()));
        }
    }

    // ----------------------------------------------- latency (timed)
    const double        tpn      = bench::ticks_per_ns();
    const std::uint64_t overhead = bench::timer_overhead_ticks();
    const std::size_t   warm     = std::min<std::size_t>(200'000, ops.size() / 10);

    {
        std::array<bench::Series, 3> series{{{"add", {}}, {"cancel", {}}, {"modify", {}}}};
        for (std::size_t k = 0; k < 3; ++k) {
            series[k].ticks.reserve(kind_count[k]);
        }

        lob::OrderBook          book(cfg);
        std::vector<lob::Trade> trades;
        trades.reserve(1024);
        std::size_t sink = 0;

        for (std::size_t i = 0; i < warm; ++i) {
            sink += bench::apply(book, ops[i], trades);
        }
        for (std::size_t i = warm; i < ops.size(); ++i) {
            const bench::Op&    op = ops[i];
            const std::uint64_t a  = bench::now_begin();
            const std::size_t   r  = bench::apply(book, op, trades);
            const std::uint64_t b  = bench::now_end();
            bench::do_not_optimize(r);
            series[static_cast<std::size_t>(op.kind)].ticks.push_back(b - a);
            sink += r;
        }
        bench::do_not_optimize(sink);

        std::printf("\nLATENCY (real %s day, after %zu warmup ops; timer overhead %.1f ns subtracted)\n",
                    symbol.c_str(), warm, static_cast<double>(overhead) / tpn);
        for (auto& s : series) {
            bench::report(s, tpn, overhead);
        }
    }

    // ------------------------------------------------- throughput
    std::printf("\nTHROUGHPUT (%zu ops, no per-op timing)\n", ops.size());
    double best_rate = 0;
    for (int round = 1; round <= 3; ++round) {
        lob::OrderBook          book(cfg);
        std::vector<lob::Trade> trades;
        trades.reserve(1024);
        std::size_t sink = 0;

        const auto a = std::chrono::steady_clock::now();
        for (const bench::Op& op : ops) {
            sink += bench::apply(book, op, trades);
        }
        const auto b = std::chrono::steady_clock::now();
        bench::do_not_optimize(sink);

        const double secs = std::chrono::duration<double>(b - a).count();
        const double rate = static_cast<double>(ops.size()) / secs;
        best_rate = std::max(best_rate, rate);
        std::printf("  run %d: %.3f s  ->  %.2f M ops/s\n", round, secs, rate / 1e6);
    }
    std::printf("\nHEADROOM: best throughput %.1f M ops/s vs. the feed's busiest millisecond %.2f M events/s (about %.0fx)\n",
                best_rate / 1e6, static_cast<double>(peak_ms) / 1e3,
                best_rate / (static_cast<double>(peak_ms) * 1e3));
    return 0;
}