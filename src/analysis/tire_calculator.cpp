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
            omi = {86.0f, 89.0f, 92.0f};
        }

        corner.lastHotPsi = FiniteOr(hotPsi, gr86::kTargetHotTirePressurePsi);
        corner.tempsOmiC = omi;
        corner.treadRemainingPct = tread;

        // Deterministic cold pressure target formula (AGENTS.md Section 6):
        // P_cold_target = P_cold_actual + (P_hot_target - P_hot_actual), target = 30.0 psi (207 kPa)
        const float deltaPsi = gr86::kTargetHotTirePressurePsi - corner.lastHotPsi;
        corner.coldDeltaPsi = deltaPsi;
        corner.recommendedColdPsi = std::clamp(corner.startingColdPsi + deltaPsi, 20.0f, 30.0f);

        // Average carcass temperature across the 3 zones (ideal iRacing operating window: 85-105 C; <= 100 C for race longevity, ~100 C qualifying peak)
        corner.avgTempC = (omi[0] + omi[1] + omi[2]) / 3.0f;
        if (corner.avgTempC < gr86::kOptimalTireTempMinC) {
            corner.tempBandStatus = TireTempBandStatus::ColdBelow85C;
            summary.anyColdTire = true;
        } else if (corner.avgTempC > gr86::kOptimalTireTempPeakMaxC) {
            corner.tempBandStatus = TireTempBandStatus::OverheatedAbove105C;
            summary.anyRaceOver100C = true;
            summary.anyOverheated105C = true;
        } else if (corner.avgTempC > gr86::kOptimalTireTempRaceMaxC) {
            corner.tempBandStatus = TireTempBandStatus::QualifyingPeak100To105C;
            summary.anyRaceOver100C = true;
        } else {
            corner.tempBandStatus = TireTempBandStatus::Optimal85To100C;
        }

        // Smooth linear OMI/IMO gradient check: T_M should sit roughly halfway between T_O and T_I
        corner.idealMiddleTempC = 0.5f * (omi[0] + omi[2]);
        corner.pressureTempDeltaC = omi[1] - corner.idealMiddleTempC;
        // Inner should be hottest, but T_I - T_O should not exceed 7.0 C
        corner.camberTempDeltaC = omi[2] - omi[0];
        corner.hasSmoothLinearGradient = (omi[2] > omi[0]) &&
                                         (omi[1] >= omi[0] - 0.5f) &&
                                         (omi[1] <= omi[2] + 0.5f) &&
                                         (std::fabs(corner.pressureTempDeltaC) <= 2.5f) &&
                                         (corner.camberTempDeltaC <= gr86::kMaxCamberTempSpreadC);

        if (corner.pressureTempDeltaC > 2.5f || corner.lastHotPsi > 30.6f) {
            corner.pressureStatus = TirePressureStatus::OverInflated;
            summary.anyThermalOverpressure = true;
            corner.note = "Centro mas caliente que bordes (presion alta): bajar presion inicial en frio.";
        } else if (corner.pressureTempDeltaC < -2.5f || corner.lastHotPsi < 29.4f) {
            corner.pressureStatus = TirePressureStatus::UnderInflated;
            summary.anyThermalUnderpressure = true;
            corner.note = "Centro mas frio que bordes (presion baja): subir presion inicial en frio.";
        } else {
            corner.pressureStatus = TirePressureStatus::Optimal;
            corner.note = corner.hasSmoothLinearGradient
                              ? "Gradiente lineal OMI/IMO suave y presion equilibrada (~30.0 psi)."
                              : "Presion central equilibrada (~30.0 psi); revisar gradiente de caida.";
        }

        if (corner.camberTempDeltaC < 1.5f) {
            corner.camberStatus = TireCamberStatus::InsufficientNegative;
            summary.anyCamberOutOfWindow = true;
        } else if (corner.camberTempDeltaC > gr86::kMaxCamberTempSpreadC) {
            corner.camberStatus = TireCamberStatus::ExcessiveNegative;
            summary.anyCamberOutOfWindow = true;
        } else {
            corner.camberStatus = TireCamberStatus::Optimal;
        }
    }

    return summary;
}

} // namespace rb
