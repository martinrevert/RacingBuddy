#pragma once

#include "analysis/tire_calculator.hpp"
#include "core/telemetry_types.hpp"
#include "core/unit_system.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace rb {

enum class IbtTireChannelMode : uint8_t {
    PitSnapshotEndOfStint = 0, // Standard GR86 behavior: temps/pressures update only when pitting/ESC
    PitSnapshotMultiStop = 1,  // Multiple pit-stop snapshots detected inside one .ibt session
    Dynamic60Hz = 2            // Continuous on-track variation detected in carcass temp / hot pressure
};

struct StintThermalLapPoint {
    int32_t lapNumber = 0;
    float lapTimeSec = 0.0f;
    bool isClean = false;
    bool isOutLap = false;
    bool isFirstLaunchLap = false;
    float peakLatG95 = 0.0f;
    float peakBrakeG95 = 0.0f;
    float peakCombinedG95 = 0.0f;
    float meanUndersteerGradDeg = 0.0f;
    float overSlipPct = 0.0f;
    float frontCarcassAvgC = 0.0f;
    float rearCarcassAvgC = 0.0f;
    float frontHotPsi = 0.0f;
    float rearHotPsi = 0.0f;
    bool hasPitSnapshotAnchor = false;
};

struct ThermalGripBin {
    float tempC = 0.0f;
    float peakCombinedG95 = 0.0f;
    float peakLatG95 = 0.0f;
    uint32_t sampleCount = 0;
};

struct StintThermalEvolutionResult {
    IbtTireChannelMode sensorMode = IbtTireChannelMode::PitSnapshotEndOfStint;
    std::string sensorModeBadge;
    std::string sensorModeExplanation;

    std::vector<StintThermalLapPoint> lapPoints;
    std::vector<ThermalGripBin> tempBins; // Populated when Dynamic60Hz or MultiStop

    int32_t switchOnLap = -1;
    int32_t peakGripLap = -1;
    int32_t thermalFalloffLap = -1;
    float peakCombinedG = 0.0f;
    float measuredOptTempMinC = gr86::kOptimalTireTempMinC;
    float measuredOptTempPeakC = gr86::kOptimalTireTempRaceMaxC;
    float measuredOptTempMaxC = gr86::kOptimalTireTempPeakMaxC;
    bool hasMeasuredTempCurve = false;

    std::string stintBehaviorSummary;
    std::vector<std::string> behaviorBullets;
};

struct PressureSweepRunSummary {
    std::string label;
    std::string trackName;
    int64_t trackId = 0;
    float trackTempC = 25.0f;
    int32_t cleanLapCount = 0;
    float bestLapSec = 0.0f;
    float meanCleanLapSec = 0.0f;

    float startingColdFrontPsi = 25.0f;
    float startingColdRearPsi = 25.0f;
    float hotFrontPsi = 30.0f;
    float hotRearPsi = 30.0f;

    float avgFrontTempC = 85.0f;
    float avgRearTempC = 82.0f;
    float frontCrownDeltaC = 0.0f;  // dTp = T_M - (T_O + T_I)/2
    float rearCrownDeltaC = 0.0f;
    float frontCamberSpreadC = 0.0f; // T_I - T_O
    float rearCamberSpreadC = 0.0f;

    float peakLatG95 = 0.0f;
    float peakBrakeG95 = 0.0f;
    float peakCombinedG95 = 0.0f;
    float steeringDegPerG = 0.0f;
    float entryUndersteerGradDeg = 0.0f;
    float midUndersteerGradDeg = 0.0f;
    float exitUndersteerGradDeg = 0.0f;
    float compositeScore = 0.0f;
};

struct PressureSweepResult {
    bool valid = false;
    int bestRunIndex = -1;
    std::vector<PressureSweepRunSummary> runs;
    std::vector<std::string> warnings;
    TireCalibrationProfile recommendedCalibration{};
    std::string verdict;
};

struct GarageDiffEntry {
    std::string section;
    std::string parameter;
    std::string valueA;
    std::string valueB;
};

