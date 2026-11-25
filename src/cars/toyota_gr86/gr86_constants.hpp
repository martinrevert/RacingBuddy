#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace rb::gr86 {

// Toyota GR86 immutable physical constants & garage option enums (AGENTS.md &
// Official Toyota GR86 Manual V2)
inline constexpr float kLockedBrakeBiasPct = 50.0f;
inline constexpr float kMinColdTirePressureKpa = 172.0f;
inline constexpr float kMinColdTirePressurePsi =
    172.0f * 0.14503774f; // ~24.95 psi (25.0 psi legal floor in iRacing GR86)
inline constexpr float kMaxColdTirePressurePsi = 32.0f;
inline constexpr float kTargetHotTirePressurePsi = 30.0f;
inline constexpr float kTargetCrossWeightPct = 50.0f;
inline constexpr float kOptimalBrakeMinPct = 0.65f;
inline constexpr float kOptimalBrakeMaxPct = 0.80f;
inline constexpr float kWheelbaseMeters = 2.575f;
inline constexpr float kSteeringRatio = 13.5f;
inline constexpr float kOptimalUpshiftRpm = 7300.0f;
inline constexpr float kRevLimiterRpm = 7420.0f;
inline constexpr float kFuelDensityKgPerLtr = 0.750f;
// GR86 Cup Michelin tire operating window observed across real iRacing .ibt
// sessions (55-85 C carcass)
inline constexpr float kOptimalTireTempMinC = 60.0f;
inline constexpr float kOptimalTireTempRaceMaxC = 85.0f;
inline constexpr float kOptimalTireTempPeakMaxC = 92.0f;
inline constexpr float kMaxCamberTempSpreadC = 7.0f;

// Discrete iRacing Toyota GR86 garage spring rate options (N/mm) and damper
// click bounds
inline constexpr std::array<float, 4> kFrontSpringRatesNmm{53.0f, 61.0f, 70.0f,
                                                           78.0f};
inline constexpr std::array<float, 4> kRearSpringRatesNmm{53.0f, 61.0f, 70.0f,
                                                          98.0f};
inline constexpr int8_t kMinDamperClicks = 1;
inline constexpr int8_t kMaxDamperClicks = 30;

// iRacing Toyota GR86 Cup minimum legal static ride heights & mechanical
// spring perch offset bounds (Front & Rear).
// Note: Decreasing Spring Perch Offset (- mm) increases preload -> RAISES ride height.
//       Increasing Spring Perch Offset (+ mm) decreases preload -> LOWERS ride height.
//       Adding negative Front Camber (-0.2 deg) lowers static Front Ride Height by ~0.7 mm.
inline constexpr float kMinFrontRideHeightMm = 111.0f;            // ~4.370 in tech floor
inline constexpr float kMinRearRideHeightMm = 114.0f;             // ~4.488 in tech floor
inline constexpr float kMinFrontPerchOffsetMm = 70.0f;            // max front ride height mechanical limit
inline constexpr float kMaxFrontPerchOffsetMm = 125.0f;           // min front ride height mechanical limit
inline constexpr float kMinRearPerchOffsetMm = 65.0f;             // max rear ride height mechanical limit
inline constexpr float kMaxRearPerchOffsetMm = 125.0f;            // min rear ride height mechanical limit
inline constexpr float kFrontCamberRideHeightDropMmPerDeg = 3.5f; // ~0.7 mm drop per -0.2 deg camber

[[nodiscard]] inline float
StepDiscreteSpringRateNmm(float currentNmm, const std::array<float, 4> &ladder,
                          int stepDir) noexcept {
  std::size_t bestIdx = 0;
  float bestDiff = std::fabs(currentNmm - ladder[0]);
  for (std::size_t i = 1; i < ladder.size(); ++i) {
    const float d = std::fabs(currentNmm - ladder[i]);
    if (d < bestDiff) {
      bestDiff = d;
      bestIdx = i;
    }
  }
  int nextIdx = static_cast<int>(bestIdx) + stepDir;
  if (nextIdx < 0)
    nextIdx = 0;
  if (nextIdx >= static_cast<int>(ladder.size()))
    nextIdx = static_cast<int>(ladder.size()) - 1;
  return ladder[static_cast<std::size_t>(nextIdx)];
}

