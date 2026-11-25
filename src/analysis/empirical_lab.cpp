#include "analysis/empirical_lab.hpp"
#include "analysis/math_channels.hpp"
#include "analysis/stint_validator.hpp"
#include "core/i18n.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numeric>
#include <sstream>

namespace rb {
namespace {

[[nodiscard]] float Percentile(std::vector<float> vals, float p) {
    if (vals.empty()) return 0.0f;
    std::sort(vals.begin(), vals.end());
    const float clamped = std::clamp(p, 0.0f, 1.0f);
    const std::size_t idx = static_cast<std::size_t>(
        std::clamp(std::lround(clamped * static_cast<float>(vals.size() - 1)),
                   0L, static_cast<long>(vals.size() - 1)));
    return vals[idx];
}

[[nodiscard]] const LapTelemetryData* PickBestReferenceLap(const TelemetryRecording& rec,
                                                           const StintValidationResult& stint) {
    if (!stint.validLaps.empty()) {
        const LapTelemetryData* best = stint.validLaps.front();
        for (const auto* lap : stint.validLaps) {
            if (lap->lapTimeSeconds > 1.0f &&
                (best->lapTimeSeconds <= 1.0f || lap->lapTimeSeconds < best->lapTimeSeconds)) {
                best = lap;
            }
        }
        return best;
    }
    const LapTelemetryData* longest = nullptr;
    for (const auto& lap : rec.laps) {
        if (!lap.empty() && (!longest || lap.size() > longest->size())) {
            longest = &lap;
        }
    }
    return longest;
}

[[nodiscard]] std::string FormatFrontArbStr(gr86::FrontArbSize sz, uint8_t setting) {
    if (sz == gr86::FrontArbSize::Disconnected) return "Disconnected";
    return std::string(sz == gr86::FrontArbSize::Stiff ? "Stiff " : "Soft ") + std::to_string(setting);
}

[[nodiscard]] std::string FormatRearArbStr(gr86::RearArbSize sz, uint8_t setting) {
    if (sz == gr86::RearArbSize::Disconnected) return "Disconnected";
    return "Soft " + std::to_string(setting);
}

[[nodiscard]] std::string FormatPadsStr(gr86::BrakePadCompound p) {
    if (p == gr86::BrakePadCompound::LowFriction) return "Low Friction";
    if (p == gr86::BrakePadCompound::HighFriction) return "High Friction";
    return "Medium Friction";
}

[[nodiscard]] std::string FormatDegVal(float v) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%.1f deg", v);
    return buf;
}

[[nodiscard]] std::string FormatClicksVal(int8_t v) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), IsEnglishActive() ? "%d clicks" : "%d clics", static_cast<int>(v));
    return buf;
}

struct LapGripMetrics {
    float peakLatG95 = 0.0f;
    float peakBrakeG95 = 0.0f;
    float peakCombinedG95 = 0.0f;
    float steeringDegPerG = 0.0f;
};

[[nodiscard]] bool IsCleanTechnicalSample(const LapTelemetryData& lap, std::size_t i) noexcept {
    if (i < lap.sampleFlags.size()) {
        const uint8_t f = lap.sampleFlags[i];
        if ((f & sample_flag::kInPitLane) != 0) return false;
        if ((f & sample_flag::kImpactOrIncidentSpike) != 0) return false;
        if ((f & sample_flag::kOnTrack) == 0) return false;
    }
    return true;
}

[[nodiscard]] LapGripMetrics ComputeLapGripMetrics(const LapTelemetryData& lap) {
    LapGripMetrics out{};
    std::vector<float> latGs;
    std::vector<float> brakeGs;
    std::vector<float> combGs;
    std::vector<float> steerPerG;

    const std::size_t n = lap.size();
    latGs.reserve(n / 2 + 1);
    brakeGs.reserve(n / 4 + 1);
    combGs.reserve(n / 2 + 1);

    for (std::size_t i = 0; i < n; ++i) {
        if (!IsCleanTechnicalSample(lap, i)) continue;
        const float spd = (i < lap.speedKmh.size()) ? lap.speedKmh[i] : 0.0f;
        if (spd < 35.0f) continue;

        const float lat = (i < lap.latAccelG.size()) ? std::fabs(lap.latAccelG[i]) : 0.0f;
        const float lon = (i < lap.longAccelG.size()) ? lap.longAccelG[i] : 0.0f;
        const float comb = std::hypot(lat, lon);

        if (lat > 0.35f) {
            latGs.push_back(lat);
            if (i < lap.steerAngleDeg.size() && lat > 0.60f) {
                steerPerG.push_back(std::fabs(lap.steerAngleDeg[i]) / lat);
            }
        }
        if (lon < -0.35f && i < lap.brakePct.size() && lap.brakePct[i] > 15.0f) {
            brakeGs.push_back(-lon);
        }
        if (comb > 0.45f) {
            combGs.push_back(comb);
        }
    }

    out.peakLatG95 = Percentile(std::move(latGs), 0.95f);
    out.peakBrakeG95 = Percentile(std::move(brakeGs), 0.95f);
    out.peakCombinedG95 = Percentile(std::move(combGs), 0.95f);
    if (!steerPerG.empty()) {
        out.steeringDegPerG = Percentile(std::move(steerPerG), 0.50f);
    }
    return out;
}

[[nodiscard]] float SampleChannelAtPct(const LapTelemetryData& lap,
                                       const std::vector<float>& values,
                                       float pct) {
    if (lap.lapDistPct.empty() || values.size() != lap.lapDistPct.size()) return 0.0f;
    const auto it = std::lower_bound(lap.lapDistPct.begin(), lap.lapDistPct.end(), pct);
    if (it == lap.lapDistPct.begin()) return values.front();
    if (it == lap.lapDistPct.end()) return values.back();
    const std::size_t hi = static_cast<std::size_t>(std::distance(lap.lapDistPct.begin(), it));
    const std::size_t lo = hi - 1;
    const float span = lap.lapDistPct[hi] - lap.lapDistPct[lo];
    if (span <= 1e-6f) return values[hi];
    const float alpha = std::clamp((pct - lap.lapDistPct[lo]) / span, 0.0f, 1.0f);
    return values[lo] + alpha * (values[hi] - values[lo]);
}

[[nodiscard]] float SampleElapsedTimeAtPct(const LapTelemetryData& lap, float pct) {
    if (lap.lapDistPct.empty() || lap.sampleTimeSec.size() != lap.lapDistPct.size()) return 0.0f;
    const float t0 = lap.sampleTimeSec.front();
    const auto it = std::lower_bound(lap.lapDistPct.begin(), lap.lapDistPct.end(), pct);
    if (it == lap.lapDistPct.begin()) return 0.0f;
    if (it == lap.lapDistPct.end()) return lap.sampleTimeSec.back() - t0;
    const std::size_t hi = static_cast<std::size_t>(std::distance(lap.lapDistPct.begin(), it));
    const std::size_t lo = hi - 1;
    const float span = lap.lapDistPct[hi] - lap.lapDistPct[lo];
    if (span <= 1e-6f) return lap.sampleTimeSec[hi] - t0;
    const float alpha = std::clamp((pct - lap.lapDistPct[lo]) / span, 0.0f, 1.0f);
    const float t = lap.sampleTimeSec[lo] + alpha * (lap.sampleTimeSec[hi] - lap.sampleTimeSec[lo]);
    return t - t0;
}

} // namespace

IbtTireChannelMode DetectIbtTireChannelMode(const TelemetryRecording& recording) {
    std::size_t onTrackTransitions = 0;
    std::size_t pitDistinctAnchors = 0;
    float prevOnTrackTemp = -1.0f;
    float prevEndLapTemp = -1.0f;

    for (const auto& lap : recording.laps) {
        const std::size_t n = lap.size();
        const auto& lfMid = lap.tireCarcassMiddleTempC[0];
        if (lfMid.size() == n) {
            for (std::size_t i = 0; i < n; ++i) {
                const float t = lfMid[i];
                if (t < 15.0f) continue;
                const float spd = (i < lap.speedKmh.size()) ? lap.speedKmh[i] : 0.0f;
                if (!lap.isOutLap && spd > 25.0f) {
                    if (prevOnTrackTemp > 15.0f && std::fabs(t - prevOnTrackTemp) > 0.05f) {
                        ++onTrackTransitions;
                    }
                    prevOnTrackTemp = t;
                }
            }
        }
        if (lap.endTireTempOmiC[0][1] > 15.0f) {
            if (prevEndLapTemp < 15.0f || std::fabs(lap.endTireTempOmiC[0][1] - prevEndLapTemp) > 0.4f) {
                ++pitDistinctAnchors;
                prevEndLapTemp = lap.endTireTempOmiC[0][1];
            }
        }
    }

    // Dynamic 60 Hz sensors show dozens/hundreds of incremental updates while moving on track
    if (onTrackTransitions >= 15) {
        return IbtTireChannelMode::Dynamic60Hz;
    }
    if (pitDistinctAnchors >= 2) {
        return IbtTireChannelMode::PitSnapshotMultiStop;
    }
    return IbtTireChannelMode::PitSnapshotEndOfStint;
}