struct SetupABComparisonResult {
    bool valid = false;
    std::string labelA;
    std::string labelB;
    std::string trackName;
    float trackTempAC = 25.0f;
    float trackTempBC = 25.0f;
    int32_t lapNumberA = -1;
    int32_t lapNumberB = -1;
    float lapTimeASec = 0.0f;
    float lapTimeBSec = 0.0f;
    float lapTimeDeltaSec = 0.0f; // B - A (negative = B faster)
    std::array<float, 3> sectorDeltaSec{0.0f, 0.0f, 0.0f};

    std::vector<GarageDiffEntry> garageDiffs;
    std::vector<std::string> warnings;

    // Spatially aligned traces by LapDistPct (0..trackLengthMeters)
    std::vector<float> distanceM;
    std::vector<float> speedAKmh;
    std::vector<float> speedBKmh;
    std::vector<float> deltaTimeSec; // B - A at each distance bin

    float peakLatGA = 0.0f;
    float peakLatGB = 0.0f;
    float peakBrakeGA = 0.0f;
    float peakBrakeGB = 0.0f;
    float entryUndersteerA = 0.0f;
    float entryUndersteerB = 0.0f;
    float midUndersteerA = 0.0f;
    float midUndersteerB = 0.0f;
    float exitUndersteerA = 0.0f;
    float exitUndersteerB = 0.0f;
    float bumpstopContactPctA = 0.0f;
    float bumpstopContactPctB = 0.0f;
    float frontDamperAsymA = 0.0f;
    float frontDamperAsymB = 0.0f;
    float rearDamperAsymA = 0.0f;
    float rearDamperAsymB = 0.0f;
    float hotFrontPsiA = 0.0f;
    float hotFrontPsiB = 0.0f;
    float hotRearPsiA = 0.0f;
    float hotRearPsiB = 0.0f;
    float frontTempAC = 0.0f;
    float frontTempBC = 0.0f;
    float rearTempAC = 0.0f;
    float rearTempBC = 0.0f;

    std::string verdict;
    std::vector<std::string> highlights;
};

// =========================================================================
// Full-Stint Fuel Consumption, Weight Shift, Dynamic Rake & Platform Analysis
// =========================================================================
struct StintPlatformLapPoint {
    int32_t lapNumber = 0;
    int32_t stintIndex = 1;
    float lapTimeSec = 0.0f;
    bool isClean = false;
    bool isLaunchLap = false;
    bool isInLap = false;
    bool hasIncident = false;
    float fuelStartL = 0.0f;
    float fuelEndL = 0.0f;
    float fuelBurnL = 0.0f;
    float estimatedMassKg = 1295.0f;
    float estimatedNoseWeightPct = 53.5f;
    float frontStraightDeflMm = 0.0f;
    float rearStraightDeflMm = 0.0f;
    float dynamicFrontRhMm = 0.0f;
    float dynamicRearRhMm = 0.0f;
    float dynamicRakeMm = 0.0f; // dynamicRearRhMm - dynamicFrontRhMm
    float rollGradientDegPerG = 0.0f;
    float frontRollSharePct = 55.0f;
    float brakingDiveMm = 0.0f;
    float bumpstopContactPct = 0.0f;
    float lowSpeedUndersteerDeg = 0.0f;
    float highSpeedUndersteerDeg = 0.0f;
    float peakCombinedG95 = 0.0f;
};

struct StintSegmentSummary {
    int32_t stintIndex = 1;
    int32_t startLapNumber = 0;
    int32_t endLapNumber = 0;
    int32_t lapCount = 0;
    float fuelStartL = 0.0f;
    float fuelEndL = 0.0f;
    float fuelUsedL = 0.0f;
    float weightLossKg = 0.0f;
    float rakeStartMm = 0.0f;
    float rakeEndMm = 0.0f;
    float rakeDriftMm = 0.0f;
    float noseWeightDriftPct = 0.0f;
};

