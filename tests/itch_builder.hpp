#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <random>
#include <vector>

// Writes ITCH-format messages, and generates a random but self-consistent feed
// together with the exact set of orders that should be resting at the end.
namespace itchbuild {

using Bytes = std::vector<std::uint8_t>;

inline void put16(Bytes& b, std::uint16_t v) {
    b.push_back(static_cast<std::uint8_t>(v >> 8));
    b.push_back(static_cast<std::uint8_t>(v));
}
inline void put32(Bytes& b, std::uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) b.push_back(static_cast<std::uint8_t>(v >> s));
}
inline void put48(Bytes& b, std::uint64_t v) {
    for (int s = 40; s >= 0; s -= 8) b.push_back(static_cast<std::uint8_t>(v >> s));
}
inline void put64(Bytes& b, std::uint64_t v) {
    for (int s = 56; s >= 0; s -= 8) b.push_back(static_cast<std::uint8_t>(v >> s));
}
inline void put_stock(Bytes& b, const char* name) {
    std::uint8_t s[8];
    std::memset(s, ' ', sizeof(s));
    std::memcpy(s, name, std::min<std::size_t>(std::strlen(name), 8));
    b.insert(b.end(), s, s + 8);
}
inline void header(Bytes& m, char type, std::uint16_t locate, std::uint64_t ts) {
    m.push_back(static_cast<std::uint8_t>(type));
    put16(m, locate);
    put16(m, 0);              // tracking number
    put48(m, ts);
}
inline void frame(Bytes& out, const Bytes& m) {
    put16(out, static_cast<std::uint16_t>(m.size()));
    out.insert(out.end(), m.begin(), m.end());
}

inline void stock_directory(Bytes& out, std::uint16_t locate, const char* name) {
    Bytes m;
    header(m, 'R', locate, 0);
    put_stock(m, name);
    m.resize(39, 0);          // remaining fields are zero
    frame(out, m);
}
inline void system_event(Bytes& out, std::uint64_t ts) {
    Bytes m;
    header(m, 'S', 0, ts);
    m.push_back('O');
    frame(out, m);
}
inline void add_order(Bytes& out, std::uint16_t locate, std::uint64_t ts,
                      std::uint64_t ref, char side, std::uint32_t shares,
                      const char* name, std::uint32_t price4, bool with_mpid = false) {
    Bytes m;
    header(m, with_mpid ? 'F' : 'A', locate, ts);
    put64(m, ref);
    m.push_back(static_cast<std::uint8_t>(side));
    put32(m, shares);
    put_stock(m, name);
    put32(m, price4);
    if (with_mpid) {
        for (char c : {'M', 'P', 'I', 'D'}) m.push_back(static_cast<std::uint8_t>(c));
    }
    frame(out, m);
}
inline void executed(Bytes& out, std::uint16_t locate, std::uint64_t ts,
                     std::uint64_t ref, std::uint32_t shares, bool with_price,
                     std::uint32_t price4) {
    Bytes m;
    header(m, with_price ? 'C' : 'E', locate, ts);
    put64(m, ref);
    put32(m, shares);
    put64(m, 1);              // match number
    if (with_price) {
        m.push_back('Y');
        put32(m, price4);
    }
    frame(out, m);
}
inline void cancel_partial(Bytes& out, std::uint16_t locate, std::uint64_t ts,
                           std::uint64_t ref, std::uint32_t shares) {
    Bytes m;
    header(m, 'X', locate, ts);
    put64(m, ref);
    put32(m, shares);
    frame(out, m);
}
inline void delete_order(Bytes& out, std::uint16_t locate, std::uint64_t ts,
                         std::uint64_t ref) {
    Bytes m;
    header(m, 'D', locate, ts);
    put64(m, ref);
    frame(out, m);
}
inline void replace_order(Bytes& out, std::uint16_t locate, std::uint64_t ts,
                          std::uint64_t ref, std::uint64_t new_ref,
                          std::uint32_t shares, std::uint32_t price4) {
    Bytes m;
    header(m, 'U', locate, ts);
    put64(m, ref);
    put64(m, new_ref);
    put32(m, shares);
    put32(m, price4);
    frame(out, m);
}

