#pragma once

#include <functional>
#include <list>
#include <map>
#include <optional>
#include <vector>

#include <lob/order.hpp>
#include <lob/types.hpp>
#include <lob/trade.hpp>

namespace lob {

class OrderBook {
public:
    std::vector<Trade> add(Order order);

    std::optional<Price> best_bid() const;       
    std::optional<Price> best_ask() const;
    std::optional<Price> spread() const;
    Quantity quantity_at(Side side, Price price) const;

    void print() const;


private:
    using Level = std::list<Order>;

    static bool crosses(const Order& incoming, Price level_price);

    template <typename Bookside>
    static void match(Order& incoming, Bookside& opposite, 
                        std::vector<Trade>& trades);

    std::map<Price, Level, std::greater<Price>> bids_;
    std::map<Price, Level>                      asks_;
};

}  // namespace lob