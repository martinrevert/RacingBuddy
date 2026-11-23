#include "analysis/stint_validator.hpp"
#include "core/i18n.hpp"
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
        if (lap.isOutLap || lap.isPaceLap || lap.isInLap) {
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
        if (lap.isIncomplete || !lap.isValid || lap.lapTimeSeconds <= 5.0f || lap.empty()) {
            ++out.rejectedOutliers;
            continue;
        }
        bestTime = std::min(bestTime, lap.lapTimeSeconds);
        cleanCandidates.push_back(&lap);
    }

    const AppLanguage lang = GetActiveLanguage();
    const bool en = IsEnglish(lang);

    if (cleanCandidates.empty()) {
        out.classification = StintClassification::InsufficientData;
        out.summaryMessage = Tr(
            lang,
            "Sin vueltas limpias validas. Completa al menos 3 vueltas sin incidentes ni outlaps.",
            "No valid clean laps. Complete at least 3 clean laps without incidents or outlaps.");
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
        out.summaryMessage = Tr(
            lang,
            "Todas las vueltas quedaron fuera de la ventana de ritmo (<1.0 s).",
            "All candidate laps fell outside the <1.0 s pace window.");
        return out;
    }

    out.bestLapTimeSec = minValid;
    out.paceSpreadSec = std::max(0.0f, maxValid - minValid);

    float totalBurnL = 0.0f;
    for (const LapTelemetryData* l : out.validLaps) {
        const float b = (l->fuelBurnedLiters > 0.01f) ? l->fuelBurnedLiters : std::max(0.0f, l->fuelStartLiters - l->fuelEndLiters);
        totalBurnL += b;
    }
    const float startFuel = out.validLaps.front()->fuelStartLiters;
    const float endFuel = out.validLaps.back()->fuelEndLiters;
    out.fuelUsedLiters = (totalBurnL > 0.05f) ? totalBurnL : std::max(0.0f, startFuel - endFuel);

    if (out.validLaps.size() >= 8) {
        out.classification = StintClassification::RaceStint;
        char buf[192];
        std::snprintf(buf, sizeof(buf),
                      en ? "Race / Endurance Stint (%zu clean laps, spread %.3f s, burn %.1f L)."
                         : "Tanda Larga / Resistencia (%zu vueltas limpias, dispersion %.3f s, consumo %.1f L).",
                      out.validLaps.size(), out.paceSpreadSec, out.fuelUsedLiters);
        out.summaryMessage = buf;
    } else if (out.validLaps.size() >= 3) {
        out.classification = StintClassification::Qualifying;
        char buf[192];
        std::snprintf(buf, sizeof(buf),
                      en ? "Valid Qualifying Stint (%zu clean laps, best %s, spread %.3f s)."
                         : "Tanda Clasificacion valida (%zu vueltas limpias, mejor %s, dispersion %.3f s).",
                      out.validLaps.size(), FormatLapTimeMmSsMs(out.bestLapTimeSec).c_str(), out.paceSpreadSec);
        out.summaryMessage = buf;
    } else {
        out.classification = StintClassification::InsufficientData;
        char buf[192];
        std::snprintf(buf, sizeof(buf),
                      en ? "Only %zu consistent clean laps (>= 3 required for setup diagnostics)."
                         : "Solo %zu vueltas limpias consistentes (se requieren >= 3 para diagnostico de setup).",
                      out.validLaps.size());
        out.summaryMessage = buf;
    }

    return out;
}

} // namespace rb