StintThermalEvolutionResult AnalyzeStintThermalEvolution(const TelemetryRecording& recording,
                                                         const TireDiagnosticSummary& tires,
                                                         UnitSystem unitSystem) {
    StintThermalEvolutionResult out{};
    const bool en = IsEnglishActive();
    out.sensorMode = DetectIbtTireChannelMode(recording);
    switch (out.sensorMode) {
        case IbtTireChannelMode::Dynamic60Hz:
            out.sensorModeBadge = Tr("Sensores Neumatico: 60 Hz Dinamico en Pista",
                                     "Tire Sensors: Dynamic 60 Hz On-Track");
            out.sensorModeExplanation = Tr(
                "Este archivo .ibt registra variaciones continuas de temperatura de carcasa en pista; "
                "se construye la curva empirica directa de Agarre (G) vs Temperatura.",
                "This .ibt file logs continuous carcass temp changes on track, letting us plot the direct Grip (G) vs. Temp curve.");
            break;
        case IbtTireChannelMode::PitSnapshotMultiStop:
            out.sensorModeBadge = Tr("Sensores Neumatico: Multi-Snapshot en Boxes",
                                     "Tire Sensors: Multi-Stop Pit Snapshots");
            out.sensorModeExplanation = Tr(
                "iRacing restringe sensores en vivo en el GR86 y actualiza temperaturas/presiones al entrar a boxes. "
                "Se detectaron multiples paradas en este .ibt para anclar la evolucion del stint junto al agarre a 60 Hz.",
                "iRacing restricts live tire sensors on GR86 and updates OMI/hot psi at pit entry. "
                "Multiple pit stops were detected in this .ibt to anchor thermal evolution alongside 60 Hz grip.");
            break;
        case IbtTireChannelMode::PitSnapshotEndOfStint:
        default:
            out.sensorModeBadge = Tr("Sensores Neumatico: Snapshot en Boxes (Estandar GR86)",
                                     "Tire Sensors: End-of-Stint Pit Snapshot (GR86 Standard)");
            out.sensorModeExplanation = Tr(
                "En el Toyota GR86, iRacing actualiza temperaturas OMI y presion caliente al volver a boxes/garaje, "
                "mientras que el agarre lateral/frenada (G) y el balance Ackermann se miden a 60 Hz en cada vuelta.",
                "On Toyota GR86, iRacing updates OMI temps and hot pressures upon returning to pits/garage, "
                "while lateral/braking grip (G) and Ackermann balance are measured at 60 Hz on every lap.");
            break;
    }

    const StintValidationResult stint = ValidateStintLaps(recording.laps);
    std::vector<std::vector<float>> bucketCombG(60); // 30 C .. 148 C in 2 C steps
    std::vector<std::vector<float>> bucketLatG(60);

    float prevAnchorTempF = -1.0f;
    for (const auto& lap : recording.laps) {
        if (lap.empty()) continue;
        if (lap.isOutLap || lap.isPaceLap || lap.isIncomplete) continue;
        const MathChannelsData math = ComputeMathChannels(lap, recording.metadata.setup);
        const LapGripMetrics grip = ComputeLapGripMetrics(lap);

        StintThermalLapPoint pt{};
        pt.lapNumber = lap.lapNumber;
        pt.lapTimeSec = lap.lapTimeSeconds;
        pt.isOutLap = lap.isOutLap;
        pt.isFirstLaunchLap = lap.isFirstLaunchLap;
        pt.isClean = lap.isValid && !lap.isOutLap && !lap.isInLap && !lap.isPaceLap &&
                     !lap.isIncomplete && !lap.isFirstLaunchLap && (lap.incidentCount == 0);
        pt.peakLatG95 = grip.peakLatG95;
        pt.peakBrakeG95 = grip.peakBrakeG95;
        pt.peakCombinedG95 = grip.peakCombinedG95;
        pt.meanUndersteerGradDeg = math.meanMidUndersteerGradDeg;
        pt.overSlipPct = math.overSlipDropoffPct;

        const float lfT = (lap.endTireTempOmiC[0][0] + lap.endTireTempOmiC[0][1] + lap.endTireTempOmiC[0][2]) / 3.0f;
        const float rfT = (lap.endTireTempOmiC[1][0] + lap.endTireTempOmiC[1][1] + lap.endTireTempOmiC[1][2]) / 3.0f;
        const float lrT = (lap.endTireTempOmiC[2][0] + lap.endTireTempOmiC[2][1] + lap.endTireTempOmiC[2][2]) / 3.0f;
        const float rrT = (lap.endTireTempOmiC[3][0] + lap.endTireTempOmiC[3][1] + lap.endTireTempOmiC[3][2]) / 3.0f;
        pt.frontCarcassAvgC = (lfT > 15.0f && rfT > 15.0f) ? 0.5f * (lfT + rfT)
                                                           : 0.5f * (tires.corners[0].avgTempC + tires.corners[1].avgTempC);
        pt.rearCarcassAvgC = (lrT > 15.0f && rrT > 15.0f) ? 0.5f * (lrT + rrT)
                                                          : 0.5f * (tires.corners[2].avgTempC + tires.corners[3].avgTempC);
        pt.frontHotPsi = (lap.endTirePressurePsi[0] > 10.0f && lap.endTirePressurePsi[1] > 10.0f)
                             ? 0.5f * (lap.endTirePressurePsi[0] + lap.endTirePressurePsi[1])
                             : 0.5f * (tires.corners[0].lastHotPsi + tires.corners[1].lastHotPsi);
        pt.rearHotPsi = (lap.endTirePressurePsi[2] > 10.0f && lap.endTirePressurePsi[3] > 10.0f)
                            ? 0.5f * (lap.endTirePressurePsi[2] + lap.endTirePressurePsi[3])
                            : 0.5f * (tires.corners[2].lastHotPsi + tires.corners[3].lastHotPsi);
        if (prevAnchorTempF > 15.0f && std::fabs(pt.frontCarcassAvgC - prevAnchorTempF) > 0.35f) {
            pt.hasPitSnapshotAnchor = true;
        }
        prevAnchorTempF = pt.frontCarcassAvgC;

        out.lapPoints.push_back(pt);

        if (out.sensorMode == IbtTireChannelMode::Dynamic60Hz &&
            lap.tireCarcassMiddleTempC[0].size() == lap.size() &&
            lap.tireCarcassMiddleTempC[1].size() == lap.size()) {
            const std::size_t n = lap.size();
            for (std::size_t i = 0; i < n; ++i) {
                if (!IsCleanTechnicalSample(lap, i)) continue;
                const float lat = (i < lap.latAccelG.size()) ? std::fabs(lap.latAccelG[i]) : 0.0f;
                const float lon = (i < lap.longAccelG.size()) ? lap.longAccelG[i] : 0.0f;
                if (lat < 0.65f) continue;
                const float avgFrontC = 0.5f * (lap.tireCarcassMiddleTempC[0][i] + lap.tireCarcassMiddleTempC[1][i]);
                if (avgFrontC < 30.0f || avgFrontC >= 150.0f) continue;
                const std::size_t bin = static_cast<std::size_t>((avgFrontC - 30.0f) / 2.0f);
                if (bin < bucketCombG.size()) {
                    bucketCombG[bin].push_back(std::hypot(lat, lon));
                    bucketLatG[bin].push_back(lat);
                }
            }
        }
    }

    // Build 2 C empirical grip bell curve when dynamic temperature data is present
    if (out.sensorMode == IbtTireChannelMode::Dynamic60Hz) {
        float bestBinG = 0.0f;
        float bestBinTemp = gr86::kOptimalTireTempRaceMaxC;
        for (std::size_t b = 0; b < bucketCombG.size(); ++b) {
            if (bucketCombG[b].size() < 8) continue;
            ThermalGripBin tb{};
            tb.tempC = 31.0f + static_cast<float>(b) * 2.0f;
            tb.peakCombinedG95 = Percentile(bucketCombG[b], 0.95f);
            tb.peakLatG95 = Percentile(bucketLatG[b], 0.95f);
            tb.sampleCount = static_cast<uint32_t>(bucketCombG[b].size());
            if (tb.peakCombinedG95 > bestBinG) {
                bestBinG = tb.peakCombinedG95;
                bestBinTemp = tb.tempC;
            }
            out.tempBins.push_back(tb);
        }
        if (out.tempBins.size() >= 3 && bestBinG > 0.5f) {
            out.hasMeasuredTempCurve = true;
            out.measuredOptTempPeakC = bestBinTemp;
            float minOpt = bestBinTemp;
            float maxOpt = bestBinTemp;
            const float threshold = bestBinG * 0.96f;
            for (const auto& tb : out.tempBins) {
                if (tb.peakCombinedG95 >= threshold) {
                    minOpt = std::min(minOpt, tb.tempC);
                    maxOpt = std::max(maxOpt, tb.tempC);
                }
            }
            out.measuredOptTempMinC = minOpt;
            out.measuredOptTempMaxC = std::max(maxOpt, bestBinTemp + 4.0f);
        }
    }

    // Identify switch-on, peak grip, and thermal falloff laps from clean laps
    int peakIdx = -1;
    for (int i = 0; i < static_cast<int>(out.lapPoints.size()); ++i) {
        const auto& pt = out.lapPoints[static_cast<std::size_t>(i)];
        if (pt.isOutLap || pt.isFirstLaunchLap) continue;
        if (pt.peakCombinedG95 > out.peakCombinedG) {
            out.peakCombinedG = pt.peakCombinedG95;
            out.peakGripLap = pt.lapNumber;
            peakIdx = i;
        }
    }
    if (peakIdx >= 0 && out.peakCombinedG > 0.4f) {
        for (int i = 0; i <= peakIdx; ++i) {
            const auto& pt = out.lapPoints[static_cast<std::size_t>(i)];
            if (pt.isOutLap || pt.isFirstLaunchLap) continue;
            if (pt.peakCombinedG95 >= out.peakCombinedG * 0.96f) {
                out.switchOnLap = pt.lapNumber;
                break;
            }
        }
        for (int i = peakIdx + 1; i < static_cast<int>(out.lapPoints.size()); ++i) {
            const auto& pt = out.lapPoints[static_cast<std::size_t>(i)];
            if (pt.isOutLap || pt.isFirstLaunchLap) continue;
            if (pt.peakCombinedG95 < out.peakCombinedG * 0.955f) {
                out.thermalFalloffLap = pt.lapNumber;
                break;
            }
        }
    }

    // Build clear pedagogical behavior explanation over the 4 tires along the stint
    const float frontAvgT = 0.5f * (tires.corners[0].avgTempC + tires.corners[1].avgTempC);
    const float rearAvgT = 0.5f * (tires.corners[2].avgTempC + tires.corners[3].avgTempC);
    const float lfWear = 100.0f - (tires.corners[0].treadRemainingPct[0] + tires.corners[0].treadRemainingPct[1] + tires.corners[0].treadRemainingPct[2]) / 3.0f;
    const float rfWear = 100.0f - (tires.corners[1].treadRemainingPct[0] + tires.corners[1].treadRemainingPct[1] + tires.corners[1].treadRemainingPct[2]) / 3.0f;
    const float lrWear = 100.0f - (tires.corners[2].treadRemainingPct[0] + tires.corners[2].treadRemainingPct[1] + tires.corners[2].treadRemainingPct[2]) / 3.0f;
    const float rrWear = 100.0f - (tires.corners[3].treadRemainingPct[0] + tires.corners[3].treadRemainingPct[1] + tires.corners[3].treadRemainingPct[2]) / 3.0f;
    const float frontWear = 0.5f * (lfWear + rfWear);
    const float rearWear = 0.5f * (lrWear + rrWear);
    const char* tUnit = TempUnitLabel(unitSystem);

    std::ostringstream sum;
    if (frontAvgT < tires.optimalTempMinC && rearAvgT < tires.optimalTempMinC) {
        if (en) {
            sum << "Tires still cold at end of stint (Front " << static_cast<int>(std::lround(TempCToDisplay(frontAvgT, unitSystem)))
                << tUnit << " / Rear " << static_cast<int>(std::lround(TempCToDisplay(rearAvgT, unitSystem)))
                << tUnit << " vs window " << static_cast<int>(std::lround(TempCToDisplay(tires.optimalTempMinC, unitSystem)))
                << "-" << static_cast<int>(std::lround(TempCToDisplay(tires.optimalTempPeakC, unitSystem))) << tUnit
                << "). Complete more clean laps or push cornering load before assessing thermal wear.";
        } else {
            sum << "Neumaticos aun frios al final de la tanda (Del " << static_cast<int>(std::lround(TempCToDisplay(frontAvgT, unitSystem)))
                << tUnit << " / Tras " << static_cast<int>(std::lround(TempCToDisplay(rearAvgT, unitSystem)))
                << tUnit << " vs ventana " << static_cast<int>(std::lround(TempCToDisplay(tires.optimalTempMinC, unitSystem)))
                << "-" << static_cast<int>(std::lround(TempCToDisplay(tires.optimalTempPeakC, unitSystem))) << tUnit
                << "). Completa mas vueltas limpias o revisa carga de giro antes de evaluar degradacion.";
        }
    } else if (tires.anyOverheated105C) {
        if (en) {
            sum << "Overheating detected above "
                << static_cast<int>(std::lround(TempCToDisplay(tires.optimalTempMaxC, unitSystem))) << tUnit
                << ": peak tire grip drops off late in the stint.";
        } else {
            sum << "Sobrecalentamiento detectado por encima de "
                << static_cast<int>(std::lround(TempCToDisplay(tires.optimalTempMaxC, unitSystem))) << tUnit
                << ": el neumatico pierde pico de agarre al final del stint.";
        }
    } else {
        if (en) {
            sum << "Balanced end temperature (Front " << static_cast<int>(std::lround(TempCToDisplay(frontAvgT, unitSystem)))
                << tUnit << " / Rear " << static_cast<int>(std::lround(TempCToDisplay(rearAvgT, unitSystem))) << tUnit << ")";
            if (out.peakGripLap > 0) {
                sum << "; peak grip measured on Lap #" << out.peakGripLap << " (" << std::fixed;
                char gBuf[24]{};
                std::snprintf(gBuf, sizeof(gBuf), "%.2f G", out.peakCombinedG);
                sum << gBuf << ")";
            }
            sum << ".";
        } else {
            sum << "Temperatura final equilibrada (Del " << static_cast<int>(std::lround(TempCToDisplay(frontAvgT, unitSystem)))
                << tUnit << " / Tras " << static_cast<int>(std::lround(TempCToDisplay(rearAvgT, unitSystem))) << tUnit << ")";
            if (out.peakGripLap > 0) {
                sum << "; pico de agarre medido en Vuelta #" << out.peakGripLap << " (" << std::fixed;
                char gBuf[24]{};
                std::snprintf(gBuf, sizeof(gBuf), "%.2f G", out.peakCombinedG);
                sum << gBuf << ")";
            }
            sum << ".";
        }
    }
    out.stintBehaviorSummary = sum.str();

    // Bullet 1: Front vs Rear thermal & wear balance
    {
        char buf[280]{};
        if (frontAvgT - rearAvgT > 6.0f || frontWear > rearWear + 4.0f) {
            std::snprintf(buf, sizeof(buf),
                          en ? "Front-axle thermal & wear bias (Front %.0f%s / %.0f%% worn vs Rear %.0f%s / %.0f%%): nose works harder (possible entry/mid understeer or excess steering scrub)."
                             : "Carga predominante en tren delantero (Del %.0f%s / desgaste %.0f%% vs Tras %.0f%s / %.0f%%): el morro trabaja mas (posible subviraje o sobre-giro de volante en entrada/apoyo).",
                          TempCToDisplay(frontAvgT, unitSystem), tUnit, frontWear,
                          TempCToDisplay(rearAvgT, unitSystem), tUnit, rearWear);
        } else if (rearAvgT - frontAvgT > 6.0f || rearWear > frontWear + 4.0f) {
            std::snprintf(buf, sizeof(buf),
                          en ? "Higher thermal load on rear axle (Rear %.0f%s / %.0f%% worn vs Front %.0f%s / %.0f%%): watch for exit wheelspin or excessive rotation."
                             : "Mayor exigencia termica en eje trasero (Tras %.0f%s / desgaste %.0f%% vs Del %.0f%s / %.0f%%): vigila patinamiento en salida o exceso de rotacion.",
                          TempCToDisplay(rearAvgT, unitSystem), tUnit, rearWear,
                          TempCToDisplay(frontAvgT, unitSystem), tUnit, frontWear);
        } else {
            std::snprintf(buf, sizeof(buf),
                          en ? "Healthy front-to-rear thermal & wear balance (Front %.0f%s vs Rear %.0f%s; wear Front %.0f%% / Rear %.0f%%)."
                             : "Balance termico longitudinal sano entre ejes (Del %.0f%s vs Tras %.0f%s; desgaste Del %.0f%% / Tras %.0f%%).",
                          TempCToDisplay(frontAvgT, unitSystem), tUnit,
                          TempCToDisplay(rearAvgT, unitSystem), tUnit, frontWear, rearWear);
        }
        out.behaviorBullets.emplace_back(buf);
    }

    // Bullet 2: Left vs Right asymmetry & crown / camber profile
    {
        const float frontCrown = 0.5f * (tires.corners[0].pressureTempDeltaC + tires.corners[1].pressureTempDeltaC);
        const float rearCrown = 0.5f * (tires.corners[2].pressureTempDeltaC + tires.corners[3].pressureTempDeltaC);
        const float frontSpread = 0.5f * (tires.corners[0].camberTempDeltaC + tires.corners[1].camberTempDeltaC);
        char buf[280]{};
        if (frontCrown > 2.0f || rearCrown > 2.0f) {
            std::snprintf(buf, sizeof(buf),
                          en ? "Domed crown (dTp Front %+.1f%s / Rear %+.1f%s): center runs hotter than shoulders -> points to hot over-inflation."
                             : "Corona abombada (dTp Del %+.1f%s / Tras %+.1f%s): el centro trabaja mas caliente que los hombros -> indica sobrepresion en caliente.",
                          TempDeltaCToDisplay(frontCrown, unitSystem), tUnit,
                          TempDeltaCToDisplay(rearCrown, unitSystem), tUnit);
        } else if (frontCrown < -2.0f || rearCrown < -2.0f) {
            std::snprintf(buf, sizeof(buf),
                          en ? "Cooler center than shoulders (dTp Front %+.1f%s / Rear %+.1f%s): slightly cupped contact patch; check hot psi and sidewall support."
                             : "Centro mas frio que hombros (dTp Del %+.1f%s / Tras %+.1f%s): huella ligeramente concava; verifica presion en caliente y rigidez de flanco.",
                          TempDeltaCToDisplay(frontCrown, unitSystem), tUnit,
                          TempDeltaCToDisplay(rearCrown, unitSystem), tUnit);
        } else {
            std::snprintf(buf, sizeof(buf),
                          en ? "Flat crown footprint (dTp Front %+.1f%s / Rear %+.1f%s) & front camber spread I-O = %+.1f%s (ideal +1.5 to +7.0 C)."
                             : "Huella plana en corona (dTp Del %+.1f%s / Tras %+.1f%s) y gradiente de camber delantero I-O = %+.1f%s (ideal +1.5 a +7.0 C).",
                          TempDeltaCToDisplay(frontCrown, unitSystem), tUnit,
                          TempDeltaCToDisplay(rearCrown, unitSystem), tUnit,
                          TempDeltaCToDisplay(frontSpread, unitSystem), tUnit);
        }
        out.behaviorBullets.emplace_back(buf);
    }

    // Bullet 3: Stint progression (Switch-on -> Peak -> Falloff)
    if (out.peakGripLap > 0) {
        std::ostringstream prog;
        if (en) {
            prog << "Stint progression (" << stint.validLaps.size() << " clean laps): ";
            if (out.switchOnLap > 0) prog << "switch-on L#" << out.switchOnLap << " -> ";
            prog << "peak grip L#" << out.peakGripLap;
            if (out.thermalFalloffLap > 0) {
                prog << " -> thermal falloff from L#" << out.thermalFalloffLap << " (>4.5% drop in combined G).";
            } else {
                prog << " with no sharp thermal dropoff by end of stint.";
            }
        } else {
            prog << "Evolucion del stint (" << stint.validLaps.size() << " vueltas limpias): ";
            if (out.switchOnLap > 0) prog << "entrada en ventana V#" << out.switchOnLap << " -> ";
            prog << "pico de agarre V#" << out.peakGripLap;
            if (out.thermalFalloffLap > 0) {
                prog << " -> caida termica desde V#" << out.thermalFalloffLap << " (>4.5% menos G combinado).";
            } else {
                prog << " sin caida termica acusada al cierre del stint.";
            }
        }
        out.behaviorBullets.push_back(prog.str());
    }

    // Bullet 4: Suggested cold pressure action summary
    {
        bool anyChange = false;
        std::ostringstream coldMsg;
        static constexpr const char* kShortNames[4] = {"FL", "FR", "RL", "RR"};
        if (tires.usingEmpiricalCalibration) {
            if (en) {
                coldMsg << "[WITH .IBT SWEEP] Cold pressure adjustments toward calibrated target (Front "
                        << FormatPressureValue(tires.targetHotPsiFront, unitSystem) << " / Rear "
                        << FormatPressureValue(tires.targetHotPsiRear, unitSystem) << "): ";
            } else {
                coldMsg << "[CON BARRIDO .IBT] Ajuste de presiones en frio hacia meta calibrada (Del "
                        << FormatPressureValue(tires.targetHotPsiFront, unitSystem) << " / Tras "
                        << FormatPressureValue(tires.targetHotPsiRear, unitSystem) << "): ";
            }
        } else {
            if (en) {
                coldMsg << "[NO SWEEP] Automatic L/R axle equalization toward max effective grip (Front "
                        << FormatPressureValue(tires.targetHotPsiFront, unitSystem) << " / Rear "
                        << FormatPressureValue(tires.targetHotPsiRear, unitSystem) << "): ";
            } else {
                coldMsg << "[SIN BARRIDO] Igualacion automatica L/R por eje hacia mayor grip efectivo (Del "
                        << FormatPressureValue(tires.targetHotPsiFront, unitSystem) << " / Tras "
                        << FormatPressureValue(tires.targetHotPsiRear, unitSystem) << "): ";
            }
        }
        for (std::size_t c = 0; c < 4; ++c) {
            const auto& cr = tires.corners[c];
            if (std::fabs(cr.coldDeltaPsi) >= 0.35f) {
                if (anyChange) coldMsg << " | ";
                coldMsg << kShortNames[c] << " " << FormatPressureValue(cr.startingColdPsi, unitSystem)
                        << " -> " << FormatPressureValue(cr.recommendedColdPsi, unitSystem)
                        << " (" << FormatPressureDelta(cr.recommendedColdPsi - cr.startingColdPsi, unitSystem) << ")";
                anyChange = true;
            }
        }
        if (!anyChange) {
            if (en) {
                coldMsg << (tires.usingEmpiricalCalibration
                                ? "all 4 corners are within +/-0.35 psi of calibrated target; keep current cold pressures."
                                : "both axles are already L/R equalized hot with flat crowns; keep current cold pressures (run a Pressure Sweep .ibt to find exact P95 peak grip).");
            } else {
                coldMsg << (tires.usingEmpiricalCalibration
                                ? "las 4 ruedas ya estan igualadas dentro de +/-0.35 psi de la meta calibrada; mantener presiones frias actuales."
                                : "ambos ejes ya estan igualados Izq/Der en caliente con corona plana; mantener presiones frias (haz un Barrido .ibt para encontrar el pico exacto de agarre P95).");
            }
        }
        out.behaviorBullets.push_back(coldMsg.str());
    }

    return out;
}

