#include <iostream>

#include <lob/order_book.hpp>

int main() {
    lob::OrderBook book;

    book.add({1, 10100, 30, lob::Side::Sell, lob::OrderType::Limit});
    book.add({2, 10200, 50, lob::Side::Sell, lob::OrderType::Limit});
    book.add({3, 10000, 20, lob::Side::Buy,  lob::OrderType::Limit});
    book.add({4,  9900, 40, lob::Side::Buy,  lob::OrderType::Limit});
    book.add({5, 10000, 15, lob::Side::Buy,  lob::OrderType::Limit});

    book.print();

    if (auto bid = book.best_bid()) {
        std::cout << "Best bid: " << *bid << "\n";
    }
    if (auto ask = book.best_ask()) {
        std::cout << "Best ask: " << *ask << "\n";
    }
    return 0;
}