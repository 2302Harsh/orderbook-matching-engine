#pragma once

#include <atomic>
#include <cstddef>
#include <type_traits>

namespace lob {

inline constexpr std::size_t kCacheLine = 64;

// Bounded single-producer single-consumer queue. Exactly ONE thread may call
// try_push and exactly ONE (other) thread may call try_pop.
template <typename T, std::size_t N>
class SpscQueue {
    static_assert(N >= 2 && (N & (N - 1)) == 0, "N must be a power of two");
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");

public:
    // Producer side. Returns false if the queue is full.
    bool try_push(const T& value) {
        const std::size_t t = tail_.load(std::memory_order_relaxed);
        if (t - head_cache_ == N) {                              // looks full...
            head_cache_ = head_.load(std::memory_order_acquire); // ...refresh and recheck
            if (t - head_cache_ == N) {
                return false;
            }
        }
        buf_[t & (N - 1)] = value;
        tail_.store(t + 1, std::memory_order_release);           // publish the slot
        return true;
    }

    // Consumer side. Returns false if the queue is empty.
    bool try_pop(T& out) {
        const std::size_t h = head_.load(std::memory_order_relaxed);
        if (h == tail_cache_) {                                  // looks empty...
            tail_cache_ = tail_.load(std::memory_order_acquire); // ...refresh and recheck
            if (h == tail_cache_) {
                return false;
            }
        }
        out = buf_[h & (N - 1)];
        head_.store(h + 1, std::memory_order_release);           // give the slot back
        return true;
    }

private:
    // Producer's cache line: written only by the producer.
    alignas(kCacheLine) std::atomic<std::size_t> tail_{0};
    std::size_t head_cache_ = 0;

    // Consumer's cache line: written only by the consumer.
    alignas(kCacheLine) std::atomic<std::size_t> head_{0};
    std::size_t tail_cache_ = 0;

    // The data, on its own lines. `{}` zero-fills it at construction, which
    // also touches every page now instead of during the run.
    alignas(kCacheLine) T buf_[N]{};
};

}  // namespace lob