PressureSweepResult AnalyzePressureSweep(const std::vector<TelemetryRecording>& runs,
                                         const std::vector<std::string>& labels,
                                         UnitSystem unitSystem) {
    PressureSweepResult out{};
    const bool en = IsEnglishActive();
    if (runs.empty()) {
        out.verdict = Tr("Carga al menos 2 archivos .ibt con distintas presiones en frio para calibrar el neumatico.",
                         "Load at least 2 .ibt files with different cold pressures to calibrate the tire model.");
        return out;
    }

    float minTrackTemp = std::numeric_limits<float>::max();
    float maxTrackTemp = std::numeric_limits<float>::lowest();
    int64_t refTrackId = runs.front().metadata.track.trackId;
    bool trackMismatch = false;

    for (std::size_t idx = 0; idx < runs.size(); ++idx) {
        const auto& rec = runs[idx];
        const StintValidationResult stint = ValidateStintLaps(rec.laps);
        const LapTelemetryData* bestLap = PickBestReferenceLap(rec, stint);
        if (bestLap == nullptr) continue;

        const TireDiagnosticSummary tires = AnalyzeTireDiagnostics(rec.metadata.setup, stint, bestLap);
        const MathChannelsData math = ComputeMathChannels(*bestLap, rec.metadata.setup);
        const LapGripMetrics grip = ComputeLapGripMetrics(*bestLap);

        PressureSweepRunSummary rs{};
        rs.label = (idx < labels.size() && !labels[idx].empty())
                       ? labels[idx]
                       : ("Run " + std::to_string(idx + 1));
        rs.trackName = rec.metadata.track.trackName;
        rs.trackId = rec.metadata.track.trackId;
        rs.trackTempC = rec.metadata.track.trackTempC;
        rs.cleanLapCount = static_cast<int32_t>(stint.validLaps.size());
        rs.bestLapSec = (stint.bestLapTimeSec > 1.0f) ? stint.bestLapTimeSec : bestLap->lapTimeSeconds;
        float sumValidLap = 0.0f;
        int countValidLap = 0;
        for (const auto* vl : stint.validLaps) {
            if (vl && vl->lapTimeSeconds > 1.0f) {
                sumValidLap += vl->lapTimeSeconds;
                ++countValidLap;
            }
        }
        rs.meanCleanLapSec = (countValidLap > 0) ? (sumValidLap / static_cast<float>(countValidLap)) : bestLap->lapTimeSeconds;

        rs.startingColdFrontPsi = 0.5f * (tires.corners[0].startingColdPsi + tires.corners[1].startingColdPsi);
        rs.startingColdRearPsi = 0.5f * (tires.corners[2].startingColdPsi + tires.corners[3].startingColdPsi);
        rs.hotFrontPsi = 0.5f * (tires.corners[0].lastHotPsi + tires.corners[1].lastHotPsi);
        rs.hotRearPsi = 0.5f * (tires.corners[2].lastHotPsi + tires.corners[3].lastHotPsi);

        rs.avgFrontTempC = 0.5f * (tires.corners[0].avgTempC + tires.corners[1].avgTempC);
        rs.avgRearTempC = 0.5f * (tires.corners[2].avgTempC + tires.corners[3].avgTempC);
        rs.frontCrownDeltaC = 0.5f * (tires.corners[0].pressureTempDeltaC + tires.corners[1].pressureTempDeltaC);
        rs.rearCrownDeltaC = 0.5f * (tires.corners[2].pressureTempDeltaC + tires.corners[3].pressureTempDeltaC);
        rs.frontCamberSpreadC = 0.5f * (tires.corners[0].camberTempDeltaC + tires.corners[1].camberTempDeltaC);
        rs.rearCamberSpreadC = 0.5f * (tires.corners[2].camberTempDeltaC + tires.corners[3].camberTempDeltaC);

        rs.peakLatG95 = grip.peakLatG95;
        rs.peakBrakeG95 = grip.peakBrakeG95;
        rs.peakCombinedG95 = grip.peakCombinedG95;
        rs.steeringDegPerG = grip.steeringDegPerG;
        rs.entryUndersteerGradDeg = math.meanEntryUndersteerGradDeg;
        rs.midUndersteerGradDeg = math.meanMidUndersteerGradDeg;
        rs.exitUndersteerGradDeg = math.meanExitUndersteerGradDeg;

        minTrackTemp = std::min(minTrackTemp, rs.trackTempC);
        maxTrackTemp = std::max(maxTrackTemp, rs.trackTempC);
        if (rs.trackId != 0 && refTrackId != 0 && rs.trackId != refTrackId) {
            trackMismatch = true;
        }
        out.runs.push_back(std::move(rs));
    }

    if (out.runs.empty()) {
        out.verdict = Tr("No se encontraron vueltas analizables en los archivos .ibt seleccionados.",
                         "No analyzable laps found in the selected .ibt files.");
        return out;
    }

    // Sort monotonically by measured hot front pressure for clean charting
    std::sort(out.runs.begin(), out.runs.end(),
              [](const PressureSweepRunSummary& a, const PressureSweepRunSummary& b) {
                  return a.hotFrontPsi < b.hotFrontPsi;
              });

    if (trackMismatch) {
        out.warnings.push_back(Tr(
            "Advertencia: los .ibt pertenecen a circuitos distintos; usa el mismo circuito para una calibracion pura.",
            "Warning: .ibt files belong to different tracks; use the same circuit for pure calibration."));
    }
    if (out.runs.size() >= 2 && (maxTrackTemp - minTrackTemp) > 3.0f) {
        char wBuf[160]{};
        std::snprintf(wBuf, sizeof(wBuf),
                      en ? "Warning: track temperature varies %.1f C across runs (use fixed Static Sky in Test Drive)."
                         : "Advertencia: temperatura de pista varia %.1f C entre tandas (usa Static Sky fijo en Test Drive).",
                      maxTrackTemp - minTrackTemp);
        out.warnings.emplace_back(wBuf);
    }

    // Score each run: normalize peak combined G + lap pace, with gentle penalty for severe crown bowing
    float maxG = 0.01f;
    float minLap = std::numeric_limits<float>::max();
    for (const auto& r : out.runs) {
        maxG = std::max(maxG, r.peakCombinedG95);
        if (r.bestLapSec > 1.0f) minLap = std::min(minLap, r.bestLapSec);
    }

    float bestScore = -1e9f;
    for (int i = 0; i < static_cast<int>(out.runs.size()); ++i) {
        auto& r = out.runs[static_cast<std::size_t>(i)];
        const float gripNorm = r.peakCombinedG95 / maxG;
        const float paceNorm = (r.bestLapSec > 1.0f && minLap < 1e8f) ? (minLap / r.bestLapSec) : 1.0f;
        const float crownPenalty = std::max(0.0f, std::fabs(r.frontCrownDeltaC) - 2.5f) * 0.015f;
        r.compositeScore = 0.60f * gripNorm + 0.40f * paceNorm - crownPenalty;
        if (r.compositeScore > bestScore) {
            bestScore = r.compositeScore;
            out.bestRunIndex = i;
        }
    }

    out.valid = (out.bestRunIndex >= 0);
    const auto& win = out.runs[static_cast<std::size_t>(out.bestRunIndex)];

    TireCalibrationProfile cal{};
    cal.trackId = trackMismatch ? 0 : win.trackId;
    cal.targetHotPsiFront = std::clamp(win.hotFrontPsi, 22.0f, 34.0f);
    cal.targetHotPsiRear = std::clamp(win.hotRearPsi, 22.0f, 34.0f);
    const float measuredTemp = 0.5f * (win.avgFrontTempC + win.avgRearTempC);
    if (measuredTemp >= 60.0f && measuredTemp <= 110.0f) {
        cal.optimalTempMinC = std::clamp(measuredTemp - 8.0f, 60.0f, 92.0f);
        cal.optimalTempPeakC = std::clamp(measuredTemp + 5.0f, cal.optimalTempMinC + 8.0f, 105.0f);
        cal.optimalTempMaxC = std::clamp(cal.optimalTempPeakC + 5.0f, cal.optimalTempPeakC + 4.0f, 112.0f);
    }
    cal.measuredPeakCombinedG = win.peakCombinedG95;
    cal.trackTempRefC = win.trackTempC;
    cal.runsAnalyzed = static_cast<int32_t>(out.runs.size());
    cal.isCalibrated = true;
    cal.notes = en ? ("Calibrated from empirical sweep (" + std::to_string(out.runs.size()) + " runs; winner: " + win.label + ").")
                   : ("Calibrado por barrido empirico (" + std::to_string(out.runs.size()) + " tandas; ganador: " + win.label + ").");
    out.recommendedCalibration = cal;

    std::ostringstream v;
    if (en) {
        v << "Empirical Winner: " << win.label << " -> Optimal Measured Hot Pressure: Front "
          << FormatPressureValue(win.hotFrontPsi, unitSystem) << " / Rear "
          << FormatPressureValue(win.hotRearPsi, unitSystem)
          << " (Grip P95: ";
    } else {
        v << "Ganador empirico: " << win.label << " -> Presion caliente optima medida: Del "
          << FormatPressureValue(win.hotFrontPsi, unitSystem) << " / Tras "
          << FormatPressureValue(win.hotRearPsi, unitSystem)
          << " (Agarre P95: ";
    }
    char gBuf[32]{};
    std::snprintf(gBuf, sizeof(gBuf), "%.2f G", win.peakCombinedG95);
    v << gBuf << (en ? ", Best Lap: " : ", Mejor vuelta: ") << FormatLapTimeMmSsMs(win.bestLapSec)
      << (en ? ", Front Crown dTp: " : ", Corona dTp Del: ");
    char dBuf[32]{};
    std::snprintf(dBuf, sizeof(dBuf), "%+.1f %s", TempDeltaCToDisplay(win.frontCrownDeltaC, unitSystem), TempUnitLabel(unitSystem));
    v << dBuf << ").";
    out.verdict = v.str();
    return out;
}

