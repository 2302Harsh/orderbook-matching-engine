#include <gtest/gtest.h>

#include <cstdint>
#include <random>

#include <lob/order_book.hpp>

#include "reference_book.hpp"

namespace {

using namespace lob;

bool same(const AddResult& a, const AddResult& b) {
    return a.status == b.status && a.remaining == b.remaining &&
           a.trades == b.trades;
}

void run_fuzz(std::uint64_t seed, int ops) {
    std::mt19937_64 rng(seed);
    auto pick = [&](int lo, int hi) {
        return std::uniform_int_distribution<int>(lo, hi)(rng);
    };

    OrderBook book(BookConfig{.min_price    = 90,
                            .max_price    = 110,
                            .max_orders   = 1u << 16,
                            .max_order_id = 1u << 16});
    ReferenceBook ref;
    OrderId      next_id = 1;

    for (int i = 0; i < ops; ++i) {
        const int roll = pick(0, 99);

        if (roll < 55) {
            // ---- add ----
            Order o;
            // ~5% of the time, reuse an old ID to exercise duplicate handling
            if (next_id > 1 && pick(0, 19) == 0) {
                o.id = static_cast<OrderId>(pick(1, static_cast<int>(next_id) - 1));
            } else {
                o.id = next_id++;
            }
            o.price    = 95 + pick(0, 10);                 // narrow band = many collisions
            o.quantity = static_cast<Quantity>(pick(0, 50));  // 0 sometimes: invalid
            o.side     = pick(0, 1) ? Side::Buy : Side::Sell;
            o.type     = pick(0, 9) == 0 ? OrderType::Market : OrderType::Limit;
            const int t = pick(0, 99);
            o.tif = t < 70 ? TimeInForce::GTC
                  : t < 85 ? TimeInForce::IOC
                           : TimeInForce::FOK;

            const AddResult a = book.add(o);
            const AddResult b = ref.add(o);
            ASSERT_TRUE(same(a, b)) << "add mismatch, seed=" << seed << " op=" << i;

        } else if (roll < 80) {
            // ---- cancel ----
            const OrderId id = static_cast<OrderId>(pick(1, static_cast<int>(next_id)));
            ASSERT_EQ(book.cancel(id), ref.cancel(id))
                << "cancel mismatch, seed=" << seed << " op=" << i;

        } else {
            // ---- modify ----
            const OrderId id = static_cast<OrderId>(pick(1, static_cast<int>(next_id)));
            const Price   p  = 95 + pick(0, 10);
            const Quantity q = static_cast<Quantity>(pick(0, 50));
            const auto a = book.modify(id, p, q);
            const auto b = ref.modify(id, p, q);
            ASSERT_EQ(a.has_value(), b.has_value())
                << "modify existence mismatch, seed=" << seed << " op=" << i;
            if (a && b) {
                ASSERT_TRUE(same(*a, *b))
                    << "modify mismatch, seed=" << seed << " op=" << i;
            }
        }

        // After EVERY operation the two books must be identical...
        ASSERT_EQ(book.snapshot(Side::Buy),  ref.snapshot(Side::Buy))
            << "bid side differs, seed=" << seed << " op=" << i;
        ASSERT_EQ(book.snapshot(Side::Sell), ref.snapshot(Side::Sell))
            << "ask side differs, seed=" << seed << " op=" << i;
        ASSERT_EQ(book.order_count(), ref.size())
            << "count differs, seed=" << seed << " op=" << i;
        // ...and the engine's own internals must be consistent.
        ASSERT_TRUE(book.check_invariants())
            << "invariant violated, seed=" << seed << " op=" << i;
    }
}

}  // namespace

TEST(Fuzz, EngineMatchesReferenceBook) {
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        ASSERT_NO_FATAL_FAILURE(run_fuzz(seed, 20000));
    }
}