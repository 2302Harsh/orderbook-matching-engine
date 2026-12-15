#include <lob/order_book.hpp>

#include <algorithm>
#include <iostream>

namespace lob {



bool OrderBook::crosses(const Order& incoming, Price level_price) {
    if (incoming.type == OrderType::Market) {
        return true;
    }
    if (incoming.side == Side::Buy) {
        return level_price <= incoming.price;
    }
    return level_price >= incoming.price;
}

// ---------------------------------------------------------------- pool

OrderBook::Slot OrderBook::allocate() {
    if (free_head_ != kNull) {              // reuse a freed slot first
        const Slot s = free_head_;
        free_head_ = nodes_[s].next;
        return s;
    }
    if (nodes_.size() < max_orders_) {      // otherwise take a never-used slot
        nodes_.emplace_back();
        return static_cast<Slot>(nodes_.size() - 1);
    }
    return kNull;                           // pool exhausted
}

void OrderBook::release(Slot s) {
    nodes_[s].next = free_head_;            // chain the slot into the free list
    free_head_ = s;
}

// ------------------------------------------------------ intrusive lists

void OrderBook::link_back(Level& level, Slot s) {
    Node& n = nodes_[s];
    n.prev = level.tail;
    n.next = kNull;
    if (level.tail != kNull) {
        nodes_[level.tail].next = s;
    } else {
        level.head = s;                     // level was empty
    }
    level.tail = s;
}

void OrderBook::unlink(Level& level, Slot s) {
    const Node& n = nodes_[s];
    if (n.prev != kNull) {
        nodes_[n.prev].next = n.next;
    } else {
        level.head = n.next;                // s was the first order
    }
    if (n.next != kNull) {
        nodes_[n.next].prev = n.prev;
    } else {
        level.tail = n.prev;                // s was the last order
    }
}

// If the best level just became empty, move the best pointer to the next
// non-empty level.
// A level just became empty: clear its bit and, if it was the best level,
// ask the bitmap for the new best one. No scanning.
void OrderBook::level_emptied(Side side, std::int64_t idx) {
    if (side == Side::Buy) {
        bid_bits_.clear(static_cast<std::size_t>(idx));
        if (idx == best_bid_) {
            best_bid_ = bid_bits_.find_last();          // -1 if no bids left
        }
    } else {
        ask_bits_.clear(static_cast<std::size_t>(idx));
        if (idx == best_ask_) {
            const std::int64_t next = ask_bits_.find_first();
            best_ask_ = (next < 0) ? n_levels_ : next;  // n_levels_ = no asks
        }
    }
}

// ------------------------------------------------------ resting orders

void OrderBook::rest(const Order& order) {
    const Slot s = allocate();
    nodes_[s].order = order;

    const std::int64_t idx = index_of(order.price);
    Level& level = (order.side == Side::Buy ? bids_ : asks_)[idx];
    link_back(level, s);

    id_slot_[order.id] = s;
    ++count_;

    if (order.side == Side::Buy) {
        bid_bits_.set(static_cast<std::size_t>(idx));
        if (idx > best_bid_) best_bid_ = idx;
    } else {
        ask_bits_.set(static_cast<std::size_t>(idx));
        if (idx < best_ask_) best_ask_ = idx;
    }
}

void OrderBook::remove_resting(Slot s) {
    const Side         side = nodes_[s].order.side;
    const std::int64_t idx  = index_of(nodes_[s].order.price);

    id_slot_[nodes_[s].order.id] = kNull;

    Level& level = (side == Side::Buy ? bids_ : asks_)[idx];
    unlink(level, s);
    release(s);
    --count_;

    if (level.head == kNull) {
        level_emptied(side, idx);
    }
}

OrderBook::OrderBook(const BookConfig& cfg)
    : min_price_(cfg.min_price),
      max_price_(cfg.max_price),
      n_levels_(cfg.max_price - cfg.min_price + 1),
      max_orders_(cfg.max_orders),
      best_bid_(-1),
      best_ask_(n_levels_),
      bids_(static_cast<std::size_t>(n_levels_)),
      asks_(static_cast<std::size_t>(n_levels_)),
      id_slot_(static_cast<std::size_t>(cfg.max_order_id), kNull),
      bid_bits_(static_cast<std::size_t>(n_levels_)),
      ask_bits_(static_cast<std::size_t>(n_levels_)) {
    nodes_.reserve(max_orders_);
}

// ------------------------------------------------------------ matching

void OrderBook::match(Order& incoming, std::vector<Trade>& trades) {
    const bool buying   = (incoming.side == Side::Buy);
    auto&      opposite = buying ? asks_ : bids_;
    const Side opp_side = buying ? Side::Sell : Side::Buy;

    while (incoming.quantity > 0) {
        const std::int64_t idx = buying ? best_ask_ : best_bid_;
        if (idx < 0 || idx >= n_levels_) {
            break;                          // opposite side is empty
        }
        const Price level_price = min_price_ + idx;
        if (!crosses(incoming, level_price)) {
            break;
        }

        Level& level = opposite[idx];
        while (incoming.quantity > 0 && level.head != kNull) {
            const Slot s = level.head;      // oldest order = time priority
            Order& resting = nodes_[s].order;
            const Quantity fill = std::min(incoming.quantity, resting.quantity);

            if (buying) {
                trades.push_back({incoming.id, resting.id, level_price, fill});
            } else {
                trades.push_back({resting.id, incoming.id, level_price, fill});
            }

            incoming.quantity -= fill;
            resting.quantity  -= fill;

            if (resting.quantity == 0) {
                id_slot_[resting.id] = kNull;   // read the id BEFORE release()
                unlink(level, s);
                release(s);
                --count_;
            }
        }

        if (level.head == kNull) {
            level_emptied(opp_side, idx);
        }
    }
}

// FOK pre-check: how much can incoming trade right now? Stops early once
// there is enough.
Quantity OrderBook::available(const Order& incoming) const {
    Quantity total = 0;
    if (incoming.side == Side::Buy) {
        for (std::int64_t i = best_ask_; i < n_levels_; ++i) {
            if (!crosses(incoming, min_price_ + i)) break;
            for (Slot s = asks_[i].head; s != kNull; s = nodes_[s].next) {
                total += nodes_[s].order.quantity;
                if (total >= incoming.quantity) return total;
            }
        }
    } else {
        for (std::int64_t i = best_bid_; i >= 0; --i) {
            if (!crosses(incoming, min_price_ + i)) break;
            for (Slot s = bids_[i].head; s != kNull; s = nodes_[s].next) {
                total += nodes_[s].order.quantity;
                if (total >= incoming.quantity) return total;
            }
        }
    }
    return total;
}

// ----------------------------------------------------------- public API

AddOutcome OrderBook::add(Order order, std::vector<Trade>& trades) {
    if (order.quantity == 0 || order.id >= id_slot_.size() ||
        id_slot_[order.id] != kNull) {
        return {AddStatus::Rejected, order.quantity};
    }

    const bool is_limit = (order.type == OrderType::Limit);
    if (is_limit && !in_range(order.price)) {
        return {AddStatus::Rejected, order.quantity};
    }

    const bool will_rest = is_limit && order.tif == TimeInForce::GTC;
    if (will_rest && pool_full()) {
        return {AddStatus::Rejected, order.quantity};
    }

    if (order.tif == TimeInForce::FOK && available(order) < order.quantity) {
        return {AddStatus::Cancelled, order.quantity};
    }

    match(order, trades);

    if (order.quantity == 0) {
        return {AddStatus::Filled, 0};
    }
    if (will_rest) {
        rest(order);
        return {AddStatus::Rested, order.quantity};
    }
    return {AddStatus::Cancelled, order.quantity};
}

AddResult OrderBook::add(Order order) {
    AddResult r;
    const AddOutcome o = add(order, r.trades);
    r.status    = o.status;
    r.remaining = o.remaining;
    return r;
}

bool OrderBook::cancel(OrderId id) {
    if (id >= id_slot_.size() || id_slot_[id] == kNull) {
        return false;
    }
    remove_resting(id_slot_[id]);
    return true;
}

std::optional<AddOutcome> OrderBook::modify(OrderId id, Price new_price,
                                            Quantity new_quantity,
                                            std::vector<Trade>& trades) {
    if (id >= id_slot_.size() || id_slot_[id] == kNull) {
        return std::nullopt;
    }

    const Slot s = id_slot_[id];
    Order order  = nodes_[s].order;

    if (new_quantity == 0) {
        remove_resting(s);
        return AddOutcome{AddStatus::Cancelled, 0};
    }

    if (new_price == order.price && new_quantity <= order.quantity) {
        nodes_[s].order.quantity = new_quantity;     // in place: keeps priority
        return AddOutcome{AddStatus::Rested, new_quantity};
    }

    if (!in_range(new_price)) {                      // refuse; order untouched
        return AddOutcome{AddStatus::Rejected, order.quantity};
    }

    remove_resting(s);
    order.price    = new_price;
    order.quantity = new_quantity;
    return add(order, trades);                       // goes to the back
}

std::optional<AddResult> OrderBook::modify(OrderId id, Price new_price,
                                           Quantity new_quantity) {
    AddResult r;
    const auto o = modify(id, new_price, new_quantity, r.trades);
    if (!o) {
        return std::nullopt;
    }
    r.status    = o->status;
    r.remaining = o->remaining;
    return r;
}

std::optional<Price> OrderBook::best_bid() const {
    if (best_bid_ < 0) {
        return std::nullopt;
    }
    return min_price_ + best_bid_;
}

std::optional<Price> OrderBook::best_ask() const {
    if (best_ask_ >= n_levels_) {
        return std::nullopt;
    }
    return min_price_ + best_ask_;
}

std::optional<Price> OrderBook::spread() const {
    const auto bid = best_bid();
    const auto ask = best_ask();
    if (!bid || !ask) {
        return std::nullopt;
    }
    return *ask - *bid;
}

Quantity OrderBook::quantity_at(Side side, Price price) const {
    if (!in_range(price)) {
        return 0;
    }
    const auto& levels = (side == Side::Buy) ? bids_ : asks_;
    Quantity total = 0;
    for (Slot s = levels[index_of(price)].head; s != kNull; s = nodes_[s].next) {
        total += nodes_[s].order.quantity;
    }
    return total;
}

std::vector<Order> OrderBook::snapshot(Side side) const {
    std::vector<Order> out;
    auto take = [&](const Level& level) {
        for (Slot s = level.head; s != kNull; s = nodes_[s].next) {
            out.push_back(nodes_[s].order);
        }
    };
    if (side == Side::Buy) {
        for (std::int64_t i = best_bid_; i >= 0; --i) {
            take(bids_[i]);
        }
    } else {
        for (std::int64_t i = best_ask_; i < n_levels_; ++i) {
            take(asks_[i]);
        }
    }
    return out;
}

bool OrderBook::check_invariants() const {
    std::size_t live = 0;

    auto check_side = [&](const std::vector<Level>& levels,
                          const LevelBitmap& bits, Side side) {
        for (std::int64_t i = 0; i < n_levels_; ++i) {
            const Level& level = levels[i];
            if (bits.test(static_cast<std::size_t>(i)) != (level.head != kNull)) {
                return false;                       // bitmap disagrees with level
            }
            if ((level.head == kNull) != (level.tail == kNull)) {
                return false;                         // half-empty level
            }
            Slot prev = kNull;
            for (Slot s = level.head; s != kNull; s = nodes_[s].next) {
                if (s >= nodes_.size() || ++live > nodes_.size()) {
                    return false;                     // bad link or cycle
                }
                const Node& n = nodes_[s];
                if (n.prev != prev) return false;     // back-link mismatch
                if (n.order.quantity == 0 || n.order.side != side ||
                    n.order.price != min_price_ + i) {
                    return false;                     // bad order in its level
                }
                if (n.order.id >= id_slot_.size() || id_slot_[n.order.id] != s) {
                    return false;                     // index disagrees
                }
                prev = s;
            }
            if (prev != level.tail) return false;     // tail is wrong
        }
        return true;
    };

    if (!check_side(bids_, bid_bits_, Side::Buy) ||
        !check_side(asks_, ask_bits_, Side::Sell)) {
        return false;
    }
    if (live != count_) {
        return false;
    }

    // Every pool slot is either live or on the free list. A freed slot must
    // not still be referenced by the id table (a stale index entry).
    std::size_t free_count = 0;
    for (Slot f = free_head_; f != kNull; f = nodes_[f].next) {
        if (f >= nodes_.size() || ++free_count > nodes_.size()) {
            return false;
        }
        const OrderId stale = nodes_[f].order.id;
        if (stale < id_slot_.size() && id_slot_[stale] == f) {
            return false;
        }
    }
    if (live + free_count != nodes_.size()) {
        return false;
    }

    // The cached best-price pointers must match reality.
    std::int64_t true_bid = -1;
    for (std::int64_t i = n_levels_ - 1; i >= 0; --i) {
        if (bids_[i].head != kNull) { true_bid = i; break; }
    }
    std::int64_t true_ask = n_levels_;
    for (std::int64_t i = 0; i < n_levels_; ++i) {
        if (asks_[i].head != kNull) { true_ask = i; break; }
    }
    if (best_bid_ != true_bid || best_ask_ != true_ask) {
        return false;
    }
    if (true_bid >= 0 && true_ask < n_levels_ && true_bid >= true_ask) {
        return false;                                 // crossed book
    }
    return true;
}

void OrderBook::print() const {
    auto show = [&](std::int64_t idx, const std::vector<Level>& levels) {
        Quantity    total = 0;
        std::size_t n     = 0;
        for (Slot s = levels[idx].head; s != kNull; s = nodes_[s].next) {
            total += nodes_[s].order.quantity;
            ++n;
        }
        if (n > 0) {
            std::cout << "  " << (min_price_ + idx) << "  qty " << total
                      << "  (" << n << " orders)\n";
        }
    };

    std::cout << "---- ASKS (best first) ----\n";
    for (std::int64_t i = best_ask_; i < n_levels_; ++i) show(i, asks_);
    std::cout << "---- BIDS (best first) ----\n";
    for (std::int64_t i = best_bid_; i >= 0; --i) show(i, bids_);
}

}  // namespace lob