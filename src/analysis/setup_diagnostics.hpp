#pragma once

#include "analysis/math_channels.hpp"
#include "analysis/stint_validator.hpp"
#include "analysis/telemetry_interpreter.hpp"
#include "analysis/tire_calculator.hpp"
#include "core/result.hpp"
#include "core/telemetry_types.hpp"
#include "core/unit_system.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace rb {

enum class SetupScenarioId : uint8_t {
  EntryUndersteer = 0,
  EntryOversteer = 1,
  MidCornerPush = 2,
  MidCornerLoose = 3,
  PowerOversteer = 4,
  PushOnExit = 5,
  AeroUndersteerHighSpeed = 6,
  AeroRearInstabilityHighSpeed = 7,
  EnduranceThermalOverpressure = 8
};

struct SetupChangeProposal {
  std::string
      component; // Closed GR86 catalog: Front ARB, Rear ARB, Front Bump Rubber,
                 // Front Spring Rate, Rear Spring Rate, Front Bump Stiffness,
                 // Rear Bump Stiffness, Front Rebound Stiffness, Rear Rebound
                 // Stiffness, Front Spring Perch Offset, Rear Spring Perch
                 // Offset, Rear Wing Angle, Front Camber, Rear Camber, Front
                 // Toe-in, Rear Toe-in, Cold Tire Pressure, Brake Pads
  std::string currentValue;
  std::string proposedValue;
  std::string secondaryAction;
  std::string engineeringReasoning;
  SetupScenarioId scenario = SetupScenarioId::MidCornerPush;
  bool isPrimary = true;
};

struct ChassisBalanceMetrics {
  float entryUndersteerPct = 0.0f;
  float entryOversteerPct = 0.0f;
  float midCornerPushPct = 0.0f;
  float midCornerLoosePct = 0.0f;
  float powerOversteerPct = 0.0f;
  float pushOnExitPct = 0.0f;
  float aeroUndersteerPct = 0.0f;
  float aeroRearInstabilityPct = 0.0f;
  float frontDamperAsymRatio = 0.0f;
  float rearDamperAsymRatio = 0.0f;
  float frontLowSpeedTimePct = 0.0f;
  float frontHighSpeedTimePct = 0.0f;
  float rearLowSpeedTimePct = 0.0f;
  float rearHighSpeedTimePct = 0.0f;
  float maxFrontBumpstopMm = 0.0f;
  float bumpstopContactPct = 0.0f;

  // Braking & electronics metrics
  float absActivePctOfBraking = 0.0f;
  float brakeOver80PctOfBraking = 0.0f;
  float maxBrakePct = 0.0f;
  float peakDecelG = 0.0f;

  // Derived empirical tire-model & vehicle dynamics metrics
  float optimalSlipAngleBetaDeg = 0.0f;
  float peakLateralGripG = 0.0f;
  float overSlipDropoffPct = 0.0f;
  float meanEntryUndersteerGradDeg = 0.0f;
  float meanMidUndersteerGradDeg = 0.0f;
  float meanExitUndersteerGradDeg = 0.0f;
  float maxFrontThermalRateCS = 0.0f;
  float meanCorneringThermalRateCS = 0.0f;
  float thermalHotspotDistMeters = 0.0f;
  float maxFrontSurfaceSpikeC = 0.0f;
  float peakBrakingSlipRatio = 0.0f;
  float peakTractionSlipRatio = 0.0f;
  std::array<float, 4> peakGripHotPressurePsi{30.0f, 30.0f, 30.0f, 30.0f};
  bool hasEmpiricalTireModelData = false;
};

enum class GarageSectionStatus : uint8_t {
  Optimal = 0,
  Attention = 1,
  ActionNeeded = 2
};

struct GarageSectionAssessment {
  std::string sectionName; // TIRES, CHASSIS > FRONT, IN-CAR DIALS, FRONT CORNERS, REAR CORNERS, REAR
  GarageSectionStatus status = GarageSectionStatus::Optimal;
  std::string whatWorksWell;
  std::string whatNeedsAdjustment;
};

struct SystemicPhaseBalance {
  std::string phaseName; // Entrada, Apoyo Medio, Salida, Alta Velocidad Aero
  float measuredUndersteerPct = 0.0f;
  float measuredOversteerPct = 0.0f;
  // Signed shift contributions (+ = more Understeer / Stability; - = more Oversteer / Rotation)
  float barsShiftPct = 0.0f;
  float springsShiftPct = 0.0f;
  float perchRakeShiftPct = 0.0f;
  float bumpstopShiftPct = 0.0f;
  float dampersShiftPct = 0.0f;
  float alignmentAeroShiftPct = 0.0f;
  float netCombinedShiftPct = 0.0f;
  bool stackingAlert = false;
  std::string coordinationNote;
};

