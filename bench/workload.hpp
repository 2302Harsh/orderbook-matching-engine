#pragma once

#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

#include <lob/order_book.hpp>

namespace bench {

enum class OpKind : std::uint8_t { Add, Cancel, Modify };

// One pre-generated operation. For Cancel only order.id matters.
// For Modify, order.id / order.price / order.quantity are id / new price / new qty.
struct Op {
    OpKind     kind;
    lob::Order order;
};

inline std::vector<Op> generate(std::size_t n, std::uint64_t seed) {
    using namespace lob;

    std::mt19937_64 rng(seed);
    std::uniform_int_distribution<int>    pct(0, 99);
    std::uniform_int_distribution<int>    qty(1, 100);
    std::normal_distribution<double>      spread_dist(0.0, 8.0);
    std::bernoulli_distribution           coin(0.5);

    const Price   mid    = 10000;
    const OrderId window = 10000;   // cancels/modifies target recent orders

    std::vector<Op> ops;
    ops.reserve(n);
    OrderId next_id = 1;

    auto recent_id = [&]() {
        const OrderId lo = next_id > window ? next_id - window : 1;
        return std::uniform_int_distribution<OrderId>(lo, next_id - 1)(rng);
    };

    for (std::size_t i = 0; i < n; ++i) {
        const int roll = pct(rng);
        Op op{};

        if (roll < 52 || next_id == 1) {
            // ---- add ----
            op.kind = OpKind::Add;
            Order& o = op.order;
            o.id       = next_id++;
            o.quantity = static_cast<Quantity>(qty(rng));
            o.side     = coin(rng) ? Side::Buy : Side::Sell;
            o.type     = OrderType::Limit;

            const Price dist = static_cast<Price>(std::llround(std::abs(spread_dist(rng))));
            const bool aggressive = pct(rng) < 10;   // 10% cross the spread

            if (aggressive) {
                o.price = (o.side == Side::Buy) ? mid + 1 + dist : mid - 1 - dist;
                o.tif   = coin(rng) ? TimeInForce::IOC : TimeInForce::GTC;
            } else {
                o.price = (o.side == Side::Buy) ? mid - 1 - dist : mid + 1 + dist;
                o.tif   = TimeInForce::GTC;
            }
        } else if (roll < 92) {
            // ---- cancel ----
            op.kind     = OpKind::Cancel;
            op.order.id = recent_id();
        } else {
            // ---- modify ----
            op.kind           = OpKind::Modify;
            op.order.id       = recent_id();
            op.order.price    = mid + static_cast<Price>(std::llround(spread_dist(rng)));
            op.order.quantity = static_cast<Quantity>(qty(rng));
        }
        ops.push_back(op);
    }
    return ops;
}

// Run one operation against a book. `trades` is a caller-owned, reused buffer.
inline std::size_t apply(lob::OrderBook& book, const Op& op,
                         std::vector<lob::Trade>& trades) {
    trades.clear();                       // keeps capacity: no allocation
    switch (op.kind) {
        case OpKind::Add:
            book.add(op.order, trades);
            return trades.size();
        case OpKind::Cancel:
            return book.cancel(op.order.id) ? 1 : 0;
        case OpKind::Modify: {
            const auto r = book.modify(op.order.id, op.order.price,
                                       op.order.quantity, trades);
            return r ? trades.size() : 0;
        }
    }
    return 0;
}

}  // namespace bench