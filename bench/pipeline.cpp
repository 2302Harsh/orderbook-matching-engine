#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

#include <lob/order_book.hpp>
#include <lob/spsc_queue.hpp>

#include "report.hpp"
#include "timing.hpp"
#include "workload.hpp"

namespace {

struct InMsg {
    bench::Op     op;
    std::uint64_t t_in;       // when this op was (or should have been) sent
};

struct OutMsg {
    std::uint64_t t_in;
    std::uint64_t t_start;    // engine began processing
    std::uint64_t t_end;      // engine finished
    std::uint32_t result;
    std::uint8_t  kind;
};

constexpr std::size_t kQueueSize = 1 << 16;
using InQ  = lob::SpscQueue<InMsg, kQueueSize>;
using OutQ = lob::SpscQueue<OutMsg, kQueueSize>;

inline std::uint64_t sat_sub(std::uint64_t a, std::uint64_t b) { return a > b ? a - b : 0; }

struct Results {
    std::array<bench::Series, 3> total{{{"add", {}}, {"cancel", {}}, {"modify", {}}}};
    std::vector<std::uint64_t>   wait_in, service, wait_out;
    std::uint64_t                skew = 0;     // timestamps that went backwards
};

void gateway(const std::vector<bench::Op>& ops, InQ& q, double rate, double tpn,
             int core, std::atomic<bool>& go, std::atomic<bool>& done) {
    if (!bench::pin_to_core(core)) std::fprintf(stderr, "warning: gateway not pinned\n");
    while (!go.load(std::memory_order_acquire)) _mm_pause();

    const std::uint64_t start    = __rdtsc();
    const double        interval = rate > 0 ? tpn * 1e9 / rate : 0.0;   // ticks per op

    for (std::size_t i = 0; i < ops.size(); ++i) {
        std::uint64_t stamp;
        if (rate > 0) {
            // Open loop: the INTENDED send time, whether or not we are on time.
            stamp = start + static_cast<std::uint64_t>(static_cast<double>(i) * interval);
            while (__rdtsc() < stamp) _mm_pause();
        } else {
            stamp = __rdtsc();                    // closed loop: as fast as possible
        }
        const InMsg m{ops[i], stamp};
        while (!q.try_push(m)) _mm_pause();       // queue full: wait (latency is counted)
    }
    done.store(true, std::memory_order_release);
}

void engine(InQ& in, OutQ& out, lob::OrderBook& book, int core, std::atomic<bool>& go,
            std::atomic<bool>& gw_done, std::atomic<bool>& eng_done, std::uint64_t& sink) {
    if (!bench::pin_to_core(core)) std::fprintf(stderr, "warning: engine not pinned\n");
    while (!go.load(std::memory_order_acquire)) _mm_pause();

    std::vector<lob::Trade> trades;
    trades.reserve(1024);
    InMsg m;

    auto handle = [&] {
        const std::uint64_t t0 = bench::now_begin();
        const std::size_t   r  = bench::apply(book, m.op, trades);
        const std::uint64_t t1 = bench::now_end();
        sink += r;
        const OutMsg o{m.t_in, t0, t1, static_cast<std::uint32_t>(r),
                       static_cast<std::uint8_t>(m.op.kind)};
        while (!out.try_push(o)) _mm_pause();
    };

    for (;;) {
        if (in.try_pop(m)) { handle(); continue; }
        if (gw_done.load(std::memory_order_acquire)) {
            if (in.try_pop(m)) { handle(); continue; }   // drain what arrived before `done`
            break;
        }
        _mm_pause();
    }
    eng_done.store(true, std::memory_order_release);
}

void publisher(OutQ& q, int core, std::atomic<bool>& go, std::atomic<bool>& eng_done,
               std::size_t warm, Results& r) {
    if (!bench::pin_to_core(core)) std::fprintf(stderr, "warning: publisher not pinned\n");
    while (!go.load(std::memory_order_acquire)) _mm_pause();

    std::size_t seen = 0;
    OutMsg      o;

    auto handle = [&] {
        const std::uint64_t t = bench::now_end();
        if (seen++ < warm) return;
        if (o.t_start < o.t_in || t < o.t_end) ++r.skew;
        r.total[o.kind].ticks.push_back(sat_sub(t, o.t_in));
        r.wait_in.push_back(sat_sub(o.t_start, o.t_in));
        r.service.push_back(o.t_end - o.t_start);
        r.wait_out.push_back(sat_sub(t, o.t_end));
    };

    for (;;) {
        if (q.try_pop(o)) { handle(); continue; }
        if (eng_done.load(std::memory_order_acquire)) {
            if (q.try_pop(o)) { handle(); continue; }
            break;
        }
        _mm_pause();
    }
}

}  // namespace