struct SystemicBalanceAnalysis {
  float frontRollStiffnessShareCurrentPct = 55.0f;  // % RSD Delantero (Springs + ARBs + Bump Rubber)
  float frontRollStiffnessShareProposedPct = 55.0f;
  float staticRakeCurrentMm = 2.88f;                // Rear Ride Height - Front Ride Height
  float staticRakeProposedMm = 2.88f;
  float staticRakeDeltaMm = 0.0f;
  float frontBumpstopClearanceCurrentMm = 20.0f;
  float frontBumpstopClearanceProposedMm = 20.0f;
  float frontBumpstopClearanceDeltaMm = 0.0f;
  std::array<SystemicPhaseBalance, 4> phases{};
  std::vector<std::string> systemicNotes;
  bool hasCrossSubsystemConflict = false;
  bool hasStackingRisk = false;
};

struct StintAggregateSummary {
  bool valid = false;
  int32_t totalRecordingLaps = 0;
  int32_t lapsAggregated = 0;
  int32_t refuelStops = 0;
  float fuelBurnPerLapL = 0.0f;
  float totalFuelUsedL = 0.0f;
  float weightLossKg = 0.0f;
  float estimatedLapsRemaining = 0.0f;
  float noseWeightStartPct = 53.5f;
  float noseWeightEndPct = 53.5f;
  float noseWeightDriftPct = 0.0f;
  float rakeStartMm = 0.0f;
  float rakeEndMm = 0.0f;
  float rakeDriftMm = 0.0f;
  float frontRhRiseMm = 0.0f;
  float rearRhRiseMm = 0.0f;
  float rollGradientDegPerG = 0.0f;
  float measuredFrontRollSharePct = 55.0f;
  float brakingDiveMm = 0.0f;
  float lowSpeedUndersteerDeg = 0.0f;
  float highSpeedUndersteerDeg = 0.0f;
  float aeroBalanceShiftDeg = 0.0f;
  float topSpeedKmh = 0.0f;
  float rearAeroSquatMm = 0.0f;
};

struct SetupDiagnosticReport {
  bool validForSetupWork = false;
  bool hasAnalyzedLap = false;
  int32_t analyzedLapNumber = -1;
  StintValidationResult stint;
  TireDiagnosticSummary tires;
  ChassisBalanceMetrics balance;
  StintAggregateSummary stintAggregate;
  gr86::GarageSetup proposedSetup;
  std::vector<SetupChangeProposal> proposals;
  std::array<GarageSectionAssessment, 6> sectionAssessments{};
  SystemicBalanceAnalysis systemic;
  std::vector<std::string> warnings;
  std::string recommendationsJson;
};

// Car-agnostic entry point: dispatches to the active car module in CarRegistry.
[[nodiscard]] SetupDiagnosticReport
DiagnoseVehicleSetup(const TelemetryRecording &recording,
                     const TelemetryAnalysisResult *lapAnalysis = nullptr,
                     int selectedLapIndex = -1,
                     UnitSystem unitSystem = UnitSystem::Metric,
                     const TireCalibrationProfile *calibration = nullptr);

// Car-agnostic proposal validator: dispatches to the active car module in CarRegistry.
[[nodiscard]] Result<void>
ValidateVehicleSetupProposal(const SetupChangeProposal &proposal,
                             const GarageSetup &resultingSetup,
                             CarId carId = CarId::ToyotaGr86);

// Evaluates telemetry stint metrics against the 9-scenario Toyota GR86
// deterministic setup matrix.
[[nodiscard]] SetupDiagnosticReport
DiagnoseGr86Setup(const TelemetryRecording &recording,
                  const TelemetryAnalysisResult *lapAnalysis = nullptr,
                  int selectedLapIndex = -1,
                  UnitSystem unitSystem = UnitSystem::Metric,
                  const TireCalibrationProfile *calibration = nullptr);

// Validates a single setup proposal against immutable Toyota GR86 mechanical limits.
[[nodiscard]] Result<void>
ValidateGr86SetupProposal(const SetupChangeProposal &proposal,
                          const gr86::GarageSetup &resultingSetup);

} // namespace rb
