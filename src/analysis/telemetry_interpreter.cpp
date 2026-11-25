#include "analysis/telemetry_interpreter.hpp"
#include "core/i18n.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rb {
namespace {

[[nodiscard]] float FormatDistDelta(float a, float b) noexcept {
    return std::max(0.0f, b - a);
}

void EvaluateAbsAbuseAndBrakePlateau(const LapTelemetryData& lap,
                                     const std::vector<float>& deltaCurve,
                                     TelemetryAnalysisResult& out) {
    const bool en = IsEnglishActive();
    const std::size_t n = lap.size();
    bool inPlateau = false;
    std::size_t plateauStartIdx = 0;
    float maxDurationSec = 0.0f;
    float bestStartDist = 0.0f;
    float bestEndDist = 0.0f;
    float bestDeltaJump = 0.0f;

    for (std::size_t i = 0; i < n; ++i) {
        const bool isMaxAbs = (lap.brakePct[i] >= 95.0f) && (lap.absActive[i] > 0.5f);
        if (isMaxAbs && !inPlateau) {
            inPlateau = true;
            plateauStartIdx = i;
        } else if ((!isMaxAbs || i + 1 == n) && inPlateau) {
            const std::size_t endIdx = isMaxAbs ? i : (i - 1);
            const float dur = lap.sampleTimeSec[endIdx] - lap.sampleTimeSec[plateauStartIdx];
            if (dur >= 0.25f && dur > maxDurationSec) {
                maxDurationSec = dur;
                bestStartDist = lap.lapDistMeters[plateauStartIdx];
                bestEndDist = lap.lapDistMeters[endIdx];
                if (endIdx < deltaCurve.size() && plateauStartIdx < deltaCurve.size()) {
                    bestDeltaJump = std::max(0.0f, deltaCurve[endIdx] - deltaCurve[plateauStartIdx]);
                }
            }
            inPlateau = false;
        }
    }

    if (maxDurationSec >= 0.25f) {
        out.hasBrakePlateau = true;
        out.absStartDist = bestStartDist;
        out.absEndDist = bestEndDist;

        const float lossEstimate = std::max(bestDeltaJump, 0.18f);
        float maxCutInPlateau = 0.0f;
        if (lap.hasBrakeAbsCutData && lap.brakeAbsCutPct.size() == n) {
            for (std::size_t i = 0; i < n; ++i) {
                if (lap.lapDistMeters[i] >= bestStartDist && lap.lapDistMeters[i] <= bestEndDist) {
                    maxCutInPlateau = std::max(maxCutInPlateau, lap.brakeAbsCutPct[i]);
                }
            }
        }
        char diagBuf[340];
        if (maxCutInPlateau > 1.0f) {
            std::snprintf(diagBuf, sizeof(diagBuf),
                          en ? "95-100%% brake plateau with sustained ABS intervention (%.2f s, peak ABS pressure cut %.0f%%) between %.0f m and %.0f m. "
                               "ABS bleeds caliper pressure, lengthens stopping distance, and overheats the front tires."
                             : "Meseta de freno al 95-100%% con intervencion continua de ABS (%.2f s, recorte maximo de presion ABS %.0f%%) entre %.0f m y %.0f m. "
                               "El ABS libera presion hidraulica, alarga la frenada y sobrecalienta los neumaticos delanteros.",
                          maxDurationSec, maxCutInPlateau, bestStartDist, bestEndDist);
        } else {
            std::snprintf(diagBuf, sizeof(diagBuf),
                          en ? "95-100%% brake plateau with sustained ABS intervention (%.2f s) between %.0f m and %.0f m. "
                               "ABS bleeds caliper pressure, lengthens stopping distance, and overheats the front tires."
                             : "Meseta de freno al 95-100%% con intervencion continua de ABS (%.2f s) entre %.0f m y %.0f m. "
                               "El ABS libera presion hidraulica, alarga la frenada y sobrecalienta los neumaticos delanteros.",
                          maxDurationSec, bestStartDist, bestEndDist);
        }

        out.findings.push_back(TelemetryFinding{
            "ABS_PLATEAU",
            FindingCategory::DriverTechnique,
            FindingSeverity::Critical,
            en ? "ABS Abuse / Brake Saturation" : "Abuso de ABS / Saturacion de Freno",
            diagBuf,
            en ? "Modulate pedal pressure between 65% and 80% (optimal GR86 threshold) and consider Low/Medium Friction pads if it persists."
               : "Modula el pedal entre 65% y 80% (umbral optimo del GR86) y considera pastillas Low/Medium Friction si persiste.",
            bestStartDist,
            bestEndDist,
            lossEstimate,
            lossEstimate > 0.15f
        });
    }
}

void EvaluateTwoStageBraking(const LapTelemetryData& lap,
                             const std::vector<float>& deltaCurve,
                             TelemetryAnalysisResult& out) {
    const bool en = IsEnglishActive();
    const std::size_t n = lap.size();
    for (std::size_t i = 5; i + 25 < n; ++i) {
        if (lap.brakePct[i] < 45.0f) continue;

        float minVal = lap.brakePct[i];
        std::size_t minIdx = i;
        const std::size_t windowEnd = std::min(n - 1, i + 90);
        bool foundDip = false;

        for (std::size_t j = i + 1; j < windowEnd; ++j) {
            if (lap.brakePct[j] < minVal) {
                minVal = lap.brakePct[j];
                minIdx = j;
            }
            if ((lap.brakePct[i] - minVal) >= 25.0f && minVal >= 8.0f && lap.brakePct[j] >= minVal + 20.0f) {
                foundDip = true;
                const float startD = lap.lapDistMeters[i];
                const float endD = lap.lapDistMeters[j];
                const float deltaJump = (j < deltaCurve.size()) ? std::max(0.0f, deltaCurve[j] - deltaCurve[i]) : 0.16f;
                const float lossEstimate = std::max(deltaJump, 0.16f);

                out.hasTwoStageBrake = true;
                out.twoStageBrakeDist = startD;

                char diagBuf[280];
                std::snprintf(diagBuf, sizeof(diagBuf),
                              en ? "Two-stage braking detected near %.0f m (dropped to %.0f%% then reapplied to %.0f%%). "
                                   "Unsettles front load transfer just before turn-in."
                                 : "Frenada en dos tiempos detectada cerca de %.0f m (caida a %.0f%% y reaplicacion a %.0f%%). "
                                   "Desestabiliza la transferencia de carga delantera antes del giro.",
                              startD, minVal, lap.brakePct[j]);

                out.findings.push_back(TelemetryFinding{
                    "TWO_STAGE_BRAKE",
                    FindingCategory::DriverTechnique,
                    FindingSeverity::Warning,
                    en ? "Two-Stage / Stepped Braking" : "Frenada en Escalon / Dos Tiempos",
                    diagBuf,
                    en ? "Hit a firm initial peak of 70-75% then bleed pressure linearly and smoothly (trail-braking) into the apex."
                       : "Aplica un pico inicial firme de 70-75% y libera de forma lineal y continua (trail-braking) hacia el vertice.",
                    startD,
                    endD,
                    lossEstimate,
                    lossEstimate > 0.15f
                });
                return;
            }
            if (lap.brakePct[j] < 3.0f && minIdx > i) break;
        }
        if (foundDip) break;
    }
}

void EvaluateTrailBrakingAndFrictionCircle(const LapTelemetryData& lap,
                                           TelemetryAnalysisResult& out) {
    const bool en = IsEnglishActive();
    const std::size_t n = lap.size();
    std::size_t brakingSamples = 0;
    std::size_t corneringSamples = 0;
    std::size_t activeCornerOrBrakeSamples = 0;
    std::size_t diagonalTrailSamples = 0;

    for (std::size_t i = 0; i < n; ++i) {
        const float longG = lap.longAccelG[i];
        const float absLatG = std::fabs(lap.latAccelG[i]);
        const bool braking = lap.brakePct[i] > 10.0f || longG < -0.35f;
        const bool cornering = absLatG > 0.45f;

        if (braking) ++brakingSamples;
        if (cornering) ++corneringSamples;
        if (braking || cornering) {
            ++activeCornerOrBrakeSamples;
            if (lap.brakePct[i] >= 5.0f && longG < -0.15f && absLatG >= 0.35f) {
                ++diagonalTrailSamples;
            }
        }
    }

    const float overlapPct = SafeDivide(static_cast<float>(diagonalTrailSamples) * 100.0f,
                                        static_cast<float>(activeCornerOrBrakeSamples), 0.0f);
    out.trailBrakingOverlapPct = overlapPct;

    if (brakingSamples >= 10 && corneringSamples >= 10 && overlapPct < 4.5f) {
        out.missingTrailBraking = true;
        const std::string pctStr = std::to_string(static_cast<int>(std::lround(overlapPct)));
        out.findings.push_back(TelemetryFinding{
            "MISSING_TRAIL_BRAKE",
            FindingCategory::DriverTechnique,
            FindingSeverity::Critical,
            en ? "Diagonal Gap in Friction Circle (Missing Trail-Braking)"
               : "Hueco Diagonal en Circulo de Friccion (Sin Trail-Braking)",
            en ? ("You completely separate straight braking from cornering (only " + pctStr +
                  "% overlap). Releasing the brakes before turning unloads the GR86 front suspension and induces entry understeer.")
               : ("Separas completamente la frenada recta del giro (solo un " + pctStr +
                  "% de solape). Al soltar el freno antes de girar, la suspension delantera del GR86 se descomprime y provoca subviraje de entrada."),
            en ? "Hold 10-15% brake pressure as you initiate turn-in to keep vertical load on the front tires toward the apex."
               : "Manten un 10-15% de freno mientras inicias el giro para retener carga en los neumaticos delanteros hasta el vertice.",
            0.0f,
            lap.trackLengthMeters,
            0.22f,
            true
        });
    }
}

void EvaluateEarlyThrottleOnCornerEntry(const LapTelemetryData& lap,
                                        TelemetryAnalysisResult& out) {
    const bool en = IsEnglishActive();
    const std::size_t n = lap.size();
    for (std::size_t i = 6; i + 5 < n; ++i) {
        const float steerAbs = std::fabs(lap.steerAngleDeg[i]);
        const float prevSteerAbs = std::fabs(lap.steerAngleDeg[i - 6]);
        const bool steeringIncreasing = steerAbs > prevSteerAbs + 1.5f && steerAbs > 15.0f;
        const bool throttleApplied = lap.throttlePct[i] > 25.0f;
        const bool buildingLateral = std::fabs(lap.latAccelG[i]) > 0.40f;

        if (steeringIncreasing && throttleApplied && buildingLateral && lap.brakePct[i] < 2.0f) {
            float maxSteerAhead = steerAbs;
            const std::size_t lookAhead = std::min(n, i + 45);
            for (std::size_t k = i + 1; k < lookAhead; ++k) {
                maxSteerAhead = std::max(maxSteerAhead, std::fabs(lap.steerAngleDeg[k]));
            }
            if (maxSteerAhead > steerAbs + 5.0f) {
                out.hasEarlyThrottle = true;
                out.earlyThrottleDist = lap.lapDistMeters[i];
                out.findings.push_back(TelemetryFinding{
                    "EARLY_THROTTLE_DRIVER",
                    FindingCategory::DriverTechnique,
                    FindingSeverity::Warning,
                    en ? "Premature Throttle Before Apex (Driver Technique)"
                       : "Acelerador Prematuro antes del Vertice (Error de Tecnica)",
                    en ? "Applying >25% throttle while still winding in steering toward the apex unloads the front axle and causes driver-induced understeer (not a setup issue)."
                       : "Aplicas >25% de acelerador mientras aun giras el volante hacia el vertice. Esto descarga el eje delantero y genera subviraje inducido por el piloto (no por el setup).",
                    en ? "Wait until reaching peak steering angle (apex) before applying throttle; fix this habit before softening the front ARB."
                       : "Espera a alcanzar el angulo maximo de volante (vertice) antes de abrir gas; corrige esto antes de ablandar la barra delantera.",
                    std::max(0.0f, lap.lapDistMeters[i] - 15.0f),
                    lap.lapDistMeters[i] + 35.0f,
                    0.16f,
                    true
                });
                return;
            }
        }
    }
}

void EvaluateCornerOverSlowingAgainstGhost(const LapTelemetryData& lap,
                                           const GhostManager* ghost,
                                           const std::vector<float>& deltaCurve,
                                           TelemetryAnalysisResult& out) {
    if (!ghost || !ghost->HasActiveGhost() || lap.size() < 40) return;
    const bool en = IsEnglishActive();

    const std::size_t n = lap.size();
    float worstLoss = 0.0f;
    float worstSpeedDiff = 0.0f;
    float worstDist = 0.0f;

    for (std::size_t i = 10; i + 10 < n; ++i) {
        const float v = lap.speedKmh[i];
        if (v < 115.0f && v <= lap.speedKmh[i - 3] && v <= lap.speedKmh[i + 3]) {
            const auto gs = ghost->SampleAtLapDistPct(lap.lapDistPct[i]);
            if (!gs.has_value()) continue;
            const float ghostKmh = gs->speedMs * 3.6f;
            const float speedDeficit = ghostKmh - v;
            if (speedDeficit > 4.0f && speedDeficit > worstSpeedDiff) {
                worstSpeedDiff = speedDeficit;
                worstDist = lap.lapDistMeters[i];
                const std::size_t exitIdx = std::min(n - 1, i + 40);
                worstLoss = std::max(0.15f, deltaCurve[exitIdx] - deltaCurve[i]);
            }
        }
    }

    if (worstSpeedDiff > 4.0f) {
        out.hasOverSlowing = true;
        out.overSlowingDist = worstDist;
        out.overSlowingSpeedDeltaKmh = worstSpeedDiff;

        char diagBuf[280];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      en ? "Minimum apex speed %.1f km/h slower than Ghost near %.0f m (over-slowing). "
                           "In the 220-bhp Toyota GR86, losing momentum costs speed down the entire next straight."
                         : "Velocidad minima en vertice %.1f km/h por debajo de la vuelta de referencia en %.0f m (over-slowing). "
                           "En el Toyota GR86 (220 bhp) perder momento cinético penaliza toda la recta siguiente.",
                      worstSpeedDiff, worstDist);

        out.findings.push_back(TelemetryFinding{
            "APEX_OVER_SLOWING",
            FindingCategory::DriverTechnique,
            FindingSeverity::Warning,
            en ? "Apex Minimum-Speed Drop (Over-Slowing)" : "Caida de Velocidad Minima en Vertice",
            diagBuf,
            en ? "Release brakes earlier toward the apex to carry 3-5 km/h more minimum speed without blowing the line."
               : "Suelta el freno progresivamente antes del vertice para llevar 3-5 km/h adicionales de velocidad minima sin perder la linea.",
            std::max(0.0f, worstDist - 35.0f),
            worstDist + 45.0f,
            worstLoss,
            worstLoss > 0.15f
        });
    }
}

