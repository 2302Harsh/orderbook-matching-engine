#pragma once

#include <lob/types.hpp>

namespace lob {

struct Trade {
    OrderId  buy_id;
    OrderId  sell_id;
    Price    price;
    Quantity quantity;

    bool operator==(const Trade&) const = default;
};

static_assert(sizeof(Trade) == 32, "Trade should be exactly 32 bytes");

}  // namespace lob