struct StintFuelAndPlatformResult {
    bool valid = false;
    int32_t totalRecordingLaps = 0;
    int32_t cleanLapsAnalyzed = 0;
    int32_t totalLapsAnalyzed = 0;        // Full technical racing laps included (clean + off-pace + incident + largada + inlap)
    int32_t incidentLapsIncluded = 0;
    int32_t launchLapsIncluded = 0;
    int32_t inLapsIncluded = 0;
    int32_t refuelStops = 0;

    float fuelStartL = 0.0f;
    float fuelEndL = 0.0f;
    float totalFuelUsedL = 0.0f;          // Cumulative fuel burned across ALL laps in recording (even partial/pace/outlap + refuels)
    float fuelBurnPerLapL = 0.0f;         // Median burn across full technical racing laps
    float estimatedLapsRemaining = 0.0f;

    float startMassKg = 1295.0f;          // Weight & Nose Weight & Rake reported over longest/primary continuous stint
    float endMassKg = 1295.0f;
    float weightLossKg = 0.0f;
    float noseWeightStartPct = 53.5f;
    float noseWeightEndPct = 53.5f;
    float noseWeightDriftPct = 0.0f; // + = shifts forward as rear-biased GR86 tank empties

    float rakeStartMm = 0.0f;
    float rakeEndMm = 0.0f;
    float rakeDriftMm = 0.0f;        // + = rear rises faster than front -> more positive rake
    float frontRhRiseMm = 0.0f;
    float rearRhRiseMm = 0.0f;

    float balanceDriftDeg = 0.0f;    // late-stint minus early-stint understeer gradient
    std::vector<StintPlatformLapPoint> lapPoints;
    std::vector<StintSegmentSummary> stints;
    std::string summary;
    std::vector<std::string> findings;
};

struct SuspensionCornerLabMetrics {
    float meanStraightDeflMm = 0.0f;
    float maxCompressionMm = 0.0f;
    float maxReboundMm = 0.0f;
    float bumpstopGapMm = 20.0f;     // Front only on GR86 (rear = 0 / N/A)
    float bumpstopMarginMm = 20.0f;  // Positive = free clearance; negative = penetration into bump rubber
    float bumpstopContactPct = 0.0f;
    float lowSpeedSymmetryPct = 0.0f;
    float lowSpeedTimePct = 0.0f;
    float highSpeedTimePct = 0.0f;
    // Static garage corner geometry & weight (iRacing CarSetup.Chassis)
    float cornerWeightLbs = 0.0f;
    float rideHeightMm = 0.0f;
    float fenderHeightMm = 0.0f;
    std::string actionHint;
};

struct ChassisSuspensionLabResult {
    bool valid = false;
    int32_t lapsAggregated = 0;
    bool usingFullStint = false;

    float rollGradientDegPerG = 0.0f;
    float maxBodyRollDeg = 0.0f;
    float measuredFrontRollSharePct = 55.0f;
    float pitchGradientDegPerG = 0.0f;
    float brakingDiveMm = 0.0f;
    float accelSquatMm = 0.0f;
    float frontBumpstopContactPct = 0.0f;
    float maxFrontBumpstopPenetrationMm = 0.0f;

    // P1 60Hz real chassis/braking/steering telemetry metrics across the stint
    bool hasRealRideHeightData = false;
    float meanDynamicRakeMm = 0.0f;
    float minSplitterRideHeightMm = 0.0f;
    bool splitterBottomingDetected = false;
    bool hasBrakeAbsCutData = false;
    float maxBrakeAbsCutPct = 0.0f;
    float meanBrakeAbsCutPct = 0.0f;
    bool hasSteeringTorqueData = false;
    float peakSteeringTorqueNm = 0.0f;
    float frontTireTorqueDropoffPct = 0.0f;

    std::array<SuspensionCornerLabMetrics, 4> corners{};
    StintFuelAndPlatformResult fuelAndPlatform{};

