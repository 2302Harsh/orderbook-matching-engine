#pragma once

#include <lob/types.hpp>

namespace lob {

struct Order {
    OrderId   id;
    Price     price;
    Quantity  quantity;
    Side      side;
    OrderType type;
    TimeInForce tif = TimeInForce::GTC;

    bool operator==(const Order&) const = default;
};

static_assert(sizeof(Order) == 24, "Order should be exactly 24 bytes");

}  // namespace lob