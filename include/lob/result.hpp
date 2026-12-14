#pragma once

#include <cstdint>
#include <vector>

#include <lob/trade.hpp>
#include <lob/types.hpp>

namespace lob {

enum class AddStatus : std::uint8_t {
    Rested,     // some or all of it is now sitting in the book
    Filled,     // completely traded, nothing left
    Cancelled,  // leftover was not rested (IOC, Market, or FOK that couldn't fill)
    Rejected    // invalid: zero quantity or duplicate ID
};

struct AddResult {
    std::vector<Trade> trades;
    AddStatus          status    = AddStatus::Rejected;
    Quantity           remaining = 0;
};

// Like AddResult, but the trades go into a buffer owned by the caller.
struct AddOutcome {
    AddStatus status    = AddStatus::Rejected;
    Quantity  remaining = 0;
};

}  // namespace lob