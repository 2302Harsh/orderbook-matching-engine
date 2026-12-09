#include <iostream>

#include <lob/order_book.hpp>

const char* to_string(lob::AddStatus s) {
    switch (s) {
        case lob::AddStatus::Rested:    return "Rested";
        case lob::AddStatus::Filled:    return "Filled";
        case lob::AddStatus::Cancelled: return "Cancelled";
        case lob::AddStatus::Rejected:  return "Rejected";
    }
    return "?";
}

void show(const lob::AddResult& r) {
    for (const auto& t : r.trades) {
        std::cout << "  TRADE buy#" << t.buy_id << " sell#" << t.sell_id
                  << " price " << t.price << " qty " << t.quantity << "\n";
    }
    std::cout << "  status=" << to_string(r.status)
              << " remaining=" << r.remaining << "\n";
}

int main() {
    using lob::OrderType;
    using lob::Side;
    using lob::TimeInForce;

    lob::OrderBook book;

    book.add({1, 10100, 30, Side::Sell, OrderType::Limit, TimeInForce::GTC});
    book.add({2, 10200, 50, Side::Sell, OrderType::Limit, TimeInForce::GTC});
    book.add({3, 10000, 20, Side::Buy,  OrderType::Limit, TimeInForce::GTC});
    book.add({4,  9900, 40, Side::Buy,  OrderType::Limit, TimeInForce::GTC});
    book.add({5, 10000, 15, Side::Buy,  OrderType::Limit, TimeInForce::GTC});

    std::cout << "== cancel #4 ==\n";
    std::cout << "  " << (book.cancel(4) ? "cancelled" : "not found") << "\n";
    std::cout << "  again: " << (book.cancel(4) ? "cancelled" : "not found") << "\n";

    std::cout << "\n== IOC Buy 100 @ 10100 ==\n";
    show(book.add({6, 10100, 100, Side::Buy, OrderType::Limit, TimeInForce::IOC}));

    std::cout << "\n== FOK Buy 60 @ 10200 ==\n";
    show(book.add({7, 10200, 60, Side::Buy, OrderType::Limit, TimeInForce::FOK}));

    std::cout << "\n== FOK Buy 50 @ 10200 ==\n";
    show(book.add({8, 10200, 50, Side::Buy, OrderType::Limit, TimeInForce::FOK}));

    std::cout << "\n== modify #3: qty 20 -> 10 (same price) ==\n";
    show(*book.modify(3, 10000, 10));

    std::cout << "\n== modify #3: qty 10 -> 25 (increase) ==\n";
    show(*book.modify(3, 10000, 25));

    std::cout << "\n== Market Sell 20 ==\n";
    show(book.add({9, 0, 20, Side::Sell, OrderType::Market, TimeInForce::GTC}));

    std::cout << "\n== modify unknown #999 ==\n";
    std::cout << "  " << (book.modify(999, 1, 1) ? "found" : "not found") << "\n";

    std::cout << "\n== duplicate id #3 ==\n";
    show(book.add({3, 9000, 10, Side::Buy, OrderType::Limit, TimeInForce::GTC}));

    std::cout << "\n";
    book.print();
    std::cout << "resting orders: " << book.order_count() << "\n";
    return 0;
}