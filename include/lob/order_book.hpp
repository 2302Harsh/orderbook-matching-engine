#pragma once

#include <functional>
#include <list>
#include <map>
#include <optional>

#include <lob/order.hpp>
#include <lob/types.hpp>

namespace lob {

class OrderBook {
public:
    void add(const Order& order);

    std::optional<Price> best_bid() const;
    std::optional<Price> best_ask() const;

    void print() const;

private:
    using Level = std::list<Order>;

    std::map<Price, Level, std::greater<Price>> bids_;
    std::map<Price, Level>                      asks_;
};

}  // namespace lob