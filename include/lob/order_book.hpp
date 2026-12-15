#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <lob/order.hpp>
#include <lob/result.hpp>
#include <lob/trade.hpp>
#include <lob/types.hpp>
#include <lob/level_bitmap.hpp>

namespace lob {

// Sizing of the book. All memory is allocated once, at construction.
struct BookConfig {
    Price         min_price    = 0;
    Price         max_price    = 65535;     // inclusive
    std::uint32_t max_orders   = 1u << 20;  // max simultaneously resting orders
    OrderId       max_order_id = 1u << 21;  // order ids must be < this
};

class OrderBook {
public:
    explicit OrderBook(const BookConfig& cfg = BookConfig{});

    // Fast path: trades are APPENDED to `trades` (the caller clears/reserves it).
    AddOutcome add(Order order, std::vector<Trade>& trades);
    std::optional<AddOutcome> modify(OrderId id, Price new_price,
                                     Quantity new_quantity,
                                     std::vector<Trade>& trades);
    bool cancel(OrderId id);

    // Convenience versions (allocate a fresh vector): used by tests and demos.
    AddResult add(Order order);
    std::optional<AddResult> modify(OrderId id, Price new_price,
                                    Quantity new_quantity);

    std::optional<Price> best_bid() const;
    std::optional<Price> best_ask() const;
    std::optional<Price> spread() const;
    Quantity quantity_at(Side side, Price price) const;

    bool contains(OrderId id) const {
        return id < id_slot_.size() && id_slot_[id] != kNull;
    }
    std::size_t order_count() const { return count_; }

    // For testing: all resting orders on one side, in priority order.
    std::vector<Order> snapshot(Side side) const;

    // For testing: verifies internal consistency. True if healthy.
    bool check_invariants() const;

    void print() const;

private:
    using Slot = std::uint32_t;
    static constexpr Slot kNull = 0xFFFFFFFFu;

    struct Node {
        Order order;
        Slot  prev;
        Slot  next;
    };
    static_assert(sizeof(Node) == 32, "Node should be exactly 32 bytes");

    struct Level {
        Slot head = kNull;   // oldest order at this price
        Slot tail = kNull;   // newest order at this price
    };

    static bool crosses(const Order& incoming, Price level_price);

    bool in_range(Price p) const { return p >= min_price_ && p <= max_price_; }
    std::int64_t index_of(Price p) const { return p - min_price_; }
    bool pool_full() const {
        return free_head_ == kNull && nodes_.size() >= max_orders_;
    }

    Slot     allocate();
    void     release(Slot s);
    void     link_back(Level& level, Slot s);
    void     unlink(Level& level, Slot s);
    void     level_emptied(Side side, std::int64_t idx);
    void     remove_resting(Slot s);
    void     rest(const Order& order);
    void     match(Order& incoming, std::vector<Trade>& trades);
    Quantity available(const Order& incoming) const;

    Price        min_price_;
    Price        max_price_;
    std::int64_t n_levels_;
    std::size_t  max_orders_;
    std::int64_t best_bid_;          // index of best bid level, -1 if none
    std::int64_t best_ask_;          // index of best ask level, n_levels_ if none
    std::size_t  count_     = 0;     // resting orders
    Slot         free_head_ = kNull; // first free pool slot

    std::vector<Level> bids_;
    std::vector<Level> asks_;
    std::vector<Slot>  id_slot_;     // order id -> pool slot (or kNull)
    std::vector<Node>  nodes_;       // the pool

    LevelBitmap        bid_bits_;    // bit i set <=> bids_[i] non-empty
    LevelBitmap        ask_bits_;
};

}  // namespace lob