#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

#include <lob/order.hpp>
#include <lob/result.hpp>

// A deliberately dumb order book. Everything is one flat vector in arrival
// order, so "position in the vector" IS time priority. Slow but obviously right.
class ReferenceBook {
public:
    lob::AddResult add(lob::Order o) {
        using namespace lob;

        if (o.quantity == 0 || locate(o.id) != orders_.end()) {
            return {{}, AddStatus::Rejected, o.quantity};
        }

        if (o.tif == TimeInForce::FOK) {
            std::uint64_t avail = 0;
            for (const Order& r : orders_) {
                if (r.side != o.side && crosses(o, r.price)) {
                    avail += r.quantity;
                }
            }
            if (avail < o.quantity) {
                return {{}, AddStatus::Cancelled, o.quantity};
            }
        }

        AddResult res;
        while (o.quantity > 0) {
            auto best = best_match(o);
            if (best == orders_.end()) {
                break;
            }
            const Quantity fill = std::min(o.quantity, best->quantity);
            if (o.side == Side::Buy) {
                res.trades.push_back({o.id, best->id, best->price, fill});
            } else {
                res.trades.push_back({best->id, o.id, best->price, fill});
            }
            o.quantity -= fill;
            best->quantity -= fill;
            if (best->quantity == 0) {
                orders_.erase(best);
            }
        }

        res.remaining = o.quantity;
        if (o.quantity == 0) {
            res.status = AddStatus::Filled;
        } else if (o.type == OrderType::Limit && o.tif == TimeInForce::GTC) {
            orders_.push_back(o);
            res.status = AddStatus::Rested;
        } else {
            res.status = AddStatus::Cancelled;
        }
        return res;
    }

    bool cancel(lob::OrderId id) {
        auto it = locate(id);
        if (it == orders_.end()) {
            return false;
        }
        orders_.erase(it);
        return true;
    }

    std::optional<lob::AddResult> modify(lob::OrderId id, lob::Price new_price,
                                         lob::Quantity new_quantity) {
        using namespace lob;
        auto it = locate(id);
        if (it == orders_.end()) {
            return std::nullopt;
        }
        Order o = *it;
        if (new_quantity == 0) {
            orders_.erase(it);
            return AddResult{{}, AddStatus::Cancelled, 0};
        }
        if (new_price == o.price && new_quantity <= o.quantity) {
            it->quantity = new_quantity;               // stays in the same position
            return AddResult{{}, AddStatus::Rested, new_quantity};
        }
        orders_.erase(it);
        o.price    = new_price;
        o.quantity = new_quantity;
        return add(o);                                 // goes to the back
    }

    std::vector<lob::Order> snapshot(lob::Side side) const {
        std::vector<lob::Order> out;
        for (const lob::Order& o : orders_) {
            if (o.side == side) {
                out.push_back(o);
            }
        }
        // stable_sort keeps arrival order among equal prices = time priority
        std::stable_sort(out.begin(), out.end(),
                         [side](const lob::Order& a, const lob::Order& b) {
                             return side == lob::Side::Buy ? a.price > b.price
                                                           : a.price < b.price;
                         });
        return out;
    }

    std::size_t size() const { return orders_.size(); }

private:
    std::vector<lob::Order> orders_;

    std::vector<lob::Order>::iterator locate(lob::OrderId id) {
        return std::find_if(orders_.begin(), orders_.end(),
                            [id](const lob::Order& o) { return o.id == id; });
    }

    static bool crosses(const lob::Order& in, lob::Price level_price) {
        if (in.type == lob::OrderType::Market) {
            return true;
        }
        return in.side == lob::Side::Buy ? level_price <= in.price
                                         : level_price >= in.price;
    }

    std::vector<lob::Order>::iterator best_match(const lob::Order& in) {
        auto best = orders_.end();
        for (auto it = orders_.begin(); it != orders_.end(); ++it) {
            if (it->side == in.side || !crosses(in, it->price)) {
                continue;
            }
            const bool better =
                best == orders_.end() ||
                (in.side == lob::Side::Buy ? it->price < best->price
                                           : it->price > best->price);
            if (better) {
                best = it;      // strictly better only, so ties keep the earlier order
            }
        }
        return best;
    }
};