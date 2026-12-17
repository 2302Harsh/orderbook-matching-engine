#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <thread>

#include <lob/spsc_queue.hpp>

TEST(Spsc, FullEmptyAndWraparound) {
    lob::SpscQueue<int, 4> q;
    int v = 0;
    EXPECT_FALSE(q.try_pop(v));                       // empty

    for (int i = 0; i < 4; ++i) EXPECT_TRUE(q.try_push(i));
    EXPECT_FALSE(q.try_push(99));                     // full: 4 items, capacity 4

    for (int i = 0; i < 4; ++i) {
        ASSERT_TRUE(q.try_pop(v));
        EXPECT_EQ(v, i);                              // FIFO order
    }
    EXPECT_FALSE(q.try_pop(v));                       // empty again

    int next = 0, expect = 0;                         // wrap the counters many times
    for (int round = 0; round < 100; ++round) {
        for (int i = 0; i < 3; ++i) ASSERT_TRUE(q.try_push(next++));
        for (int i = 0; i < 3; ++i) {
            ASSERT_TRUE(q.try_pop(v));
            ASSERT_EQ(v, expect++);
        }
    }
}

TEST(Spsc, TwoThreadsKeepOrderAcrossWraparound) {
    auto q = std::make_unique<lob::SpscQueue<std::uint64_t, 1024>>();
    constexpr std::uint64_t kN = 2'000'000;
    std::uint64_t bad = 0, sum = 0;

    std::thread consumer([&] {
        std::uint64_t v = 0;
        for (std::uint64_t i = 0; i < kN; ++i) {
            while (!q->try_pop(v)) std::this_thread::yield();
            if (v != i) ++bad;
            sum += v;
        }
    });
    for (std::uint64_t i = 0; i < kN; ++i) {
        while (!q->try_push(i)) std::this_thread::yield();
    }
    consumer.join();

    EXPECT_EQ(bad, 0u);
    EXPECT_EQ(sum, kN * (kN - 1) / 2);
}

// A multi-word payload: if publishing were broken, the consumer could see the
// new tail with only part of the struct written ("torn" read).
struct Payload {
    std::uint64_t a, b, c;
};

TEST(Spsc, MultiWordPayloadIsNeverTorn) {
    auto q = std::make_unique<lob::SpscQueue<Payload, 256>>();
    constexpr std::uint64_t kN = 1'000'000;
    std::uint64_t torn = 0;

    std::thread consumer([&] {
        Payload p{};
        for (std::uint64_t i = 0; i < kN; ++i) {
            while (!q->try_pop(p)) std::this_thread::yield();
            if (p.b != p.a * 3 || p.c != ~p.a) ++torn;
        }
    });
    for (std::uint64_t i = 0; i < kN; ++i) {
        const Payload p{i, i * 3, ~i};
        while (!q->try_push(p)) std::this_thread::yield();
    }
    consumer.join();
    EXPECT_EQ(torn, 0u);
}