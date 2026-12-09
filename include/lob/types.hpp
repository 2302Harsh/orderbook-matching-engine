#pragma once

#include <cstdint>

namespace lob {

using OrderId  = std::uint64_t;
using Price    = std::int64_t;
using Quantity = std::uint32_t;

enum class Side : std::uint8_t { Buy, Sell };

enum class OrderType : std::uint8_t { Limit, Market };

enum class TimeInForce : std::uint8_t { GTC, IOC, FOK }; 
// GTC - Good-Till-Cancel (Normal limit order remainig quatity rests in  orderbook)
// IOC - Immediate-Or-Cancel ( trade what ever quatity is available right now and cancel rest)
// FOK - Fill or kill (trade whole quatity right away or cancel whole order)

}  // namespace lob