#pragma once

#include <functional>
#include <list>
#include <map>
#include <optional>
#include <vector>
#include <unordered_map>

#include <lob/order.hpp>
#include <lob/types.hpp>
#include <lob/trade.hpp>
#include <lob/result.hpp>

namespace lob {

class OrderBook {
public:
    AddResult add(Order order);
    bool cancel(OrderId id);
    std::optional<AddResult> modify(OrderId id, Price new_price,
                                    Quantity new_quantity);

    std::optional<Price> best_bid() const;       
    std::optional<Price> best_ask() const;
    std::optional<Price> spread() const;
    Quantity quantity_at(Side side, Price price) const;

    bool contains(OrderId id) const { return index_.contains(id); }
    std::size_t order_count() const { return index_.size(); }

    // For testing: all resting orders on one side, in priority order
    // (best price first, then oldest first).
    std::vector<Order> snapshot(Side side) const;

    // For testing: verifies internal consistency. True if healthy.
    bool check_invariants() const;

    void print() const;


private:
    using Level = std::list<Order>;

    struct Locator {
        Side           side;
        Price          price;
        Level::iterator it;
    };

    static bool crosses(const Order& incoming, Price level_price);

    template <typename BookSide>
    static Quantity available(const Order& incoming, const BookSide& opposite);

    template <typename BookSide>
    static void erase_resting(BookSide& side, Price price, Level::iterator it);

    template <typename Bookside>
    void match(Order& incoming, Bookside& opposite, 
                        std::vector<Trade>& trades);

    void rest(const Order& order);

    std::map<Price, Level, std::greater<Price>> bids_;
    std::map<Price, Level>                      asks_;
    std::unordered_map<OrderId, Locator>        index_;
};

}  // namespace lob