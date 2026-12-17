#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace itch {

// ---- big-endian readers (work on any host byte order) ----------------------

inline std::uint16_t be16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>((p[0] << 8) | p[1]);
}
inline std::uint32_t be32(const std::uint8_t* p) {
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) |
           (std::uint32_t{p[2]} << 8) | std::uint32_t{p[3]};
}
inline std::uint64_t be48(const std::uint8_t* p) {          // the 6-byte timestamp
    return (std::uint64_t{be16(p)} << 32) | be32(p + 2);
}
inline std::uint64_t be64(const std::uint8_t* p) {
    return (std::uint64_t{be32(p)} << 32) | be32(p + 4);
}

// ---- decoded message --------------------------------------------------------

// Everything the book needs from an order-related message.
struct Event {
    std::uint64_t ref       = 0;   // order reference number
    std::uint64_t new_ref   = 0;   // only for 'U' (replace)
    std::uint64_t timestamp = 0;   // ns since midnight
    std::uint32_t shares    = 0;   // added / executed / cancelled shares
    std::uint32_t price4    = 0;   // price in 1/10000 dollar (add and replace)
    char          type      = 0;   // 'A','F','E','C','X','D','U'
    char          side      = 0;   // 'B' or 'S' (add only)
};

enum class Kind { Other, Directory, Order, Malformed };

struct Decoded {
    Kind          kind   = Kind::Other;
    std::uint16_t locate = 0;
    char          stock[8] = {};    // only for Directory
    Event         ev;
};

// Decode one message (without its 2-byte length prefix).
inline Decoded decode(const std::uint8_t* p, std::size_t len) {
    Decoded d;
    if (len < 11) {
        d.kind = Kind::Malformed;
        return d;
    }
    d.locate       = be16(p + 1);
    d.ev.type      = static_cast<char>(p[0]);
    d.ev.timestamp = be48(p + 5);

    std::size_t want = 0;           // the exact length this type must have
    switch (d.ev.type) {
        case 'R': want = 39; break;
        case 'A': want = 36; break;
        case 'F': want = 40; break;
        case 'E': want = 31; break;
        case 'C': want = 36; break;
        case 'X': want = 23; break;
        case 'D': want = 19; break;
        case 'U': want = 35; break;
        default:  return d;         // a type we don't use: Kind::Other
    }
    if (len != want) {
        d.kind = Kind::Malformed;
        return d;
    }

    switch (d.ev.type) {
        case 'R':
            std::memcpy(d.stock, p + 11, 8);
            d.kind = Kind::Directory;
            break;
        case 'A':
        case 'F':
            d.ev.ref    = be64(p + 11);
            d.ev.side   = static_cast<char>(p[19]);
            d.ev.shares = be32(p + 20);
            d.ev.price4 = be32(p + 32);
            d.kind      = Kind::Order;
            break;
        case 'E':
        case 'C':
        case 'X':
            d.ev.ref    = be64(p + 11);
            d.ev.shares = be32(p + 19);
            d.kind      = Kind::Order;
            break;
        case 'D':
            d.ev.ref = be64(p + 11);
            d.kind   = Kind::Order;
            break;
        case 'U':
            d.ev.ref     = be64(p + 11);
            d.ev.new_ref = be64(p + 19);
            d.ev.shares  = be32(p + 27);
            d.ev.price4  = be32(p + 31);
            d.kind       = Kind::Order;
            break;
    }
    return d;
}

// ---- reading a stream of length-prefixed messages ---------------------------

enum class FrameStatus { Ok, Eof, Corrupt };

inline FrameStatus read_frame(std::FILE* f, std::uint8_t* buf, std::size_t cap,
                              std::size_t& len) {
    std::uint8_t hdr[2];
    const std::size_t got = std::fread(hdr, 1, 2, f);
    if (got == 0) {
        return FrameStatus::Eof;
    }
    if (got != 2) {
        return FrameStatus::Corrupt;
    }
    len = be16(hdr);
    if (len == 0 || len > cap) {
        return FrameStatus::Corrupt;
    }
    return std::fread(buf, 1, len, f) == len ? FrameStatus::Ok
                                             : FrameStatus::Corrupt;
}

struct LoadResult {
    std::vector<Event>                events;       // target symbol only
    std::array<std::uint64_t, 256>    type_counts{};  // every message type seen
    std::uint64_t                     total     = 0;
    std::uint64_t                     malformed = 0;
    bool                              found     = false;
    bool                              truncated = false;
    std::uint16_t                     locate    = 0;
};

// Read a whole stream, keeping only order messages for `symbol`.
// max_events == 0 means no limit.
inline LoadResult load(std::FILE* f, const std::string& symbol,
                       std::size_t max_events = 0) {
    LoadResult r;

    char want[8];                                  // ITCH pads names with spaces
    std::memset(want, ' ', sizeof(want));
    std::memcpy(want, symbol.data(), std::min<std::size_t>(symbol.size(), 8));

    std::uint8_t buf[256];
    for (;;) {
        std::size_t len = 0;
        const FrameStatus st = read_frame(f, buf, sizeof(buf), len);
        if (st == FrameStatus::Eof) {
            break;
        }
        if (st == FrameStatus::Corrupt) {
            r.truncated = true;
            break;
        }
        ++r.total;
        ++r.type_counts[buf[0]];

        const Decoded d = decode(buf, len);
        switch (d.kind) {
            case Kind::Malformed:
                ++r.malformed;
                break;
            case Kind::Directory:
                if (std::memcmp(d.stock, want, 8) == 0) {
                    r.found  = true;
                    r.locate = d.locate;
                }
                break;
            case Kind::Order:
                if (r.found && d.locate == r.locate) {
                    r.events.push_back(d.ev);
                    if (max_events != 0 && r.events.size() >= max_events) {
                        return r;
                    }
                }
                break;
            case Kind::Other:
                break;
        }
    }
    return r;
}

}  // namespace itch