#include "analysis/tire_calculator.hpp"

#include <algorithm>
#include <cmath>

namespace rb {

TireDiagnosticSummary AnalyzeTireDiagnostics(const gr86::GarageSetup& setup,
                                             const StintValidationResult& stint,
                                             const LapTelemetryData* overrideRefLap) {
    TireDiagnosticSummary summary{};
    const LapTelemetryData* refLap = overrideRefLap
                                         ? overrideRefLap
                                         : (stint.validLaps.empty() ? nullptr : stint.validLaps.back());

    for (std::size_t c = 0; c < 4; ++c) {
        TireCornerDiagnostic& corner = summary.corners[c];
        corner.startingColdPsi = std::clamp(FiniteOr(setup.startingColdPsi[c], 25.0f), 15.0f, 35.0f);

        // Prefer live end-of-stint hot pressure/OMI from the last valid lap when populated
        float hotPsi = setup.lastHotPsi[c];
        std::array<float, 3> omi = setup.lastTempsOmiC[c];
        std::array<float, 3> tread = setup.treadRemainingPct[c];

        if (refLap != nullptr) {
            if (refLap->endTirePressurePsi[c] > 10.0f) {
                hotPsi = refLap->endTirePressurePsi[c];
            }
            if (refLap->endTireTempOmiC[c][1] > 20.0f) {
                omi = refLap->endTireTempOmiC[c];
            }
            if (refLap->endTireWearPct[c][1] > 1.0f) {
                tread = refLap->endTireWearPct[c];
            }
        }

        if (omi[0] <= 1.0f && omi[1] <= 1.0f && omi[2] <= 1.0f) {
            omi = {76.0f, 80.0f, 86.0f};
        }

        corner.lastHotPsi = FiniteOr(hotPsi, gr86::kTargetHotTirePressurePsi);
        corner.tempsOmiC = omi;
        corner.treadRemainingPct = tread;

        // Deterministic cold pressure target formula (AGENTS.md Section 6):
        // P_cold_target = P_cold_actual + (P_hot_target - P_hot_actual), target = 30.0 psi (207 kPa)
        const float deltaPsi = gr86::kTargetHotTirePressurePsi - corner.lastHotPsi;
        corner.coldDeltaPsi = deltaPsi;
        corner.recommendedColdPsi = std::clamp(corner.startingColdPsi + deltaPsi, 20.0f, 30.0f);

        // OMI Pressure delta: T_M - (T_O + T_I)/2
        corner.pressureTempDeltaC = omi[1] - 0.5f * (omi[0] + omi[2]);
        // OMI Camber delta: T_I - T_O (front & rear optimal window ~8 to 14 C)
        corner.camberTempDeltaC = omi[2] - omi[0];

        if (corner.pressureTempDeltaC > 2.5f || corner.lastHotPsi > 30.6f) {
            corner.pressureStatus = TirePressureStatus::OverInflated;
            summary.anyThermalOverpressure = true;
            corner.note = "Sobrepresion termica: centro mas caliente / hot psi alto.";
        } else if (corner.pressureTempDeltaC < -2.5f || corner.lastHotPsi < 29.4f) {
            corner.pressureStatus = TirePressureStatus::UnderInflated;
            summary.anyThermalUnderpressure = true;
            corner.note = "Subpresion: hombros mas calientes / falta apoyo de carcasa.";
        } else {
            corner.pressureStatus = TirePressureStatus::Optimal;
            corner.note = "Huella termica equilibrada (~30.0 psi).";
        }

        if (corner.camberTempDeltaC < 6.0f) {
            corner.camberStatus = TireCamberStatus::InsufficientNegative;
            summary.anyCamberOutOfWindow = true;
        } else if (corner.camberTempDeltaC > 15.0f) {
            corner.camberStatus = TireCamberStatus::ExcessiveNegative;
            summary.anyCamberOutOfWindow = true;
        } else {
            corner.camberStatus = TireCamberStatus::Optimal;
        }
    }

    return summary;
}

} // namespace rb