void EvaluateFrontBumpstops(const LapTelemetryData& lap,
                            const MathChannelsData& math,
                            const gr86::GarageSetup& setup,
                            TelemetryAnalysisResult& out) {
    out.frontBumpstopPenetrationMm = math.maxFrontBumpstopPenetrationMm;
    if (math.maxFrontBumpstopPenetrationMm <= 0.5f) return;
    const bool en = IsEnglishActive();

    float contactDist = 0.0f;
    float endDist = 0.0f;
    for (std::size_t i = 0; i < lap.size(); ++i) {
        const float pen = std::max(math.frontLeftBumpstopDeflMm[i], math.frontRightBumpstopDeflMm[i]);
        if (pen > 0.5f) {
            if (contactDist == 0.0f) contactDist = lap.lapDistMeters[i];
            endDist = lap.lapDistMeters[i];
        }
    }
    out.bumpstopContactDist = contactDist;

    char diagBuf[280];
    std::snprintf(diagBuf, sizeof(diagBuf),
                  en ? "Physical front bump-rubber contact (+%.1f mm beyond free travel, %.1f%% of lap) near %.0f m. "
                       "Front axle rate spikes abruptly, saturating the outside front tire (snap understeer)."
                     : "Contacto fisico con topes de goma delanteros (+%.1f mm sobre el recorrido libre, %.1f%% de la vuelta) cerca de %.0f m. "
                       "La rigidez delantera se dispara subitamente, saturando el neumatico exterior (snap understeer).",
                  math.maxFrontBumpstopPenetrationMm, math.bumpstopContactPctOfLap, contactDist);

    char recBuf[260];
    if (setup.frontBumpRubberLengthMm > 0.5f) {
        // Real discrete iRacing GR86 bump rubber options: 0.030 -> 0.025 -> 0.020 -> 0.000
        const float curMm = setup.frontBumpRubberLengthMm;
        const float targetMm = (curMm > 27.5f) ? 25.0f : ((curMm > 22.5f) ? 20.0f : 0.0f);
        std::snprintf(recBuf, sizeof(recBuf),
                      en ? "Reduce Front Bump Rubber Length in the iRacing garage from %.3f (%.0f mm) to %.3f (%.0f mm) to restore free travel."
                         : "Reduce Front Bump Rubber Length en el garaje de iRacing de %.3f (%.0f mm) a %.3f (%.0f mm) para recuperar recorrido libre.",
                      curMm / 1000.0f, curMm, targetMm / 1000.0f, targetMm);
    } else {
        std::snprintf(recBuf, sizeof(recBuf),
                      en ? "Front Bump Rubber is already at 0.000 (0 mm, minimum). Raise front ride height (lower Front Spring Perch Offset -1.0 mm L+R) or stiffen Front Spring Rate / Front Bump Stiffness."
                         : "Front Bump Rubber ya esta en 0.000 (0 mm, minimo). Sube altura delantera (baja Front Spring Perch Offset -1.0 mm L+R) o endurece Front Spring Rate / Front Bump Stiffness.");
    }

    out.findings.push_back(TelemetryFinding{
        "FRONT_BUMPSTOP_HIT",
        FindingCategory::ChassisSetup,
        FindingSeverity::Critical,
        en ? "Front Suspension Bumpstop Contact" : "Contacto con Topes de Suspension Delanteros",
        diagBuf,
        recBuf,
        contactDist,
        std::max(contactDist + 20.0f, endDist),
        0.19f,
        true
    });
}

void EvaluateDamperHistograms(const MathChannelsData& math, TelemetryAnalysisResult& out) {
    const bool en = IsEnglishActive();
    const float frontAsym = 0.5f * (math.damperHistograms[0].lowSpeedAsymmetryRatio +
                                    math.damperHistograms[1].lowSpeedAsymmetryRatio);
    const float rearAsym = 0.5f * (math.damperHistograms[2].lowSpeedAsymmetryRatio +
                                   math.damperHistograms[3].lowSpeedAsymmetryRatio);

    out.frontDamperAsymmetryRatio = frontAsym;
    out.rearDamperAsymmetryRatio = rearAsym;

    if (frontAsym > 0.22f) {
        out.hasDamperAsymmetry = true;
        out.findings.push_back(TelemetryFinding{
            "DAMPER_FRONT_BUMP_ASYM",
            FindingCategory::ChassisSetup,
            FindingSeverity::Info,
            en ? "Front Damper Low-Speed Asymmetry" : "Asimetria de Amortiguador Delantero (Baja Velocidad)",
            en ? "Front damper histogram shows excess compression resistance (Front Bump) vs rebound, which can induce initial entry understeer."
               : "El histograma delantero muestra mayor resistencia relativa en compresion (Front Bump) frente a extension. Puede provocar subviraje inicial en frenada.",
            en ? "Soften Front Bump Stiffness (-1 to -2 clicks) to allow smoother nose weight transfer."
               : "Ablandar Front Bump Stiffness (-1 a -2 clics) para permitir transferencia de carga mas progresiva.",
            0.0f,
            0.0f,
            0.10f,
            false
        });
    } else if (rearAsym < -0.22f) {
        out.hasDamperAsymmetry = true;
        out.findings.push_back(TelemetryFinding{
            "DAMPER_REAR_REBOUND_ASYM",
            FindingCategory::ChassisSetup,
            FindingSeverity::Info,
            en ? "Rear Damper Fast-Extension Asymmetry" : "Asimetria de Amortiguador Trasero (Extension Rapida)",
            en ? "Rear axle extends too quickly in low-speed vs compression, unloading the rear tires on corner entry braking."
               : "El eje trasero se descomprime rapido en baja velocidad respecto a compresion, descargando el tren posterior al frenar.",
            en ? "Stiffen Rear Rebound (-1 to -2 clicks on GR86 V2: lower clicks = higher extension resistance) if entry instability appears."
               : "Aumenta resistencia de Rear Rebound (-1 a -2 clics segun Manual GR86 V2) si percibes nerviosismo en frenada de entrada.",
            0.0f,
            0.0f,
            0.10f,
            false
        });
    }
}