int main(int argc, char** argv) {
    const double      rate = argc > 1 ? std::atof(argv[1]) : 0.0;   // ops/s, 0 = max
    const std::size_t n    = argc > 2 ? static_cast<std::size_t>(std::strtoull(argv[2], nullptr, 10))
                                      : 2'000'000;
    const int core_gw  = argc > 3 ? std::atoi(argv[3]) : 1;
    const int core_eng = argc > 4 ? std::atoi(argv[4]) : 2;
    const int core_pub = argc > 5 ? std::atoi(argv[5]) : 3;
    const std::size_t warm = n / 10;

#ifndef NDEBUG
    std::printf("WARNING: this is not a Release build. Numbers are meaningless.\n");
#endif
    std::printf("PIPELINE: %zu ops, %s, cores gateway=%d engine=%d publisher=%d (%u logical CPUs)\n",
                n, rate > 0 ? "open loop" : "closed loop (as fast as possible)",
                core_gw, core_eng, core_pub, std::thread::hardware_concurrency());
    if (rate > 0) std::printf("          target rate %.0f ops/s\n", rate);

    const double        tpn      = bench::ticks_per_ns();
    const std::uint64_t overhead = bench::timer_overhead_ticks();
    const std::vector<bench::Op> ops = bench::generate(n, 42);

    std::array<std::size_t, 3> kind_count{};
    for (const bench::Op& op : ops) ++kind_count[static_cast<std::size_t>(op.kind)];

    lob::BookConfig cfg;
    cfg.max_order_id = n + 2;               // the generator issues at most n ids

    // ---- baseline: the same ops on one thread, no queues ----
    std::uint64_t base_sink = 0;
    std::size_t   base_live = 0;
    double        base_rate = 0;
    {
        lob::OrderBook          book(cfg);
        std::vector<lob::Trade> trades;
        trades.reserve(1024);
        const auto a = std::chrono::steady_clock::now();
        for (const bench::Op& op : ops) base_sink += bench::apply(book, op, trades);
        const auto b = std::chrono::steady_clock::now();
        base_rate = static_cast<double>(n) / std::chrono::duration<double>(b - a).count();
        base_live = book.order_count();
    }

    // ---- the pipeline ----
    auto in_q  = std::make_unique<InQ>();
    auto out_q = std::make_unique<OutQ>();
    lob::OrderBook book(cfg);

    Results res;
    for (std::size_t k = 0; k < 3; ++k) res.total[k].ticks.reserve(kind_count[k]);
    res.wait_in.reserve(n);
    res.service.reserve(n);
    res.wait_out.reserve(n);

    std::atomic<bool> go{false}, gw_done{false}, eng_done{false};
    std::uint64_t     eng_sink = 0;

    std::thread t_pub(publisher, std::ref(*out_q), core_pub, std::ref(go), std::ref(eng_done),
                      warm, std::ref(res));
    std::thread t_eng(engine, std::ref(*in_q), std::ref(*out_q), std::ref(book), core_eng,
                      std::ref(go), std::ref(gw_done), std::ref(eng_done), std::ref(eng_sink));
    std::thread t_gw(gateway, std::cref(ops), std::ref(*in_q), rate, tpn, core_gw,
                     std::ref(go), std::ref(gw_done));

    std::this_thread::sleep_for(std::chrono::milliseconds(300));   // let threads pin and park
    const auto t0 = std::chrono::steady_clock::now();
    go.store(true, std::memory_order_release);
    t_gw.join();
    t_eng.join();
    t_pub.join();
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    // ---- report ----
    std::printf("\nEND-TO-END LATENCY (gateway stamp -> publisher receipt, %zu warmup ops excluded)\n", warm);
    for (auto& s : res.total) bench::report(s, tpn, 0);

    std::printf("\nWHERE THE TIME GOES (all op types together)\n");
    bench::Series s_in{"gw->eng", std::move(res.wait_in)};
    bench::Series s_sv{"engine", std::move(res.service)};
    bench::Series s_out{"eng->pub", std::move(res.wait_out)};
    bench::report(s_in, tpn, 0);
    bench::report(s_sv, tpn, overhead);
    bench::report(s_out, tpn, 0);

    std::printf("\nTHROUGHPUT  pipeline %.2f M ops/s   single thread (no queues) %.2f M ops/s\n",
                static_cast<double>(n) / secs / 1e6, base_rate / 1e6);

    const bool same = (eng_sink == base_sink) && (book.order_count() == base_live) &&
                      book.check_invariants();
    std::printf("CORRECTNESS pipeline result matches single-thread run: %s\n", same ? "yes" : "NO");
    std::printf("CLOCK SKEW  timestamps that went backwards across cores: %llu\n",
                static_cast<unsigned long long>(res.skew));
    return same ? 0 : 2;
}