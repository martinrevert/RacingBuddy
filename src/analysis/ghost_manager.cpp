#include "analysis/ghost_manager.hpp"
#include "db/storage_repository.hpp"

#include <algorithm>
#include <cmath>

namespace rb {
namespace {

constexpr float kDegToRad = 0.0174532925f;

[[nodiscard]] float Lerp(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

[[nodiscard]] GhostInterpolatedState InterpolateBetween(const GhostSample& a,
                                                      const GhostSample& b,
                                                      float t,
                                                      float queryPct) noexcept {
    GhostInterpolatedState out{};
    out.lapDistPct = queryPct;
    out.lapDistMeters = Lerp(a.lapDistMeters, b.lapDistMeters, t);
    out.elapsedTimeSec = Lerp(a.elapsedTimeSec, b.elapsedTimeSec, t);
    out.speedMs = Lerp(a.speedMs, b.speedMs, t);
    out.throttle = Lerp(a.throttle, b.throttle, t);
    out.brake = Lerp(a.brake, b.brake, t);
    out.steerAngleRad = Lerp(a.steerAngleRad, b.steerAngleRad, t);
    out.yawRateRadS = Lerp(a.yawRateRadS, b.yawRateRadS, t);
    out.latAccelMs2 = Lerp(a.latAccelMs2, b.latAccelMs2, t);
    return out;
}

} // namespace

bool GhostManager::IsLapEligibleForGhost(const LapTelemetryData& lap) noexcept {
    return lap.isValid && !lap.isOutLap && !lap.isInLap && !lap.isPaceLap &&
           !lap.isIncomplete && !lap.isFirstLaunchLap &&
           lap.incidentCount == 0 && lap.lapTimeSeconds > 5.0f && lap.size() >= 2;
}

bool GhostManager::IsValidGhostSampleSet(float lapTimeSeconds,
                                         const std::vector<GhostSample>& samples,
                                         float trackLengthMeters) noexcept {
    if (samples.size() < 2 || !std::isfinite(lapTimeSeconds) || lapTimeSeconds < 12.0f) {
        return false;
    }
    if (trackLengthMeters > 100.0f) {
        const float avgSpeedMs = trackLengthMeters / lapTimeSeconds;
        // GR86 physical ceiling is well below 80 m/s (288 km/h) lap-average
        if (!std::isfinite(avgSpeedMs) || avgSpeedMs > 80.0f) {
            return false;
        }
    }
    float minPct = 1.0f;
    float maxPct = 0.0f;
    float minElapsed = samples.front().elapsedTimeSec;
    float maxElapsed = samples.back().elapsedTimeSec;
    for (const auto& s : samples) {
        if (!std::isfinite(s.lapDistPct) || !std::isfinite(s.elapsedTimeSec)) {
            return false;
        }
        minPct = std::min(minPct, s.lapDistPct);
        maxPct = std::max(maxPct, s.lapDistPct);
        minElapsed = std::min(minElapsed, s.elapsedTimeSec);
        maxElapsed = std::max(maxElapsed, s.elapsedTimeSec);
    }
    if ((maxPct - minPct) < 0.85f) {
        return false;
    }
    if (minElapsed > 5.0f || maxElapsed < 0.70f * lapTimeSeconds || maxElapsed > lapTimeSeconds + 3.0f) {
        return false;
    }
    return true;
}

std::vector<GhostSample> GhostManager::BuildGhostSamplesFromLap(const LapTelemetryData& lap) {
    std::vector<GhostSample> out;
    const std::size_t n = lap.size();
    out.reserve(n);

    for (std::size_t i = 0; i < n; ++i) {
        GhostSample gs{};
        gs.lapDistPct = std::clamp(FiniteOr(lap.lapDistPct[i]), 0.0f, 0.99999f);
        gs.lapDistMeters = FiniteOr(i < lap.lapDistMeters.size() ? lap.lapDistMeters[i] : 0.0f);
        gs.elapsedTimeSec = FiniteOr(i < lap.sampleTimeSec.size() ? lap.sampleTimeSec[i] : 0.0f);
        gs.speedMs = FiniteOr(i < lap.speedKmh.size() ? lap.speedKmh[i] / 3.6f : 0.0f);
        gs.throttle = std::clamp(FiniteOr(i < lap.throttlePct.size() ? lap.throttlePct[i] * 0.01f : 0.0f), 0.0f, 1.0f);
        gs.brake = std::clamp(FiniteOr(i < lap.brakePct.size() ? lap.brakePct[i] * 0.01f : 0.0f), 0.0f, 1.0f);
        gs.steerAngleRad = FiniteOr(i < lap.steerAngleDeg.size() ? lap.steerAngleDeg[i] * kDegToRad : 0.0f);
        gs.yawRateRadS = FiniteOr(i < lap.yawRateRadS.size() ? lap.yawRateRadS[i] : 0.0f);
        gs.latAccelMs2 = FiniteOr(i < lap.latAccelG.size() ? lap.latAccelG[i] * 9.80665f : 0.0f);
        out.push_back(gs);
    }

    std::sort(out.begin(), out.end(), [](const GhostSample& a, const GhostSample& b) {
        return a.lapDistPct < b.lapDistPct;
    });

    // Deduplicate identical LapDistPct points while keeping ascending elapsedTimeSec
    out.erase(std::unique(out.begin(), out.end(), [](const GhostSample& a, const GhostSample& b) {
        return std::fabs(a.lapDistPct - b.lapDistPct) < 1e-6f;
    }), out.end());

    return out;
}

Result<void> GhostManager::SetActiveGhost(int64_t trackId,
                                          float lapTimeSeconds,
                                          std::vector<GhostSample> samples,
                                          float trackLengthMeters) {
    if (!IsValidGhostSampleSet(lapTimeSeconds, samples, trackLengthMeters)) {
        return ErrorCode::InvalidArgument;
    }
    std::sort(samples.begin(), samples.end(), [](const GhostSample& a, const GhostSample& b) {
        return a.lapDistPct < b.lapDistPct;
    });
    trackId_ = trackId;
    lapTimeSeconds_ = lapTimeSeconds;
    samples_ = std::move(samples);
    return Result<void>::Ok();
}

bool GhostManager::ConsiderCompletedLap(const LapTelemetryData& lap, StorageRepository* repo) {
    if (!IsLapEligibleForGhost(lap)) {
        return false;
    }

    const bool shouldReplace = !HasActiveGhost() ||
                               (trackId_ != lap.trackId) ||
                               (lap.lapTimeSeconds < lapTimeSeconds_);
    if (!shouldReplace) {
        return false;
    }

    auto ghostSamples = BuildGhostSamplesFromLap(lap);
    if (!IsValidGhostSampleSet(lap.lapTimeSeconds, ghostSamples, lap.trackLengthMeters)) {
        return false;
    }

    if (repo != nullptr && repo->IsOpen()) {
        (void)repo->SaveGhostLap(lap.trackId, lap.lapTimeSeconds, true, ghostSamples);
    }

    trackId_ = lap.trackId;
    lapTimeSeconds_ = lap.lapTimeSeconds;
    samples_ = std::move(ghostSamples);
    return true;
}

Result<bool> GhostManager::LoadBestFromRepository(StorageRepository& repo,
                                                  int64_t trackId,
                                                  float trackLengthMeters) {
    auto recRes = repo.LoadBestGhostForTrack(trackId);
    if (!recRes) return recRes.error();
    if (!recRes.value().has_value()) return false;

    const auto& rec = recRes.value().value();
    auto setRes = SetActiveGhost(rec.trackId, rec.lapTimeSeconds, rec.samples, trackLengthMeters);
    if (!setRes) return false;
    return true;
}

void GhostManager::Clear() noexcept {
    trackId_ = 0;
    lapTimeSeconds_ = 0.0f;
    samples_.clear();
}

std::optional<GhostInterpolatedState> GhostManager::SampleAtLapDistPct(float lapDistPct) const noexcept {
    if (!HasActiveGhost() || !std::isfinite(lapDistPct)) {
        return std::nullopt;
    }

    float pct = std::fmod(lapDistPct, 1.0f);
    if (pct < 0.0f) pct += 1.0f;

    // Binary search first sample with s.lapDistPct > pct
    auto it = std::upper_bound(samples_.begin(), samples_.end(), pct,
                               [](float val, const GhostSample& s) {
                                   return val < s.lapDistPct;
                               });

    if (it == samples_.begin()) {
        // Wrap around between last sample (e.g. 0.999) and first sample (e.g. 0.001)
        const GhostSample& prev = samples_.back();
        const GhostSample& next = samples_.front();
        const float span = (1.0f - prev.lapDistPct) + next.lapDistPct;
        const float offset = (pct >= prev.lapDistPct) ? (pct - prev.lapDistPct) : ((1.0f - prev.lapDistPct) + pct);
        const float t = std::clamp(SafeDivide(offset, span, 0.0f), 0.0f, 1.0f);

        // Adjust elapsed time across start/finish wrap using total lapTimeSeconds_
        GhostSample wrappedNext = next;
        wrappedNext.elapsedTimeSec = lapTimeSeconds_ + next.elapsedTimeSec;
        GhostInterpolatedState st = InterpolateBetween(prev, wrappedNext, t, pct);
        if (st.elapsedTimeSec >= lapTimeSeconds_) {
            st.elapsedTimeSec -= lapTimeSeconds_;
        }
        return st;
    }

    if (it == samples_.end()) {
        // Wrap around between last sample and lap finish (elapsed = lapTimeSeconds_)
        const GhostSample& prev = samples_.back();
        const GhostSample& next = samples_.front();
        const float span = (1.0f - prev.lapDistPct) + next.lapDistPct;
        const float offset = pct - prev.lapDistPct;
        const float t = std::clamp(SafeDivide(offset, span, 0.0f), 0.0f, 1.0f);

        GhostSample wrappedNext = next;
        wrappedNext.elapsedTimeSec = lapTimeSeconds_ + next.elapsedTimeSec;
        return InterpolateBetween(prev, wrappedNext, t, pct);
    }

    const GhostSample& b = *it;
    const GhostSample& a = *(it - 1);
    const float span = b.lapDistPct - a.lapDistPct;
    const float t = std::clamp(SafeDivide(pct - a.lapDistPct, span, 0.0f), 0.0f, 1.0f);
    return InterpolateBetween(a, b, t, pct);
}

std::optional<GhostInterpolatedState> GhostManager::SampleAtDistanceMeters(float lapDistMeters,
                                                                           float trackLengthMeters) const noexcept {
    if (trackLengthMeters <= 1.0f) return std::nullopt;
    return SampleAtLapDistPct(SafeDivide(lapDistMeters, trackLengthMeters, 0.0f));
}

float GhostManager::ComputeTimeDeltaSeconds(float currentLapDistPct,
                                            float currentElapsedLapTimeSec) const noexcept {
    const auto ghost = SampleAtLapDistPct(currentLapDistPct);
    if (!ghost.has_value()) return 0.0f;
    return currentElapsedLapTimeSec - ghost->elapsedTimeSec;
}

std::vector<float> GhostManager::ComputeLapDeltaCurve(const LapTelemetryData& lap) const {
    std::vector<float> deltas(lap.size(), 0.0f);
    if (!HasActiveGhost()) return deltas;

    for (std::size_t i = 0; i < lap.size(); ++i) {
        const float t = (i < lap.sampleTimeSec.size()) ? lap.sampleTimeSec[i] : 0.0f;
        deltas[i] = ComputeTimeDeltaSeconds(lap.lapDistPct[i], t);
    }
    return deltas;
}

} // namespace rb