void EvaluateP1AndCornerInsights(const LapTelemetryData& lap,
                                 const MathChannelsData& math,
                                 const gr86::GarageSetup& setup,
                                 const GhostManager* ghost,
                                 TelemetryAnalysisResult& out) {
    const bool en = IsEnglishActive();
    const std::size_t n = lap.size();

    out.hasRealRideHeightData = math.hasRideHeightMetrics;
    out.minSplitterRideHeightMm = math.minSplitterRideHeightMm;
    out.hasBrakeAbsCutData = math.hasBrakeAbsCutMetrics;
    out.maxBrakeAbsCutPct = math.maxBrakeAbsCutPct;
    out.hasSteeringTorqueData = math.hasSteeringTorqueMetrics;
    out.frontTireTorqueDropoffPct = math.frontTireTorqueDropoffPct;
    out.maxFrontThermalRateCS = math.maxFrontThermalRateCS;
    out.hasTcCutData = math.hasTcCutMetrics;
    out.tcCutActivePct = math.tcCutActivePctOfThrottle;
    out.maxTcCutPct = math.maxTcCutPct;
    out.hasShiftData = math.hasShiftMetrics;
    out.earlyShiftCount = math.earlyShiftCount;
    out.revLimiterTimeSec = math.revLimiterTimeSec;
    out.meanShiftIndicatorPct = math.meanShiftIndicatorAtUpshiftPct;
    out.hasFfbClippingData = math.hasFfbClippingMetrics;
    out.ffbClippingPct = math.ffbClippingPct;
    out.hasVertRollPitchData = math.hasVertRollPitchMetrics;
    out.peakVertAccelG = math.peakVertAccelG;
    out.peakRollRateDegS = math.peakRollRateDegS;
    out.meanEntryPitchRateDegS = math.meanEntryPitchRateDegS;
    out.hasWindVectorData = math.hasWindVectorMetrics;
    out.meanHeadwindKmh = math.meanHeadwindKmh;
    out.maxCrosswindKmh = math.maxCrosswindKmh;
    out.hasEngineHealthData = lap.hasEngineHealthData;
    out.maxWaterTempC = lap.maxWaterTempC;
    out.maxOilTempC = lap.maxOilTempC;
    out.draftPctOfLap = math.draftPctOfLap;
    out.trafficCornerPctOfLap = math.trafficCornerPctOfLap;

    // 1. Front Splitter Bottoming (CFSRrideHeight < 5 mm)
    if (math.hasRideHeightMetrics && math.splitterBottomingDetected && lap.splitterRideHeightMm.size() == n) {
        float minDist = 0.0f;
        float minVal = 1e6f;
        for (std::size_t i = 0; i < n; ++i) {
            if (lap.speedKmh[i] > 25.0f && lap.splitterRideHeightMm[i] < minVal) {
                minVal = lap.splitterRideHeightMm[i];
                minDist = lap.lapDistMeters[i];
            }
        }
        char diagBuf[280];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      en ? "Center front splitter (CFSRrideHeight) drops to %.1f mm (< 5 mm) near %.0f m, contacting the asphalt under load/curbs and disturbing front aero grip."
                         : "El splitter delantero (CFSRrideHeight) baja hasta %.1f mm (< 5 mm) cerca del metro %.0f, rozando el asfalto bajo carga/pianos y perdiendo apoyo delantero.",
                      math.minSplitterRideHeightMm, minDist);
        char recBuf[240];
        if (setup.frontSpringRateNmm < 77.5f) {
            std::snprintf(recBuf, sizeof(recBuf),
                          en ? "Raise front ride height (lower Front Spring Perch Offset -1.0 mm L+R) or stiffen Front Spring Rate from %.0f to %.0f N/mm."
                             : "Sube altura delantera (baja Front Spring Perch Offset -1.0 mm L+R) o sube Front Spring Rate de %.0f a %.0f N/mm.",
                          setup.frontSpringRateNmm, gr86::StepFrontSpringRateNmm(setup.frontSpringRateNmm, +1));
        } else {
            std::snprintf(recBuf, sizeof(recBuf),
                          en ? "Front springs are already at max (78 N/mm). Raise front ride height by lowering Front Spring Perch Offset (-1.0 to -2.0 mm L+R)."
                             : "Los muelles delanteros ya estan al maximo (78 N/mm). Sube la altura delantera bajando Front Spring Perch Offset (-1.0 a -2.0 mm L+R).");
        }
        out.findings.push_back(TelemetryFinding{
            "SPLITTER_BOTTOMING",
            FindingCategory::ChassisSetup,
            FindingSeverity::Critical,
            en ? "Front Splitter Bottoming (CFSRrideHeight)" : "Roce de Splitter Delantero (CFSRrideHeight)",
            diagBuf,
            recBuf,
            std::max(0.0f, minDist - 25.0f),
            minDist + 25.0f,
            0.14f,
            false
        });
    }

    // 2. Front Tire Saturation via FFB Torque Dropoff (SteeringWheelTorque)
    if (math.hasSteeringTorqueMetrics && math.frontTireTorqueDropoffPct > 10.0f &&
        lap.steeringWheelTorqueNm.size() == n) {
        float worstDist = 0.0f;
        float worstDropRatio = 0.0f;
        for (std::size_t i = 5; i < n; ++i) {
            const float absLat = std::fabs(lap.latAccelG[i]);
            const float curSt = std::fabs(lap.steerAngleDeg[i]);
            const float prevSt = std::fabs(lap.steerAngleDeg[i - 5]);
            const float curTq = std::fabs(lap.steeringWheelTorqueNm[i]);
            const float prevTq = std::fabs(lap.steeringWheelTorqueNm[i - 5]);
            if (absLat > 0.65f && curSt > 20.0f && prevTq > 2.5f && curSt > prevSt + 3.0f && curTq < prevTq * 0.88f) {
                const float drop = (prevTq - curTq) / prevTq;
                if (drop > worstDropRatio) {
                    worstDropRatio = drop;
                    worstDist = lap.lapDistMeters[i];
                }
            }
        }
        char diagBuf[300];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      en ? "Front tire pneumatic-trail saturation detected in %.1f%% of cornering (strongest near %.0f m): steering lock keeps increasing while SteeringWheelTorque drops, meaning the front tires are scrubbing past peak slip angle."
                         : "Saturacion de neumatico delantero detectada en %.1f%% del apoyo en curva (pico cerca de %.0f m): sigues girando el volante mientras cae el torque FFB (SteeringWheelTorque), señal de sobre-deslizamiento delantero.",
                      math.frontTireTorqueDropoffPct, worstDist);
        out.findings.push_back(TelemetryFinding{
            "FFB_FRONT_SATURATION",
            FindingCategory::DriverTechnique,
            FindingSeverity::Warning,
            en ? "Front Tire Saturation via Steering Torque (FFB)" : "Saturacion Delantera por Torque de Volante (FFB)",
            diagBuf,
            en ? "When the wheel goes light mid-corner, unwind 5-10 deg of steering lock and carry a touch more trail-brake on entry to recover front bite."
               : "Cuando el volante se afloje en mitad de curva, abre 5-10 deg de direccion y sosten un poco mas el trail-braking en entrada para recuperar agarre delantero.",
            std::max(0.0f, worstDist - 35.0f),
            worstDist + 45.0f,
            0.13f,
            false
        });
    }

    // 3. Peak ABS Pressure Cut Spike (even without a 0.25s 100% plateau)
    if (!out.hasBrakePlateau && math.hasBrakeAbsCutMetrics && math.maxBrakeAbsCutPct > 35.0f &&
        lap.brakeAbsCutPct.size() == n) {
        float peakDist = 0.0f;
        float peakVal = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            if (lap.brakeAbsCutPct[i] > peakVal) {
                peakVal = lap.brakeAbsCutPct[i];
                peakDist = lap.lapDistMeters[i];
            }
        }
        char diagBuf[280];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      en ? "ABS cut up to %.0f%% of brake line pressure (avg %.0f%% when active) near %.0f m. Heavy ABS pressure bleed reduces peak deceleration and heats the front tread."
                         : "El ABS recorto hasta %.0f%% de la presion de frenado (prom %.0f%% al activarse) cerca de %.0f m. Un recorte fuerte alarga la frenada y calienta la banda delantera.",
                      math.maxBrakeAbsCutPct, math.meanBrakeAbsCutPctWhenActive, peakDist);
        out.findings.push_back(TelemetryFinding{
            "ABS_PRESSURE_CUT_SPIKE",
            FindingCategory::DriverTechnique,
            FindingSeverity::Warning,
            en ? "High ABS Hydraulic Cut (BrakeABScutPct)" : "Recorte Alto de Presion ABS (BrakeABScutPct)",
            diagBuf,
            en ? "Peak brake around 70-80% and bleed off smoothly as speed drops so ABS stays under 20% cut."
               : "Frena inicialmente en el umbral del 70-80% y suelta progresivamente al perder velocidad para mantener el recorte ABS por debajo del 20%.",
            std::max(0.0f, peakDist - 40.0f),
            peakDist + 40.0f,
            0.11f,
            false
        });
    }

    // 4. Front Surface Thermal Hotspot (dT/dt at 60Hz)
    if (math.maxFrontThermalRateCS > 1.5f && math.thermalHotspotDistMeters > 1.0f) {
        char diagBuf[280];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      en ? "Sharpest front tire surface heating spike (%.2f C/s) occurs near %.0f m. Repeated thermal spikes degrade front grip across multi-lap stints."
                         : "El mayor pico de calentamiento superficial delantero (%.2f C/s) ocurre cerca del metro %.0f. Estos picos repetidos degradan el agarre delantero en tandas largas.",
                      math.maxFrontThermalRateCS, math.thermalHotspotDistMeters);
        out.findings.push_back(TelemetryFinding{
            "FRONT_THERMAL_HOTSPOT",
            FindingCategory::DriverTechnique,
            FindingSeverity::Info,
            en ? "Front Tire Thermal Hotspot (60Hz Surface dT/dt)" : "Punto Caliente Termico Delantero (dT/dt 60Hz)",
            diagBuf,
            en ? "Avoid scrubbing the front tires with excess steering angle or ABS lockup through this corner to preserve stint pace."
               : "Evita arrastrar el tren delantero con exceso de volante o activacion de ABS en esta curva para conservar ritmo en carrera.",
            std::max(0.0f, math.thermalHotspotDistMeters - 40.0f),
            math.thermalHotspotDistMeters + 40.0f,
            0.08f,
            false
        });
    }

    // 5 & 6. Corner-by-Corner Diagnostics (Worst Time-Loss Corner + Worst Balance Corner)
    const auto corners = SegmentLapCorners(lap, math, ghost);
    if (!corners.empty()) {
        // 5. Worst corner vs Reference
        const CornerSegmentMetrics* worstTimeCorner = nullptr;
        for (const auto& c : corners) {
            if (c.hasReference && c.sectorTimeDeltaSec > 0.12f) {
                if (!worstTimeCorner || c.sectorTimeDeltaSec > worstTimeCorner->sectorTimeDeltaSec) {
                    worstTimeCorner = &c;
                }
            }
        }
        if (worstTimeCorner != nullptr) {
            const auto& c = *worstTimeCorner;
            char diagBuf[320];
            if (c.hasBrakePointDelta && std::fabs(c.brakePointDeltaM) >= 3.0f) {
                std::snprintf(diagBuf, sizeof(diagBuf),
                              en ? "Turn %d (apex %.0f m) is your biggest time loss (+%.2f s vs Reference): braked %+.0f m %s and carried %+.1f km/h at the apex (%.0f km/h)."
                                 : "La Curva %d (vertice %.0f m) es tu mayor perdida de tiempo (+%.2f s vs Referencia): frenaste %+.0f m %s y pasaste a %+.1f km/h en el vertice (%.0f km/h).",
                              c.cornerNumber, c.apexDistMeters, c.sectorTimeDeltaSec,
                              std::fabs(c.brakePointDeltaM),
                              (c.brakePointDeltaM > 0.0f) ? (en ? "later" : "mas tarde") : (en ? "earlier" : "mas temprano"),
                              c.apexSpeedDeltaKmh, c.minApexSpeedKmh);
            } else {
                std::snprintf(diagBuf, sizeof(diagBuf),
                              en ? "Turn %d (apex %.0f m) is your biggest time loss (+%.2f s vs Reference), carrying %+.1f km/h at the apex (%.0f km/h, balance K_US %+.1f deg)."
                                 : "La Curva %d (vertice %.0f m) es tu mayor perdida de tiempo (+%.2f s vs Referencia), pasando a %+.1f km/h en el vertice (%.0f km/h, balance K_US %+.1f deg).",
                              c.cornerNumber, c.apexDistMeters, c.sectorTimeDeltaSec,
                              c.apexSpeedDeltaKmh, c.minApexSpeedKmh, c.meanUndersteerDeg);
            }
            const char* rec = (c.apexSpeedDeltaKmh < -2.5f)
                                  ? (en ? "Focus on rolling higher minimum apex speed and earlier throttle commitment exiting this corner."
                                        : "Concentrate en mantener mayor velocidad minima en el vertice y abrir gas mas temprano al salir de esta curva.")
                                  : (en ? "Compare brake release and steering trace against the Reference in this corner to tighten your line."
                                        : "Compara la soltada de freno y traza de volante contra la Referencia en esta curva para cerrar la linea.");
            out.findings.push_back(TelemetryFinding{
                "WORST_CORNER_DELTA",
                FindingCategory::DriverTechnique,
                FindingSeverity::Warning,
                en ? ("Biggest Time Loss: Turn " + std::to_string(c.cornerNumber))
                   : ("Mayor Perdida de Tiempo: Curva " + std::to_string(c.cornerNumber)),
                diagBuf,
                rec,
                c.startDistMeters,
                c.endDistMeters,
                c.sectorTimeDeltaSec,
                c.sectorTimeDeltaSec > 0.15f
            });
        }

        // 6. Strongest Understeer or Oversteer/Countersteer corner (signed Ackermann K_US)
        const CornerSegmentMetrics* worstUsCorner = nullptr;
        const CornerSegmentMetrics* worstOsCorner = nullptr;
        for (const auto& c : corners) {
            if (c.meanUndersteerDeg > 3.0f && (!worstUsCorner || c.meanUndersteerDeg > worstUsCorner->meanUndersteerDeg)) {
                worstUsCorner = &c;
            }
            if (c.meanUndersteerDeg < -1.5f && (!worstOsCorner || c.meanUndersteerDeg < worstOsCorner->meanUndersteerDeg)) {
                worstOsCorner = &c;
            }
        }
        if (worstOsCorner != nullptr) {
            const auto& c = *worstOsCorner;
            char diagBuf[280];
            std::snprintf(diagBuf, sizeof(diagBuf),
                          en ? "Turn %d (apex %.0f m) shows pronounced oversteer / counter-steering (signed Ackermann K_US = %.1f deg, peak %.2f G)."
                             : "La Curva %d (vertice %.0f m) muestra sobreviraje / contravolante marcado (Ackermann con signo K_US = %.1f deg, pico %.2f G).",
                          c.cornerNumber, c.apexDistMeters, c.meanUndersteerDeg, c.peakLatG);
            out.findings.push_back(TelemetryFinding{
                "CORNER_OVERSTEER_COUNTERSTEER",
                FindingCategory::ChassisSetup,
                FindingSeverity::Warning,
                en ? ("Oversteer / Countersteer in Turn " + std::to_string(c.cornerNumber))
                   : ("Sobreviraje / Contravolante en Curva " + std::to_string(c.cornerNumber)),
                diagBuf,
                en ? "Smooth brake release into Turn " + std::to_string(c.cornerNumber) + "; if it persists on clean inputs, soften Rear ARB or lower Rear Rebound (-1/-2 clicks)."
                   : "Suaviza la soltada de freno en Curva " + std::to_string(c.cornerNumber) + "; si persiste con manejo limpio, ablanda Rear ARB o baja Rear Rebound (-1/-2 clics).",
                c.startDistMeters,
                c.endDistMeters,
                0.12f,
                false
            });
        } else if (worstUsCorner != nullptr) {
            const auto& c = *worstUsCorner;
            char diagBuf[280];
            std::snprintf(diagBuf, sizeof(diagBuf),
                          en ? "Turn %d (apex %.0f m) shows sustained front understeer (signed Ackermann K_US = +%.1f deg, peak %.2f G)."
                             : "La Curva %d (vertice %.0f m) muestra subviraje delantero sostenido (Ackermann con signo K_US = +%.1f deg, pico %.2f G).",
                          c.cornerNumber, c.apexDistMeters, c.meanUndersteerDeg, c.peakLatG);
            out.findings.push_back(TelemetryFinding{
                "CORNER_UNDERSTEER_EXCESS",
                FindingCategory::ChassisSetup,
                FindingSeverity::Info,
                en ? ("Mid-Corner Understeer in Turn " + std::to_string(c.cornerNumber))
                   : ("Subviraje en Apoyo en Curva " + std::to_string(c.cornerNumber)),
                diagBuf,
                en ? "Hold light trail-brake to the apex first; if the nose still pushes, soften Front ARB one step or add -0.5 mm Front Toe-out."
                   : "Sosten un ligero trail-braking hasta el vertice primero; si el morro sigue empujando, ablanda Front ARB un paso o suma -0.5 mm de Front Toe-out.",
                c.startDistMeters,
                c.endDistMeters,
                0.10f,
                false
            });
        }
    }

    // 7. True Traction Control (TC) Cut on Exit (ThrottleRaw vs Throttle + Rear Traction Coupling)
    if (math.hasTcCutMetrics && (math.tcCutActivePctOfThrottle > 3.5f || math.maxTcCutPct > 25.0f) &&
        math.tcCutPct.size() == n) {
        float peakDist = 0.0f;
        float peakCut = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            if (math.tcCutPct[i] > peakCut) {
                peakCut = math.tcCutPct[i];
                peakDist = lap.lapDistMeters[i];
            }
        }
        char diagBuf[320];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      en ? "Traction Control cut engine power in %.1f%% of throttle application (peak %.0f%% cut near %.0f m, TC dial=%d, rear slip=%.1f%%). Excessive TC cut kills exit acceleration."
                         : "El Control de Traccion (TC) recorto acelerador en %.1f%% de la aceleracion (pico %.0f%% cerca de %.0f m, dial TC=%d, slip trasero=%.1f%%). El corte de TC frena la salida de curva.",
                      math.tcCutActivePctOfThrottle, peakCut, peakDist,
                      lap.lastLiveTcDial >= 0 ? static_cast<int>(lap.lastLiveTcDial) : static_cast<int>(setup.tcSetting),
                      math.peakTractionSlipRatio * 100.0f);
        out.findings.push_back(TelemetryFinding{
            "TC_EXIT_INTERVENTION",
            FindingCategory::DriverTechnique,
            (math.tcCutActivePctOfThrottle > 8.0f) ? FindingSeverity::Warning : FindingSeverity::Info,
            en ? "Traction Control Intervention on Exit (ThrottleRaw vs Throttle)"
               : "Intervencion del Control de Traccion en Salida (ThrottleRaw vs Throttle)",
            diagBuf,
            en ? "Unwind steering earlier before full throttle; if TC still cuts on clean exits, raise Rear Bump (+1 click) or soften Rear ARB / lower TC dial 1 step."
               : "Abre direccion antes de pisar a fondo; si el TC sigue cortando con salida limpia, sube Rear Bump (+1 clic), ablanda Rear ARB o baja 1 punto el dial TC (F8).",
            std::max(0.0f, peakDist - 30.0f),
            peakDist + 45.0f,
            0.12f,
            false
        });
    }

    // 8. Shift Timing Coach (Early Shifts & Rev Limiter Bounce)
    if (math.hasShiftMetrics && (math.earlyShiftCount >= 2 || math.revLimiterTimeSec > 0.30f)) {
        const float focusDist = !math.shiftEventDistMeters.empty() ? math.shiftEventDistMeters.front() : 0.0f;
        char diagBuf[320];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      en ? "Shift efficiency issue: %d early upshift(s) (<85%% ShiftIndicator, avg %.0f%%) and %.2f s spent on the rev limiter (%d late shifts). On the 228 hp GR86, suboptimal shift RPM costs straight-line speed."
                         : "Perdida en cambios de marcha: %d cambio(s) prematuro(s) (<85%% ShiftIndicator, prom %.0f%%) y %.2f s pegado al limitador (%d cambios tardios). En el GR86 de 228 CV esto cuesta velocidad punta.",
                      math.earlyShiftCount, math.meanShiftIndicatorAtUpshiftPct,
                      math.revLimiterTimeSec, math.lateRevLimiterCount);
        out.findings.push_back(TelemetryFinding{
            "SHIFT_TIMING_COACH",
            FindingCategory::DriverTechnique,
            (math.revLimiterTimeSec > 0.60f || math.earlyShiftCount >= 4) ? FindingSeverity::Warning : FindingSeverity::Info,
            en ? "Shift Timing & Rev Limiter Coach (RPM / ShiftIndicator)"
               : "Coach de Cambios de Marcha y Limitador (RPM / ShiftIndicator)",
            diagBuf,
            en ? "Upshift cleanly at 92-98% ShiftIndicator (~7250-7350 RPM on GR86): avoid short-shifting below 85% and avoid bouncing off the limiter."
               : "Sube de marcha al 92-98% del ShiftIndicator (~7250-7350 RPM en el GR86): evita cambiar corto por debajo del 85% y no golpees el corte de inyeccion.",
            std::max(0.0f, focusDist - 40.0f),
            focusDist + 60.0f,
            0.11f,
            false
        });
    }

    // 9. FFB Clipping Detection (SteeringWheelPctTorque >= 98%)
    if (math.hasFfbClippingMetrics && math.ffbClippingPct > 8.0f) {
        char diagBuf[280];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      en ? "Force Feedback is clipping in %.1f%% of loaded cornering (peak %.0f%% torque). Clipping flattens steering feel and masks front-tire understeer saturation."
                         : "Tu volante sufre clipping de FFB en %.1f%% del apoyo en curva (pico %.0f%%). El clipping aplana las sensaciones y te oculta cuando el eje delantero pierde agarre.",
                      math.ffbClippingPct, math.peakFfbPctTorque * 100.0f);
        out.findings.push_back(TelemetryFinding{
            "FFB_CLIPPING",
            FindingCategory::DriverTechnique,
            FindingSeverity::Warning,
            en ? "Steering Wheel FFB Clipping Detected" : "Clipping de Force Feedback (FFB) en Volante",
            diagBuf,
            en ? "Lower iRacing FFB Strength (Auto button in F9 Black Box) by 10-15% so peak cornering torque stays below 95%."
               : "Reduce la fuerza FFB en iRacing (boton Auto en caja negra F9) un 10-15% para que el pico en curva quede por debajo del 95%.",
            0.0f,
            lap.trackLengthMeters,
            0.08f,
            false
        });
    }

    // 10. Curb/Bump vs Smooth-Asphalt Bumpstop Attribution + Transient Roll/Pitch Rate vs Low-Speed Dampers
    if (math.hasVertRollPitchMetrics && math.maxFrontBumpstopPenetrationMm > 0.5f && math.bumpstopOnBumpOrCurbPct > 65.0f) {
        char diagBuf[300];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      en ? "%.0f%% of front bumpstop hits coincide with high vertical G spikes (peak %.2f G) or curbs. This points to curb/bump compression rather than pure steady-state cornering bottoming."
                         : "El %.0f%% de los golpes al tope delantero coinciden con picos verticales (pico %.2f G) o pianos. Esto indica compresion por baches/pianos mas que falta de apoyo en asfalto liso.",
                      math.bumpstopOnBumpOrCurbPct, math.peakVertAccelG);
        out.findings.push_back(TelemetryFinding{
            "BUMPSTOP_CURB_ATTRIBUTION",
            FindingCategory::ChassisSetup,
            FindingSeverity::Info,
            en ? "Bumpstop Hits Driven by Curbs / Vertical Bumps (VertAccel)"
               : "Topes Causados por Pianos / Baches Verticales (VertAccel)",
            diagBuf,
            en ? "Avoid aggressive curb riding or shorten Front Bump Rubber by 1 step (e.g. -5 mm) before stiffening Front Springs (stiffer springs worsen curb compliance)."
               : "Evita subirte tan duro a pianos o recorta Front Bump Rubber un paso (-5 mm) antes de endurecer muelles delanteros (muelles mas duros rebotan mas en pianos).",
            std::max(0.0f, out.bumpstopContactDist - 25.0f),
            out.bumpstopContactDist + 25.0f,
            0.07f,
            false
        });
    }

    if (math.hasVertRollPitchMetrics && (math.peakRollRateDegS > 13.0f || math.meanEntryPitchRateDegS > 5.0f)) {
        char diagBuf[280];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      en ? "Rapid chassis transient rates detected (Peak Roll Rate %.1f deg/s, Entry Braking Pitch Rate %.1f deg/s), destabilizing weight transfer into turn-in."
                         : "Transferencia de peso brusca detectada (Rolido pico %.1f deg/s, Cabeceo en frenada %.1f deg/s), desestabilizando el apoyo al iniciar el giro.",
                      math.peakRollRateDegS, math.meanEntryPitchRateDegS);
        out.findings.push_back(TelemetryFinding{
            "TRANSIENT_ROLL_PITCH_RATE",
            FindingCategory::ChassisSetup,
            FindingSeverity::Info,
            en ? "High Transient Roll/Pitch Rate (Low-Speed Dampers)"
               : "Velocidad Alta de Rolido/Cabeceo (Amortiguadores Baja Vel.)",
            diagBuf,
            en ? "Tighten Front Bump (+1/+2 clicks) to slow braking dive and/or lower Rear Rebound (-1/-2 clicks) to restrain rear lift on entry."
               : "Sube Front Bump (+1/+2 clics) para frenar el cabeceo al frenar y/o baja Rear Rebound (-1/-2 clics) para contener la expansion trasera en entrada.",
            0.0f,
            lap.trackLengthMeters,
            0.08f,
            false
        });
    }

    // 11. Car Damage, Yellow Flags, Traffic/Draft & Engine Thermal Health
    if (lap.hasCarDamage) {
        char diagBuf[280];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      en ? "Car damage active on this lap (Mandatory repair %.1f s, Optional %.1f s). Bent suspension or aero damage distorts balance, top speed, and setup diagnostics."
                         : "Auto con danos activos en esta vuelta (Reparacion obligatoria %.1f s, opcional %.1f s). El dano aero o de suspension distorsiona el balance y los consejos de setup.",
                      lap.maxPitRepairLeftSec, lap.maxPitOptRepairLeftSec);
        out.findings.push_back(TelemetryFinding{
            "CAR_DAMAGE_ACTIVE",
            FindingCategory::ChassisSetup,
            FindingSeverity::Critical,
            en ? "Active Car Damage Detected (PitRepairLeft)" : "Danos Activos en el Auto (PitRepairLeft)",
            diagBuf,
            en ? "Do NOT tune mechanical setup from this damaged lap; select an undamaged lap for setup decisions."
               : "NO ajustes el setup mecanico basandote en esta vuelta danada; selecciona una vuelta sin danos para decidir cambios.",
            0.0f,
            lap.trackLengthMeters,
            0.25f,
            true
        });
    }

    if (lap.hasEngineHealthData && (lap.maxWaterTempC > 105.0f || lap.maxOilTempC > 125.0f)) {
        char diagBuf[260];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      en ? "Elevated engine temperatures (Water %.1f C, Oil %.1f C, Min Oil Press %.1f bar) — check for radiator damage or prolonged slipstream."
                         : "Temperaturas elevadas de motor (Agua %.1f C, Aceite %.1f C, Presion aceite min %.1f bar) — revisa si hay dano frontal o exceso de rebufo.",
                      lap.maxWaterTempC, lap.maxOilTempC, lap.minOilPressBar);
        out.findings.push_back(TelemetryFinding{
            "ENGINE_OVERHEAT",
            FindingCategory::ChassisSetup,
            FindingSeverity::Warning,
            en ? "Engine Thermal Alert (Water/Oil Temp)" : "Alerta Termica de Motor (Agua / Aceite)",
            diagBuf,
            en ? "Pull out of close slipstream on long straights to feed clean air to the radiator, or pit for repairs if damaged."
               : "Sal del rebufo pegado en rectas largas para refrigerar el radiador, o pasa por boxes si tienes dano frontal.",
            0.0f,
            lap.trackLengthMeters,
            0.05f,
            false
        });
    }

    if (lap.hadYellowFlag || math.trafficCornerPctOfLap > 15.0f || math.draftPctOfLap > 12.0f) {
        char diagBuf[300];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      en ? "External race factors on this lap: YellowFlag=%s | Draft=%.1f%% | Corner Traffic=%.1f%%. Lap time and top speed are affected by track traffic/flags."
                         : "Factores externos de carrera en esta vuelta: Bandera Amarilla=%s | Rebufo=%.1f%% | Trafico en curva=%.1f%%. El tiempo y velocidad punta estan condicionados.",
                      lap.hadYellowFlag ? "YES" : "NO", math.draftPctOfLap, math.trafficCornerPctOfLap);
        out.findings.push_back(TelemetryFinding{
            "RACE_TRAFFIC_FLAGS",
            FindingCategory::DriverTechnique,
            FindingSeverity::Info,
            en ? "Race Context: Yellow Flags / Draft / Traffic" : "Contexto de Carrera: Banderas / Rebufo / Trafico",
            diagBuf,
            en ? "Compare against clean-air laps before judging aero drag or cornering pace loss."
               : "Compara contra vueltas en aire limpio antes de evaluar perdida de ritmo o carga aerodinamica.",
            0.0f,
            lap.trackLengthMeters,
            0.0f,
            false
        });
    }
}

} // namespace

