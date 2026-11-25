#pragma once

#include <cstdint>
#include <string_view>

namespace rb {

enum class CarId : uint8_t {
  Unknown = 0,
  ToyotaGr86 = 1,
  Generic = 255
};

enum class DrivetrainType : uint8_t {
  Rwd = 0,
  Awd = 1,
  Fwd = 2
};

// Static physical, kinematic, powertrain, and garage guardrail specification for a car module.
// Each car lives in its own folder under src/cars/<car_key>/ and populates this struct.
struct CarProfileSpec {
  CarId id = CarId::Generic;
  std::string_view carKey = "generic";
  std::string_view displayName = "Generic iRacing Car";
  std::string_view shortName = "Generic";
  DrivetrainType drivetrain = DrivetrainType::Rwd;

  // Chassis geometry & steering
  float wheelbaseMeters = 2.60f;
  float steeringRatio = 13.5f;
  float fuelDensityKgPerLtr = 0.750f;
  float targetCrossWeightPct = 50.0f;

  // Powertrain & shift targets
  float optimalUpshiftRpm = 7300.0f;
  float revLimiterRpm = 7500.0f;
  float optimalBrakeMinPct = 0.65f;
  float optimalBrakeMaxPct = 0.85f;

  // Tire operating envelope
  float minColdTirePressureKpa = 140.0f;
  float minColdTirePressurePsi = 20.3f;
  float maxColdTirePressurePsi = 35.0f;
  float targetHotTirePressurePsi = 29.0f;
  float optimalTireTempMinC = 60.0f;
  float optimalTireTempRaceMaxC = 90.0f;
  float optimalTireTempPeakMaxC = 100.0f;
  float maxCamberTempSpreadC = 7.0f;

  // Garage capabilities & mechanical guardrails
  bool hasAbs = true;
  bool hasTc = true;
  bool hasAdjustableBrakeBias = true;
  float lockedBrakeBiasPct = 50.0f; // Only enforced when !hasAdjustableBrakeBias
  bool hasAdjustableRearCamber = true;
  bool hasAdjustableDifferentials = true;
  bool hasFrontBumpRubbers = true;
  bool hasRearBumpRubbers = false;
  bool allowRearToeOut = false;
  bool damperReboundInverted = false; // True on Toyota GR86 (lower clicks = stiffer rebound)

  // Static ride height & spring perch offset limits (0.0f = unenforced)
  float minFrontRideHeightMm = 0.0f;
  float minRearRideHeightMm = 0.0f;
  float minFrontPerchOffsetMm = 0.0f;
  float maxFrontPerchOffsetMm = 0.0f;
  float minRearPerchOffsetMm = 0.0f;
  float maxRearPerchOffsetMm = 0.0f;
  float frontCamberRideHeightDropMmPerDeg = 0.0f;
  int8_t minDamperClicks = 1;
  int8_t maxDamperClicks = 30;
};

} // namespace rb
