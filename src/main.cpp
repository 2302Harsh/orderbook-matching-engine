#include <iostream>
#include <vector>

#include <lob/order_book.hpp>

void print_trades(const std::vector<lob::Trade>& trades) {
    if (trades.empty()) {
        std::cout << "  (no trades)\n";
    }
    for (const auto& t : trades) {
        std::cout << "  TRADE buy#" << t.buy_id << " sell#" << t.sell_id
                  << " price " << t.price << " qty " << t.quantity << "\n";
    }
}

int main() {
    lob::OrderBook book;

    book.add({1, 10100, 30, lob::Side::Sell, lob::OrderType::Limit});
    book.add({2, 10200, 50, lob::Side::Sell, lob::OrderType::Limit});
    book.add({3, 10000, 20, lob::Side::Buy,  lob::OrderType::Limit});
    book.add({4,  9900, 40, lob::Side::Buy,  lob::OrderType::Limit});
    book.add({5, 10000, 15, lob::Side::Buy,  lob::OrderType::Limit});

    std::cout << "== Buy 40 @ 10150 ==\n";
    print_trades(book.add({6, 10150, 40, lob::Side::Buy, lob::OrderType::Limit}));
    book.print();

    std::cout << "\n== Market Sell 100 ==\n";
    print_trades(book.add({7, 0, 100, lob::Side::Sell, lob::OrderType::Market}));
    book.print();

    return 0;
}