[[nodiscard]] inline float StepFrontSpringRateNmm(float currentNmm,
                                                  int stepDir) noexcept {
  return StepDiscreteSpringRateNmm(currentNmm, kFrontSpringRatesNmm, stepDir);
}

[[nodiscard]] inline float StepRearSpringRateNmm(float currentNmm,
                                                 int stepDir) noexcept {
  return StepDiscreteSpringRateNmm(currentNmm, kRearSpringRatesNmm, stepDir);
}

enum class BrakePadCompound : uint8_t {
  LowFriction = 0,
  MediumFriction = 1,
  HighFriction = 2
};

enum class FrontArbSize : uint8_t { Disconnected = 0, Soft = 1, Stiff = 2 };

enum class RearArbSize : uint8_t { Disconnected = 0, Soft = 1 };

enum class RearWingAngle : uint8_t { Deg5 = 5, Deg10 = 10, Deg15 = 15 };

struct GarageSetup {
  // Tires (LF, RF, LR, RR)
  std::array<float, 4> startingColdPsi{25.0f, 25.0f, 25.0f, 25.0f};
  std::array<float, 4> lastHotPsi{30.0f, 30.0f, 30.0f, 30.0f};
  std::array<std::array<float, 3>, 4>
      lastTempsOmiC{}; // [corner][0=Outer, 1=Middle, 2=Inner]
  std::array<std::array<float, 3>, 4> treadRemainingPct{
      {{100.0f, 100.0f, 100.0f},
       {100.0f, 100.0f, 100.0f},
       {100.0f, 100.0f, 100.0f},
       {100.0f, 100.0f, 100.0f}}};

  // Brakes & Electronics (Brake bias is structurally locked at 50.0% on Toyota GR86)
  float brakeBiasPct = kLockedBrakeBiasPct;
  BrakePadCompound brakePads = BrakePadCompound::MediumFriction;
  uint8_t absSetting = 2; // 0..3
  uint8_t tcSetting = 1;  // 0..3

  // Suspension & Dampers (iRacing Toyota GR86 discrete spring rates:
  // 53/61/70/78 F, 53/61/70/98 R)
  float frontSpringRateNmm = 61.0f;
  float rearSpringRateNmm = 61.0f;
  int8_t frontBumpClicks = 0;
  int8_t rearBumpClicks = 0;
  int8_t frontReboundClicks = 0;
  int8_t rearReboundClicks = 0;
  float frontSpringPerchOffsetMm = 0.0f;
  float rearSpringPerchOffsetMm = 0.0f;
  float frontBumpRubberLengthMm = 20.0f; // Front axle ONLY on GR86

  // Per-corner static garage readings (Official Toyota GR86 Manual V2 defaults,
  // LF/RF/LR/RR)
  std::array<float, 4> cornerWeightLbs{816.0f, 778.0f, 721.0f, 681.0f};
  std::array<float, 4> rideHeightMm{112.85f, 112.83f, 115.72f, 115.72f};
  std::array<float, 4> fenderHeightMm{590.55f, 590.04f, 603.25f, 603.25f};
  std::array<float, 4> cornerSpringPerchOffsetMm{87.50f, 92.00f, 73.00f,
                                                 78.51f};

  // Anti-Roll Bars
  FrontArbSize frontArbSize = FrontArbSize::Soft;
  uint8_t frontArbSetting = 2; // 1..3
  RearArbSize rearArbSize = RearArbSize::Soft;
  uint8_t rearArbSetting = 1; // 1..2 when Soft

  // Alignment
  float frontCamberDeg = -3.2f;
  float rearCamberDeg = -2.8f;
  float frontToeInMm = -1.0f; // Negative = toe-out
  float rearToeInMm = 2.0f; // Guardrail: must remain >= 0 on GR86 (never rear toe-out)

  // Aero, Weight & Fuel
  RearWingAngle rearWingAngle = RearWingAngle::Deg10;
  float crossWeightPct = kTargetCrossWeightPct;
  float noseWeightPct = 53.5f;
  float fuelLevelLiters = 25.0f;
};

[[nodiscard]] constexpr bool IsValidRearWingAngle(int degrees) noexcept {
  return degrees == 5 || degrees == 10 || degrees == 15;
}

} // namespace rb::gr86
