#pragma once

#include "core/telemetry_types.hpp"

#include <array>
#include <cstddef>
#include <vector>

namespace rb {

inline constexpr std::size_t kDamperHistogramBins = 30; // -150 to +150 mm/s in 10 mm/s buckets
inline constexpr float kDamperHistMinMmS = -150.0f;
inline constexpr float kDamperHistMaxMmS = 150.0f;
inline constexpr float kLowSpeedThresholdMmS = 25.0f;

struct DamperHistogramCorner {
    std::array<float, kDamperHistogramBins> binCentersMmS{};
    std::array<float, kDamperHistogramBins> pctTime{};
    float lowSpeedBumpPct = 0.0f;
    float lowSpeedReboundPct = 0.0f;
    float highSpeedBumpPct = 0.0f;
    float highSpeedReboundPct = 0.0f;
    float lowSpeedAsymmetryRatio = 0.0f; // (bump - rebound) / (bump + rebound)
};

struct MathChannelsData {
    // BumpstopDeflection = DamperPos - BumpstopGap (front axle only on GR86)
    std::vector<float> frontLeftBumpstopDeflMm;
    std::vector<float> frontRightBumpstopDeflMm;
    float maxFrontBumpstopPenetrationMm = 0.0f;
    float bumpstopContactPctOfLap = 0.0f;

    // Estimated chassis slip angle in degrees (safe-divided against zero speed)
    std::vector<float> slipAngleDeg;

    // 2D closed track coordinates integrated from speed and yaw rate
    std::vector<float> trackMapX;
    std::vector<float> trackMapY;

    // Damper velocity histograms for FL, FR, RL, RR
    std::array<DamperHistogramCorner, 4> damperHistograms{};
};

// Computes derived engineering math channels from a single lap and GR86 setup parameters.
[[nodiscard]] MathChannelsData ComputeMathChannels(const LapTelemetryData& lap,
                                                   const gr86::GarageSetup& setup);

// Computes theoretical max G envelope radius from observed lap peaks (with safe floor).
[[nodiscard]] float EstimateFrictionCircleRadiusG(const LapTelemetryData& lap) noexcept;

} // namespace rb
