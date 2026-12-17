#pragma once

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include <lob/itch.hpp>

#include "workload.hpp"

namespace bench {

struct TranslateStats {
    std::uint64_t dropped_out_of_band = 0;  // price outside the ladder window
    std::uint64_t dropped_subpenny    = 0;  // price not on a whole cent
    std::uint64_t ignored_dropped     = 0;  // later messages about a dropped order
    std::uint64_t unknown_refs        = 0;  // message about an order we never saw
    std::uint64_t duplicate_refs      = 0;  // add with a reference already live
    std::uint64_t overfills           = 0;  // execute/cancel more than remaining
    std::uint64_t peak_live           = 0;  // most orders resting at once
    std::uint64_t live_at_end         = 0;
    lob::OrderId  max_id              = 0;  // largest internal id handed out
};

// Turns feed events into engine operations.
//  * feed order references -> small internal ids, recycled when orders die
//  * E / C / X -> quantity reduction (modify), or cancel if nothing is left
//  * D -> cancel,  U -> cancel + add
inline std::vector<Op> translate(const std::vector<itch::Event>& events,
                                 lob::Price min_price, lob::Price max_price,
                                 TranslateStats& st) {
    using namespace lob;

    constexpr OrderId kDropped = 0;    // internal ids start at 1, so 0 = "dropped"

    struct Live {
        OrderId  id;
        Quantity qty;
        Price    price;
        Side     side;
    };
    std::unordered_map<std::uint64_t, Live> live;
    using It = std::unordered_map<std::uint64_t, Live>::iterator;

    std::vector<OrderId> free_ids;
    OrderId              next_id = 1;
    std::uint64_t        n_live  = 0;

    std::vector<Op> ops;
    ops.reserve(events.size() + events.size() / 8);

    auto alloc_id = [&]() -> OrderId {
        if (!free_ids.empty()) {
            const OrderId id = free_ids.back();
            free_ids.pop_back();
            return id;
        }
        return next_id++;
    };

    // Forget an order. Frees its internal id unless it was a dropped one.
    auto kill = [&](It it) {
        if (it->second.id != kDropped) {
            free_ids.push_back(it->second.id);
            --n_live;
        }
        live.erase(it);
    };

    auto cancel_op = [&](OrderId id) {
        Op op{};
        op.kind     = OpKind::Cancel;
        op.order.id = id;
        ops.push_back(op);
    };

    auto add_order = [&](std::uint64_t ref, Side side, std::uint32_t shares,
                         std::uint32_t price4) {
        if (live.contains(ref)) {
            ++st.duplicate_refs;
            return;
        }
        if (shares == 0) {
            return;
        }
        if (price4 % 100 != 0) {                       // sub-penny price
            ++st.dropped_subpenny;
            live[ref] = Live{kDropped, 0, 0, side};
            return;
        }
        const Price cents = price4 / 100;
        if (cents < min_price || cents > max_price) {
            ++st.dropped_out_of_band;
            live[ref] = Live{kDropped, 0, 0, side};
            return;
        }
        const OrderId id = alloc_id();
        live[ref] = Live{id, shares, cents, side};
        ++n_live;
        st.peak_live = std::max(st.peak_live, n_live);

        Op op{};
        op.kind  = OpKind::Add;
        op.order = Order{id, cents, shares, side, OrderType::Limit,
                         TimeInForce::GTC};
        ops.push_back(op);
    };

    for (const itch::Event& e : events) {
        switch (e.type) {
            case 'A':
            case 'F':
                add_order(e.ref, e.side == 'B' ? Side::Buy : Side::Sell,
                          e.shares, e.price4);
                break;

            case 'E':
            case 'C':
            case 'X': {
                const It it = live.find(e.ref);
                if (it == live.end()) { ++st.unknown_refs; break; }
                Live& l = it->second;
                if (l.id == kDropped) { ++st.ignored_dropped; break; }

                if (e.shares > l.qty) {
                    ++st.overfills;
                }
                l.qty -= std::min<Quantity>(e.shares, l.qty);

                Op op{};
                op.order.id = l.id;
                if (l.qty == 0) {
                    op.kind = OpKind::Cancel;
                    ops.push_back(op);
                    kill(it);                  // after this, `l` is dangling
                } else {
                    op.kind           = OpKind::Modify;
                    op.order.price    = l.price;
                    op.order.quantity = l.qty;
                    ops.push_back(op);
                }
                break;
            }

            case 'D': {
                const It it = live.find(e.ref);
                if (it == live.end()) { ++st.unknown_refs; break; }
                if (it->second.id == kDropped) {
                    ++st.ignored_dropped;
                } else {
                    cancel_op(it->second.id);
                }
                kill(it);
                break;
            }

            case 'U': {
                const It it = live.find(e.ref);
                if (it == live.end()) { ++st.unknown_refs; break; }
                const Side side = it->second.side;     // 'U' carries no side field
                if (it->second.id == kDropped) {
                    ++st.ignored_dropped;
                } else {
                    cancel_op(it->second.id);
                }
                kill(it);
                add_order(e.new_ref, side, e.shares, e.price4);
                break;
            }
        }
    }

    st.live_at_end = n_live;
    st.max_id      = next_id - 1;
    return ops;
}

}  // namespace bench