    // Decimated 60Hz stint scatter samples for Roll vs LatG and Pitch vs LongG plots
    std::vector<float> scatterLatG;
    std::vector<float> scatterRollDeg;
    std::vector<float> scatterLongG;
    std::vector<float> scatterPitchDeg;

    std::string summary;
    std::vector<std::string> recommendations;
};

struct AeroSpeedBin {
    std::string label;
    float centerSpeedKmh = 0.0f;
    float meanUndersteerGradDeg = 0.0f;
    float peakLatG95 = 0.0f;
    uint32_t sampleCount = 0;
};

struct AeroLabResult {
    bool valid = false;
    int32_t lapsAggregated = 0;
    int currentWingDeg = 10;
    int recommendedWingDeg = 10;

    float topSpeedKmh = 0.0f;
    float fastCornerMinSpeedKmh = 0.0f;
    float fastCornerPeakLatG95 = 0.0f;
    float lowSpeedUndersteerDeg = 0.0f;   // < 110 km/h
    float highSpeedUndersteerDeg = 0.0f;  // > 130 km/h
    float aeroBalanceShiftDeg = 0.0f;     // highSpeed - lowSpeed (+ = pushes more at high speed)

    float frontAeroSquatMm = 0.0f;        // Straight compression >150 km/h vs 85-115 km/h
    float rearAeroSquatMm = 0.0f;
    float highSpeedRakeShiftMm = 0.0f;    // Negative = rear squats more than front under aero load

    std::vector<AeroSpeedBin> speedBins;
    std::string verdict;
    std::vector<std::string> notes;
};

struct AeroWingSweepRunSummary {
    std::string label;
    int wingAngleDeg = 10;
    float trackTempC = 25.0f;
    float bestLapSec = 0.0f;
    float topSpeedKmh = 0.0f;
    float fastCornerMinSpeedKmh = 0.0f;
    float fastCornerPeakLatG95 = 0.0f;
    float highSpeedUndersteerDeg = 0.0f;
    float aeroBalanceShiftDeg = 0.0f;
    float rearAeroSquatMm = 0.0f;
    float fuelBurnPerLapL = 0.0f;
};

struct AeroWingSweepResult {
    bool valid = false;
    int bestRunIndex = -1;
    std::vector<AeroWingSweepRunSummary> runs;
    std::vector<std::string> warnings;
    std::string verdict;
};

[[nodiscard]] IbtTireChannelMode DetectIbtTireChannelMode(const TelemetryRecording& recording);

[[nodiscard]] StintThermalEvolutionResult AnalyzeStintThermalEvolution(
    const TelemetryRecording& recording,
    const TireDiagnosticSummary& tires,
    UnitSystem unitSystem = UnitSystem::Metric);

[[nodiscard]] PressureSweepResult AnalyzePressureSweep(
    const std::vector<TelemetryRecording>& runs,
    const std::vector<std::string>& labels = {},
    UnitSystem unitSystem = UnitSystem::Metric);

[[nodiscard]] SetupABComparisonResult CompareSetupRunsAB(
    const TelemetryRecording& runA,
    const TelemetryRecording& runB,
    const std::string& labelA = "Run A",
    const std::string& labelB = "Run B",
    UnitSystem unitSystem = UnitSystem::Metric);

[[nodiscard]] StintFuelAndPlatformResult AnalyzeStintFuelAndPlatform(
    const TelemetryRecording& recording,
    UnitSystem unitSystem = UnitSystem::Metric);

[[nodiscard]] ChassisSuspensionLabResult AnalyzeStintChassisAndSuspension(
    const TelemetryRecording& recording,
    UnitSystem unitSystem = UnitSystem::Metric);

[[nodiscard]] AeroLabResult AnalyzeStintAerodynamics(
    const TelemetryRecording& recording,
    UnitSystem unitSystem = UnitSystem::Metric);

[[nodiscard]] AeroWingSweepResult AnalyzeAeroWingSweep(
    const std::vector<TelemetryRecording>& runs,
    const std::vector<std::string>& labels = {},
    UnitSystem unitSystem = UnitSystem::Metric);

} // namespace rb
