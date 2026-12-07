#include <lob/order_book.hpp>

#include <iostream>
#include <algorithm>

namespace lob {

std::vector<Trade> OrderBook::add(Order order) {
    std::vector<Trade> trades;

    if (order.side == Side::Buy) {
        match(order, asks_, trades);
    } else {
        match(order, bids_, trades);
    }

    if (order.quantity > 0 && order.type == OrderType::Limit) {
        if (order.side == Side::Buy) {
            bids_[order.price].push_back(order);
        } else {
            asks_[order.price].push_back(order);
        }
    }

    return trades;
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

std::optional<Price> OrderBook::spread() const{
    if(asks_.empty() || bids_.empty()){
        return std::nullopt;
    }
    return asks_.begin()->first - bids_.begin()->first;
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
                level.pop_front();
            }
        }

        if (level.empty()) {
            opposite.erase(level_it);
        }
    }
}



}  // namespace lob