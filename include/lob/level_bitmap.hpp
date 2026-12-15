#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace lob {

// A 3-layer, 64-ary bitmap over up to 64^3 = 262,144 positions.
// Supports set / clear / test, and "lowest set bit" / "highest set bit" in
// three instructions each.
class LevelBitmap {
public:
    explicit LevelBitmap(std::size_t n_bits) {
        std::size_t bits = n_bits;
        for (auto& layer : layers_) {
            const std::size_t words = (bits + 63) / 64;
            layer.assign(words == 0 ? 1 : words, 0);
            bits = layer.size();
        }
        if (layers_[2].size() != 1) {
            throw std::invalid_argument("LevelBitmap: too many price levels");
        }
    }

    void set(std::size_t i) {
        for (auto& layer : layers_) {
            layer[i >> 6] |= std::uint64_t{1} << (i & 63);
            i >>= 6;
        }
    }

    void clear(std::size_t i) {
        for (auto& layer : layers_) {
            std::uint64_t& w = layer[i >> 6];
            w &= ~(std::uint64_t{1} << (i & 63));
            if (w != 0) {
                break;              // word still has bits: parent stays set
            }
            i >>= 6;                // word is empty: clear its bit in the parent
        }
    }

    bool test(std::size_t i) const {
        return ((layers_[0][i >> 6] >> (i & 63)) & 1u) != 0;
    }

    // Lowest set bit, or -1 if none.
    std::int64_t find_first() const {
        if (layers_[2][0] == 0) {
            return -1;
        }
        std::size_t i = static_cast<std::size_t>(std::countr_zero(layers_[2][0]));
        i = (i << 6) | static_cast<std::size_t>(std::countr_zero(layers_[1][i]));
        i = (i << 6) | static_cast<std::size_t>(std::countr_zero(layers_[0][i]));
        return static_cast<std::int64_t>(i);
    }

    // Highest set bit, or -1 if none.
    std::int64_t find_last() const {
        if (layers_[2][0] == 0) {
            return -1;
        }
        std::size_t i = 63 - static_cast<std::size_t>(std::countl_zero(layers_[2][0]));
        i = (i << 6) | (63 - static_cast<std::size_t>(std::countl_zero(layers_[1][i])));
        i = (i << 6) | (63 - static_cast<std::size_t>(std::countl_zero(layers_[0][i])));
        return static_cast<std::int64_t>(i);
    }

private:
    std::array<std::vector<std::uint64_t>, 3> layers_;
};

}  // namespace lob