SetupABComparisonResult CompareSetupRunsAB(const TelemetryRecording& runA,
                                           const TelemetryRecording& runB,
                                           const std::string& labelA,
                                           const std::string& labelB,
                                           UnitSystem unitSystem) {
    SetupABComparisonResult out{};
    const bool en = IsEnglishActive();
    out.labelA = labelA;
    out.labelB = labelB;
    out.trackName = runA.metadata.track.trackName;
    out.trackTempAC = runA.metadata.track.trackTempC;
    out.trackTempBC = runB.metadata.track.trackTempC;

    const StintValidationResult stintA = ValidateStintLaps(runA.laps);
    const StintValidationResult stintB = ValidateStintLaps(runB.laps);
    const LapTelemetryData* lapA = PickBestReferenceLap(runA, stintA);
    const LapTelemetryData* lapB = PickBestReferenceLap(runB, stintB);
    if (!lapA || !lapB) {
        out.verdict = Tr("Se necesitan vueltas validas en Run A y Run B para comparar.",
                         "Valid laps are required in both Run A and Run B to compare.");
        return out;
    }

    if (runA.metadata.track.trackId != 0 && runB.metadata.track.trackId != 0 &&
        runA.metadata.track.trackId != runB.metadata.track.trackId) {
        out.warnings.push_back(Tr("Advertencia: Run A y Run B corresponden a circuitos distintos.",
                                  "Warning: Run A and Run B belong to different circuits."));
    }
    if (std::fabs(out.trackTempAC - out.trackTempBC) > 3.0f) {
        char wBuf[160]{};
        std::snprintf(wBuf, sizeof(wBuf),
                      en ? "Track temperature spread: Run A %.1f C vs Run B %.1f C."
                         : "Diferencia de temperatura de pista: Run A %.1f C vs Run B %.1f C.",
                      out.trackTempAC, out.trackTempBC);
        out.warnings.emplace_back(wBuf);
    }

    // 1. Diff all 6 Toyota GR86 garage sections
    const auto& sA = runA.metadata.setup;
    const auto& sB = runB.metadata.setup;
    auto addDiff = [&](const char* sec, const char* param, const std::string& vA, const std::string& vB) {
        if (vA != vB) {
            out.garageDiffs.push_back(GarageDiffEntry{sec, param, vA, vB});
        }
    };

    addDiff("FRONT", "Front ARB", FormatFrontArbStr(sA.frontArbSize, sA.frontArbSetting), FormatFrontArbStr(sB.frontArbSize, sB.frontArbSetting));
    if (std::fabs(sA.frontToeInMm - sB.frontToeInMm) > 0.05f)
        addDiff("FRONT", "Front Toe-in", FormatToeValue(sA.frontToeInMm, unitSystem), FormatToeValue(sB.frontToeInMm, unitSystem));
    if (std::fabs(sA.frontBumpRubberLengthMm - sB.frontBumpRubberLengthMm) > 0.2f)
        addDiff("FRONT", "Front Bump Rubber", FormatLengthFineValue(sA.frontBumpRubberLengthMm, unitSystem), FormatLengthFineValue(sB.frontBumpRubberLengthMm, unitSystem));
    if (std::fabs(sA.frontSpringRateNmm - sB.frontSpringRateNmm) > 0.2f)
        addDiff("FRONT CORNERS", "Front Spring Rate", FormatSpringValue(sA.frontSpringRateNmm, unitSystem), FormatSpringValue(sB.frontSpringRateNmm, unitSystem));
    if (std::fabs(sA.frontSpringPerchOffsetMm - sB.frontSpringPerchOffsetMm) > 0.1f)
        addDiff("FRONT CORNERS", "Front Perch Offset", FormatLengthFineValue(sA.frontSpringPerchOffsetMm, unitSystem), FormatLengthFineValue(sB.frontSpringPerchOffsetMm, unitSystem));
    if (sA.frontBumpClicks != sB.frontBumpClicks)
        addDiff("FRONT CORNERS", "Front Bump", FormatClicksVal(sA.frontBumpClicks), FormatClicksVal(sB.frontBumpClicks));
    if (sA.frontReboundClicks != sB.frontReboundClicks)
        addDiff("FRONT CORNERS", "Front Rebound", FormatClicksVal(sA.frontReboundClicks), FormatClicksVal(sB.frontReboundClicks));
    if (std::fabs(sA.frontCamberDeg - sB.frontCamberDeg) > 0.05f)
        addDiff("FRONT CORNERS", "Front Camber", FormatDegVal(sA.frontCamberDeg), FormatDegVal(sB.frontCamberDeg));

    if (std::fabs(sA.rearSpringRateNmm - sB.rearSpringRateNmm) > 0.2f)
        addDiff("REAR CORNERS", "Rear Spring Rate", FormatSpringValue(sA.rearSpringRateNmm, unitSystem), FormatSpringValue(sB.rearSpringRateNmm, unitSystem));
    if (std::fabs(sA.rearSpringPerchOffsetMm - sB.rearSpringPerchOffsetMm) > 0.1f)
        addDiff("REAR CORNERS", "Rear Perch Offset", FormatLengthFineValue(sA.rearSpringPerchOffsetMm, unitSystem), FormatLengthFineValue(sB.rearSpringPerchOffsetMm, unitSystem));
    if (sA.rearBumpClicks != sB.rearBumpClicks)
        addDiff("REAR CORNERS", "Rear Bump", FormatClicksVal(sA.rearBumpClicks), FormatClicksVal(sB.rearBumpClicks));
    if (sA.rearReboundClicks != sB.rearReboundClicks)
        addDiff("REAR CORNERS", "Rear Rebound", FormatClicksVal(sA.rearReboundClicks), FormatClicksVal(sB.rearReboundClicks));
    if (std::fabs(sA.rearCamberDeg - sB.rearCamberDeg) > 0.05f)
        addDiff("REAR CORNERS", "Rear Camber", FormatDegVal(sA.rearCamberDeg), FormatDegVal(sB.rearCamberDeg));
    if (std::fabs(sA.rearToeInMm - sB.rearToeInMm) > 0.05f)
        addDiff("REAR CORNERS", "Rear Toe-in", FormatToeValue(sA.rearToeInMm, unitSystem), FormatToeValue(sB.rearToeInMm, unitSystem));

    addDiff("REAR", "Rear ARB", FormatRearArbStr(sA.rearArbSize, sA.rearArbSetting), FormatRearArbStr(sB.rearArbSize, sB.rearArbSetting));
    if (sA.rearWingAngle != sB.rearWingAngle)
        addDiff("REAR", "Rear Wing Angle", std::to_string(static_cast<int>(sA.rearWingAngle)) + " deg", std::to_string(static_cast<int>(sB.rearWingAngle)) + " deg");
    if (sA.brakePads != sB.brakePads)
        addDiff("IN-CAR DIALS", "Brake Pads", FormatPadsStr(sA.brakePads), FormatPadsStr(sB.brakePads));
    if (sA.absSetting != sB.absSetting)
        addDiff("IN-CAR DIALS", "ABS Setting", std::to_string(sA.absSetting), std::to_string(sB.absSetting));
    if (sA.tcSetting != sB.tcSetting)
        addDiff("IN-CAR DIALS", "TC Setting", std::to_string(sA.tcSetting), std::to_string(sB.tcSetting));
    const float coldFA = 0.5f * (sA.startingColdPsi[0] + sA.startingColdPsi[1]);
    const float coldFB = 0.5f * (sB.startingColdPsi[0] + sB.startingColdPsi[1]);
    if (std::fabs(coldFA - coldFB) > 0.15f)
        addDiff("TIRES", "Cold Pressure Front", FormatPressureValue(coldFA, unitSystem), FormatPressureValue(coldFB, unitSystem));
    const float coldRA = 0.5f * (sA.startingColdPsi[2] + sA.startingColdPsi[3]);
    const float coldRB = 0.5f * (sB.startingColdPsi[2] + sB.startingColdPsi[3]);
    if (std::fabs(coldRA - coldRB) > 0.15f)
        addDiff("TIRES", "Cold Pressure Rear", FormatPressureValue(coldRA, unitSystem), FormatPressureValue(coldRB, unitSystem));

    // 2. Compute telemetry metrics for both laps
    const MathChannelsData mathA = ComputeMathChannels(*lapA, sA);
    const MathChannelsData mathB = ComputeMathChannels(*lapB, sB);
    const LapGripMetrics gripA = ComputeLapGripMetrics(*lapA);
    const LapGripMetrics gripB = ComputeLapGripMetrics(*lapB);
    const TireDiagnosticSummary tiresA = AnalyzeTireDiagnostics(sA, stintA, lapA);
    const TireDiagnosticSummary tiresB = AnalyzeTireDiagnostics(sB, stintB, lapB);

    out.lapNumberA = lapA->lapNumber;
    out.lapNumberB = lapB->lapNumber;
    out.lapTimeASec = lapA->lapTimeSeconds;
    out.lapTimeBSec = lapB->lapTimeSeconds;
    out.lapTimeDeltaSec = out.lapTimeBSec - out.lapTimeASec;

    out.peakLatGA = gripA.peakLatG95;
    out.peakLatGB = gripB.peakLatG95;
    out.peakBrakeGA = gripA.peakBrakeG95;
    out.peakBrakeGB = gripB.peakBrakeG95;
    out.entryUndersteerA = mathA.meanEntryUndersteerGradDeg;
    out.entryUndersteerB = mathB.meanEntryUndersteerGradDeg;
    out.midUndersteerA = mathA.meanMidUndersteerGradDeg;
    out.midUndersteerB = mathB.meanMidUndersteerGradDeg;
    out.exitUndersteerA = mathA.meanExitUndersteerGradDeg;
    out.exitUndersteerB = mathB.meanExitUndersteerGradDeg;
    out.bumpstopContactPctA = mathA.bumpstopContactPctOfLap;
    out.bumpstopContactPctB = mathB.bumpstopContactPctOfLap;
    out.frontDamperAsymA = 0.5f * (mathA.damperHistograms[0].lowSpeedAsymmetryRatio + mathA.damperHistograms[1].lowSpeedAsymmetryRatio) * 100.0f;
    out.frontDamperAsymB = 0.5f * (mathB.damperHistograms[0].lowSpeedAsymmetryRatio + mathB.damperHistograms[1].lowSpeedAsymmetryRatio) * 100.0f;
    out.rearDamperAsymA = 0.5f * (mathA.damperHistograms[2].lowSpeedAsymmetryRatio + mathA.damperHistograms[3].lowSpeedAsymmetryRatio) * 100.0f;
    out.rearDamperAsymB = 0.5f * (mathB.damperHistograms[2].lowSpeedAsymmetryRatio + mathB.damperHistograms[3].lowSpeedAsymmetryRatio) * 100.0f;
    out.hotFrontPsiA = 0.5f * (tiresA.corners[0].lastHotPsi + tiresA.corners[1].lastHotPsi);
    out.hotFrontPsiB = 0.5f * (tiresB.corners[0].lastHotPsi + tiresB.corners[1].lastHotPsi);
    out.hotRearPsiA = 0.5f * (tiresA.corners[2].lastHotPsi + tiresA.corners[3].lastHotPsi);
    out.hotRearPsiB = 0.5f * (tiresB.corners[2].lastHotPsi + tiresB.corners[3].lastHotPsi);
    out.frontTempAC = 0.5f * (tiresA.corners[0].avgTempC + tiresA.corners[1].avgTempC);
    out.frontTempBC = 0.5f * (tiresB.corners[0].avgTempC + tiresB.corners[1].avgTempC);
    out.rearTempAC = 0.5f * (tiresA.corners[2].avgTempC + tiresA.corners[3].avgTempC);
    out.rearTempBC = 0.5f * (tiresB.corners[2].avgTempC + tiresB.corners[3].avgTempC);

    // 3. Spatially aligned traces by LapDistPct (200 bins)
    const float trackLen = (runA.metadata.track.trackLengthMeters > 100.0f)
                               ? runA.metadata.track.trackLengthMeters
                               : (!lapA->lapDistMeters.empty() ? lapA->lapDistMeters.back() : 4000.0f);
    constexpr std::size_t kBins = 200;
    out.distanceM.resize(kBins);
    out.speedAKmh.resize(kBins);
    out.speedBKmh.resize(kBins);
    out.deltaTimeSec.resize(kBins);
    for (std::size_t i = 0; i < kBins; ++i) {
        const float pct = static_cast<float>(i) / static_cast<float>(kBins - 1);
        out.distanceM[i] = pct * trackLen;
        out.speedAKmh[i] = SampleChannelAtPct(*lapA, lapA->speedKmh, pct);
        out.speedBKmh[i] = SampleChannelAtPct(*lapB, lapB->speedKmh, pct);
        out.deltaTimeSec[i] = SampleElapsedTimeAtPct(*lapB, pct) - SampleElapsedTimeAtPct(*lapA, pct);
    }

    const float dS1 = SampleElapsedTimeAtPct(*lapB, 0.333f) - SampleElapsedTimeAtPct(*lapA, 0.333f);
    const float dS2 = (SampleElapsedTimeAtPct(*lapB, 0.666f) - SampleElapsedTimeAtPct(*lapA, 0.666f)) - dS1;
    const float dS3 = out.lapTimeDeltaSec - (dS1 + dS2);
    out.sectorDeltaSec = {dS1, dS2, dS3};

    // 4. Plain-language engineering verdict
    out.valid = true;
    {
        char vBuf[256]{};
        if (out.lapTimeDeltaSec < -0.05f) {
            std::snprintf(vBuf, sizeof(vBuf),
                          en ? "POSITIVE CHANGE: %s is %.3fs faster than %s (%s vs %s)."
                             : "CAMBIO POSITIVO: %s es %.3fs mas rapido que %s (%s vs %s).",
                          labelB.c_str(), -out.lapTimeDeltaSec, labelA.c_str(),
                          FormatLapTimeMmSsMs(out.lapTimeBSec).c_str(),
                          FormatLapTimeMmSsMs(out.lapTimeASec).c_str());
        } else if (out.lapTimeDeltaSec > 0.05f) {
            std::snprintf(vBuf, sizeof(vBuf),
                          en ? "SLOWER CHANGE: %s loses +%.3fs compared to %s (%s vs %s)."
                             : "CAMBIO MAS LENTO: %s pierde +%.3fs respecto a %s (%s vs %s).",
                          labelB.c_str(), out.lapTimeDeltaSec, labelA.c_str(),
                          FormatLapTimeMmSsMs(out.lapTimeBSec).c_str(),
                          FormatLapTimeMmSsMs(out.lapTimeASec).c_str());
        } else {
            std::snprintf(vBuf, sizeof(vBuf),
                          en ? "EQUIVALENT PACE (%+.3fs): evaluate mechanical balance and tire temps to pick."
                             : "RITMO EQUIVALENTE (%+.3fs): evalua balance mecanico y temperatura de neumatico para elegir.",
                          out.lapTimeDeltaSec);
        }
        out.verdict = vBuf;
    }

    auto addHighlight = [&](const char* fmt, float a, float b, const char* unit) {
        char hBuf[200]{};
        std::snprintf(hBuf, sizeof(hBuf), fmt, a, unit, b, unit, b - a, unit);
        out.highlights.emplace_back(hBuf);
    };
    addHighlight(en ? "Lateral Grip P95: %.2f%s -> %.2f%s (%+.2f%s)" : "Agarre Lateral P95: %.2f%s -> %.2f%s (%+.2f%s)", out.peakLatGA, out.peakLatGB, " G");
    addHighlight(en ? "Braking P95: %.2f%s -> %.2f%s (%+.2f%s)" : "Frenada P95: %.2f%s -> %.2f%s (%+.2f%s)", out.peakBrakeGA, out.peakBrakeGB, " G");
    addHighlight(en ? "Mid-Corner Ackermann (+US/-OS): %+.2f%s -> %+.2f%s (%+.2f%s)" : "Ackermann Apoyo Medio (+Sub/-Sob): %+.2f%s -> %+.2f%s (%+.2f%s)", out.midUndersteerA, out.midUndersteerB, " deg");
    addHighlight(en ? "Front Bumpstop Contact: %.1f%s -> %.1f%s (%+.1f%s)" : "Contacto Tope Delantero: %.1f%s -> %.1f%s (%+.1f%s)", out.bumpstopContactPctA, out.bumpstopContactPctB, "%");

    return out;
}

namespace {

constexpr float kFuelDensityKgPerL = 0.75f;
constexpr float kGr86FuelRearShare = 0.68f;  // GR86 tank under rear seat (~68% rear / 32% front)
constexpr float kGr86FuelFrontShare = 0.32f;
constexpr float kGr86TrackWidthMm = 1520.0f;
constexpr float kGr86WheelbaseMm = 2575.0f;

[[nodiscard]] std::vector<const LapTelemetryData*> CollectStintLapsForAggregate(const TelemetryRecording& rec,
                                                                                bool& outUsingFullStint) {
    // Technical vehicle analyses (Fuel, Weight, Variable Rake, Chassis/Roll/Suspension, Aero)
    // MUST use ALL complete racing laps: clean, off-pace, incident (1x/2x/4x), Largada 1, and Inlaps.
    // Only Outlaps, Pace/Formation laps, and Incomplete partial laps are excluded from per-lap averages.
    std::vector<const LapTelemetryData*> techLaps;
    techLaps.reserve(rec.laps.size());
    for (const auto& lap : rec.laps) {
        if (!lap.empty() && !lap.isOutLap && !lap.isPaceLap && !lap.isIncomplete) {
            techLaps.push_back(&lap);
        }
    }
    if (!techLaps.empty()) {
        outUsingFullStint = (techLaps.size() >= 2);
        return techLaps;
    }

    // Fallback for tiny sessions (e.g. only partial/outlaps recorded)
    for (const auto& lap : rec.laps) {
        if (!lap.empty()) techLaps.push_back(&lap);
    }
    outUsingFullStint = (techLaps.size() >= 2);
    return techLaps;
}

[[nodiscard]] float LapFuelBurnLiters(const LapTelemetryData& lap) noexcept {
    if (lap.fuelBurnedLiters > 0.001f && std::isfinite(lap.fuelBurnedLiters)) {
        return lap.fuelBurnedLiters;
    }
    if (!lap.fuelLevelLiters.empty()) {
        float burn = 0.0f;
        float prev = lap.fuelLevelLiters.front();
        for (std::size_t i = 1; i < lap.fuelLevelLiters.size(); ++i) {
            const float f = lap.fuelLevelLiters[i];
            if (f > 0.05f && std::isfinite(f)) {
                if (f < prev) {
                    const float drop = prev - f;
                    if (drop < 0.5f) burn += drop;
                }
                prev = f;
            }
        }
        if (burn > 0.001f) return burn;
    }
    if (lap.fuelStartLiters > 0.05f && lap.fuelEndLiters > 0.05f && lap.fuelStartLiters >= lap.fuelEndLiters) {
        return lap.fuelStartLiters - lap.fuelEndLiters;
    }
    return 0.0f;
}

[[nodiscard]] float EstimateInitialMassKg(const gr86::GarageSetup& s) noexcept {
    const float sumLbs = s.cornerWeightLbs[0] + s.cornerWeightLbs[1] +
                         s.cornerWeightLbs[2] + s.cornerWeightLbs[3];
    if (sumLbs > 1800.0f && sumLbs < 4000.0f) {
        return sumLbs * 0.45359237f;
    }
    return 1295.0f; // Official Toyota GR86 Cup race weight with driver + fuel
}

[[nodiscard]] float StaticFrontRhMm(const gr86::GarageSetup& s) noexcept {
    const float avg = 0.5f * (s.rideHeightMm[0] + s.rideHeightMm[1]);
    return (avg > 40.0f && avg < 250.0f) ? avg : 112.0f;
}

[[nodiscard]] float StaticRearRhMm(const gr86::GarageSetup& s) noexcept {
    const float avg = 0.5f * (s.rideHeightMm[2] + s.rideHeightMm[3]);
    return (avg > 40.0f && avg < 250.0f) ? avg : 115.0f;
}

[[nodiscard]] float EstimateRollDegAtSample(const LapTelemetryData& lap, std::size_t i) noexcept {
    if (i < lap.rollDeg.size() && std::fabs(lap.rollDeg[i]) > 1e-4f) {
        return lap.rollDeg[i];
    }
    if (i < lap.flShockDeflMm.size() && i < lap.frShockDeflMm.size()) {
        const float diffMm = lap.flShockDeflMm[i] - lap.frShockDeflMm[i];
        return std::atan2(diffMm, kGr86TrackWidthMm) * 57.2957795f;
    }
    return 0.0f;
}

[[nodiscard]] float EstimatePitchDegAtSample(const LapTelemetryData& lap, std::size_t i) noexcept {
    if (i < lap.pitchDeg.size() && std::fabs(lap.pitchDeg[i]) > 1e-4f) {
        return lap.pitchDeg[i];
    }
    if (i < lap.flShockDeflMm.size() && i < lap.frShockDeflMm.size() &&
        i < lap.rlShockDeflMm.size() && i < lap.rrShockDeflMm.size()) {
        const float frontAvg = 0.5f * (lap.flShockDeflMm[i] + lap.frShockDeflMm[i]);
        const float rearAvg = 0.5f * (lap.rlShockDeflMm[i] + lap.rrShockDeflMm[i]);
        return std::atan2(frontAvg - rearAvg, kGr86WheelbaseMm) * 57.2957795f;
    }
    return 0.0f;
}

} // namespace