TelemetryAnalysisResult AnalyzeLapTelemetry(const LapTelemetryData& lap,
                                              const MathChannelsData& math,
                                              const gr86::GarageSetup& setup,
                                              const GhostManager* ghost) {
    TelemetryAnalysisResult out{};
    if (lap.empty()) return out;
    out.hasValidData = true;
    const bool en = IsEnglishActive();

    const std::vector<float> deltaCurve = (ghost && ghost->HasActiveGhost())
                                              ? ghost->ComputeLapDeltaCurve(lap)
                                              : std::vector<float>(lap.size(), 0.0f);

    EvaluateAbsAbuseAndBrakePlateau(lap, deltaCurve, out);
    EvaluateTwoStageBraking(lap, deltaCurve, out);
    EvaluateTrailBrakingAndFrictionCircle(lap, out);
    EvaluateEarlyThrottleOnCornerEntry(lap, out);
    EvaluateCornerOverSlowingAgainstGhost(lap, ghost, deltaCurve, out);
    EvaluateFrontBumpstops(lap, math, setup, out);
    EvaluateDamperHistograms(math, out);
    EvaluateP1AndCornerInsights(lap, math, setup, ghost, out);

    // Guardrail: Driver technique comes before chassis setup adjustments, then Critical before Warning/Info, then time impact descending.
    std::sort(out.findings.begin(), out.findings.end(), [](const TelemetryFinding& a, const TelemetryFinding& b) {
        if (a.category != b.category) {
            return a.category == FindingCategory::DriverTechnique;
        }
        if (a.severity != b.severity) {
            return static_cast<uint8_t>(a.severity) > static_cast<uint8_t>(b.severity);
        }
        return a.estimatedTimeLossSec > b.estimatedTimeLossSec;
    });

    if (out.findings.empty()) {
        out.findings.push_back(TelemetryFinding{
            "CLEAN_EXECUTION",
            FindingCategory::DriverTechnique,
            FindingSeverity::Info,
            en ? "Stable Technique & Platform" : "Tecnica y Plataforma Estables",
            en ? "Smooth brake-to-turn-in transitions (consistent trail-braking), no sustained ABS saturation, and no harmful front bumpstop hits."
               : "Transiciones suaves de freno a giro (trail-braking consistente), sin saturacion de ABS ni contacto perjudicial con topes delanteros.",
            en ? "Use the Ghost speed trace comparison to shave tenths via higher minimum apex speed."
               : "Usa la comparativa de velocidad contra tu vuelta de referencia para raspar decimas en velocidad minima de vertice.",
            0.0f,
            lap.trackLengthMeters,
            0.0f,
            false
        });
    }

    (void)FormatDistDelta(0.0f, 0.0f);
    return out;
}

