#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

namespace rb {

inline constexpr std::size_t kSpscCacheLine = 64;

// Lock-free Single-Producer Single-Consumer ring buffer (SKILL_CPP_MODERN-v2.md).
template <typename T, std::size_t Capacity>
class SPSCQueue {
    static_assert(Capacity >= 2 && (Capacity & (Capacity - 1)) == 0,
                  "SPSCQueue capacity must be a power of two >= 2.");
    static_assert(std::is_nothrow_move_assignable_v<T> || std::is_trivially_copyable_v<T>,
                  "SPSCQueue elements must be trivially copyable or nothrow move-assignable.");

public:
    SPSCQueue() noexcept = default;
    ~SPSCQueue() = default;

    SPSCQueue(const SPSCQueue&) = delete;
    SPSCQueue& operator=(const SPSCQueue&) = delete;

    [[nodiscard]] bool push(const T& value) noexcept {
        const std::size_t currentTail = tail_.load(std::memory_order_relaxed);
        const std::size_t currentHead = head_.load(std::memory_order_acquire);
        if ((currentTail - currentHead) >= Capacity) {
            return false; // Backpressure / queue full
        }
        buffer_[currentTail & (Capacity - 1)] = value;
        tail_.store(currentTail + 1, std::memory_order_release);
        return true;
    }

    [[nodiscard]] bool push(T&& value) noexcept {
        const std::size_t currentTail = tail_.load(std::memory_order_relaxed);
        const std::size_t currentHead = head_.load(std::memory_order_acquire);
        if ((currentTail - currentHead) >= Capacity) {
            return false;
        }
        buffer_[currentTail & (Capacity - 1)] = std::move(value);
        tail_.store(currentTail + 1, std::memory_order_release);
        return true;
    }

    [[nodiscard]] bool pop(T& outValue) noexcept {
        const std::size_t currentHead = head_.load(std::memory_order_relaxed);
        const std::size_t currentTail = tail_.load(std::memory_order_acquire);
        if (currentHead == currentTail) {
            return false; // Empty
        }
        outValue = std::move(buffer_[currentHead & (Capacity - 1)]);
        head_.store(currentHead + 1, std::memory_order_release);
        return true;
    }

    [[nodiscard]] std::size_t size_approx() const noexcept {
        const std::size_t t = tail_.load(std::memory_order_acquire);
        const std::size_t h = head_.load(std::memory_order_acquire);
        return t - h;
    }

    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return Capacity; }

private:
    alignas(kSpscCacheLine) std::array<T, Capacity> buffer_{};
    alignas(kSpscCacheLine) std::atomic<std::size_t> head_{0};
    alignas(kSpscCacheLine) std::atomic<std::size_t> tail_{0};
};

} // namespace rb
