#include <gtest/gtest.h>

#include <initializer_list>
#include <random>
#include <set>

#include <lob/level_bitmap.hpp>

TEST(LevelBitmap, MatchesSetOracle) {
    for (std::size_t n : std::initializer_list<std::size_t>{
             1, 63, 64, 65, 4096, 4097, 65536, 262144}) {
        lob::LevelBitmap bm(n);
        std::set<std::int64_t> oracle;
        std::mt19937_64 rng(n);

        for (int step = 0; step < 20000; ++step) {
            const std::size_t i = rng() % n;
            if (rng() & 1) {
                bm.set(i);
                oracle.insert(static_cast<std::int64_t>(i));
            } else {
                bm.clear(i);
                oracle.erase(static_cast<std::int64_t>(i));
            }
            const std::int64_t first = oracle.empty() ? -1 : *oracle.begin();
            const std::int64_t last  = oracle.empty() ? -1 : *oracle.rbegin();
            ASSERT_EQ(bm.find_first(), first) << "n=" << n << " step=" << step;
            ASSERT_EQ(bm.find_last(),  last)  << "n=" << n << " step=" << step;
            ASSERT_EQ(bm.test(i), oracle.count(static_cast<std::int64_t>(i)) == 1);
        }
    }
}

TEST(LevelBitmap, RejectsTooManyLevels) {
    EXPECT_THROW(lob::LevelBitmap bm(262145), std::invalid_argument);
}