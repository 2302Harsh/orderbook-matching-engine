#include <lob/order_book.hpp>

#include <algorithm>
#include <iostream>
#include <iterator>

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

template <typename BookSide>
Quantity OrderBook::available(const Order& incoming, const BookSide& opposite) {
    Quantity total = 0;
    for (const auto& [price, level] : opposite) {
        if (!crosses(incoming, price)) {
            break;
        }
        for (const Order& o : level) {
            total += o.quantity;
            if (total >= incoming.quantity) {
                return total;
            }
        }
    }
    return total;
}

template <typename BookSide>
void OrderBook::erase_resting(BookSide& side, Price price, Level::iterator it) {
    auto level_it = side.find(price);
    level_it->second.erase(it);
    if (level_it->second.empty()) {
        side.erase(level_it);
    }
}

template <typename BookSide>
void OrderBook::match(Order& incoming, BookSide& opposite,
                      std::vector<Trade>& trades) {
    while (incoming.quantity > 0 && !opposite.empty()) {
        auto level_it = opposite.begin();
        const Price level_price = level_it->first;

        if (!crosses(incoming, level_price)) {
            break;
        }

        Level& level = level_it->second;

        while (incoming.quantity > 0 && !level.empty()) {
            Order& resting = level.front();
            const Quantity fill = std::min(incoming.quantity, resting.quantity);

            if (incoming.side == Side::Buy) {
                trades.push_back({incoming.id, resting.id, level_price, fill});
            } else {
                trades.push_back({resting.id, incoming.id, level_price, fill});
            }

            incoming.quantity -= fill;
            resting.quantity  -= fill;

            if (resting.quantity == 0) {
                index_.erase(resting.id);
                level.pop_front();
            }
        }

        if (level.empty()) {
            opposite.erase(level_it);
        }
    }
}

void OrderBook::rest(const Order& order) {
    Level& level = (order.side == Side::Buy) ? bids_[order.price]
                                             : asks_[order.price];
    level.push_back(order);
    index_.emplace(order.id,
                   Locator{order.side, order.price, std::prev(level.end())});
}

AddResult OrderBook::add(Order order) {
    if (order.quantity == 0 || index_.contains(order.id)) {
        return {{}, AddStatus::Rejected, order.quantity};
    }

    AddResult result;
    const bool is_buy = (order.side == Side::Buy);

    if (order.tif == TimeInForce::FOK) {
        const Quantity avail = is_buy ? available(order, asks_)
                                      : available(order, bids_);
        if (avail < order.quantity) {
            result.status    = AddStatus::Cancelled;
            result.remaining = order.quantity;
            return result;
        }
    }

    if (is_buy) {
        match(order, asks_, result.trades);
    } else {
        match(order, bids_, result.trades);
    }

    result.remaining = order.quantity;

    if (order.quantity == 0) {
        result.status = AddStatus::Filled;
    } else if (order.type == OrderType::Limit && order.tif == TimeInForce::GTC) {
        rest(order);
        result.status = AddStatus::Rested;
    } else {
        result.status = AddStatus::Cancelled;
    }
    return result;
}

bool OrderBook::cancel(OrderId id) {
    const auto found = index_.find(id);
    if (found == index_.end()) {
        return false;
    }

    const Locator loc = found->second;
    if (loc.side == Side::Buy) {
        erase_resting(bids_, loc.price, loc.it);
    } else {
        erase_resting(asks_, loc.price, loc.it);
    }
    index_.erase(found);
    return true;
}

std::optional<AddResult> OrderBook::modify(OrderId id, Price new_price,
                                           Quantity new_quantity) {
    const auto found = index_.find(id);
    if (found == index_.end()) {
        return std::nullopt;
    }

    const Locator loc = found->second;
    Order order = *loc.it;

    if (new_quantity == 0) {
        cancel(id);
        return AddResult{{}, AddStatus::Cancelled, 0};
    }

    if (new_price == order.price && new_quantity <= order.quantity) {
        loc.it->quantity = new_quantity;
        return AddResult{{}, AddStatus::Rested, new_quantity};
    }

    cancel(id);
    order.price    = new_price;
    order.quantity = new_quantity;
    return add(order);
}

std::optional<Price> OrderBook::best_bid() const {
    if (bids_.empty()) {
        return std::nullopt;
    }
    return bids_.begin()->first;
}

std::optional<Price> OrderBook::best_ask() const {
    if (asks_.empty()) {
        return std::nullopt;
    }
    return asks_.begin()->first;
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
    Quantity total = 0;

    if (side == Side::Buy) {
        auto it = bids_.find(price);
        if (it == bids_.end()) {
            return 0;
        }
        for (const Order& o : it->second) {
            total += o.quantity;
        }
    } else {
        auto it = asks_.find(price);
        if (it == asks_.end()) {
            return 0;
        }
        for (const Order& o : it->second) {
            total += o.quantity;
        }
    }
    return total;
}

void OrderBook::print() const {
    std::cout << "---- ASKS (best first) ----\n";
    for (const auto& [price, level] : asks_) {
        Quantity total = 0;
        for (const Order& o : level) {
            total += o.quantity;
        }
        std::cout << "  " << price << "  qty " << total
                  << "  (" << level.size() << " orders)\n";
    }
    std::cout << "---- BIDS (best first) ----\n";
    for (const auto& [price, level] : bids_) {
        Quantity total = 0;
        for (const Order& o : level) {
            total += o.quantity;
        }
        std::cout << "  " << price << "  qty " << total
                  << "  (" << level.size() << " orders)\n";
    }
}

std::vector<Order> OrderBook::snapshot(Side side) const {
    std::vector<Order> out;
    if (side == Side::Buy) {
        for (const auto& [price, level] : bids_) {
            out.insert(out.end(), level.begin(), level.end());
        }
    } else {
        for (const auto& [price, level] : asks_) {
            out.insert(out.end(), level.begin(), level.end());
        }
    }
    return out;
}

bool OrderBook::check_invariants() const {
    std::size_t count = 0;

    auto check_side = [&](const auto& book_side, Side side) {
        for (const auto& [price, level] : book_side) {
            if (level.empty()) {
                return false;                       // empty level left behind
            }
            for (auto it = level.begin(); it != level.end(); ++it) {
                ++count;
                if (it->quantity == 0 || it->price != price || it->side != side) {
                    return false;                   // bad order in its level
                }
                const auto found = index_.find(it->id);
                if (found == index_.end() ||
                    &*found->second.it != &*it ||   // index points at a different node
                    found->second.price != price ||
                    found->second.side != side) {
                    return false;
                }
            }
        }
        return true;
    };

    if (!check_side(bids_, Side::Buy) || !check_side(asks_, Side::Sell)) {
        return false;
    }
    if (count != index_.size()) {
        return false;                               // stale index entries
    }
    if (!bids_.empty() && !asks_.empty() &&
        bids_.begin()->first >= asks_.begin()->first) {
        return false;                               // crossed book
    }
    return true;
}

}  // namespace lob