StintFuelAndPlatformResult AnalyzeStintFuelAndPlatform(const TelemetryRecording& recording,
                                                       UnitSystem unitSystem) {
    StintFuelAndPlatformResult out{};
    const bool en = IsEnglishActive();
    out.totalRecordingLaps = static_cast<int32_t>(recording.laps.size());
    if (recording.laps.empty()) {
        out.summary = Tr("Sin vueltas cargadas para analizar consumo de combustible, peso y rake variable.",
                         "No laps loaded to analyze fuel burn, weight shift, and variable rake.");
        return out;
    }

    // 1. Sum exact total fuel burned across ALL laps in the recording (Pace, Outlap, Inlap, Incomplete, Incident, Clean)
    float totalCumulativeFuelL = 0.0f;
    int32_t maxStintSeen = 1;
    int32_t refuelCount = 0;
    for (std::size_t idx = 0; idx < recording.laps.size(); ++idx) {
        const auto& l = recording.laps[idx];
        totalCumulativeFuelL += LapFuelBurnLiters(l);
        maxStintSeen = std::max(maxStintSeen, l.stintIndex);
        if (l.hadRefuel || (idx > 0 && l.fuelStartLiters > recording.laps[idx - 1].fuelEndLiters + 1.5f)) {
            ++refuelCount;
        }
    }
    out.refuelStops = std::max(refuelCount, maxStintSeen - 1);

    bool usingFullStint = false;
    const auto laps = CollectStintLapsForAggregate(recording, usingFullStint);
    if (laps.empty()) {
        out.summary = Tr("No se encontraron vueltas con muestras para analisis de tanda completa.",
                         "No laps with telemetry samples found for full-stint analysis.");
        return out;
    }

    const auto& setup = recording.metadata.setup;
    const float baseMassKg = EstimateInitialMassKg(setup);
    const float baseNosePct = std::clamp(FiniteOr(setup.noseWeightPct, 53.5f), 45.0f, 62.0f);
    const float baseFrontRh = StaticFrontRhMm(setup);
    const float baseRearRh = StaticRearRhMm(setup);
    const float frontSpringNmm = std::max(25.0f, FiniteOr(setup.frontSpringRateNmm, 52.5f));
    const float rearSpringNmm = std::max(25.0f, FiniteOr(setup.rearSpringRateNmm, 57.5f));
    const float bumpGapMm = std::max(8.0f, FiniteOr(setup.frontBumpRubberLengthMm, 20.0f));

    // Per-stint reference baselines (resets cleanly after every refueling pit stop)
    int32_t activeStintId = -999;
    float stintRefFuelL = 0.0f;
    float stintRefFrontStraightDefl = -1.0f;
    float stintRefRearStraightDefl = -1.0f;

    std::vector<float> lapBurns;
    for (const auto* lapPtr : laps) {
        const auto& lap = *lapPtr;
        const MathChannelsData math = ComputeMathChannels(lap, setup);
        const LapGripMetrics grip = ComputeLapGripMetrics(lap);

        if (lap.stintIndex != activeStintId) {
            activeStintId = lap.stintIndex;
            stintRefFuelL = (lap.fuelStartLiters > 0.1f) ? lap.fuelStartLiters : std::max(1.0f, setup.fuelLevelLiters);
            stintRefFrontStraightDefl = -1.0f;
            stintRefRearStraightDefl = -1.0f;
        }

        StintPlatformLapPoint pt{};
        pt.lapNumber = lap.lapNumber;
        pt.stintIndex = lap.stintIndex;
        pt.lapTimeSec = lap.lapTimeSeconds;
        pt.isClean = lap.isValid && !lap.isOutLap && !lap.isInLap && !lap.isPaceLap &&
                     !lap.isIncomplete && !lap.isFirstLaunchLap && (lap.incidentCount == 0);
        pt.isLaunchLap = lap.isFirstLaunchLap;
        pt.isInLap = lap.isInLap;
        pt.hasIncident = (lap.incidentCount > 0);
        pt.fuelStartL = (lap.fuelStartLiters > 0.05f) ? lap.fuelStartLiters : stintRefFuelL;
        pt.fuelEndL = (lap.fuelEndLiters > 0.05f) ? lap.fuelEndLiters : pt.fuelStartL;
        pt.fuelBurnL = LapFuelBurnLiters(lap);

        if (!lap.isOutLap && !lap.isPaceLap && !lap.isIncomplete && !lap.isInLap &&
            pt.fuelBurnL > 0.05f && pt.fuelBurnL < 12.0f) {
            lapBurns.push_back(pt.fuelBurnL);
        } else if (!lap.isOutLap && !lap.isPaceLap && !lap.isIncomplete && pt.fuelBurnL > 0.05f && pt.fuelBurnL < 12.0f) {
            lapBurns.push_back(pt.fuelBurnL);
        }

        const float avgLapFuelL = 0.5f * (pt.fuelStartL + pt.fuelEndL);
        const float fuelBurnedInStintL = std::max(0.0f, stintRefFuelL - avgLapFuelL);
        const float burnedKg = fuelBurnedInStintL * kFuelDensityKgPerL;

        pt.estimatedMassKg = std::max(950.0f, baseMassKg - burnedKg);
        const float startFrontMassKg = baseMassKg * (baseNosePct / 100.0f);
        const float curFrontMassKg = std::max(400.0f, startFrontMassKg - kGr86FuelFrontShare * burnedKg);
        pt.estimatedNoseWeightPct = std::clamp((curFrontMassKg / pt.estimatedMassKg) * 100.0f, 45.0f, 65.0f);

        // Extract clean on-track straight-line neutral shock deflections, roll gradient, roll share, dive, and balance
        std::vector<float> straightF;
        std::vector<float> straightR;
        std::vector<float> brakeFrontDefl;
        double sumLatAbs = 0.0;
        double sumRollAbs = 0.0;
        double sumFrontRollDiff = 0.0;
        double sumTotalRollDiff = 0.0;
        double sumLowUs = 0.0;
        std::size_t cntLowUs = 0;
        double sumHighUs = 0.0;
        std::size_t cntHighUs = 0;

        const std::size_t n = lap.size();
        for (std::size_t i = 0; i < n; ++i) {
            if (!IsCleanTechnicalSample(lap, i)) continue;
            const float spd = (i < lap.speedKmh.size()) ? lap.speedKmh[i] : 0.0f;
            const float lat = (i < lap.latAccelG.size()) ? std::fabs(lap.latAccelG[i]) : 0.0f;
            const float lon = (i < lap.longAccelG.size()) ? lap.longAccelG[i] : 0.0f;

            const bool hasShocks = (i < lap.flShockDeflMm.size() && i < lap.frShockDeflMm.size() &&
                                    i < lap.rlShockDeflMm.size() && i < lap.rrShockDeflMm.size());
            if (hasShocks && spd > 75.0f && lat < 0.15f && std::fabs(lon) < 0.18f) {
                straightF.push_back(0.5f * (lap.flShockDeflMm[i] + lap.frShockDeflMm[i]));
                straightR.push_back(0.5f * (lap.rlShockDeflMm[i] + lap.rrShockDeflMm[i]));
            }
            if (hasShocks && lon < -0.45f && spd > 40.0f) {
                brakeFrontDefl.push_back(0.5f * (lap.flShockDeflMm[i] + lap.frShockDeflMm[i]));
            }
            if (lat > 0.40f && spd > 40.0f) {
                sumLatAbs += static_cast<double>(lat);
                sumRollAbs += static_cast<double>(std::fabs(EstimateRollDegAtSample(lap, i)));
                if (hasShocks) {
                    const float df = std::fabs(lap.flShockDeflMm[i] - lap.frShockDeflMm[i]);
                    const float dr = std::fabs(lap.rlShockDeflMm[i] - lap.rrShockDeflMm[i]);
                    if (df + dr > 0.5f) {
                        sumFrontRollDiff += static_cast<double>(df);
                        sumTotalRollDiff += static_cast<double>(df + dr);
                    }
                }
                if (i < math.understeerGradientDeg.size()) {
                    const float us = math.understeerGradientDeg[i];
                    if (spd < 110.0f) {
                        sumLowUs += static_cast<double>(us);
                        ++cntLowUs;
                    } else if (spd > 130.0f) {
                        sumHighUs += static_cast<double>(us);
                        ++cntHighUs;
                    }
                }
            }
        }

        pt.frontStraightDeflMm = straightF.empty() ? 0.0f : Percentile(straightF, 0.50f);
        pt.rearStraightDeflMm = straightR.empty() ? 0.0f : Percentile(straightR, 0.50f);
        if (stintRefFrontStraightDefl < -0.5f && !straightF.empty()) {
            stintRefFrontStraightDefl = pt.frontStraightDeflMm;
            stintRefRearStraightDefl = pt.rearStraightDeflMm;
        }

        // When real 60Hz ride height sensors (LFrideHeight..RRrideHeight) are present in the .ibt,
        // compute dynamic ride height & rake directly from iRacing's measured chassis heights.
        bool usedDirectRideHeight = false;
        if (lap.hasRideHeightData && lap.rideHeightMm[0].size() == n && lap.rideHeightMm[2].size() == n) {
            std::vector<float> directFrontRh;
            std::vector<float> directRearRh;
            for (std::size_t i = 0; i < n; ++i) {
                if (!IsCleanTechnicalSample(lap, i)) continue;
                const float spd = (i < lap.speedKmh.size()) ? lap.speedKmh[i] : 0.0f;
                const float lat = (i < lap.latAccelG.size()) ? std::fabs(lap.latAccelG[i]) : 0.0f;
                const float lon = (i < lap.longAccelG.size()) ? std::fabs(lap.longAccelG[i]) : 0.0f;
                if (spd > 75.0f && lat < 0.15f && lon < 0.18f) {
                    const float fRh = 0.5f * (lap.rideHeightMm[0][i] + lap.rideHeightMm[1][i]);
                    const float rRh = 0.5f * (lap.rideHeightMm[2][i] + lap.rideHeightMm[3][i]);
                    if (fRh > 15.0f && rRh > 15.0f) {
                        directFrontRh.push_back(fRh);
                        directRearRh.push_back(rRh);
                    }
                }
            }
            if (directFrontRh.size() >= 5 && directRearRh.size() >= 5) {
                pt.dynamicFrontRhMm = Percentile(directFrontRh, 0.50f);
                pt.dynamicRearRhMm = Percentile(directRearRh, 0.50f);
                pt.dynamicRakeMm = pt.dynamicRearRhMm - pt.dynamicFrontRhMm;
                usedDirectRideHeight = true;
            }
        }
        if (!usedDirectRideHeight) {
            // Fallback: Dynamic ride height shift from measured straight-line shock unloading, cross-checked with spring physics
            const float analyticalFrontRiseMm = (kGr86FuelFrontShare * burnedKg * 9.80665f) / (2.0f * frontSpringNmm);
            const float analyticalRearRiseMm = (kGr86FuelRearShare * burnedKg * 9.80665f) / (2.0f * rearSpringNmm);
            const float measuredFrontRiseMm = (!straightF.empty() && stintRefFrontStraightDefl > -0.5f)
                                                  ? (stintRefFrontStraightDefl - pt.frontStraightDeflMm)
                                                  : 0.0f;
            const float measuredRearRiseMm = (!straightR.empty() && stintRefRearStraightDefl > -0.5f)
                                                 ? (stintRefRearStraightDefl - pt.rearStraightDeflMm)
                                                 : 0.0f;

            const float frontRiseMm = (std::fabs(measuredFrontRiseMm) > 0.05f && std::fabs(measuredFrontRiseMm) < 12.0f)
                                          ? measuredFrontRiseMm
                                          : analyticalFrontRiseMm;
            const float rearRiseMm = (std::fabs(measuredRearRiseMm) > 0.05f && std::fabs(measuredRearRiseMm) < 12.0f)
                                         ? measuredRearRiseMm
                                         : analyticalRearRiseMm;

            pt.dynamicFrontRhMm = baseFrontRh + frontRiseMm;
            pt.dynamicRearRhMm = baseRearRh + rearRiseMm;
            pt.dynamicRakeMm = pt.dynamicRearRhMm - pt.dynamicFrontRhMm;
        }

        pt.rollGradientDegPerG = (sumLatAbs > 1.0) ? static_cast<float>(sumRollAbs / sumLatAbs) : 0.0f;
        pt.frontRollSharePct = (sumTotalRollDiff > 1.0)
                                   ? std::clamp(static_cast<float>(100.0 * sumFrontRollDiff / sumTotalRollDiff), 25.0f, 80.0f)
                                   : 55.0f;
        const float maxBrakeF = brakeFrontDefl.empty() ? pt.frontStraightDeflMm : Percentile(brakeFrontDefl, 0.95f);
        pt.brakingDiveMm = std::max(0.0f, maxBrakeF - pt.frontStraightDeflMm);
        pt.bumpstopContactPct = math.bumpstopContactPctOfLap;
        pt.lowSpeedUndersteerDeg = (cntLowUs > 0) ? static_cast<float>(sumLowUs / static_cast<double>(cntLowUs)) : math.meanMidUndersteerGradDeg;
        pt.highSpeedUndersteerDeg = (cntHighUs > 0) ? static_cast<float>(sumHighUs / static_cast<double>(cntHighUs)) : math.meanMidUndersteerGradDeg;
        pt.peakCombinedG95 = grip.peakCombinedG95;

        if (pt.isClean) ++out.cleanLapsAnalyzed;
        if (pt.hasIncident) ++out.incidentLapsIncluded;
        if (pt.isLaunchLap) ++out.launchLapsIncluded;
        if (pt.isInLap) ++out.inLapsIncluded;
        ++out.totalLapsAnalyzed;
        out.lapPoints.push_back(pt);
    }

    if (out.lapPoints.empty()) return out;
    out.valid = true;

    // Group per-stint summaries so multi-stint 87-lap sessions track fuel & rake cleanly within each stint
    std::size_t mainStintStartIdx = 0;
    std::size_t mainStintEndIdx = 0;
    int32_t mainStintMaxLaps = 0;
    for (std::size_t sStart = 0; sStart < out.lapPoints.size();) {
        const int32_t sid = out.lapPoints[sStart].stintIndex;
        std::size_t sEnd = sStart;
        float stintBurn = 0.0f;
        while (sEnd < out.lapPoints.size() && out.lapPoints[sEnd].stintIndex == sid) {
            stintBurn += out.lapPoints[sEnd].fuelBurnL;
            ++sEnd;
        }
        const auto& p0 = out.lapPoints[sStart];
        const auto& p1 = out.lapPoints[sEnd - 1];
        StintSegmentSummary seg{};
        seg.stintIndex = sid;
        seg.startLapNumber = p0.lapNumber;
        seg.endLapNumber = p1.lapNumber;
        seg.lapCount = static_cast<int32_t>(sEnd - sStart);
        seg.fuelStartL = p0.fuelStartL;
        seg.fuelEndL = p1.fuelEndL;
        seg.fuelUsedL = std::max(stintBurn, std::max(0.0f, seg.fuelStartL - seg.fuelEndL));
        seg.weightLossKg = seg.fuelUsedL * kFuelDensityKgPerL;
        seg.rakeStartMm = p0.dynamicRakeMm;
        seg.rakeEndMm = p1.dynamicRakeMm;
        seg.rakeDriftMm = seg.rakeEndMm - seg.rakeStartMm;
        seg.noseWeightDriftPct = p1.estimatedNoseWeightPct - p0.estimatedNoseWeightPct;
        out.stints.push_back(seg);

        if (seg.lapCount > mainStintMaxLaps) {
            mainStintMaxLaps = seg.lapCount;
            mainStintStartIdx = sStart;
            mainStintEndIdx = sEnd - 1;
        }
        sStart = sEnd;
    }

    const auto& firstMain = out.lapPoints[mainStintStartIdx];
    const auto& lastMain = out.lapPoints[mainStintEndIdx];
    out.fuelStartL = out.lapPoints.front().fuelStartL;
    out.fuelEndL = out.lapPoints.back().fuelEndL;
    out.totalFuelUsedL = (totalCumulativeFuelL > 0.05f)
                             ? totalCumulativeFuelL
                             : std::max(0.0f, out.fuelStartL - out.fuelEndL);
    if (!lapBurns.empty()) {
        out.fuelBurnPerLapL = Percentile(lapBurns, 0.50f);
    } else if (out.lapPoints.size() >= 2 && out.totalFuelUsedL > 0.05f) {
        out.fuelBurnPerLapL = out.totalFuelUsedL / static_cast<float>(out.lapPoints.size());
    }
    out.estimatedLapsRemaining = (out.fuelBurnPerLapL > 0.05f) ? (out.fuelEndL / out.fuelBurnPerLapL) : 0.0f;

    // Weight, Nose Weight, and Dynamic Rake Drift reflect the primary continuous stint (avoiding refueling sawtooth cancellation)
    const float mainStintFuelL = out.stints.empty() ? out.totalFuelUsedL : out.stints[0].fuelUsedL;
    const float mainFuelUsedForStint = [&]() {
        for (const auto& sg : out.stints) {
            if (sg.stintIndex == firstMain.stintIndex) return sg.fuelUsedL;
        }
        return mainStintFuelL;
    }();
    out.startMassKg = baseMassKg;
    out.weightLossKg = mainFuelUsedForStint * kFuelDensityKgPerL;
    out.endMassKg = std::max(950.0f, out.startMassKg - out.weightLossKg);
    out.noseWeightStartPct = firstMain.estimatedNoseWeightPct;
    out.noseWeightEndPct = lastMain.estimatedNoseWeightPct;
    out.noseWeightDriftPct = out.noseWeightEndPct - out.noseWeightStartPct;

    out.rakeStartMm = firstMain.dynamicRakeMm;
    out.rakeEndMm = lastMain.dynamicRakeMm;
    out.rakeDriftMm = out.rakeEndMm - out.rakeStartMm;
    out.frontRhRiseMm = lastMain.dynamicFrontRhMm - firstMain.dynamicFrontRhMm;
    out.rearRhRiseMm = lastMain.dynamicRearRhMm - firstMain.dynamicRearRhMm;

    if ((mainStintEndIdx - mainStintStartIdx + 1) >= 3) {
        const std::size_t stintLen = mainStintEndIdx - mainStintStartIdx + 1;
        const std::size_t k = std::max<std::size_t>(1, stintLen / 3);
        float earlyUs = 0.0f, lateUs = 0.0f;
        for (std::size_t i = 0; i < k; ++i) {
            const auto& ePt = out.lapPoints[mainStintStartIdx + i];
            const auto& lPt = out.lapPoints[mainStintEndIdx - i];
            earlyUs += 0.5f * (ePt.lowSpeedUndersteerDeg + ePt.highSpeedUndersteerDeg);
            lateUs += 0.5f * (lPt.lowSpeedUndersteerDeg + lPt.highSpeedUndersteerDeg);
        }
        out.balanceDriftDeg = (lateUs - earlyUs) / static_cast<float>(k);
    }

    char sBuf[380]{};
    std::snprintf(sBuf, sizeof(sBuf),
                  en ? "Race/Stint: %d technical laps of %d total (%d clean, %d incident, %d start, %d inlap; %d refuels) | "
                       "Fuel Burn: %.2f %s/lap (Total %.1f %s) | Rake (Stint %d): %s -> %s (%+.2f %s) | Nose Weight: %.2f%% -> %.2f%% (%+.2f%%)."
                     : "Carrera/Tanda: %d vueltas tecnicas de %d totales (%d limpias, %d con incidente, %d largada, %d inlap; %d recargas) | "
                       "Consumo: %.2f %s/vta (Total %.1f %s) | Rake (Stint %d): %s -> %s (%+.2f %s) | Nose Weight: %.2f%% -> %.2f%% (%+.2f%%).",
                  out.totalLapsAnalyzed, out.totalRecordingLaps,
                  out.cleanLapsAnalyzed, out.incidentLapsIncluded, out.launchLapsIncluded, out.inLapsIncluded,
                  out.refuelStops,
                  FuelLitersToDisplay(out.fuelBurnPerLapL, unitSystem), FuelUnitLabel(unitSystem),
                  FuelLitersToDisplay(out.totalFuelUsedL, unitSystem), FuelUnitLabel(unitSystem),
                  firstMain.stintIndex,
                  FormatLengthFineValue(out.rakeStartMm, unitSystem).c_str(),
                  FormatLengthFineValue(out.rakeEndMm, unitSystem).c_str(),
                  LengthMmToDisplay(out.rakeDriftMm, unitSystem), LengthFineUnitLabel(unitSystem),
                  out.noseWeightStartPct, out.noseWeightEndPct, out.noseWeightDriftPct);
    out.summary = sBuf;

    if (out.weightLossKg > 0.8f) {
        char f1[260]{};
        std::snprintf(f1, sizeof(f1),
                      en ? "Stint %d (-%.1f kg fuel burned): GR86 rear-mounted tank unloads rear axle faster: Rear RH +%+.2f %s vs Front +%+.2f %s (Rake %+.2f %s)."
                         : "En el Stint %d (-%.1f kg por combustible), el tanque trasero del GR86 descarga mas la zaga: altura trasera sube %+.2f %s vs delantera %+.2f %s (Rake %+.2f %s).",
                      firstMain.stintIndex,
                      out.weightLossKg,
                      LengthMmToDisplay(out.rearRhRiseMm, unitSystem), LengthFineUnitLabel(unitSystem),
                      LengthMmToDisplay(out.frontRhRiseMm, unitSystem), LengthFineUnitLabel(unitSystem),
                      LengthMmToDisplay(out.rakeDriftMm, unitSystem), LengthFineUnitLabel(unitSystem));
        out.findings.emplace_back(f1);
    }
    if (out.rakeDriftMm >= 0.45f) {
        out.findings.push_back(Tr(
            "Variacion apreciable de Rake por combustible (> +0.45 mm): el auto gana rotacion en entrada/alta velocidad hacia el final del stint; "
            "en tandas largas considera +1.0 mm de Rear Perch Offset (bajar ligeramente la zaga inicial) o +5 deg de ala si se vuelve suelto.",
            "Significant fuel-driven Rake shift (> +0.45 mm): the car gains entry/high-speed rotation late in the stint; "
            "for long stints consider +1.0 mm Rear Perch Offset (lower initial rear) or +5 deg wing if it grows loose."));
    } else if (out.totalFuelUsedL > 0.5f) {
        out.findings.push_back(Tr(
            "Variacion de Rake moderada dentro del stint (< 0.45 mm): la plataforma aerodinamica/mecanica se mantiene estable con el consumo actual.",
            "Moderate within-stint Rake drift (< 0.45 mm): aero/mechanical platform stays stable across fuel burn."));
    }
    if (out.estimatedLapsRemaining > 0.5f) {
        char f2[180]{};
        std::snprintf(f2, sizeof(f2),
                      en ? "Estimated remaining range at end: ~%.1f laps with %.1f %s in tank (front bumpstop clearance: %.1f mm)."
                         : "Autonomia estimada al cierre: ~%.1f vueltas restantes con %.1f %s en tanque (margen bumpstop delantero: %.1f mm).",
                      out.estimatedLapsRemaining,
                      FuelLitersToDisplay(out.fuelEndL, unitSystem), FuelUnitLabel(unitSystem),
                      bumpGapMm);
        out.findings.emplace_back(f2);
    }

    return out;
}

