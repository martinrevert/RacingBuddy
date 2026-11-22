#pragma once

#include "analysis/ghost_manager.hpp"
#include "analysis/math_channels.hpp"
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

    std::vector<TelemetryFinding> findings;
};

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

[[nodiscard]] const std::vector<ChartGlossaryEntry>& GetTelemetryChartGlossary() noexcept;
[[nodiscard]] const ChartGlossaryEntry* LookupGlossaryEntry(std::string_view key) noexcept;
[[nodiscard]] std::string_view LookupGlossaryTooltip(std::string_view key) noexcept;

} // namespace rb
