#include "analysis/stint_validator.hpp"
#include "core/unit_system.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace rb {

StintValidationResult ValidateStintLaps(const std::vector<LapTelemetryData>& laps) {
    StintValidationResult out{};
    out.totalLaps = laps.size();

    std::vector<const LapTelemetryData*> cleanCandidates;
    float bestTime = std::numeric_limits<float>::max();

    for (const auto& lap : laps) {
        if (lap.isOutLap) {
            ++out.rejectedOutlaps;
            continue;
        }
        if (lap.isFirstLaunchLap) {
            ++out.rejectedLaunchLaps;
            continue;
        }
        if (lap.incidentCount > 0) {
            ++out.rejectedIncidents;
            continue;
        }
        if (!lap.isValid || lap.lapTimeSeconds <= 5.0f || lap.empty()) {
            ++out.rejectedOutliers;
            continue;
        }
        bestTime = std::min(bestTime, lap.lapTimeSeconds);
        cleanCandidates.push_back(&lap);
    }

    if (cleanCandidates.empty()) {
        out.classification = StintClassification::InsufficientData;
        out.summaryMessage = "Sin vueltas limpias validas. Completa al menos 3 vueltas sin incidentes ni outlaps.";
        return out;
    }

    // Filter out laps > 1.0 s slower than the clean stint pace (AGENTS.md Section 6 & 10)
    float minValid = std::numeric_limits<float>::max();
    float maxValid = 0.0f;
    for (const LapTelemetryData* lap : cleanCandidates) {
        if ((lap->lapTimeSeconds - bestTime) > 1.0f) {
            ++out.rejectedOutliers;
            continue;
        }
        minValid = std::min(minValid, lap->lapTimeSeconds);
        maxValid = std::max(maxValid, lap->lapTimeSeconds);
        out.validLaps.push_back(lap);
    }

    if (out.validLaps.empty()) {
        out.classification = StintClassification::InsufficientData;
        out.summaryMessage = "Todas las vueltas quedaron fuera de la ventana de ritmo (<1.0 s).";
        return out;
    }

    out.bestLapTimeSec = minValid;
    out.paceSpreadSec = std::max(0.0f, maxValid - minValid);

    const float startFuel = out.validLaps.front()->fuelStartLiters;
    const float endFuel = out.validLaps.back()->fuelEndLiters;
    out.fuelUsedLiters = std::max(0.0f, startFuel - endFuel);

    if (out.validLaps.size() >= 8) {
        out.classification = StintClassification::RaceStint;
        char buf[192];
        std::snprintf(buf, sizeof(buf),
                      "Tanda Larga / Resistencia (%zu vueltas limpias, dispersion %.3f s, consumo %.1f L).",
                      out.validLaps.size(), out.paceSpreadSec, out.fuelUsedLiters);
        out.summaryMessage = buf;
    } else if (out.validLaps.size() >= 3) {
        out.classification = StintClassification::Qualifying;
        char buf[192];
        std::snprintf(buf, sizeof(buf),
                      "Tanda Clasificacion valida (%zu vueltas limpias, mejor %s, dispersion %.3f s).",
                      out.validLaps.size(), FormatLapTimeMmSsMs(out.bestLapTimeSec).c_str(), out.paceSpreadSec);
        out.summaryMessage = buf;
    } else {
        out.classification = StintClassification::InsufficientData;
        char buf[192];
        std::snprintf(buf, sizeof(buf),
                      "Solo %zu vueltas limpias consistentes (se requieren >= 3 para diagnostico de setup).",
                      out.validLaps.size());
        out.summaryMessage = buf;
    }

    return out;
}

} // namespace rb