std::vector<CornerSegmentMetrics> SegmentLapCorners(const LapTelemetryData& lap,
                                                    const MathChannelsData& math,
                                                    const GhostManager* ghost) {
    std::vector<CornerSegmentMetrics> corners;
    const std::size_t n = lap.size();
    if (n < 30 || lap.lapDistMeters.size() < n || lap.latAccelG.size() < n || lap.speedKmh.size() < n) {
        return corners;
    }

    const bool hasGhost = (ghost != nullptr && ghost->HasActiveGhost());
    const std::vector<float> deltaCurve = hasGhost ? ghost->ComputeLapDeltaCurve(lap)
                                                   : std::vector<float>(n, 0.0f);

    // Pass 1: Detect contiguous high-lateral-load corner intervals (|LatAccel| > 0.45 G)
    struct RawInterval {
        std::size_t startIdx = 0;
        std::size_t endIdx = 0;
        int sign = 0; // +1 = left (positive latG/yaw), -1 = right
    };
    std::vector<RawInterval> rawIntervals;
    bool inCorner = false;
    RawInterval cur{};
    double latSignSum = 0.0;

    for (std::size_t i = 0; i < n; ++i) {
        const float spd = FiniteOr(lap.speedKmh[i], 0.0f);
        const float latG = FiniteOr(lap.latAccelG[i], 0.0f);
        const float absLat = std::fabs(latG);
        const int sgn = (latG >= 0.0f) ? 1 : -1;

        if (!inCorner) {
            if (spd > 20.0f && absLat > 0.45f) {
                inCorner = true;
                cur = RawInterval{i, i, sgn};
                latSignSum = static_cast<double>(latG);
            }
        } else {
            // Split immediately on a sustained opposite-direction turn (chicane / S-bend)
            const bool directionFlipped = (absLat > 0.45f && sgn != cur.sign);
            if (spd <= 15.0f || absLat < 0.30f || directionFlipped) {
                cur.endIdx = (i > cur.startIdx) ? (i - 1) : i;
                cur.sign = (latSignSum >= 0.0) ? 1 : -1;
                rawIntervals.push_back(cur);
                inCorner = false;
                if (directionFlipped && spd > 20.0f) {
                    inCorner = true;
                    cur = RawInterval{i, i, sgn};
                    latSignSum = static_cast<double>(latG);
                }
            } else {
                cur.endIdx = i;
                latSignSum += static_cast<double>(latG);
            }
        }
    }
    if (inCorner) {
        cur.sign = (latSignSum >= 0.0) ? 1 : -1;
        rawIntervals.push_back(cur);
    }

    // Pass 2: Merge short same-direction gaps (< 35 m) such as double-apex corners
    std::vector<RawInterval> merged;
    for (const auto& iv : rawIntervals) {
        if (!merged.empty() && merged.back().sign == iv.sign) {
            const float gapM = lap.lapDistMeters[iv.startIdx] - lap.lapDistMeters[merged.back().endIdx];
            if (gapM >= 0.0f && gapM < 35.0f) {
                merged.back().endIdx = iv.endIdx;
                continue;
            }
        }
        merged.push_back(iv);
    }

    // Pass 3: Expand entry/exit windows and compute per-corner metrics
    int cornerNo = 0;
    for (const auto& iv : merged) {
        const float rawLenM = lap.lapDistMeters[iv.endIdx] - lap.lapDistMeters[iv.startIdx];
        if (rawLenM < 20.0f) continue;

        float peakLat = 0.0f;
        for (std::size_t k = iv.startIdx; k <= iv.endIdx; ++k) {
            peakLat = std::max(peakLat, std::fabs(FiniteOr(lap.latAccelG[k], 0.0f)));
        }
        if (peakLat < 0.55f) continue;

        // Walk back up to 180 m to capture braking zone entry
        std::size_t entryIdx = iv.startIdx;
        const float startRefDist = lap.lapDistMeters[iv.startIdx];
        while (entryIdx > 0 && (startRefDist - lap.lapDistMeters[entryIdx]) < 180.0f) {
            const float brk = (entryIdx < lap.brakePct.size()) ? lap.brakePct[entryIdx] : 0.0f;
            if (brk < 5.0f && entryIdx < iv.startIdx && (iv.startIdx - entryIdx) > 10) {
                // Stop once we've walked past the beginning of braking
                if ((entryIdx > 0 ? lap.brakePct[entryIdx - 1] : 0.0f) < 5.0f) {
                    break;
                }
            }
            --entryIdx;
        }
        // If there was no braking at all before this corner, start 30 m before turn-in
        bool hadBrakeBefore = false;
        for (std::size_t k = entryIdx; k <= iv.startIdx; ++k) {
            if (k < lap.brakePct.size() && lap.brakePct[k] > 8.0f) {
                hadBrakeBefore = true;
                break;
            }
        }
        if (!hadBrakeBefore) {
            entryIdx = iv.startIdx;
            while (entryIdx > 0 && (startRefDist - lap.lapDistMeters[entryIdx]) < 30.0f) {
                --entryIdx;
            }
        }

        // Extend exit up to 50 m after lateral load settles
        std::size_t exitIdx = iv.endIdx;
        const float endRefDist = lap.lapDistMeters[iv.endIdx];
        while (exitIdx + 1 < n && (lap.lapDistMeters[exitIdx] - endRefDist) < 50.0f) {
            ++exitIdx;
        }

        CornerSegmentMetrics cm{};
        cm.cornerNumber = ++cornerNo;
        cm.isRightTurn = (iv.sign < 0);
        cm.startDistMeters = lap.lapDistMeters[entryIdx];
        cm.endDistMeters = lap.lapDistMeters[exitIdx];
        cm.entrySpeedKmh = lap.speedKmh[entryIdx];
        cm.peakLatG = peakLat;

        // Minimum speed apex inside [entryIdx, exitIdx]
        std::size_t apexIdx = iv.startIdx;
        float minSpd = 1e6f;
        double usSum = 0.0;
        std::size_t usCnt = 0;
        std::size_t absOnCnt = 0;
        std::size_t brakeOnCnt = 0;
        float pilotBrakeStartDist = -1.0f;

        for (std::size_t k = entryIdx; k <= exitIdx; ++k) {
            const float spd = FiniteOr(lap.speedKmh[k], 0.0f);
            if (spd < minSpd) {
                minSpd = spd;
                apexIdx = k;
            }
            const float brk = (k < lap.brakePct.size()) ? FiniteOr(lap.brakePct[k], 0.0f) : 0.0f;
            if (brk > cm.peakBrakePct) cm.peakBrakePct = brk;
            if (brk > 10.0f) {
                ++brakeOnCnt;
                if (pilotBrakeStartDist < 0.0f && k <= iv.endIdx) {
                    pilotBrakeStartDist = lap.lapDistMeters[k];
                }
                if (k < lap.absActive.size() && lap.absActive[k] > 0.5f) {
                    ++absOnCnt;
                }
            }
            if (lap.hasBrakeAbsCutData && k < lap.brakeAbsCutPct.size()) {
                cm.peakAbsCutPct = std::max(cm.peakAbsCutPct, FiniteOr(lap.brakeAbsCutPct[k], 0.0f));
            }
            if (k >= iv.startIdx && k <= iv.endIdx && k < math.understeerGradientDeg.size()) {
                usSum += static_cast<double>(math.understeerGradientDeg[k]);
                ++usCnt;
            }
        }

        cm.apexDistMeters = lap.lapDistMeters[apexIdx];
        cm.minApexSpeedKmh = (minSpd < 1e5f) ? minSpd : cm.entrySpeedKmh;
        cm.meanUndersteerDeg = (usCnt > 0) ? static_cast<float>(usSum / static_cast<double>(usCnt)) : 0.0f;
        if (!lap.hasBrakeAbsCutData && brakeOnCnt > 0) {
            cm.peakAbsCutPct = SafeDivide(static_cast<float>(absOnCnt) * 100.0f, static_cast<float>(brakeOnCnt), 0.0f);
        }

        if (hasGhost && exitIdx < deltaCurve.size()) {
            cm.hasReference = true;
            cm.sectorTimeDeltaSec = deltaCurve[exitIdx] - deltaCurve[entryIdx];
            float refMinSpd = 1e6f;
            float refBrakeStartDist = -1.0f;
            for (std::size_t k = entryIdx; k <= exitIdx; ++k) {
                if (k >= lap.lapDistPct.size()) break;
                const auto gs = ghost->SampleAtLapDistPct(lap.lapDistPct[k]);
                if (!gs.has_value()) continue;
                const float gSpd = gs->speedMs * 3.6f;
                if (gSpd < refMinSpd) refMinSpd = gSpd;
                if (refBrakeStartDist < 0.0f && gs->brake > 0.10f && k <= iv.endIdx) {
                    refBrakeStartDist = lap.lapDistMeters[k];
                }
            }
            if (refMinSpd < 1e5f) {
                cm.refMinApexSpeedKmh = refMinSpd;
                cm.apexSpeedDeltaKmh = cm.minApexSpeedKmh - refMinSpd;
            }
            if (pilotBrakeStartDist >= 0.0f && refBrakeStartDist >= 0.0f) {
                cm.brakePointDeltaM = pilotBrakeStartDist - refBrakeStartDist;
                cm.hasBrakePointDelta = true;
            }
        }

        corners.push_back(cm);
    }

    return corners;
}