ChassisSuspensionLabResult AnalyzeStintChassisAndSuspension(const TelemetryRecording& recording,
                                                            UnitSystem unitSystem) {
    ChassisSuspensionLabResult out{};
    const bool en = IsEnglishActive();
    if (recording.laps.empty()) {
        out.summary = Tr("Carga un archivo .ibt para analizar rolido del chasis, cabeceo y las 4 suspensiones en toda la tanda.",
                         "Load an .ibt file to analyze body roll, pitch, and all 4 suspension corners across the entire stint.");
        return out;
    }

    out.fuelAndPlatform = AnalyzeStintFuelAndPlatform(recording, unitSystem);
    const auto laps = CollectStintLapsForAggregate(recording, out.usingFullStint);
    if (laps.empty()) return out;

    const auto& setup = recording.metadata.setup;

    // Precompute straight-line static front shock deflection baseline (real iRacing .ibt includes ~75-90 mm static compression)
    std::array<float, 2> staticFrontDeflRefMm{0.0f, 0.0f};
    {
        std::array<std::vector<float>, 2> baseStraight;
        for (const auto* lapPtr : laps) {
            const auto& lap = *lapPtr;
            const std::size_t n = lap.size();
            for (std::size_t i = 0; i < n; ++i) {
                if (!IsCleanTechnicalSample(lap, i)) continue;
                const float spd = (i < lap.speedKmh.size()) ? lap.speedKmh[i] : 0.0f;
                const float lat = (i < lap.latAccelG.size()) ? lap.latAccelG[i] : 0.0f;
                const float lon = (i < lap.longAccelG.size()) ? lap.longAccelG[i] : 0.0f;
                if (spd > 40.0f && std::fabs(lat) < 0.15f && std::fabs(lon) < 0.18f &&
                    i < lap.flShockDeflMm.size() && i < lap.frShockDeflMm.size()) {
                    baseStraight[0].push_back(lap.flShockDeflMm[i]);
                    baseStraight[1].push_back(lap.frShockDeflMm[i]);
                }
            }
        }
        for (std::size_t c = 0; c < 2; ++c) {
            if (baseStraight[c].size() >= 10) {
                std::nth_element(baseStraight[c].begin(),
                                 baseStraight[c].begin() + baseStraight[c].size() / 2,
                                 baseStraight[c].end());
                const float med = baseStraight[c][baseStraight[c].size() / 2];
                staticFrontDeflRefMm[c] = (med > 40.0f) ? med : 0.0f;
            }
        }
    }
    // Unified with math_channels.cpp: ~55 mm free dynamic travel with 0 mm rubber on real iRacing .ibt
    const bool isRealStaticIbt = (staticFrontDeflRefMm[0] > 0.0f || staticFrontDeflRefMm[1] > 0.0f);
    const float bumpGapMm = std::max(5.0f, (isRealStaticIbt ? 55.0f : 40.0f) - FiniteOr(setup.frontBumpRubberLengthMm, 20.0f));

    double sumLatSq = 0.0, sumLatRoll = 0.0;
    double sumLonSq = 0.0, sumLonPitch = 0.0;
    double sumFrontRollDiff = 0.0, sumTotalRollDiff = 0.0;

    std::array<std::vector<float>, 4> straightDefls;
    std::array<float, 4> maxComp{-1e6f, -1e6f, -1e6f, -1e6f};
    std::array<float, 4> maxReb{1e6f, 1e6f, 1e6f, 1e6f};
    std::array<std::size_t, 4> bumpHits{0, 0, 0, 0};
    std::size_t totalMotionSamples = 0;

    // Accumulate damper velocity histograms across ALL clean on-track samples (ignoring pit boxes & crash spikes)
    std::array<std::size_t, 4> lowBumpCnt{0, 0, 0, 0};
    std::array<std::size_t, 4> lowRebCnt{0, 0, 0, 0};
    std::array<std::size_t, 4> highBumpCnt{0, 0, 0, 0};
    std::array<std::size_t, 4> highRebCnt{0, 0, 0, 0};
    std::vector<float> brakeFrontDefls;
    std::vector<float> accelRearDefls;

    std::size_t totalSamplesAllLaps = 0;
    for (const auto* lp : laps) totalSamplesAllLaps += lp->size();
    const std::size_t scatterStride = std::max<std::size_t>(1, totalSamplesAllLaps / 500);
    std::size_t globalSampleIdx = 0;

    for (const auto* lapPtr : laps) {
        const auto& lap = *lapPtr;
        const std::size_t n = lap.size();
        for (std::size_t i = 0; i < n; ++i, ++globalSampleIdx) {
            if (!IsCleanTechnicalSample(lap, i)) continue;
            const float spd = (i < lap.speedKmh.size()) ? lap.speedKmh[i] : 0.0f;
            if (spd < 25.0f) continue;

            const float lat = (i < lap.latAccelG.size()) ? lap.latAccelG[i] : 0.0f;
            const float lon = (i < lap.longAccelG.size()) ? lap.longAccelG[i] : 0.0f;
            const float roll = EstimateRollDegAtSample(lap, i);
            const float pitch = EstimatePitchDegAtSample(lap, i);

            if (std::fabs(roll) > out.maxBodyRollDeg) out.maxBodyRollDeg = std::fabs(roll);
            if (std::fabs(lat) > 0.25f) {
                sumLatSq += static_cast<double>(lat) * static_cast<double>(lat);
                sumLatRoll += static_cast<double>(std::fabs(lat)) * static_cast<double>(std::fabs(roll));
            }
            if (std::fabs(lon) > 0.25f) {
                sumLonSq += static_cast<double>(lon) * static_cast<double>(lon);
                sumLonPitch += static_cast<double>(std::fabs(lon)) * static_cast<double>(std::fabs(pitch));
            }

            if ((globalSampleIdx % scatterStride) == 0) {
                out.scatterLatG.push_back(lat);
                out.scatterRollDeg.push_back(roll);
                out.scatterLongG.push_back(lon);
                out.scatterPitchDeg.push_back(pitch);
            }

            if (i < lap.flShockVelMmS.size() && i < lap.frShockVelMmS.size() &&
                i < lap.rlShockVelMmS.size() && i < lap.rrShockVelMmS.size()) {
                const float v[4] = {lap.flShockVelMmS[i], lap.frShockVelMmS[i], lap.rlShockVelMmS[i], lap.rrShockVelMmS[i]};
                for (std::size_t c = 0; c < 4; ++c) {
                    const float vv = FiniteOr(v[c], 0.0f);
                    if (vv >= 0.0f) {
                        if (vv <= kLowSpeedThresholdMmS) ++lowBumpCnt[c];
                        else ++highBumpCnt[c];
                    } else {
                        if (vv >= -kLowSpeedThresholdMmS) ++lowRebCnt[c];
                        else ++highRebCnt[c];
                    }
                }
            }

            if (i < lap.flShockDeflMm.size() && i < lap.frShockDeflMm.size() &&
                i < lap.rlShockDeflMm.size() && i < lap.rrShockDeflMm.size()) {
                const float d[4] = {lap.flShockDeflMm[i], lap.frShockDeflMm[i], lap.rlShockDeflMm[i], lap.rrShockDeflMm[i]};
                ++totalMotionSamples;
                for (std::size_t c = 0; c < 4; ++c) {
                    maxComp[c] = std::max(maxComp[c], d[c]);
                    maxReb[c] = std::min(maxReb[c], d[c]);
                    if (c < 2) {
                        const float dynDefl = d[c] - staticFrontDeflRefMm[c];
                        if (dynDefl > bumpGapMm) {
                            ++bumpHits[c];
                            out.maxFrontBumpstopPenetrationMm = std::max(out.maxFrontBumpstopPenetrationMm, dynDefl - bumpGapMm);
                        }
                    }
                    if (spd > 75.0f && std::fabs(lat) < 0.15f && std::fabs(lon) < 0.18f) {
                        straightDefls[c].push_back(d[c]);
                    }
                }
                if (std::fabs(lat) > 0.45f) {
                    const float df = std::fabs(d[0] - d[1]);
                    const float dr = std::fabs(d[2] - d[3]);
                    if (df + dr > 0.5f) {
                        sumFrontRollDiff += static_cast<double>(df);
                        sumTotalRollDiff += static_cast<double>(df + dr);
                    }
                }
                if (lon < -0.45f) brakeFrontDefls.push_back(0.5f * (d[0] + d[1]));
                if (lon > 0.25f) accelRearDefls.push_back(0.5f * (d[2] + d[3]));
            }
        }
    }

    out.valid = true;
    out.lapsAggregated = static_cast<int32_t>(laps.size());
    out.rollGradientDegPerG = (sumLatSq > 1.0) ? static_cast<float>(sumLatRoll / sumLatSq) : 0.0f;
    out.pitchGradientDegPerG = (sumLonSq > 1.0) ? static_cast<float>(sumLonPitch / sumLonSq) : 0.0f;
    out.measuredFrontRollSharePct = (sumTotalRollDiff > 1.0)
                                        ? std::clamp(static_cast<float>(100.0 * sumFrontRollDiff / sumTotalRollDiff), 25.0f, 80.0f)
                                        : 55.0f;

    for (std::size_t c = 0; c < 4; ++c) {
        auto& cm = out.corners[c];
        cm.cornerWeightLbs = recording.metadata.setup.cornerWeightLbs[c];
        cm.rideHeightMm = recording.metadata.setup.rideHeightMm[c];
        cm.fenderHeightMm = recording.metadata.setup.fenderHeightMm[c];
        cm.meanStraightDeflMm = straightDefls[c].empty() ? 0.0f : Percentile(straightDefls[c], 0.50f);
        cm.maxCompressionMm = (maxComp[c] > -1e5f) ? maxComp[c] : 0.0f;
        cm.maxReboundMm = (maxReb[c] < 1e5f) ? maxReb[c] : 0.0f;
        if (c < 2) {
            const float dynMaxComp = cm.maxCompressionMm - staticFrontDeflRefMm[c];
            cm.bumpstopGapMm = staticFrontDeflRefMm[c] + bumpGapMm;
            cm.bumpstopMarginMm = bumpGapMm - dynMaxComp;
        } else {
            cm.bumpstopGapMm = 0.0f;
            cm.bumpstopMarginMm = 0.0f;
        }
        cm.bumpstopContactPct = (c < 2 && totalMotionSamples > 0)
                                    ? (100.0f * static_cast<float>(bumpHits[c]) / static_cast<float>(totalMotionSamples))
                                    : 0.0f;
        const std::size_t totVel = lowBumpCnt[c] + lowRebCnt[c] + highBumpCnt[c] + highRebCnt[c];
        const float lbPct = SafeDivide(static_cast<float>(lowBumpCnt[c]) * 100.0f, static_cast<float>(totVel), 0.0f);
        const float lrPct = SafeDivide(static_cast<float>(lowRebCnt[c]) * 100.0f, static_cast<float>(totVel), 0.0f);
        const float hbPct = SafeDivide(static_cast<float>(highBumpCnt[c]) * 100.0f, static_cast<float>(totVel), 0.0f);
        const float hrPct = SafeDivide(static_cast<float>(highRebCnt[c]) * 100.0f, static_cast<float>(totVel), 0.0f);
        cm.lowSpeedTimePct = lbPct + lrPct;
        cm.highSpeedTimePct = hbPct + hrPct;
        cm.lowSpeedSymmetryPct = SafeDivide(lbPct - lrPct, cm.lowSpeedTimePct, 0.0f) * 100.0f;

        if (c < 2 && cm.bumpstopContactPct > 2.0f) {
            cm.actionHint = (setup.frontBumpRubberLengthMm > 0.5f)
                                ? Tr("Tope del.: bajar Bump Rubber o subir Front Spring.",
                                     "Front bumpstop: shorten Rubber or stiffen Spring.")
                                : Tr("Tope del. (0 mm): subir Front Spring o bajar Perch.",
                                     "Front bottoming (0mm): stiffen Spring / lower Perch.");
        } else if (cm.lowSpeedSymmetryPct < -2.5f) {
            cm.actionHint = (c < 2) ? Tr("+1 clic Front Rebound (ext. lenta)", "+1 click Front Rebound (slow reb)")
                                    : Tr("+1 clic Rear Rebound (ext. lenta)", "+1 click Rear Rebound (slow reb)");
        } else if (cm.lowSpeedSymmetryPct > 2.5f) {
            cm.actionHint = (c < 2) ? Tr("-1 clic Front Bump (comp. lenta)", "-1 click Front Bump (slow comp)")
                                    : Tr("-1 clic Rear Bump (comp. lenta)", "-1 click Rear Bump (slow comp)");
        } else {
            cm.actionHint = Tr("Recorrido e histograma centrados (OK).", "Travel and histogram centered (OK).");
        }
    }

    const float meanStraightF = 0.5f * (out.corners[0].meanStraightDeflMm + out.corners[1].meanStraightDeflMm);
    const float meanStraightR = 0.5f * (out.corners[2].meanStraightDeflMm + out.corners[3].meanStraightDeflMm);
    out.brakingDiveMm = brakeFrontDefls.empty() ? 0.0f : std::max(0.0f, Percentile(brakeFrontDefls, 0.95f) - meanStraightF);
    out.accelSquatMm = accelRearDefls.empty() ? 0.0f : std::max(0.0f, Percentile(accelRearDefls, 0.95f) - meanStraightR);
    out.frontBumpstopContactPct = std::max(out.corners[0].bumpstopContactPct, out.corners[1].bumpstopContactPct);

    // Aggregate P1 60Hz real chassis/braking/steering channels across the stint
    {
        double rakeSum = 0.0;
        std::size_t rakeCnt = 0;
        float minSplitter = 1e6f;
        double absCutSum = 0.0;
        std::size_t absCutCnt = 0;
        std::size_t ffbCornerCnt = 0;
        std::size_t ffbDropCnt = 0;
        for (const auto* lapPtr : laps) {
            const auto& lap = *lapPtr;
            const std::size_t n = lap.size();
            if (lap.hasRideHeightData && lap.rideHeightMm[0].size() == n && lap.rideHeightMm[2].size() == n) {
                const bool hasSplit = (lap.splitterRideHeightMm.size() == n);
                for (std::size_t i = 0; i < n; ++i) {
                    if (!IsCleanTechnicalSample(lap, i)) continue;
                    const float spd = (i < lap.speedKmh.size()) ? lap.speedKmh[i] : 0.0f;
                    if (spd < 25.0f) continue;
                    if (hasSplit && lap.splitterRideHeightMm[i] > -50.0f && lap.splitterRideHeightMm[i] < 400.0f) {
                        minSplitter = std::min(minSplitter, lap.splitterRideHeightMm[i]);
                    }
                    if (spd > 100.0f && std::fabs(i < lap.latAccelG.size() ? lap.latAccelG[i] : 0.0f) < 0.25f) {
                        const float fRh = 0.5f * (lap.rideHeightMm[0][i] + lap.rideHeightMm[1][i]);
                        const float rRh = 0.5f * (lap.rideHeightMm[2][i] + lap.rideHeightMm[3][i]);
                        if (fRh > 10.0f && rRh > 10.0f) {
                            rakeSum += static_cast<double>(rRh - fRh);
                            ++rakeCnt;
                        }
                    }
                }
            }
            if (lap.hasBrakeAbsCutData && lap.brakeAbsCutPct.size() == n) {
                out.hasBrakeAbsCutData = true;
                for (std::size_t i = 0; i < n; ++i) {
                    if (!IsCleanTechnicalSample(lap, i)) continue;
                    const float cut = FiniteOr(lap.brakeAbsCutPct[i], 0.0f);
                    if (cut > out.maxBrakeAbsCutPct) out.maxBrakeAbsCutPct = cut;
                    if (cut > 1.0f) {
                        absCutSum += static_cast<double>(cut);
                        ++absCutCnt;
                    }
                }
            }
            if (lap.hasSteeringTorqueData && lap.steeringWheelTorqueNm.size() == n) {
                out.hasSteeringTorqueData = true;
                for (std::size_t i = 0; i < n; ++i) {
                    if (!IsCleanTechnicalSample(lap, i)) continue;
                    const float absTq = std::fabs(FiniteOr(lap.steeringWheelTorqueNm[i], 0.0f));
                    if (absTq > out.peakSteeringTorqueNm) out.peakSteeringTorqueNm = absTq;
                    if (i >= 5) {
                        const float absLat = std::fabs(i < lap.latAccelG.size() ? lap.latAccelG[i] : 0.0f);
                        const float curSt = std::fabs(i < lap.steerAngleDeg.size() ? lap.steerAngleDeg[i] : 0.0f);
                        const float prevSt = std::fabs(lap.steerAngleDeg[i - 5]);
                        const float prevTq = std::fabs(FiniteOr(lap.steeringWheelTorqueNm[i - 5], 0.0f));
                        if (absLat > 0.65f && curSt > 20.0f && prevTq > 2.5f) {
                            ++ffbCornerCnt;
                            if (curSt > prevSt + 3.0f && absTq < prevTq * 0.88f) ++ffbDropCnt;
                        }
                    }
                }
            }
        }
        if (rakeCnt > 0 || minSplitter < 1e5f) {
            out.hasRealRideHeightData = true;
            out.meanDynamicRakeMm = (rakeCnt > 0) ? static_cast<float>(rakeSum / static_cast<double>(rakeCnt)) : 0.0f;
            out.minSplitterRideHeightMm = (minSplitter < 1e5f) ? minSplitter : 0.0f;
            out.splitterBottomingDetected = (minSplitter < 5.0f);
        }
        out.meanBrakeAbsCutPct = (absCutCnt > 0) ? static_cast<float>(absCutSum / static_cast<double>(absCutCnt)) : 0.0f;
        out.frontTireTorqueDropoffPct = SafeDivide(static_cast<float>(ffbDropCnt) * 100.0f, static_cast<float>(ffbCornerCnt), 0.0f);
        if (out.splitterBottomingDetected) {
            out.recommendations.push_back(Tr(
                "Splitter delantero (CFSRrideHeight < 5 mm): el labio delantero toca el asfalto. Sube altura delantera (baja Front Spring Perch Offset -1.0 mm L+R) o endurece Front Spring.",
                "Front splitter bottoming (CFSRrideHeight < 5 mm): splitter contacts asphalt. Raise front ride height (lower Front Spring Perch Offset -1.0 mm L+R) or stiffen Front Spring."));
        }
        if (out.hasSteeringTorqueData && out.frontTireTorqueDropoffPct > 12.0f) {
            out.recommendations.push_back(Tr(
                "Saturacion de neumatico delantero por FFB (caida de SteeringWheelTorque al girar mas): evita sobre-girar el volante o revisa Front ARB / presion delantera.",
                "Front tire saturation via FFB (SteeringWheelTorque drops while adding lock): avoid over-turning the wheel or check Front ARB / front pressure."));
        }
    }

    char sumBuf[340]{};
    std::snprintf(sumBuf, sizeof(sumBuf),
                  en ? "Aggregate over %d lap(s): Roll %.2f deg/G (Max %.2f deg, Front Share %.1f%%) | "
                       "Braking Dive %s | Front Bumpstop Contact %.1f%% | Fuel Rake Drift %+.2f %s."
                     : "Analisis agregado de %d vuelta(s): Rolido %.2f deg/G (Max %.2f deg, Reparto Del %.1f%%) | "
                       "Dive frenada %s | Contacto Tope Del %.1f%% | Drift Rake por combustible %+.2f %s.",
                  out.lapsAggregated,
                  out.rollGradientDegPerG,
                  out.maxBodyRollDeg,
                  out.measuredFrontRollSharePct,
                  FormatLengthFineValue(out.brakingDiveMm, unitSystem).c_str(),
                  out.frontBumpstopContactPct,
                  LengthMmToDisplay(out.fuelAndPlatform.rakeDriftMm, unitSystem),
                  LengthFineUnitLabel(unitSystem));
    out.summary = sumBuf;

    if (out.rollGradientDegPerG > 2.8f) {
        out.recommendations.push_back(Tr(
            "Rolido elevado (> 2.8 deg/G): el chasis pierde geometria de camber en apoyo. Evalua endurecer Front/Rear ARB o subir Spring Rates.",
            "High body roll (> 2.8 deg/G): chassis loses camber geometry mid-corner. Consider stiffer Front/Rear ARBs or Spring Rates."));
    } else if (out.rollGradientDegPerG > 0.2f && out.rollGradientDegPerG < 1.3f) {
        out.recommendations.push_back(Tr(
            "Rolido muy rigido (< 1.3 deg/G): plataforma muy plana pero potencial perdida de agarre mecanico en baches/curvas lentas.",
            "Very stiff roll (< 1.3 deg/G): flat platform but potential mechanical grip loss over bumps & slow corners."));
    } else {
        out.recommendations.push_back(Tr(
            "Gradiente de rolido dentro de ventana saludable del GR86 (1.3 - 2.8 deg/G).",
            "Body roll gradient sits inside the healthy GR86 window (1.3 - 2.8 deg/G)."));
    }

    if (out.frontBumpstopContactPct > 2.0f) {
        const std::string pctStr = std::to_string(static_cast<int>(std::lround(out.frontBumpstopContactPct)));
        out.recommendations.push_back(
            en ? ("Front bumpstop active for " + pctStr +
                  "% of the stint: shorten Front Bump Rubber (-5 mm) or stiffen Front Spring Rate to avoid abrupt mechanical understeer.")
               : ("Tope delantero activo en " + pctStr +
                  "% de la tanda: reduce Front Bump Rubber (-5 mm) o sube Front Spring Rate para evitar subviraje mecanico abrupto."));
    }
    if (out.measuredFrontRollSharePct > 62.0f) {
        out.recommendations.push_back(Tr(
            "Reparto de rolido medido muy cargado adelante (> 62%): ablandar Front ARB o endurecer Rear ARB libera rotacion en apoyo medio.",
            "Measured front roll distribution very high (> 62%): softening Front ARB or stiffening Rear ARB frees mid-corner rotation."));
    } else if (out.measuredFrontRollSharePct < 45.0f) {
        out.recommendations.push_back(Tr(
            "Reparto de rolido medido desplazado atras (< 45%): si notas sobreviraje en apoyo, endurece Front ARB o ablanda Rear ARB.",
            "Measured roll balance shifted rearward (< 45%): if loose mid-corner, stiffen Front ARB or soften Rear ARB."));
    }

    return out;
}

