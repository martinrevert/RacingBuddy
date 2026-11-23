#include "core/telemetry_pipeline.hpp"
#include "core/ibt_reader.hpp"

#include <chrono>

namespace rb {

TelemetryPipeline::TelemetryPipeline()
    : sampleQueue_(std::make_unique<SPSCQueue<TelemetrySample, kSampleQueueCapacity>>()),
      currentLapRing_(std::make_unique<std::array<TelemetrySample, kMaxSamplesPerLap>>()) {}

TelemetryPipeline::~TelemetryPipeline() {
    Stop();
}

void TelemetryPipeline::Start(std::unique_ptr<ITelemetrySource> source,
                              std::optional<std::vector<GhostSample>> initialGhost,
                              int64_t ghostTrackId,
                              float ghostLapTimeSec) {
    Stop();
    source_ = std::move(source);
    if (!source_) return;

    trackInfo_ = source_->GetSessionMetadata().track;
    if (trackInfo_.trackLengthMeters <= 1.0f) {
        trackInfo_.trackLengthMeters = 3660.0f;
    }

    ghostManager_.Clear();
    if (initialGhost.has_value() && initialGhost->size() >= 2) {
        (void)ghostManager_.SetActiveGhost(ghostTrackId, ghostLapTimeSec, std::move(*initialGhost));
        coachingEngine_.RebuildCornerMapFromGhost(ghostManager_, trackInfo_.trackLengthMeters);
    }

    currentLapSampleCount_ = 0;
    currentLapNumber_ = -1;
    currentLapStartTimeSec_ = 0.0f;
    lapTimerFreezeCleared_ = false;
    droppedSamples_.store(0, std::memory_order_relaxed);

    running_.store(true, std::memory_order_release);
    producerThread_ = std::thread(&TelemetryPipeline::ProducerLoop, this);
    consumerThread_ = std::thread(&TelemetryPipeline::ConsumerLoop, this);
}

void TelemetryPipeline::Stop() {
    running_.store(false, std::memory_order_release);
    if (producerThread_.joinable()) {
        producerThread_.join();
    }
    if (consumerThread_.joinable()) {
        consumerThread_.join();
    }
    if (source_) {
        source_->Disconnect();
        source_.reset();
    }
}

std::optional<LapTelemetryData> TelemetryPipeline::PopCompletedLap() {
    std::lock_guard<std::mutex> lock(completedLapMutex_);
    if (!latestCompletedLap_.has_value()) return std::nullopt;
    auto out = std::move(latestCompletedLap_);
    latestCompletedLap_.reset();
    return out;
}

void TelemetryPipeline::ProducerLoop() {
    while (running_.load(std::memory_order_acquire)) {
        if (!source_->IsConnected()) {
            if (!source_->Connect()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                continue;
            }
            trackInfo_ = source_->GetSessionMetadata().track;
            if (trackInfo_.trackLengthMeters <= 1.0f) {
                trackInfo_.trackLengthMeters = 3660.0f;
            }
        }

        TelemetrySample sample{};
        if (source_->PollNextSample(sample)) {
            if (!sampleQueue_->push(sample)) {
                if (source_->IsRealTimeBlocking()) {
                    droppedSamples_.fetch_add(1, std::memory_order_relaxed);
                } else {
                    while (running_.load(std::memory_order_acquire) && !sampleQueue_->push(sample)) {
                        std::this_thread::yield();
                    }
                }
            }
        } else {
            // Brief yield only when source has no new event (e.g. offline replay EOF)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
}

void TelemetryPipeline::FinalizeCurrentLapBuffer() {
    if (currentLapSampleCount_ < 30) {
        currentLapSampleCount_ = 0;
        return;
    }

    std::vector<TelemetrySample> slice(currentLapRing_->begin(),
                                       currentLapRing_->begin() + static_cast<std::ptrdiff_t>(currentLapSampleCount_));
    auto laps = SegmentSamplesIntoLaps(slice, trackInfo_);
    if (!laps.empty()) {
        LapTelemetryData completed = std::move(laps.back());
        if (ghostManager_.ConsiderCompletedLap(completed, nullptr)) {
            coachingEngine_.RebuildCornerMapFromGhost(ghostManager_, trackInfo_.trackLengthMeters);
        }
        std::lock_guard<std::mutex> lock(completedLapMutex_);
        latestCompletedLap_ = std::move(completed);
    }
    currentLapSampleCount_ = 0;
}

void TelemetryPipeline::ConsumerLoop() {
    int emptySpins = 0;
    while (running_.load(std::memory_order_acquire)) {
        TelemetrySample sample{};
        if (!sampleQueue_->pop(sample)) {
            if (++emptySpins < 64) {
                std::this_thread::yield();
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            continue;
        }
        emptySpins = 0;

        if (currentLapNumber_ < 0) {
            currentLapNumber_ = sample.lap;
            currentLapStartTimeSec_ = static_cast<float>(sample.sessionTimeSec);
            lapTimerFreezeCleared_ = (sample.lapCurrentLapTimeSec >= 0.0f && sample.lapCurrentLapTimeSec < 5.0f);
        } else if (sample.lap != currentLapNumber_) {
            FinalizeCurrentLapBuffer();
            currentLapNumber_ = sample.lap;
            currentLapStartTimeSec_ = static_cast<float>(sample.sessionTimeSec);
            lapTimerFreezeCleared_ = false;
        }

        if (currentLapSampleCount_ < kMaxSamplesPerLap) {
            (*currentLapRing_)[currentLapSampleCount_++] = sample;
        }

        const float sinceLapStartSec = std::max(0.0f, static_cast<float>(sample.sessionTimeSec) - currentLapStartTimeSec_);
        if (!lapTimerFreezeCleared_ &&
            sample.lapCurrentLapTimeSec >= 0.0f &&
            sample.lapCurrentLapTimeSec <= std::max(4.0f, sinceLapStartSec + 1.25f)) {
            lapTimerFreezeCleared_ = true;
        }
        const float elapsedLapTime = (lapTimerFreezeCleared_ && sample.lapCurrentLapTimeSec > 0.0f)
                                         ? sample.lapCurrentLapTimeSec
                                         : sinceLapStartSec;

        CoachingEvent evt{};
        if (coachingEngine_.ProcessSample(sample, ghostManager_, trackInfo_.trackLengthMeters, evt)) {
            (void)audioEventQueue_.push(evt);
        }

        TelemetrySnapshot snap{};
        snap.tickNumber = sample.tickCount;
        snap.speedMs = sample.speedMs;
        snap.lapDistMeters = sample.lapDistMeters;
        snap.lapDistPct = sample.lapDistPct;
        snap.throttle = sample.throttle;
        snap.brake = sample.brake;
        snap.steerAngleRad = sample.steeringWheelAngleRad;
        snap.absIntervening = sample.brakeAbsActive;
        snap.isInPitLane = sample.isInPitLane;
        snap.onTrack = sample.onTrack;
        snap.connected = true;
        snap.currentEvent = coachingEngine_.ActiveBannerEvent();

        if (const auto ghost = ghostManager_.SampleAtLapDistPct(sample.lapDistPct); ghost.has_value()) {
            snap.ghostThrottle = ghost->throttle;
            snap.ghostBrake = ghost->brake;
            snap.deltaToGhostSec = elapsedLapTime - ghost->elapsedTimeSec;
        }

        snapshotPublisher_.Publish(snap);
    }
}

} // namespace rb