const std::vector<ChartGlossaryEntry>& GetTelemetryChartGlossary(AppLanguage lang) noexcept {
    static const std::vector<ChartGlossaryEntry> kGlossaryEs = {
        {
            "session_manager",
            "Gestor de Sesion, Circuito y Archivos (.ibt / Garage61)",
            "Centro de carga de telemetria real y selector de vueltas de la sesion.",
            "1) Pulsa 'Abrir .ibt...' para explorar tu carpeta Documentos\\iRacing\\telemetry y cargar una sesion grabada (recuerda activar telemetria en iRacing con Alt+L). "
            "2) Tambien puedes abrir exportaciones JSON de Garage61 o conducir en vivo para que las vueltas completadas aparezcan aqui automaticamente. "
            "3) Haz clic en cualquier vuelta de la lista inferior para recalcular graficas, diagnostico de pista y reporte de suspension.",
            "OUTLAP indica vuelta de salida de boxes; INCIDENTE indica que hubo al menos 1x (off-track o toque); LIMPIA indica vuelta valida sin incidentes. "
            "La 'Referencia Activa' muestra la mejor vuelta limpia que actua como Ghost espacial contra la cual se calculan todos los deltas de tiempo.",
            "Para validar un setup de clasificacion o carrera en el GR86 procura grabar tandas de al menos 3 vueltas limpias seguidas con el mismo combustible y neumaticos en temperatura."
        },
        {
            "workbench_overview",
            "Estacion de Telemetria Sincronizada (Telemetry Workbench)",
            "Visor nativo de canales fisicos alineados estrictamente por distancia recorrida en metros (nunca por tiempo).",
            "1) Arrastra con clic derecho o usa la rueda del mouse sobre cualquier grafica superior para hacer zoom en una frenada o curva: las 4 trazas superiores comparten el eje X en metros automaticamente. "
            "2) Haz doble clic en una grafica o pulsa 'Reset Zoom' para volver a ver la vuelta completa. "
            "3) Mueve el cursor sobre cualquier curva y observa la linea vertical amarilla sincronizada y el punto en el Mapa 2D.",
            "Las graficas superiores te muestran QUE hiciste metro a metro (Velocidad, Pedales, Volante, Topes). "
            "Las 3 inferiores resumen EL COMPORTAMIENTO GLOBAL del auto en la vuelta: adherencia combinada (Circulo G-G), trabajo hidraulico de amortiguadores (Histograma) y sectores donde ganas o pierdes tiempo (Mapa 2D).",
            "Empieza siempre mirando donde sube la curva naranja de Delta Time en Grafica 1, baja a Pedales (Grafica 2) y Volante (Grafica 3) en ese mismo metro para descubrir si el origen es frenada tardia, abuso de ABS o falta de rotacion del chasis."
        },
        {
            "delta_speed",
            "1. Delta Time y Velocidad vs Referencia",
            "Compara tu velocidad instantanea (azul) frente a tu vuelta de referencia Ghost (blanca) y grafica la diferencia acumulada de tiempo (naranja).",
            "Inspecciona donde la linea naranja de Delta sufre un salto ascendente pronunciado. Haz zoom en ese rango de metros (por ejemplo, 150 m antes y despues del vertice) o usa 'Inspeccionar Zona' desde el panel derecho.",
            "- Pendiente naranja HACIA ABAJO: estas ganando tiempo respecto al Ghost.\n"
            "- Pendiente naranja HACIA ARRIBA: estas perdiendo tiempo en ese sector.\n"
            "- Si tu curva azul cae por debajo de la blanca en el fondo de la curva (V-min mas baja), frenaste de mas o estrangulaste el vertice (over-slowing).\n"
            "- Si pierdes progresivamente en toda la recta siguiente, saliste lento de la curva anterior.",
            "El Toyota GR86 tiene 220 hp y poca carga aerodinamica: prioriza velocidad minima en vertice (momentum) y traccion limpia en la salida por encima de frenar 3 metros mas tarde."
        },
        {
            "pedals_abs",
            "2. Pedales (Acelerador / Freno) e Intervencion de ABS",
            "Superpone acelerador (verde), presion de freno (rojo) y zonas sombreadas amarillas donde intervino el ABS de iRacing.",
            "Observa la forma de las montanas rojas de freno: pico inicial firme al entrar en la frenada seguido de una rampa descendente suave (trail-braking) mientras giras hacia el vertice.",
            "- Meseta plana roja en 95-100% + sombreado amarillo ABS: estas saturando el hidraulico; el ABS suelta presion de pinza, alarga la distancia de frenado y recalienta las gomas delanteras.\n"
            "- Doble pico rojo (bajar a 20% y volver a subir): frenada en dos tiempos por calcular mal el punto de frenado.\n"
            "- Pico verde abrupto seguido de soltar acelerador en medio de la curva: gas prematuro antes del vertice.",
            "Modula el freno del GR86 entre 65% y 80% de presion maxima para lograr la maxima desaceleracion sin despertar el ABS. Si aun rozando 75% salta demasiado, evalua pastillas Medium o Low Friction en el garaje."
        },
        {
            "steering_yaw",
            "3. Angulo de Direccion y Yaw Rate",
            "Compara el angulo que aplicas con el volante (cian) frente a la velocidad angular real con que rota el chasis (violeta, Yaw Rate en rad/s).",
            "Revisa la relacion entre ambas curvas desde que sueltas el freno en la entrada hasta la mitad de la curva.",
            "- Volante muy girado (>45-60 deg) mientras el Yaw Rate se queda plano o cae: SUBVIRAJE mecanico (el tren delantero patina y el auto sigue recto).\n"
            "- Picos bruscos de Yaw Rate con poco volante o contraviraje: SOBREVIRAJE (la zaga desliza).\n"
            "- Dos o tres correcciones de volante dentro de un mismo apoyo lento indican inestabilidad de plataforma.",
            "Antes de tocar la barra delantera para corregir subviraje, comprueba en Pedales que no estes aplicando gas antes del vertice ni soltando el freno de golpe antes de girar."
        },
        {
            "throttle_shift_brake",
            "4. Coach de Aceleracion, Cambios & Frenos (TC / Shift / ABS / RPM)",
            "Integra en una sola grafica tus pedales reales vs crudos (corte de TC y ABS), el indicador de cambio optimo y las RPM/marchas para maximizar traccion y velocidad en recta.",
            "Observa: (1) zonas naranjas de corte TC (ThrottleRaw > Throttle) al salir de curva, (2) zonas amarillas de corte ABS en frenada, y (3) la curva de RPM/ShiftIndicator al cambiar de marcha.",
            "- Corte de TC frecuente en salida: abres gas demasiado pronto o con demasiado volante (o falta traccion trasera).\n"
            "- Cambios prematuros (<85% ShiftIndicator) o rebotes al limitador (>99% / 7400 RPM): en el GR86 de 228 CV cuestan decimas valiosas en cada recta.\n"
            "- Recorte ABS >25%: frena en el umbral del 70-80% y suelta suave hacia el vertice.",
            "Cambia entre 92-98% del ShiftIndicator (~7250-7350 RPM), abre direccion antes de pisar a fondo para evitar cortes de TC y modula el freno para mantener el ABS por debajo del 20%."
        },
        {
            "bumpstop",
            "4. Canal Matematico: Contacto con Topes Delanteros (Bumpstop)",
            "Calcula la penetracion fisica de la suspension delantera sobre la goma progresiva (Bump Rubber), causa directa de subviraje brusco.",
            "Observa los picos positivos por encima de la linea horizontal de 0 mm durante frenadas fuertes o curvas rapidas con baches/compresion.",
            "- Valores por debajo de 0 mm: suspension trabajando libre sobre el muelle y el amortiguador.\n"
            "- Picos positivos (> +0.5 mm): la horquilla delantera hizo tope fisico contra la goma. En ese instante la rigidez del eje delantero se dispara abruptamente y el neumatico exterior se satura (subviraje subito).",
            "Si haces tope frecuente en plena curva o frenada, ve al garaje del GR86 y REDUCE 'Front Bump Rubber Length' (por ejemplo de 20 mm a 17 mm) o aumenta ligeramente el Front Spring Rate (recuerda que el GR86 NO tiene topes ajustables atras)."
        },
        {
            "friction_circle",
            "5A. Diagrama G-G (Circulo de Friccion)",
            "Grafica de dispersion bidimensional entre G lateral y G longitudinal que revela la eficiencia de tu trail-braking respecto al limite de agarre.",
            "Analiza la forma general de la nube de puntos azul respecto a la circunferencia gris exterior.",
            "- Un piloto avanzado llena los cuadrantes inferiores (diagonales entre -long G y +/-lat G), mostrando que combina frenada con giro (trail-braking).\n"
            "- Una forma de 'cruz +' con huecos vacios en las diagonales inferiores indica que terminas de frenar recto, sueltas el freno y recien despues giras.",
            "Aprovecha el circulo completo manteniendo 10-15% de freno hasta el vertice para cargar el eje delantero y rotar el Toyota GR86 sin arrastrar las ruedas."
        },
        {
            "damper_histogram",
            "5B. Histograma de Velocidad de Amortiguador",
            "Distribucion porcentual del tiempo que pasan los amortiguadores moviendose entre -150 mm/s (extension/rebound) y +150 mm/s (compresion/bump).",
            "Compara las barras del eje delantero (azul) con la traza trasera (naranja) y revisa la simetria en baja velocidad (entre las dos lineas amarillas de +/-25 mm/s).",
            "- Campana centrada cerca de 0 mm/s y simetrica izquierda/derecha (< +/-18%): amortiguacion equilibrada.\n"
            "- Asimetria positiva fuerte adelante (> +18%): compresion lenta demasiado dura (cuesta transferir peso al frenar o absorbe mal pianos).\n"
            "- Asimetria negativa atras (< -18%): extension trasera demasiado rapida (la zaga sube veloz al frenar y pierde estabilidad).",
            "Baja velocidad (+/-25 mm/s) controla balanceo del chasis (freno, acelerador, giro) con Bump/Rebound Stiffness. Alta velocidad (>25 mm/s) refleja baches y pianos donde mandan los muelles."
        },
        {
            "track_map",
            "5C. Mapa 2D del Circuito",
            "Reconstruccion geometrica cerrada del circuito integrando velocidad y Yaw Rate, coloreada por sectores de ganancia o perdida respecto al Ghost.",
            "Al mover el mouse sobre cualquiera de las graficas de telemetria superiores, el rombo amarillo en el Mapa 2D te situa exactamente en el punto de la pista correspondiente.",
            "- Puntos verdes: sectores donde ganas tiempo contra la vuelta de referencia.\n"
            "- Puntos rojos: curvas o rectas donde cedes tiempo al Ghost.",
            "Usa el mapa para identificar visualmente que curva exacta corresponde a una zona roja de perdida o a un pico de contacto con topes."
        },
        {
            "interpretation_panel",
            "Interpretacion del Ingeniero de Pista (Diagnostico Pedagogico)",
            "Motor analitico que traduce las anomalias matematicas de las curvas en lenguaje claro y accionable, priorizando la tecnica del piloto antes que el setup.",
            "1) Lee las tarjetas de arriba hacia abajo: siempre estan ordenadas por categoria ([PILOTO] primero, [CHASIS GR86] despues) y por impacto estimado en segundos.\n"
            "2) Pulsa 'Inspeccionar Zona' en cualquier tarjeta para hacer zoom automatico en la Estacion de Telemetria justo en los metros del problema.",
            "Si aparece una tarjeta critica de [PILOTO] (por ejemplo 'Abuso de ABS', 'Sin Trail-Braking' o 'Acelerador Prematuro'), ese error esta generando subviraje o sobrecalentamiento artificial.\n"
            "Cuando las tarjetas de [PILOTO] estan limpias pero persisten hallazgos de [CHASIS GR86], los ajustes de suspension seran realmente efectivos.",
            "Corrige primero los avisos de tecnica en cabina con el HUD activo, y solo despues aplica los ajustes de garaje sugeridos."
        },
        {
            "setup_panel",
            "Setup Toyota GR86 & Calculador de Presiones",
            "Motor determinista especifico del Toyota GR86 que evalua la tanda, calcula presiones optimas en frio y propone cambios legales de suspension.",
            "1) Revisa el encabezado para saber si la tanda tiene validacion completa (>=3 vueltas limpias sin incidentes) o analisis orientativo (1-2 vueltas / con 1x).\n"
            "2) Consulta tu setup actual leido del .ibt, los porcentajes medidos por fase y la tabla inferior de modificaciones propuestas.\n"
            "3) Opcionalmente guarda el perfil resultante en tu base SQLite local.",
            "El motor respeta estrictamente las limitaciones fisicas del GR86 en iRacing: Brake Bias fijo al 50.0%, topes ajustables SOLO en el eje delantero, Cross Weight equilibrado al 50.0%, sin Toe-out trasero (<0 mm) y aleron trasero discreto de 5, 10 o 15 grados.",
            "Aplica un cambio principal por tanda (maximo dos si son de distinto eje o presion de gomas) para verificar en pista que la sensacion mejora sin efectos secundarios."
        },
        {
            "setup_balance",
            "Diagnostico Determinista, Vision Sistemica (% RSD) y 6 Secciones del Garaje",
            "Evalua el auto como un sistema acoplado combinando Barras ARB, Muelles, Perch Offsets/Rake, Topes Delanteros, Amortiguadores, Alineacion, Aleron y Diales F8.",
            "1) Revisa '% RSD Delantero' (porcentaje de rigidez al rolido delante vs atras sumando Barras + Muelles + Topes) y la Matriz Sistemica por Fase para comprobar que no se sobreacumule subviraje o sobreviraje.\n"
            "2) Revisa los 3 canales matematicos empiricos (Beta optimo vs Pico G, Gradiente Ackermann +Sub/-Sob y degradacion termica dT/dt).\n"
            "3) Revisa la Auditoria de las 6 Secciones del Garaje para saber exactamente que funciona bien y que variar en esa vuelta.",
            "- Subviraje en Entrada: bajar Front Bump Stiffness (-2 clics) o subir Rear Rebound (+2 clics).\n"
            "- Sobreviraje en Entrada (Manual GR86 V2): bajar Rear Rebound (-2 clics, mayor resistencia a expandirse al frenar) y subir Rear Perch Offset (+1.0 mm L+R).\n"
            "- Sobreviraje en Salida: ablandar Rear Spring Rate y subir Rear Bump (+2 clics para traccion).\n"
            "- Subviraje en Salida: subir Front Rebound (+2 clics, menor resistencia a expandirse = mas agarre delantero) y bajar Rear Bump (-2 clics).",
            "Si el panel sistemico marca alerta de acumulacion (>12% neto en una fase), aplica primero Paso 1 (Tope/Barras/Presiones), da 3 vueltas limpias y luego aplica Paso 2 (Muelles/Amortiguadores/Perch) solo si aun falta ajuste."
        },
        {
            "setup_tires",
            "Analisis Empirico de Presiones en Frio y Gradiente Lineal OMI / IMO",
            "Calcula ajustes de presion en frio segun tu calibracion empirica por barrido .ibt o, si aun no calibraste, por corona plana OMI/IMO (dTp = T_M - (T_O+T_I)/2 ~= 0 C) y gradiente de camber T_I - T_O <= 7 C sin asumir una presion fija.",
            "En las ruedas izquierdas (LF/LR) se lee O M I (Exterior/Centro/Interior) y en las derechas (RF/RR) I M O (Interior/Centro/Exterior), igual que en el garaje de iRacing.",
            "- Ventana termica ideal T_avg: 85 C a 105 C (185-221 F). En clasificacion el agarre maximo llega cerca de 100 C; en carrera evita superar los 100 C para conservar vida util.\n"
            "- Gradiente lineal suave: el centro T_M debe quedar a mitad de camino entre Exterior e Interior (T_M ~= (T_O + T_I)/2). Centro mas caliente que bordes = bajar presion inicial; centro mas frio = subir presion inicial.\n"
            "- Regla de caida (7 C): la parte interior debe ser la mas caliente (T_I > T_O), pero la diferencia T_I - T_O no debe superar los 7 C.",
            "Usa siempre las temperaturas de carcasa (CL/CM/CR) y vigila la tasa dT/dt en curva (>0.5 G) para detectar que curva especifica esta cocinando tus neumaticos delanteros."
        },
        {
            "ai_terminal",
            "Ingeniero de Pista AI (Ollama Local / Google Gemini con Dossier Sistemico)",
            "Asistente de ingenieria senior que recibe el Dossier Sistemico completo (6 secciones del garaje, % RSD, 3 canales matematicos derivados, OMI/IMO y evolucion del stint) bajo Guardrail mecanico GR86.",
            "1) Elige 'Ollama (Local Loopback)' o 'Google Gemini API' (puedes cargar tu clave y modelo en Settings / panel AI).\n"
            "2) Pregunta por causas raiz cruzadas, compromisos entre curva lenta y rapida, estrategia Paso 1 vs Paso 2 o ajustes F8 (ABS/TC).",
            "Si el LLM no responde en 10 segundos, entra el Fallback Determinista Nivel 1 sin congelar la app. Toda propuesta ilegal (Brake Bias, Rear Bump Rubber, Rear Toe-out) es bloqueada automaticamente.",
            "Pidele al ingeniero AI que contraste tus metricas de Beta, Gradiente Ackermann y dT/dt para decidir si el limite actual es tecnica de conduccion o balance mecanico."
        },
        {
            "settings_panel",
            "Settings / Configuracion de Teclado, Volante, Overlays y Logs",
            "Panel de configuracion persistente en %LOCALAPPDATA%\\RacingBuddy\\settings.json sin atajos predefinidos para evitar choques con iRacing.",
            "1) Pulsa 'Asignar' junto a cada accion (Alternar HUD, Editar HUD o Push-to-Talk) y presiona tu tecla/combinacion o cualquier boton de tu volante/botonera DirectInput8.\n"
            "2) Activa 'Iniciar directamente en modo Overlays' si quieres abrir directamente los overlays transparentes sobre iRacing.\n"
            "3) Ajusta el nivel de log asincrono en disco (por defecto 'info') y las opciones de audio/ducking.",
            "Todos los atajos nacen 'Sin asignar' a proposito para nunca pisar Ctrl/Alt+K ni teclas nativas de iRacing.\n"
            "Los logs se escriben asincronamente en disco dentro de %LOCALAPPDATA%\\RacingBuddy\\logs\\racingbuddy.log sin bloquear el hilo de 60 Hz.",
            "Te recomendamos asignar botones del volante para 'Push-to-Talk' y 'Alternar HUD / Dashboard', y dejar 'Editar HUD' asignado a una combinacion de teclado comoda cuando ajustas tu layout."
        }
    };

    static const std::vector<ChartGlossaryEntry> kGlossaryEn = {
        {
            "session_manager",
            "Session, Track & Telemetry Files Manager (.ibt / Garage61)",
            "Central loader for real telemetry runs and per-lap session selector.",
            "1) Click 'Open .ibt...' to browse Documents\\iRacing\\telemetry and load a recorded session (enable iRacing telemetry with Alt+L). "
            "2) You can also load Garage61 JSON exports or drive live so completed laps appear automatically. "
            "3) Click any lap in the list below to recompute synced traces, coaching interpretation, and suspension reports.",
            "OUTLAP marks pit exit; INCIDENT marks laps with >=1x (off-track or contact); RECORD/CLEAN marks valid flying laps within pace. "
            "Technical labs (Fuel/Weight/Rake/Chassis/Aero) aggregate all complete racing laps while filtering out pit-lane and crash-spike 60 Hz samples.",
            "For qualifying or race setup validation in the GR86, try recording stints of at least 3 clean flying laps in a row with consistent fuel and warm tires."
        },
        {
            "workbench_overview",
            "Synchronized Telemetry Workbench",
            "Native telemetry analyzer aligned strictly by track distance (meters), never by elapsed time.",
            "1) Right-drag or scroll the mouse wheel on any upper plot to zoom into a corner: all 4 distance-aligned traces lock their X-axis together automatically. "
            "2) Double-click a plot or press 'Reset Zoom' to view the full lap again. "
            "3) Hover over any curve to synchronize the yellow cursor across all charts and locate the car on the 2D Track Map.",
            "Upper plots show WHAT you did meter by meter (Speed/Delta, Pedals/ABS, Steering/Yaw, Front Bumpstops). "
            "The lower 3 charts summarize OVERALL vehicle behavior: combined grip (G-G Friction Circle), hydraulic damper work (Histograms), and time gain/loss sectors (2D Map).",
            "Always look first where the orange Delta Time trace rises steeply in Chart 1, then check Pedals (Chart 2) and Steering (Chart 3) at that exact meter to pinpoint late braking, ABS abuse, or lack of rotation."
        },
        {
            "delta_speed",
            "1. Delta Time & Speed vs Ghost Reference",
            "Compares your live speed (blue) against your Ghost reference lap (white) and plots cumulative time delta (orange).",
            "Inspect where the orange Delta curve slopes sharply upward. Zoom into that range (e.g. 150 m before/after the apex) or use 'Inspect Zone' from the interpretation panel.",
            "- Downward orange slope: you are gaining time vs Ghost.\n"
            "- Upward orange slope: you are losing time in that section.\n"
            "- If your blue speed dips below white at mid-corner (lower V-min), you over-slowed the apex.\n"
            "- If you bleed time steadily down the whole following straight, your corner exit momentum suffered.",
            "With 220 bhp and low downforce, the Toyota GR86 rewards apex minimum speed (momentum) and clean corner exits far more than braking 3 meters deeper."
        },
        {
            "pedals_abs",
            "2. Pedals (Throttle / Brake) & ABS Intervention",
            "Overlays throttle (green), brake pressure (red), and yellow-shaded zones where iRacing ABS intervened.",
            "Examine the shape of the red braking trace: firm initial pressure hit followed by a smooth diagonal release (trail-braking) toward the apex.",
            "- Flat 95-100% red plateau + yellow ABS shading: hydraulic saturation; ABS dumps caliper pressure, stretches braking distance, and overheats front tires.\n"
            "- Double red peak (drop to ~20% then brake harder again): two-stage braking from misjudging the brake marker.\n"
            "- Abrupt green throttle spike followed by a lift mid-corner: premature throttle before the apex.",
            "Modulate GR86 braking between 65% and 80% max pressure for peak deceleration without triggering ABS. If 75% still trips ABS easily, test Medium or Low Friction pads in the garage."
        },
        {
            "steering_yaw",
            "3. Steering Wheel Angle & Yaw Rate",
            "Compares driver steering input (cyan) against actual chassis yaw rotation velocity (purple, Yaw Rate in rad/s).",
            "Check the relationship between steering angle and yaw rate from brake release at corner entry through mid-corner.",
            "- High steering (>45-60 deg) while Yaw Rate stays flat or drops: mechanical UNDERSTEER (front tires wash out).\n"
            "- Sharp Yaw Rate spikes with little steering or counter-steer: OVERSTEER (rear axle sliding).\n"
            "- Two or three steering corrections mid-corner indicate platform instability.",
            "Before softening the front ARB for understeer, verify in Pedals that you are not opening throttle before the apex or dumping the brake before turn-in."
        },
        {
            "throttle_shift_brake",
            "4. Throttle, Shift & Brake Coach (TC / Shift / ABS / RPM)",
            "Combines driver vs ECU-cut pedals (TC cut and ABS cut), optimal shift indicator, and RPM/gear trace in one view to maximize corner exit traction and straight-line acceleration.",
            "Inspect: (1) orange TC cut zones (ThrottleRaw > Throttle) on corner exit, (2) yellow ABS cut zones under braking, and (3) RPM/ShiftIndicator at every upshift.",
            "- Frequent TC cut on exit: opening full throttle too early with too much steering lock (or rear traction limit).\n"
            "- Early upshifts (<85% ShiftIndicator) or rev-limiter bounce (>99% / 7400 RPM): on the 228 hp GR86, suboptimal shift RPM costs valuable tenths on every straight.\n"
            "- ABS cut >25%: threshold-brake at 70-80% and bleed smoothly toward the apex.",
            "Shift cleanly at 92-98% ShiftIndicator (~7250-7350 RPM), unwind steering earlier on exit to eliminate TC cut, and modulate braking so ABS stays below 20%."
        },
        {
            "bumpstop",
            "4. Math Channel: Front Bumpstop Contact",
            "Calculates physical front suspension penetration into the progressive bump rubber—a direct trigger of sudden snap understeer.",
            "Inspect positive peaks rising above the horizontal 0 mm threshold under heavy braking or compressed fast corners.",
            "- Below 0 mm: suspension riding freely on the spring and damper.\n"
            "- Positive spikes (> +0.5 mm): front suspension hit the physical bump rubber. Front wheel rate jumps instantly, saturating the outside front tire (snap understeer).",
            "If bumpstop contact happens frequently mid-corner or under braking, REDUCE 'Front Bump Rubber Length' in the GR86 garage (e.g., 20 mm -> 17 mm) or stiffen Front Spring Rate slightly (rear has NO adjustable bump rubbers)."
        },
        {
            "friction_circle",
            "5A. G-G Diagram (Friction Circle)",
            "2D scatter plot of Lateral G vs Longitudinal G revealing trail-braking efficiency relative to the tire's adhesion circle.",
            "Look at the overall shape of the blue sample cloud compared with the outer gray grip envelope.",
            "- Skilled drivers fill the lower diagonal quadrants (-Long G + +/-Lat G), blending braking and turning together (trail-braking).\n"
            "- A '+' cross shape with empty lower diagonals shows braking strictly in a straight line and releasing completely before turning.",
            "Use the full tire grip circle by bleeding 10-15% brake pressure into turn-in to pin the GR86 nose and rotate cleanly without scrubbing."
        },
        {
            "damper_histogram",
            "5B. Damper Velocity Histogram",
            "Percentage time distribution of shock velocities from -150 mm/s (rebound/extension) to +150 mm/s (bump/compression).",
            "Compare front axle bars (blue) with the rear curve (orange) and inspect low-speed symmetry inside the +/-25 mm/s yellow markers.",
            "- Centered bell near 0 mm/s and balanced compression/rebound (< +/-18%): healthy damping balance.\n"
            "- Strong positive front asymmetry (> +18%): low-speed bump too stiff (resists weight transfer under braking / harsh on curbs).\n"
            "- Strong negative rear asymmetry (< -18%): rear rebound releases too quickly (rear lifts sharply under braking).",
            "Low speed (+/-25 mm/s) controls body roll/pitch via Bump/Rebound clicks. High speed (>25 mm/s) reflects bumps and curbs governed mostly by springs."
        },
        {
            "track_map",
            "5C. 2D Track Map",
            "Closed geometric circuit reconstruction integrating speed and yaw rate, color-coded by sectors gaining or losing time vs Ghost.",
            "Hover your mouse over any upper telemetry trace to move the yellow diamond marker synchronously along the 2D Track Map.",
            "- Green dots: sectors where you gain time against the reference lap.\n"
            "- Red dots: corners or straights where you lose time to the Ghost.",
            "Use the 2D map to match a delta-loss slope or bumpstop spike directly to the exact corner on track."
        },
        {
            "interpretation_panel",
            "Trackside Engineer Interpretation (Pedagogical Diagnostics)",
            "Analytical rule engine translating curve anomalies into plain-language guidance, always prioritizing driver technique before mechanical setup changes.",
            "1) Read cards top-to-bottom: they are ranked with [DRIVER] technique issues first, [CHASIS GR86] setup items second, sorted by estimated lap-time loss.\n"
            "2) Click 'Inspect Zone' on any card to zoom the Telemetry Workbench straight to that section of track.",
            "Whenever a critical [DRIVER] issue appears (such as 'ABS Abuse', 'Missing Trail-Braking', or 'Premature Throttle'), that input habit creates artificial understeer or tire overheating.\n"
            "Once [DRIVER] items are clear and [GR86 CHASSIS] items remain, garage changes will work predictably.",
            "Fix cockpit driving cues with the live HUD first before applying garage setup clicks."
        },
        {
            "setup_panel",
            "Toyota GR86 Setup & Tire Pressure Calculator",
            "GR86-specific deterministic engineering engine validating the stint, computing target cold tire pressures, and proposing legal suspension tweaks.",
            "1) Check the stint banner to verify full validation (>=3 clean consistent laps) vs advisory inspection (1-2 laps or incidents).\n"
            "2) Inspect the setup parsed from the .ibt, measured corner-phase balance, and proposed changes table.\n"
            "3) Optionally save profiles to local SQLite storage.",
            "Strictly enforces GR86 physics in iRacing: 50.0% locked Brake Bias, front-only Bump Rubbers, 50.0% Cross Weight, zero negative Rear Toe-out, and discrete 5/10/15 deg Rear Wing settings.",
            "Apply one main mechanical change per stint (at most two if on separate axles or tire pressures) to verify feel cleanly on track."
        },
        {
            "setup_balance",
            "Deterministic Balance, Systemic View (% RSD) & 6 Garage Sections",
            "Evaluates the GR86 as a coupled system combining ARBs, Springs, Perch Offsets/Rake, Front Bumpstops, Dampers, Alignment, Rear Wing, and F8 dials.",
            "1) Check 'Front % RSD' (front roll stiffness distribution from ARBs + Springs + Bumpstops) and the Phase Matrix to avoid stacking understeer or oversteer across systems.\n"
            "2) Check all 3 derived math channels (Optimal Beta vs Peak G, Ackermann Gradient +US/-OS, and Thermal Rate dT/dt).\n"
            "3) Review the 6-Garage-Sections Audit for what works vs what to adjust.",
            "- Entry Understeer: soften Front Bump (-2 clicks) or raise Rear Rebound (+2 clicks).\n"
            "- Entry Oversteer (GR86 V2 Manual): lower Rear Rebound (-2 clicks for stronger extension control) and raise Rear Perch Offset (+1.0 mm L+R).\n"
            "- Exit Oversteer: soften Rear Spring Rate and stiffen Rear Bump (+2 clicks for traction).\n"
            "- Exit Understeer: raise Front Rebound (+2 clicks) and soften Rear Bump (-2 clicks).",
            "If the systemic matrix flags >12% net shift in one phase, apply Priority Step 1 (Bumpstop/ARBs/Pressures) first, run 3 clean laps, then apply Step 2 only if needed."
        },
        {
            "setup_tires",
            "Empirical Cold Pressure & Linear OMI / IMO Crown Analysis",
            "Computes cold pressure targets from your .ibt empirical Pressure Sweep calibration, or equalizes L/R hot axle grip with flat OMI/IMO crowns (dTp ~= 0 C) and T_I - T_O <= 7 C without inventing a fixed pressure.",
            "Left tires (LF/LR) display O M I (Outer/Middle/Inner) and right tires (RF/RR) display I M O (Inner/Middle/Outer), matching the iRacing garage.",
            "- Optimal T_avg window: 85 C to 105 C (185-221 F). Peak qualifying grip sits near 100 C; keep race stint averages <= 100 C for longevity.\n"
            "- Smooth linear crown: middle T_M should track the midpoint (T_O + T_I)/2. Hot center = lower cold psi; cool center = raise cold psi.\n"
            "- Camber spread (7 C rule): inner should be warmest (T_I > T_O), keeping T_I - T_O <= 7 C.",
            "Always read carcass temps (CL/CM/CR) when available and watch dT/dt (>0.5 G) to see which corner is cooking front tires."
        },
        {
            "ai_terminal",
            "AI Trackside Engineer (Local Ollama / Google Gemini with Systemic Dossier)",
            "Senior engineering assistant fed with the full Systemic Dossier (6 garage sections, % RSD, 3 math channels, OMI/IMO, and full-stint lap progression) guarded by strict GR86 rules.",
            "1) Select 'Ollama (Local Loopback)' or 'Google Gemini API' (configure key/model in Settings).\n"
            "2) Ask about cross-coupled root causes, low-speed vs high-speed trade-offs, Step 1 vs Step 2 test plans, or F8 ABS/TC dials.",
            "If the LLM times out or is unreachable, Level-1 Deterministic Fallback responds cleanly without freezing the UI. Illegal setup hallucinations are blocked automatically.",
            "Ask the AI Engineer to compare your optimal Beta, Ackermann Gradient, and dT/dt metrics to separate driving limits from chassis setup."
        },
        {
            "settings_panel",
            "Settings: Keyboard, Wheel Buttons, HUD Overlays, Language & Logs",
            "Persistent configuration saved in %LOCALAPPDATA%\\RacingBuddy\\settings.json with all shortcuts unbound by default to avoid iRacing conflicts.",
            "1) Choose Language (Español / English) and Unit System (Metric / Imperial).\n"
            "2) Click 'Assign' next to any action (Toggle HUD, Edit HUD, Push-to-Talk) and press any key combo or DirectInput8 wheel/button-box button.\n"
            "3) Toggle Piper/Whisper local voice engines and async disk logging verbosity.",
            "Shortcuts start Unbound deliberately so nothing collides with iRacing keybinds (e.g. Alt+K).\n"
            "Logs write asynchronously to %LOCALAPPDATA%\\RacingBuddy\\logs\\racingbuddy.log without touching the 60 Hz hot path.",
            "Bind wheel buttons to Push-to-Talk and Toggle HUD/Dashboard, and bind Edit HUD to a comfortable keyboard combo when arranging your overlay layout."
        }
    };

    return IsEnglish(lang) ? kGlossaryEn : kGlossaryEs;
}

const ChartGlossaryEntry* LookupGlossaryEntry(std::string_view key, AppLanguage lang) noexcept {
    for (const auto& entry : GetTelemetryChartGlossary(lang)) {
        if (entry.key == key) return &entry;
    }
    return nullptr;
}

std::string_view LookupGlossaryTooltip(std::string_view key, AppLanguage lang) noexcept {
    if (const auto* entry = LookupGlossaryEntry(key, lang)) {
        return entry->explanation;
    }
    return Tr(lang, "Sin descripcion disponible.", "No description available.");
}

} // namespace rb
