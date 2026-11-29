#include <lob/order_book.hpp>

#include <iostream>

namespace lob {

void OrderBook::add(const Order& order) {
    if (order.side == Side::Buy) {
        bids_[order.price].push_back(order);
    } else {
        asks_[order.price].push_back(order);
    }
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

}  // namespace lob