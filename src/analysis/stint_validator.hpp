#pragma once

#include "core/telemetry_types.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace rb {

enum class StintClassification : uint8_t {
    InsufficientData = 0,
    Qualifying = 1,   // >= 3 clean consistent laps
    RaceStint = 2     // >= 8 clean laps (endurance / thermal / fuel drift analysis)
};

struct StintValidationResult {
    StintClassification classification = StintClassification::InsufficientData;
    std::vector<const LapTelemetryData*> validLaps;
    std::size_t totalLaps = 0;
    std::size_t rejectedOutlaps = 0;
    std::size_t rejectedLaunchLaps = 0;
    std::size_t rejectedIncidents = 0;
    std::size_t rejectedOutliers = 0;
    float bestLapTimeSec = 0.0f;
    float paceSpreadSec = 0.0f;
    float fuelUsedLiters = 0.0f;
    std::string summaryMessage;
};

// Filters laps strictly per AGENTS.md Guardrail #3 (rejects outlaps, incident laps, and >1.0s outliers).
[[nodiscard]] StintValidationResult ValidateStintLaps(const std::vector<LapTelemetryData>& laps);

} // namespace rb
