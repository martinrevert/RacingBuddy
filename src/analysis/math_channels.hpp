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

    // Estimated front slip angle in degrees (safe-divided against zero speed)
    std::vector<float> slipAngleDeg;

    // Derived Math Channel 1: Vehicle Slip Angle beta = atan(Vy / Vx) & empirical grip curve (LatAccel vs beta)
    std::vector<float> vehicleSlipAngleBetaDeg;
    float optimalSlipAngleBetaDeg = 0.0f;
    float peakLateralGripG = 0.0f;
    float overSlipDropoffPct = 0.0f;

    // Derived Math Channel 2: Front vs Rear Slip Angle (Ackermann Understeer/Oversteer Gradient)
    // Positive = front-tire saturation (Understeer); Negative = rear slip (Oversteer)
    std::vector<float> understeerGradientDeg;
    float meanEntryUndersteerGradDeg = 0.0f;
    float meanMidUndersteerGradDeg = 0.0f;
    float meanExitUndersteerGradDeg = 0.0f;

    // Derived Math Channel 3: Thermal Degradation Rate (dT/dt of front carcass CM in cornering |LatAccel| > 0.5G)
    std::vector<float> frontThermalDegradationRateCS;
    float maxFrontThermalRateCS = 0.0f;
    float meanCorneringThermalRateCS = 0.0f;
    float thermalHotspotDistMeters = 0.0f;
    float maxFrontSurfaceSpikeC = 0.0f;

    // Longitudinal Slip Ratios from wheel speeds (LF/RF vs LR/RR) and peak-G empirical hot pressures
    std::vector<float> frontLongitudinalSlipRatio;
    std::vector<float> rearLongitudinalSlipRatio;
    float peakBrakingSlipRatio = 0.0f;
    float peakTractionSlipRatio = 0.0f;
    std::array<float, 4> peakGripHotPressurePsi{30.0f, 30.0f, 30.0f, 30.0f};
    bool hasEmpiricalTireModelData = false;

    // P1 60Hz GR86 channels: Real Ride Heights, Splitter Clearance, ABS Cut %, and FFB Front Tire Saturation
    bool hasRideHeightMetrics = false;
    float meanDynamicRakeMm = 0.0f;          // Rear - Front real ride height (>100 km/h)
    float minSplitterRideHeightMm = 0.0f;    // Min CFSRrideHeight in motion (>25 km/h)
    bool splitterBottomingDetected = false;  // CFSRrideHeight < 5.0 mm
    bool hasBrakeAbsCutMetrics = false;
    float maxBrakeAbsCutPct = 0.0f;          // Peak BrakeABScutPct (0..100%)
    float meanBrakeAbsCutPctWhenActive = 0.0f;
    bool hasSteeringTorqueMetrics = false;
    float peakSteeringTorqueNm = 0.0f;       // Peak |SteeringWheelTorque|
    float frontTireTorqueDropoffPct = 0.0f;  // % of cornering where |steer| rises while |FFB torque| drops >12%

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
