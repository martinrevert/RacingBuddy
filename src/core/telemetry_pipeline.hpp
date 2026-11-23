#pragma once

#include "analysis/coaching_engine.hpp"
#include "analysis/ghost_manager.hpp"
#include "core/atomic_snapshot.hpp"
#include "core/spsc_queue.hpp"
#include "core/telemetry_source.hpp"
#include "core/telemetry_types.hpp"

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace rb {

// Hosts Thread 1 (iRSDK Producer) and Thread 2 (60 Hz Telemetry & Coaching) with zero hot-path locks/allocs.
class TelemetryPipeline {
public:
    static constexpr std::size_t kSampleQueueCapacity = 1024;
    static constexpr std::size_t kAudioEventQueueCapacity = 128;
    static constexpr std::size_t kMaxSamplesPerLap = 16384; // >4.5 min @ 60 Hz preallocated

    TelemetryPipeline();
    ~TelemetryPipeline();

    TelemetryPipeline(const TelemetryPipeline&) = delete;
    TelemetryPipeline& operator=(const TelemetryPipeline&) = delete;

    void Start(std::unique_ptr<ITelemetrySource> source,
               std::optional<std::vector<GhostSample>> initialGhost = std::nullopt,
               int64_t ghostTrackId = 0,
               float ghostLapTimeSec = 0.0f);
    void Stop();

    [[nodiscard]] bool IsRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    [[nodiscard]] TelemetrySnapshot ReadLatestSnapshot() noexcept { return snapshotPublisher_.ReadLatest(); }
    [[nodiscard]] bool PopCoachingEvent(CoachingEvent& outEvent) noexcept { return audioEventQueue_.pop(outEvent); }
    [[nodiscard]] std::optional<LapTelemetryData> PopCompletedLap();

    [[nodiscard]] uint64_t DroppedSampleCount() const noexcept { return droppedSamples_.load(std::memory_order_relaxed); }

private:
    void ProducerLoop();
    void ConsumerLoop();
    void FinalizeCurrentLapBuffer();

    std::unique_ptr<ITelemetrySource> source_;
    std::unique_ptr<SPSCQueue<TelemetrySample, kSampleQueueCapacity>> sampleQueue_;
    SPSCQueue<CoachingEvent, kAudioEventQueueCapacity> audioEventQueue_;
    TelemetryStatePublisher snapshotPublisher_;

    // Preallocated fixed ring buffer for the current lap in Thread 2 (ZERO heap alloc during 60 Hz ticks)
    std::unique_ptr<std::array<TelemetrySample, kMaxSamplesPerLap>> currentLapRing_;
    std::size_t currentLapSampleCount_ = 0;
    int32_t currentLapNumber_ = -1;
    float currentLapStartTimeSec_ = 0.0f;
    bool lapTimerFreezeCleared_ = false;

    GhostManager ghostManager_;
    CoachingEngine coachingEngine_;
    TrackInfo trackInfo_{};

    std::mutex completedLapMutex_; // Only used when a full lap completes (~once every 90 s, never per 60 Hz tick)
    std::optional<LapTelemetryData> latestCompletedLap_;

    std::atomic<bool> running_{false};
    std::atomic<uint64_t> droppedSamples_{0};
    std::thread producerThread_;
    std::thread consumerThread_;
};

} // namespace rb
