#pragma once

#include "analysis/ghost_manager.hpp"
#include "analysis/math_channels.hpp"
#include "analysis/telemetry_interpreter.hpp"
#include "core/telemetry_types.hpp"
#include "core/unit_system.hpp"

#include <cstddef>
#include <vector>

namespace rb::ui {

// Min-max decimation preserving every peak and trough while keeping vertex count bounded by 2 * maxBuckets.
void DecimateMinMax(const std::vector<float>& srcX,
                    const std::vector<float>& srcY,
                    std::size_t maxBuckets,
                    std::vector<float>& outX,
                    std::vector<float>& outY);

class TelemetryWorkbenchView {
public:
    void SetLapData(const LapTelemetryData* lap,
                    const MathChannelsData* math,
                    const GhostManager* ghost);
    void SetUnitSystem(UnitSystem unitSystem) noexcept;

    void FocusDistanceRange(float startMeters, float endMeters, float cursorMeters) noexcept;
    void ResetZoom() noexcept;
    void Render();

    [[nodiscard]] float CursorDistanceMeters() const noexcept { return static_cast<float>(cursorDistM_); }

private:
    void RebuildPreallocatedBuffers(std::size_t maxBuckets);

    const LapTelemetryData* lap_ = nullptr;
    const MathChannelsData* math_ = nullptr;
    const GhostManager* ghost_ = nullptr;
    UnitSystem unitSystem_ = UnitSystem::Metric;
    UnitSystem lastBuiltUnitSystem_ = UnitSystem::Metric;

    double xMin_ = 0.0;
    double xMax_ = 3660.0;
    double cursorDistM_ = -1.0;
    bool pendingAxisReset_ = false;
    bool pendingAxisFocus_ = false;

    std::size_t lastSampleCount_ = 0;
    std::size_t lastBucketTarget_ = 0;
    const LapTelemetryData* lastLapPtr_ = nullptr;
    float lastGhostLapTime_ = -1.0f;

    // Preallocated rendering buffers (zero heap allocations inside Render steady state)
    std::vector<float> decDist_;
    std::vector<float> decSpeed_;
    std::vector<float> decDeltaX_;
    std::vector<float> decDelta_;
    std::vector<float> decGhostX_;
    std::vector<float> decGhostSpeed_;

    std::vector<float> decPedalX_;
    std::vector<float> decThrottle_;
    std::vector<float> decBrakeX_;
    std::vector<float> decBrake_;
    std::vector<float> decAbsX_;
    std::vector<float> decAbs_;

    std::vector<float> decSteerX_;
    std::vector<float> decSteer_;
    std::vector<float> decYawX_;
    std::vector<float> decYaw_;

    std::vector<float> decTcCutX_;
    std::vector<float> decTcCut_;
    std::vector<float> decRpmX_;
    std::vector<float> decRpm_;
    std::vector<float> decShiftIndX_;
    std::vector<float> decShiftInd_;
    std::vector<float> decAbsCutX_;
    std::vector<float> decAbsCut_;
    std::vector<float> earlyShiftX_;
    std::vector<float> earlyShiftY_;
    std::vector<float> lateShiftX_;
    std::vector<float> lateShiftY_;

    std::vector<float> ggLat_;
    std::vector<float> ggLong_;
    std::vector<float> ggEnvelopeX_;
    std::vector<float> ggEnvelopeY_;

    std::vector<float> rawDelta_;
    std::vector<float> rawGhostSpeed_;
    std::vector<float> rawAbsScaled_;

    std::vector<float> mapGainX_;
    std::vector<float> mapGainY_;
    std::vector<float> mapLossX_;
    std::vector<float> mapLossY_;
    std::vector<float> trackOutlineX_;
    std::vector<float> trackOutlineY_;
    std::vector<float> damperBinCenters_;
    std::vector<CornerSegmentMetrics> corners_;
};

} // namespace rb::ui