AeroLabResult AnalyzeStintAerodynamics(const TelemetryRecording& recording,
                                       UnitSystem unitSystem) {
    AeroLabResult out{};
    const bool en = IsEnglishActive();
    if (recording.laps.empty()) {
        out.verdict = Tr("Carga un archivo .ibt para analizar balance aerodinamico (curva lenta vs rapida) y squat de aleron.",
                         "Load an .ibt file to analyze aerodynamic balance (low vs high speed corners) and wing squat.");
        return out;
    }

    bool usingFullStint = false;
    const auto laps = CollectStintLapsForAggregate(recording, usingFullStint);
    if (laps.empty()) return out;

    const auto& setup = recording.metadata.setup;
    out.lapsAggregated = static_cast<int32_t>(laps.size());
    out.currentWingDeg = static_cast<int>(setup.rearWingAngle);
    out.recommendedWingDeg = out.currentWingDeg;

    struct SpeedRangeDef {
        const char* label;
        float lo;
        float hi;
        float center;
    };
    static constexpr SpeedRangeDef kBins[5] = {
        {"< 90 km/h", 35.0f, 90.0f, 75.0f},
        {"90-115 km/h", 90.0f, 115.0f, 102.5f},
        {"115-135 km/h", 115.0f, 135.0f, 125.0f},
        {"135-160 km/h", 135.0f, 160.0f, 147.5f},
        {"> 160 km/h", 160.0f, 300.0f, 175.0f}
    };

    std::array<double, 5> binSumUs{0, 0, 0, 0, 0};
    std::array<std::vector<float>, 5> binLatGs;
    double lowSumUs = 0.0;
    std::size_t lowCnt = 0;
    double highSumUs = 0.0;
    std::size_t highCnt = 0;
    std::vector<float> fastCornerSpeeds;
    std::vector<float> fastCornerLatGs;
    std::vector<float> midSpdStraightF, midSpdStraightR;
    std::vector<float> hiSpdStraightF, hiSpdStraightR;

    for (const auto* lapPtr : laps) {
        const auto& lap = *lapPtr;
        const MathChannelsData math = ComputeMathChannels(lap, setup);
        const std::size_t n = lap.size();
        for (std::size_t i = 0; i < n; ++i) {
            if (!IsCleanTechnicalSample(lap, i)) continue;
            const float spd = (i < lap.speedKmh.size()) ? lap.speedKmh[i] : 0.0f;
            if (spd > out.topSpeedKmh) out.topSpeedKmh = spd;

            const float lat = (i < lap.latAccelG.size()) ? std::fabs(lap.latAccelG[i]) : 0.0f;
            const float lon = (i < lap.longAccelG.size()) ? lap.longAccelG[i] : 0.0f;
            const bool hasShocks = (i < lap.flShockDeflMm.size() && i < lap.frShockDeflMm.size() &&
                                    i < lap.rlShockDeflMm.size() && i < lap.rrShockDeflMm.size());

            // Straight-line aero squat measurement (comparing >150 km/h vs 85-115 km/h at low G)
            if (hasShocks && lat < 0.12f && std::fabs(lon) < 0.20f) {
                const float fDefl = 0.5f * (lap.flShockDeflMm[i] + lap.frShockDeflMm[i]);
                const float rDefl = 0.5f * (lap.rlShockDeflMm[i] + lap.rrShockDeflMm[i]);
                if (spd >= 85.0f && spd <= 115.0f) {
                    midSpdStraightF.push_back(fDefl);
                    midSpdStraightR.push_back(rDefl);
                } else if (spd >= 150.0f) {
                    hiSpdStraightF.push_back(fDefl);
                    hiSpdStraightR.push_back(rDefl);
                }
            }

            if (lat > 0.45f && spd > 35.0f && i < math.understeerGradientDeg.size()) {
                const float us = math.understeerGradientDeg[i];
                for (std::size_t b = 0; b < 5; ++b) {
                    if (spd >= kBins[b].lo && spd < kBins[b].hi) {
                        binSumUs[b] += static_cast<double>(us);
                        binLatGs[b].push_back(lat);
                        break;
                    }
                }
                if (spd < 110.0f) {
                    lowSumUs += static_cast<double>(us);
                    ++lowCnt;
                } else if (spd >= 130.0f) {
                    highSumUs += static_cast<double>(us);
                    ++highCnt;
                    fastCornerSpeeds.push_back(spd);
                    fastCornerLatGs.push_back(lat);
                }
            }
        }
    }

    for (std::size_t b = 0; b < 5; ++b) {
        if (!binLatGs[b].empty()) {
            AeroSpeedBin sb{};
            sb.label = kBins[b].label;
            sb.centerSpeedKmh = kBins[b].center;
            sb.sampleCount = static_cast<uint32_t>(binLatGs[b].size());
            sb.meanUndersteerGradDeg = static_cast<float>(binSumUs[b] / static_cast<double>(sb.sampleCount));
            sb.peakLatG95 = Percentile(binLatGs[b], 0.95f);
            out.speedBins.push_back(std::move(sb));
        }
    }

    out.valid = true;
    out.lowSpeedUndersteerDeg = (lowCnt > 0) ? static_cast<float>(lowSumUs / static_cast<double>(lowCnt)) : 0.0f;
    out.highSpeedUndersteerDeg = (highCnt > 0) ? static_cast<float>(highSumUs / static_cast<double>(highCnt)) : out.lowSpeedUndersteerDeg;
    out.aeroBalanceShiftDeg = out.highSpeedUndersteerDeg - out.lowSpeedUndersteerDeg;
    out.fastCornerMinSpeedKmh = fastCornerSpeeds.empty() ? 0.0f : Percentile(fastCornerSpeeds, 0.15f);
    out.fastCornerPeakLatG95 = fastCornerLatGs.empty() ? 0.0f : Percentile(fastCornerLatGs, 0.95f);

    if (!midSpdStraightF.empty() && !hiSpdStraightF.empty()) {
        out.frontAeroSquatMm = Percentile(hiSpdStraightF, 0.50f) - Percentile(midSpdStraightF, 0.50f);
        out.rearAeroSquatMm = Percentile(hiSpdStraightR, 0.50f) - Percentile(midSpdStraightR, 0.50f);
        // More rear squat than front squat reduces dynamic rake at high speed
        out.highSpeedRakeShiftMm = out.frontAeroSquatMm - out.rearAeroSquatMm;
    }

    const auto fuelPlat = AnalyzeStintFuelAndPlatform(recording, unitSystem);

    // Recommendation strictly constrained to GR86 discrete wing angles: 5, 10, 15 deg
    if (highCnt >= 15 && out.aeroBalanceShiftDeg < -0.9f && out.currentWingDeg < 15) {
        out.recommendedWingDeg = (out.currentWingDeg <= 5) ? 10 : 15;
        out.verdict = en ? ("AERO INSTABILITY (>130 km/h): car is looser in fast corners than slow ones -> step Rear Wing up from " +
                            std::to_string(out.currentWingDeg) + " deg to " + std::to_string(out.recommendedWingDeg) + " deg.")
                         : ("INESTABILIDAD AERO (>130 km/h): el auto sobrevira mas en curva rapida que en lenta -> subir aleron trasero de " +
                            std::to_string(out.currentWingDeg) + " deg a " + std::to_string(out.recommendedWingDeg) + " deg.");
    } else if (highCnt >= 15 && out.aeroBalanceShiftDeg > 1.2f && out.currentWingDeg > 5) {
        out.recommendedWingDeg = (out.currentWingDeg >= 15) ? 10 : 5;
        out.verdict = en ? ("AERO UNDERSTEER (>130 km/h): excess rear load restricts fast-corner rotation and top speed -> drop Rear Wing from " +
                            std::to_string(out.currentWingDeg) + " deg to " + std::to_string(out.recommendedWingDeg) + " deg.")
                         : ("SUBVIRAJE AERO (>130 km/h): exceso de carga trasera frena la rotacion en rapida y resta punta -> bajar aleron de " +
                            std::to_string(out.currentWingDeg) + " deg a " + std::to_string(out.recommendedWingDeg) + " deg.");
    } else {
        out.verdict = en ? ("BALANCED AERO PLATFORM with Rear Wing at " + std::to_string(out.currentWingDeg) +
                            " deg (fast vs low-speed shift: " + std::to_string(out.aeroBalanceShiftDeg).substr(0, 5) + " deg).")
                         : ("BALANCE AERO EQUILIBRADO con aleron en " + std::to_string(out.currentWingDeg) +
                            " deg (diferencia curva rapida vs lenta: " + std::to_string(out.aeroBalanceShiftDeg).substr(0, 5) + " deg).");
    }

    {
        char n1[240]{};
        std::snprintf(n1, sizeof(n1),
                      en ? "Top speed: %.1f %s | Fast corner (>130 km/h) P95: %.2f G | Straight aero squat (>150 vs 100 km/h): Front %+.2f %s / Rear %+.2f %s."
                         : "Velocidad punta: %.1f %s | Curva rapida (>130 km/h) P95: %.2f G | Compresion aero recta (>150 vs 100 km/h): Del %+.2f %s / Tras %+.2f %s.",
                      SpeedKmhToDisplay(out.topSpeedKmh, unitSystem), SpeedUnitLabel(unitSystem),
                      out.fastCornerPeakLatG95,
                      LengthMmToDisplay(out.frontAeroSquatMm, unitSystem), LengthFineUnitLabel(unitSystem),
                      LengthMmToDisplay(out.rearAeroSquatMm, unitSystem), LengthFineUnitLabel(unitSystem));
        out.notes.emplace_back(n1);
    }
    if (fuelPlat.rakeDriftMm > 0.35f) {
        char n2[240]{};
        std::snprintf(n2, sizeof(n2),
                      en ? "Fuel-Aero Coupling: dynamic rake rises %+.2f %s as the rear tank empties -> shifts aero balance forward late in stint (validate high-speed stability low on fuel)."
                         : "Acoplamiento Combustible-Aero: el rake dinamico sube %+.2f %s durante el stint al vaciarse el tanque trasero -> desplaza carga aero hacia adelante en las ultimas vueltas (valida estabilidad en rapida con poco combustible).",
                      LengthMmToDisplay(fuelPlat.rakeDriftMm, unitSystem), LengthFineUnitLabel(unitSystem));
        out.notes.emplace_back(n2);
    }

    return out;
}

