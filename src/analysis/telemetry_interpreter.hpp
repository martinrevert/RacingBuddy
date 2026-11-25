#pragma once

#include "analysis/ghost_manager.hpp"
#include "analysis/math_channels.hpp"
#include "core/i18n.hpp"
#include "core/telemetry_types.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

enum class FindingCategory : uint8_t {
    DriverTechnique = 0, // Must be addressed before mechanical setup changes
    ChassisSetup = 1
};

enum class FindingSeverity : uint8_t {
    Info = 0,
    Warning = 1,
    Critical = 2
};

struct TelemetryFinding {
    std::string patternId;
    FindingCategory category = FindingCategory::DriverTechnique;
    FindingSeverity severity = FindingSeverity::Warning;
    std::string title;
    std::string diagnosis;
    std::string recommendation;
    float startDistMeters = 0.0f;
    float endDistMeters = 0.0f;
    float estimatedTimeLossSec = 0.0f;
    bool highTimeImpact = false; // > 0.15 s loss
};

struct TelemetryAnalysisResult {
    bool hasValidData = false;
    bool hasBrakePlateau = false;
    float absStartDist = 0.0f;
    float absEndDist = 0.0f;

    bool hasTwoStageBrake = false;
    float twoStageBrakeDist = 0.0f;

    bool missingTrailBraking = false;
    float trailBrakingOverlapPct = 0.0f;

    bool hasOverSlowing = false;
    float overSlowingDist = 0.0f;
    float overSlowingSpeedDeltaKmh = 0.0f;

    bool hasEarlyThrottle = false;
    float earlyThrottleDist = 0.0f;

    bool hasDamperAsymmetry = false;
    float frontDamperAsymmetryRatio = 0.0f;
    float rearDamperAsymmetryRatio = 0.0f;

    float frontBumpstopPenetrationMm = 0.0f;
    float bumpstopContactDist = 0.0f;

    // P1 60Hz summary KPIs surfaced in Trackside Engineer header
    bool hasRealRideHeightData = false;
    float minSplitterRideHeightMm = 0.0f;
    bool hasBrakeAbsCutData = false;
    float maxBrakeAbsCutPct = 0.0f;
    bool hasSteeringTorqueData = false;
    float frontTireTorqueDropoffPct = 0.0f;
    float maxFrontThermalRateCS = 0.0f;

    // Extended 60Hz KPIs surfaced in Trackside Engineer header & AI Dossier
    bool hasTcCutData = false;
    float tcCutActivePct = 0.0f;
    float maxTcCutPct = 0.0f;
    bool hasShiftData = false;
    int earlyShiftCount = 0;
    float revLimiterTimeSec = 0.0f;
    float meanShiftIndicatorPct = 0.0f;
    bool hasFfbClippingData = false;
    float ffbClippingPct = 0.0f;
    bool hasVertRollPitchData = false;
    float peakVertAccelG = 1.0f;
    float peakRollRateDegS = 0.0f;
    float meanEntryPitchRateDegS = 0.0f;
    bool hasWindVectorData = false;
    float meanHeadwindKmh = 0.0f;
    float maxCrosswindKmh = 0.0f;
    bool hasEngineHealthData = false;
    float maxWaterTempC = 0.0f;
    float maxOilTempC = 0.0f;
    float draftPctOfLap = 0.0f;
    float trafficCornerPctOfLap = 0.0f;

    std::vector<TelemetryFinding> findings;
};

struct CornerSegmentMetrics {
    int cornerNumber = 0;            // 1-based corner index
    bool isRightTurn = true;         // true = Right, false = Left
    float startDistMeters = 0.0f;    // Brake / entry start
    float apexDistMeters = 0.0f;     // Minimum speed apex distance
    float endDistMeters = 0.0f;      // Corner exit distance
    float entrySpeedKmh = 0.0f;
    float minApexSpeedKmh = 0.0f;
    float refMinApexSpeedKmh = 0.0f;
    float apexSpeedDeltaKmh = 0.0f;  // Pilot - Ref (+ faster, - slower)
    float sectorTimeDeltaSec = 0.0f; // Delta(end) - Delta(start) (+ losing time, - gaining)
    float brakePointDeltaM = 0.0f;   // Pilot brake start - Ref brake start (+ later, - earlier)
    float peakBrakePct = 0.0f;
    float peakAbsCutPct = 0.0f;      // BrakeABScutPct peak (0..100%) or ABS active %
    float meanUndersteerDeg = 0.0f;  // Signed Ackermann gradient (+ understeer, - oversteer)
    float peakLatG = 0.0f;
    bool hasReference = false;
    bool hasBrakePointDelta = false;
};

// Automatically segments a lap into corners and computes per-corner telemetry & reference deltas.
[[nodiscard]] std::vector<CornerSegmentMetrics> SegmentLapCorners(const LapTelemetryData& lap,
                                                                  const MathChannelsData& math,
                                                                  const GhostManager* ghost = nullptr);

struct ChartGlossaryEntry {
    std::string_view key;
    std::string_view title;
    std::string_view explanation;
    std::string_view howToUse{};
    std::string_view howToInterpret{};
    std::string_view gr86ActionGuide{};
};

// Evaluates telemetry curves and produces ranked, pedagogical findings separating driver technique vs chassis setup.
[[nodiscard]] TelemetryAnalysisResult AnalyzeLapTelemetry(const LapTelemetryData& lap,
                                                          const MathChannelsData& math,
                                                          const gr86::GarageSetup& setup,
                                                          const GhostManager* ghost = nullptr);

[[nodiscard]] const std::vector<ChartGlossaryEntry>& GetTelemetryChartGlossary(
    AppLanguage lang = GetActiveLanguage()) noexcept;
[[nodiscard]] const ChartGlossaryEntry* LookupGlossaryEntry(
    std::string_view key,
    AppLanguage lang = GetActiveLanguage()) noexcept;
[[nodiscard]] std::string_view LookupGlossaryTooltip(
    std::string_view key,
    AppLanguage lang = GetActiveLanguage()) noexcept;

} // namespace rb