// ---------------------------------------------------------------- generator

struct ModelOrder {
    std::uint16_t locate;
    char          side;       // 'B' or 'S'
    std::uint32_t shares;
    std::uint32_t price4;
    std::uint64_t seq;        // arrival order, for queue priority
};

struct SyntheticFeed {
    Bytes                                bytes;
    std::map<std::uint64_t, ModelOrder>  live;   // what should rest at the end
};

// Two stocks: locate 1 = "TEST", locate 2 = "OTHER". Buys are always below
// 100.00 and sells above it, so (like a real post-matching feed) adds never cross.
inline SyntheticFeed make_feed(std::uint64_t seed, int n_events) {
    std::mt19937_64 rng(seed);
    auto pick = [&](std::uint64_t lo, std::uint64_t hi) { return lo + rng() % (hi - lo + 1); };

    SyntheticFeed feed;
    Bytes&        out = feed.bytes;
    stock_directory(out, 1, "TEST");
    stock_directory(out, 2, "OTHER");
    system_event(out, 0);

    std::vector<std::uint64_t> refs;
    std::uint64_t next_ref = 1'000'000'000ULL;      // big, sparse, like real refs
    std::uint64_t seq      = 0;
    std::uint64_t ts       = 34'200'000'000'000ULL; // 09:30:00

    auto name = [](std::uint16_t locate) { return locate == 1 ? "TEST" : "OTHER"; };
    auto price_for = [&](char side) {
        const std::uint64_t cents = side == 'B' ? 9970 + pick(0, 29) : 10001 + pick(0, 29);
        return static_cast<std::uint32_t>(cents * 100);
    };

    auto do_add = [&] {
        const std::uint16_t locate = pick(0, 9) < 7 ? 1 : 2;
        const char          side   = pick(0, 1) ? 'B' : 'S';
        const auto          shares = static_cast<std::uint32_t>(pick(1, 500));
        const std::uint32_t price4 = price_for(side);
        const std::uint64_t ref    = next_ref;
        next_ref += pick(1, 5);
        add_order(out, locate, ts, ref, side, shares, name(locate), price4, pick(0, 9) == 0);
        feed.live[ref] = ModelOrder{locate, side, shares, price4, seq++};
        refs.push_back(ref);
    };

    for (int i = 0; i < n_events; ++i) {
        ts += pick(1, 5000);
        if (i % 5000 == 0) {
            system_event(out, ts);                  // noise the parser must skip
        }
        const std::uint64_t roll = pick(0, 99);
        if (refs.empty() || roll < 45) {
            do_add();
            continue;
        }

        const std::size_t   idx = pick(0, refs.size() - 1);
        const std::uint64_t ref = refs[idx];
        ModelOrder&         m   = feed.live[ref];

        if (roll < 65) {                            // delete
            delete_order(out, m.locate, ts, ref);
            feed.live.erase(ref);
            refs[idx] = refs.back();
            refs.pop_back();
        } else if (roll < 80) {                     // execute (E or C)
            const auto shares = static_cast<std::uint32_t>(pick(1, m.shares));
            executed(out, m.locate, ts, ref, shares, pick(0, 1) == 1, m.price4);
            m.shares -= shares;
            if (m.shares == 0) {
                feed.live.erase(ref);
                refs[idx] = refs.back();
                refs.pop_back();
            }
        } else if (roll < 85) {                     // partial cancel
            if (m.shares > 1) {
                const auto cut = static_cast<std::uint32_t>(pick(1, m.shares - 1));
                cancel_partial(out, m.locate, ts, ref, cut);
                m.shares -= cut;
            }
        } else {                                    // replace
            const std::uint64_t new_ref = next_ref;
            next_ref += pick(1, 5);
            const auto          shares = static_cast<std::uint32_t>(pick(1, 500));
            const std::uint32_t price4 = price_for(m.side);
            replace_order(out, m.locate, ts, ref, new_ref, shares, price4);
            const ModelOrder fresh{m.locate, m.side, shares, price4, seq++};
            feed.live.erase(ref);                   // `m` is dangling after this
            feed.live[new_ref] = fresh;
            refs[idx]          = new_ref;
        }
    }
    return feed;
}

}  // namespace itchbuild