#pragma once

#include "core/telemetry_types.hpp"

#include <array>
#include <atomic>
#include <cstdint>

namespace rb {

// Lock-free wait-free Triple Buffer publisher (Thread 2 -> Thread 4) avoiding false sharing and torn reads.
template <typename T>
class TripleBuffer {
    static_assert(std::is_trivially_copyable_v<T>, "TripleBuffer requires trivially copyable payload.");

public:
    TripleBuffer() noexcept = default;

    void Publish(const T& state) noexcept {
        buffers_[writeIdx_] = state;
        const uint8_t prev = sharedState_.exchange(static_cast<uint8_t>(writeIdx_ | kDirtyBit),
                                                  std::memory_order_acq_rel);
        writeIdx_ = static_cast<uint8_t>(prev & kIndexMask);
    }

    [[nodiscard]] T ReadLatest() noexcept {
        const uint8_t current = sharedState_.load(std::memory_order_acquire);
        if ((current & kDirtyBit) != 0) {
            const uint8_t prev = sharedState_.exchange(readIdx_, std::memory_order_acq_rel);
            readIdx_ = static_cast<uint8_t>(prev & kIndexMask);
        }
        return buffers_[readIdx_];
    }

private:
    static constexpr uint8_t kIndexMask = 0x03;
    static constexpr uint8_t kDirtyBit = 0x04;

    struct alignas(kCacheLineSize) Slot {
        T data{};
        operator T&() noexcept { return data; }
        Slot& operator=(const T& v) noexcept {
            data = v;
            return *this;
        }
    };

    std::array<Slot, 3> buffers_{};
    alignas(kCacheLineSize) std::atomic<uint8_t> sharedState_{0};
    alignas(kCacheLineSize) uint8_t writeIdx_{1};
    alignas(kCacheLineSize) uint8_t readIdx_{2};
};

using TelemetryStatePublisher = TripleBuffer<TelemetrySnapshot>;

} // namespace rb
