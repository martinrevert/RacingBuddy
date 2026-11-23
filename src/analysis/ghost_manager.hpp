#pragma once

#include "core/result.hpp"
#include "core/telemetry_types.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace rb {

class StorageRepository;

struct GhostInterpolatedState {
    float lapDistPct = 0.0f;
    float lapDistMeters = 0.0f;
    float elapsedTimeSec = 0.0f;
    float speedMs = 0.0f;
    float throttle = 0.0f;
    float brake = 0.0f;
    float steerAngleRad = 0.0f;
    float yawRateRadS = 0.0f;
    float latAccelMs2 = 0.0f;
};

// Manages the active reference Ghost lap in RAM and performs strict spatial distance interpolation.
class GhostManager {
public:
    GhostManager() = default;

    // Strict clean-RECORD eligibility rule shared across GhostManager, UI, and StorageRepository.
    [[nodiscard]] static bool IsLapEligibleForGhost(const LapTelemetryData& lap) noexcept;

    // Physical sanity check guarding against corrupt/partial/launch blobs or impossible lap times.
    [[nodiscard]] static bool IsValidGhostSampleSet(float lapTimeSeconds,
                                                      const std::vector<GhostSample>& samples,
                                                      float trackLengthMeters = 0.0f) noexcept;

    // Converts a LapTelemetryData recording into GhostSample[] (sorted strictly by LapDistPct).
    [[nodiscard]] static std::vector<GhostSample> BuildGhostSamplesFromLap(const LapTelemetryData& lap);

    // Sets a Ghost directly in memory.
    [[nodiscard]] Result<void> SetActiveGhost(int64_t trackId,
                                              float lapTimeSeconds,
                                              std::vector<GhostSample> samples,
                                              float trackLengthMeters = 0.0f);

    // Auto-bootstrap & auto-update policy (AGENTS.md Section 4A):
    // Returns true if the candidate clean lap replaced or bootstrapped the active Ghost.
    [[nodiscard]] bool ConsiderCompletedLap(const LapTelemetryData& lap,
                                            StorageRepository* repo = nullptr);

    // Loads historical best Ghost for trackId from SQLite3.
    [[nodiscard]] Result<bool> LoadBestFromRepository(StorageRepository& repo,
                                                      int64_t trackId,
                                                      float trackLengthMeters = 0.0f);

    void Clear() noexcept;

    [[nodiscard]] bool HasActiveGhost() const noexcept { return samples_.size() >= 2; }
    [[nodiscard]] int64_t ActiveTrackId() const noexcept { return trackId_; }
    [[nodiscard]] float ActiveLapTimeSeconds() const noexcept { return lapTimeSeconds_; }
    [[nodiscard]] const std::vector<GhostSample>& Samples() const noexcept { return samples_; }

    // Strict spatial alignment by LapDistPct [0.0, 1.0) — NEVER by elapsed time.
    [[nodiscard]] std::optional<GhostInterpolatedState> SampleAtLapDistPct(float lapDistPct) const noexcept;

    // Strict spatial alignment by metric distance [0.0, trackLengthMeters).
    [[nodiscard]] std::optional<GhostInterpolatedState> SampleAtDistanceMeters(float lapDistMeters,
                                                                               float trackLengthMeters) const noexcept;

    // Positive delta = driver is slower than Ghost; Negative delta = driver is faster than Ghost.
    [[nodiscard]] float ComputeTimeDeltaSeconds(float currentLapDistPct,
                                                float currentElapsedLapTimeSec) const noexcept;

    // Computes per-sample delta curve aligned by distance for Telemetry Workbench plotting.
    [[nodiscard]] std::vector<float> ComputeLapDeltaCurve(const LapTelemetryData& lap) const;

private:
    int64_t trackId_ = 0;
    float lapTimeSeconds_ = 0.0f;
    std::vector<GhostSample> samples_;
};

} // namespace rb
