#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <utility>
#include <vector>

#include <lob/itch.hpp>
#include <lob/order_book.hpp>

#include "itch_builder.hpp"
#include "itch_translate.hpp"

namespace {

using namespace lob;
using Pairs = std::vector<std::pair<Price, Quantity>>;

// What the model says should rest on one side, in priority order:
// best price first, then earliest arrival.
Pairs model_side(const std::map<std::uint64_t, itchbuild::ModelOrder>& live,
                 std::uint16_t locate, char side) {
    std::vector<const itchbuild::ModelOrder*> v;
    for (const auto& [ref, m] : live) {
        if (m.locate == locate && m.side == side) v.push_back(&m);
    }
    std::sort(v.begin(), v.end(), [side](const auto* a, const auto* b) {
        if (a->price4 != b->price4) {
            return side == 'B' ? a->price4 > b->price4 : a->price4 < b->price4;
        }
        return a->seq < b->seq;
    });
    Pairs out;
    for (const auto* m : v) out.emplace_back(m->price4 / 100, m->shares);
    return out;
}

Pairs engine_side(const OrderBook& book, Side side) {
    Pairs out;
    for (const Order& o : book.snapshot(side)) out.emplace_back(o.price, o.quantity);
    return out;
}

}  // namespace

TEST(Itch, DecodesAddOrderInBigEndian) {
    itchbuild::Bytes out;
    itchbuild::add_order(out, 7, 34'200'000'000'000ULL, 0x1122334455667788ULL,
                         'B', 300, "AAPL", 1502500);

    ASSERT_EQ(itch::be16(out.data()), 36);         // the length prefix
    const auto d = itch::decode(out.data() + 2, 36);
    ASSERT_EQ(d.kind, itch::Kind::Order);
    EXPECT_EQ(d.locate, 7);
    EXPECT_EQ(d.ev.type, 'A');
    EXPECT_EQ(d.ev.timestamp, 34'200'000'000'000ULL);
    EXPECT_EQ(d.ev.ref, 0x1122334455667788ULL);
    EXPECT_EQ(d.ev.side, 'B');
    EXPECT_EQ(d.ev.shares, 300u);
    EXPECT_EQ(d.ev.price4, 1502500u);              // $150.25
}

TEST(Itch, WrongLengthIsMalformedAndUnknownTypesAreOther) {
    itchbuild::Bytes out;
    itchbuild::delete_order(out, 1, 0, 42);
    EXPECT_EQ(itch::decode(out.data() + 2, 19).kind, itch::Kind::Order);
    EXPECT_EQ(itch::decode(out.data() + 2, 18).kind, itch::Kind::Malformed);

    itchbuild::Bytes sys;
    itchbuild::system_event(sys, 5);
    EXPECT_EQ(itch::decode(sys.data() + 2, 12).kind, itch::Kind::Other);
}

TEST(Itch, ReplayMatchesIndependentModel) {
    for (std::uint64_t seed = 1; seed <= 5; ++seed) {
        auto feed = itchbuild::make_feed(seed, 100000);

        std::FILE* f = fmemopen(feed.bytes.data(), feed.bytes.size(), "r");
        ASSERT_NE(f, nullptr);
        const itch::LoadResult loaded = itch::load(f, "TEST");
        std::fclose(f);

        ASSERT_TRUE(loaded.found);
        EXPECT_EQ(loaded.malformed, 0u);
        EXPECT_FALSE(loaded.truncated);

        bench::TranslateStats st;
        const auto ops = bench::translate(loaded.events, 9000, 11000, st);
        EXPECT_EQ(st.unknown_refs, 0u) << "seed=" << seed;
        EXPECT_EQ(st.duplicate_refs, 0u);
        EXPECT_EQ(st.overfills, 0u);
        EXPECT_EQ(st.dropped_out_of_band, 0u);
        EXPECT_EQ(st.max_id, st.peak_live);        // ids are recycled

        OrderBook book(BookConfig{.min_price    = 9000,
                                  .max_price    = 11000,
                                  .max_orders   = static_cast<std::uint32_t>(st.peak_live + 16),
                                  .max_order_id = st.max_id + 1});
        std::vector<Trade> trades;
        std::size_t        crossing = 0;
        for (const bench::Op& op : ops) {
            trades.clear();
            switch (op.kind) {
                case bench::OpKind::Add: {
                    const auto r = book.add(op.order, trades);
                    ASSERT_NE(r.status, AddStatus::Rejected) << "seed=" << seed;
                    crossing += trades.size();
                    break;
                }
                case bench::OpKind::Cancel:
                    ASSERT_TRUE(book.cancel(op.order.id)) << "seed=" << seed;
                    break;
                case bench::OpKind::Modify: {
                    const auto r = book.modify(op.order.id, op.order.price,
                                               op.order.quantity, trades);
                    ASSERT_TRUE(r.has_value()) << "seed=" << seed;
                    crossing += trades.size();
                    break;
                }
            }
        }

        EXPECT_EQ(crossing, 0u);
        EXPECT_TRUE(book.check_invariants());
        EXPECT_EQ(book.order_count(), st.live_at_end);
        ASSERT_EQ(engine_side(book, Side::Buy),  model_side(feed.live, 1, 'B')) << "seed=" << seed;
        ASSERT_EQ(engine_side(book, Side::Sell), model_side(feed.live, 1, 'S')) << "seed=" << seed;
    }
}