#include "analysis/tire_calculator.hpp"
#include "core/i18n.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rb {

TireDiagnosticSummary AnalyzeTireDiagnostics(const gr86::GarageSetup& setup,
                                             const StintValidationResult& stint,
                                             const LapTelemetryData* overrideRefLap,
                                             const TireCalibrationProfile* calibration) {
    TireDiagnosticSummary summary{};
    const bool useCal = (calibration != nullptr && calibration->isCalibrated);
    summary.usingEmpiricalCalibration = useCal;
    summary.optimalTempMinC = useCal ? std::clamp(calibration->optimalTempMinC, 55.0f, 95.0f)
                                     : gr86::kOptimalTireTempMinC;
    summary.optimalTempPeakC = useCal ? std::clamp(calibration->optimalTempPeakC, summary.optimalTempMinC + 5.0f, 110.0f)
                                      : gr86::kOptimalTireTempRaceMaxC;
    summary.optimalTempMaxC = useCal ? std::clamp(calibration->optimalTempMaxC, summary.optimalTempPeakC + 3.0f, 120.0f)
                                     : gr86::kOptimalTireTempPeakMaxC;

    const LapTelemetryData* refLap = overrideRefLap
                                         ? overrideRefLap
                                         : (stint.validLaps.empty() ? nullptr : stint.validLaps.back());

    for (std::size_t c = 0; c < 4; ++c) {
        TireCornerDiagnostic& corner = summary.corners[c];
        corner.startingColdPsi = std::clamp(FiniteOr(setup.startingColdPsi[c], gr86::kMinColdTirePressurePsi),
                                            gr86::kMinColdTirePressurePsi, gr86::kMaxColdTirePressurePsi);

        // Start from true end-of-run SessionInfo/final-frame pit snapshot values
        float hotPsi = setup.lastHotPsi[c];
        std::array<float, 3> omi = setup.lastTempsOmiC[c];
        std::array<float, 3> tread = setup.treadRemainingPct[c];

        // Only override from per-lap end channels when the lap actually carries distinct live values
        if (refLap != nullptr) {
            if (refLap->endTirePressurePsi[c] > 10.0f) {
                hotPsi = refLap->endTirePressurePsi[c];
            }
            const bool lapHasTemp = (refLap->endTireTempOmiC[c][0] > 20.0f &&
                                     refLap->endTireTempOmiC[c][1] > 20.0f &&
                                     refLap->endTireTempOmiC[c][2] > 20.0f);
            const bool lapTempHasSpread =
                std::fabs(refLap->endTireTempOmiC[c][0] - refLap->endTireTempOmiC[c][2]) > 0.2f ||
                std::fabs(refLap->endTireTempOmiC[c][1] - refLap->endTireTempOmiC[c][0]) > 0.2f;
            const bool setupHasSpread =
                std::fabs(omi[0] - omi[2]) > 0.2f || std::fabs(omi[1] - omi[0]) > 0.2f;
            if (lapHasTemp && (lapTempHasSpread || !setupHasSpread)) {
                omi = refLap->endTireTempOmiC[c];
            }
            const bool lapHasWear = (refLap->endTireWearPct[c][0] > 0.5f &&
                                     refLap->endTireWearPct[c][1] > 0.5f &&
                                     refLap->endTireWearPct[c][2] > 0.5f);
            const bool lapWearMoved = (refLap->endTireWearPct[c][0] < 99.8f ||
                                       refLap->endTireWearPct[c][1] < 99.8f ||
                                       refLap->endTireWearPct[c][2] < 99.8f);
            const bool setupWearMoved = (tread[0] < 99.8f || tread[1] < 99.8f || tread[2] < 99.8f);
            if (lapHasWear && (lapWearMoved || !setupWearMoved)) {
                tread = refLap->endTireWearPct[c];
            }
        }

        if (omi[0] <= 1.0f && omi[1] <= 1.0f && omi[2] <= 1.0f) {
            omi = {86.0f, 89.0f, 92.0f};
        }

        corner.lastHotPsi = (hotPsi > 10.0f && std::isfinite(hotPsi)) ? hotPsi : corner.startingColdPsi;
        corner.tempsOmiC = omi;
        corner.treadRemainingPct = tread;

        // Average carcass temperature across the 3 zones against active operating window
        corner.avgTempC = (omi[0] + omi[1] + omi[2]) / 3.0f;
        if (corner.avgTempC < summary.optimalTempMinC) {
            corner.tempBandStatus = TireTempBandStatus::ColdBelow85C;
            summary.anyColdTire = true;
        } else if (corner.avgTempC > summary.optimalTempMaxC) {
            corner.tempBandStatus = TireTempBandStatus::OverheatedAbove105C;
            summary.anyRaceOver100C = true;
            summary.anyOverheated105C = true;
        } else if (corner.avgTempC > summary.optimalTempPeakC) {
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
                                         (std::fabs(corner.pressureTempDeltaC) <= 2.0f) &&
                                         (corner.camberTempDeltaC <= gr86::kMaxCamberTempSpreadC);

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

    // Second pass: compute per-axle target hot pressures and cold adjustments
    // - Mode A (useCal == true): Calibrated Pressure Sweep target -> equalizes FL=FR and RL=RR toward measured max-grip hot pressure
    // - Mode B (useCal == false): NO fixed 207 kPa fallback -> equalizes FL=FR and RL=RR per axle toward the axle's highest-grip
    //   (lower non-cupped) crown-corrected hot pressure so left & right match symmetrically in hot conditions!
    for (int axle = 0; axle < 2; ++axle) {
        const std::size_t idxL = static_cast<std::size_t>(axle * 2);
        const std::size_t idxR = idxL + 1;
        auto& cL = summary.corners[idxL];
        auto& cR = summary.corners[idxR];

        float axleTargetHotPsi = 0.0f;
        if (useCal) {
            axleTargetHotPsi = std::clamp(
                (axle == 0) ? calibration->targetHotPsiFront : calibration->targetHotPsiRear,
                20.0f, 34.0f);
        } else {
            auto crownCorrectedHot = [](const TireCornerDiagnostic& c) -> float {
                if (c.pressureTempDeltaC > 2.0f) {
                    return c.lastHotPsi - std::clamp((c.pressureTempDeltaC - 1.0f) * 0.35f, 0.4f, 2.0f);
                }
                if (c.pressureTempDeltaC < -2.0f) {
                    return c.lastHotPsi + std::clamp((-c.pressureTempDeltaC - 1.0f) * 0.35f, 0.4f, 2.0f);
                }
                return c.lastHotPsi;
            };
            const float tgtL = crownCorrectedHot(cL);
            const float tgtR = crownCorrectedHot(cR);
            const bool cuppedL = (cL.pressureTempDeltaC < -2.0f);
            const bool cuppedR = (cR.pressureTempDeltaC < -2.0f);
            // Maximize effective grip: prefer the lower hot pressure side when neither side is underinflated/cupped;
            // if one side is cupped, average both crown-corrected targets to balance the axle safely.
            if (!cuppedL && !cuppedR) {
                axleTargetHotPsi = std::min(tgtL, tgtR);
            } else if (cuppedL && cuppedR) {
                axleTargetHotPsi = std::max(tgtL, tgtR);
            } else {
                axleTargetHotPsi = 0.5f * (tgtL + tgtR);
            }
            // Respect the GR86 iRacing legal minimum cold pressure (172 kPa / 25.0 psi):
            // an axle's equalized hot target cannot drop below what either side achieves at 172 kPa cold.
            const float minAchievableHotL = gr86::kMinColdTirePressurePsi + std::max(0.0f, cL.lastHotPsi - cL.startingColdPsi);
            const float minAchievableHotR = gr86::kMinColdTirePressurePsi + std::max(0.0f, cR.lastHotPsi - cR.startingColdPsi);
            const float minAchievableAxleHot = std::max(minAchievableHotL, minAchievableHotR);
            axleTargetHotPsi = std::clamp(std::max(axleTargetHotPsi, minAchievableAxleHot), 25.0f, 34.0f);
        }

        if (axle == 0) summary.targetHotPsiFront = axleTargetHotPsi;
        else summary.targetHotPsiRear = axleTargetHotPsi;

        for (std::size_t cIdx : {idxL, idxR}) {
            auto& corner = summary.corners[cIdx];
            corner.targetHotPsi = axleTargetHotPsi;
            float deltaPsi = axleTargetHotPsi - corner.lastHotPsi;
            if (useCal && std::fabs(deltaPsi) < 0.35f) {
                if (corner.pressureTempDeltaC > 2.0f) {
                    deltaPsi = -0.4f;
                } else if (corner.pressureTempDeltaC < -2.0f) {
                    deltaPsi = 0.4f;
                }
            }
            const float rawRecCold = corner.startingColdPsi + deltaPsi;
            const bool clampedAtMinFloor = (rawRecCold < gr86::kMinColdTirePressurePsi - 0.05f);
            corner.recommendedColdPsi = std::clamp(rawRecCold, gr86::kMinColdTirePressurePsi, gr86::kMaxColdTirePressurePsi);
            corner.coldDeltaPsi = corner.recommendedColdPsi - corner.startingColdPsi;
            const float appliedDeltaPsi = corner.coldDeltaPsi;

            char targetBuf[32]{};
            std::snprintf(targetBuf, sizeof(targetBuf), "%.1f psi", axleTargetHotPsi);
            const bool lrAsym = std::fabs(cL.lastHotPsi - cR.lastHotPsi) >= 0.35f;
            const bool en = IsEnglishActive();

            if (clampedAtMinFloor && std::fabs(appliedDeltaPsi) < 0.35f) {
                corner.pressureStatus = (deltaPsi <= -0.35f) ? TirePressureStatus::OverInflated : TirePressureStatus::Optimal;
                if (deltaPsi <= -0.35f) {
                    summary.anyThermalOverpressure = true;
                }
                corner.note = en
                                  ? ("Already at GR86 minimum cold pressure (172 kPa / 25.0 psi) - cannot lower further; manage heat via slip/driving or camber.")
                                  : ("Ya esta en el minimo legal del GR86 (172 kPa / 25.0 psi) - no se puede bajar mas en frio; gestiona calor con manejo o camber.");
            } else if (appliedDeltaPsi <= -0.35f) {
                corner.pressureStatus = TirePressureStatus::OverInflated;
                summary.anyThermalOverpressure = true;
                if (useCal) {
                    corner.note = en
                                      ? ("Hot pressure above calibrated target (" + std::string(targetBuf) + "): lower cold psi.")
                                      : ("Presion caliente por encima de meta calibrada (" + std::string(targetBuf) + "): bajar frio.");
                } else if (corner.pressureTempDeltaC > 2.0f) {
                    corner.note = en
                                      ? ("Domed crown (dTp > +2 C) / high on axle: lower cold psi to equalize axle at " + std::string(targetBuf) + ".")
                                      : ("Corona abombada (dTp > +2 C) / alta en el eje: bajar frio para igualar eje en " + std::string(targetBuf) + ".");
                } else if (lrAsym) {
                    corner.note = en
                                      ? ("More loaded / higher hot psi than axle mate: lower cold psi to equalize L/R hot (" + std::string(targetBuf) + ") & maximize grip.")
                                      : ("Rueda mas cargada/alta que su par del eje: bajar frio para igualar L/R en caliente (" + std::string(targetBuf) + ") y maximizar grip.");
                } else {
                    corner.note = en
                                      ? ("Lower cold psi toward axle target (" + std::string(targetBuf) + ").")
                                      : ("Bajar frio hacia objetivo de eje (" + std::string(targetBuf) + ").");
                }
            } else if (appliedDeltaPsi >= 0.35f) {
                corner.pressureStatus = TirePressureStatus::UnderInflated;
                summary.anyThermalUnderpressure = true;
                if (useCal) {
                    corner.note = en
                                      ? ("Hot pressure below calibrated target (" + std::string(targetBuf) + "): raise cold psi.")
                                      : ("Presion caliente por debajo de meta calibrada (" + std::string(targetBuf) + "): subir frio.");
                } else if (corner.pressureTempDeltaC < -2.0f) {
                    corner.note = en
                                      ? ("Cupped crown (dTp < -2 C): raise cold psi to support center & equalize axle at " + std::string(targetBuf) + ".")
                                      : ("Corona concava (dTp < -2 C): subir frio para apoyar centro e igualar eje en " + std::string(targetBuf) + ".");
                } else {
                    corner.note = en
                                      ? ("Raise cold psi to equalize L/R hot pressure on axle (" + std::string(targetBuf) + ").")
                                      : ("Subir frio para igualar L/R en caliente en el eje (" + std::string(targetBuf) + ").");
                }
            } else {
                corner.pressureStatus = TirePressureStatus::Optimal;
                if (useCal) {
                    corner.note = en
                                      ? ("On calibrated target (" + std::string(targetBuf) + ") and equalized across axle.")
                                      : ("En meta calibrada (" + std::string(targetBuf) + ") e igualada en el eje.");
                } else if (en) {
                    corner.note = corner.hasSmoothLinearGradient
                                      ? ("Highest-grip axle reference (" + std::string(targetBuf) + ") with flat crown: hold cold psi.")
                                      : ("Highest-grip axle reference (" + std::string(targetBuf) + "): hold cold psi and check camber.");
                } else {
                    corner.note = corner.hasSmoothLinearGradient
                                      ? ("Referencia de mayor grip del eje (" + std::string(targetBuf) + ") con corona plana: mantener frio.")
                                      : ("Referencia de mayor grip del eje (" + std::string(targetBuf) + "): mantener frio y revisar camber.");
                }
            }
        }
    }

    return summary;
}

} // namespace rb