AeroWingSweepResult AnalyzeAeroWingSweep(const std::vector<TelemetryRecording>& runs,
                                         const std::vector<std::string>& labels,
                                         UnitSystem unitSystem) {
    AeroWingSweepResult out{};
    const bool en = IsEnglishActive();
    if (runs.empty()) {
        out.verdict = Tr("Carga 2 o 3 archivos .ibt con distintos angulos de aleron (5, 10, 15 deg) para medir velocidad punta vs agarre en rapida.",
                         "Load 2 or 3 .ibt files with different wing angles (5, 10, 15 deg) to measure top speed vs high-speed grip.");
        return out;
    }

    float minTemp = std::numeric_limits<float>::max();
    float maxTemp = std::numeric_limits<float>::lowest();

    for (std::size_t idx = 0; idx < runs.size(); ++idx) {
        const auto& rec = runs[idx];
        const StintValidationResult stint = ValidateStintLaps(rec.laps);
        const LapTelemetryData* bestLap = PickBestReferenceLap(rec, stint);
        if (!bestLap) continue;

        const AeroLabResult aero = AnalyzeStintAerodynamics(rec, unitSystem);
        const StintFuelAndPlatformResult fuel = AnalyzeStintFuelAndPlatform(rec, unitSystem);

        AeroWingSweepRunSummary rs{};
        rs.wingAngleDeg = aero.currentWingDeg;
        rs.label = (idx < labels.size() && !labels[idx].empty())
                       ? labels[idx]
                       : ((en ? "Wing " : "Ala ") + std::to_string(rs.wingAngleDeg) + " deg");
        rs.trackTempC = rec.metadata.track.trackTempC;
        rs.bestLapSec = (stint.bestLapTimeSec > 1.0f) ? stint.bestLapTimeSec : bestLap->lapTimeSeconds;
        rs.topSpeedKmh = aero.topSpeedKmh;
        rs.fastCornerMinSpeedKmh = aero.fastCornerMinSpeedKmh;
        rs.fastCornerPeakLatG95 = aero.fastCornerPeakLatG95;
        rs.highSpeedUndersteerDeg = aero.highSpeedUndersteerDeg;
        rs.aeroBalanceShiftDeg = aero.aeroBalanceShiftDeg;
        rs.rearAeroSquatMm = aero.rearAeroSquatMm;
        rs.fuelBurnPerLapL = fuel.fuelBurnPerLapL;

        minTemp = std::min(minTemp, rs.trackTempC);
        maxTemp = std::max(maxTemp, rs.trackTempC);
        out.runs.push_back(std::move(rs));
    }

    if (out.runs.empty()) {
        out.verdict = Tr("No se encontraron vueltas validas en los archivos .ibt del barrido aero.",
                         "No valid laps found in the aero sweep .ibt files.");
        return out;
    }

    std::sort(out.runs.begin(), out.runs.end(),
              [](const AeroWingSweepRunSummary& a, const AeroWingSweepRunSummary& b) {
                  return a.wingAngleDeg < b.wingAngleDeg;
              });

    if (out.runs.size() >= 2 && (maxTemp - minTemp) > 3.0f) {
        char wBuf[160]{};
        std::snprintf(wBuf, sizeof(wBuf),
                      en ? "Warning: track temperature varies %.1f C across aero runs (use fixed Static Sky)."
                         : "Advertencia: temperatura de pista varia %.1f C entre tandas aero (usa Static Sky fijo).",
                      maxTemp - minTemp);
        out.warnings.emplace_back(wBuf);
    }

    float bestTime = std::numeric_limits<float>::max();
    for (int i = 0; i < static_cast<int>(out.runs.size()); ++i) {
        if (out.runs[static_cast<std::size_t>(i)].bestLapSec > 1.0f &&
            out.runs[static_cast<std::size_t>(i)].bestLapSec < bestTime) {
            bestTime = out.runs[static_cast<std::size_t>(i)].bestLapSec;
            out.bestRunIndex = i;
        }
    }
    if (out.bestRunIndex < 0) out.bestRunIndex = 0;
    out.valid = true;

    const auto& win = out.runs[static_cast<std::size_t>(out.bestRunIndex)];
    char vBuf[320]{};
    std::snprintf(vBuf, sizeof(vBuf),
                  en ? "Best Measured Wing: %d deg (%s) -> Lap %s | Top Speed %.1f %s | Fast Grip P95 %.2f G | Aero Shift %+.2f deg."
                     : "Mejor aleron medido: %d deg (%s) -> Vuelta %s | Punta %.1f %s | Agarre rapida P95 %.2f G | Shift Aero %+.2f deg.",
                  win.wingAngleDeg, win.label.c_str(),
                  FormatLapTimeMmSsMs(win.bestLapSec).c_str(),
                  SpeedKmhToDisplay(win.topSpeedKmh, unitSystem), SpeedUnitLabel(unitSystem),
                  win.fastCornerPeakLatG95, win.aeroBalanceShiftDeg);
    out.verdict = vBuf;
    return out;
}

} // namespace rb
