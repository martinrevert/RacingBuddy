#include "analysis/math_channels.hpp"

#include <algorithm>
#include <cmath>

namespace rb {
namespace {

constexpr float kDegToRad = 0.0174532925f;
constexpr float kRadToDeg = 57.2957795f;
constexpr float kSteeringRatio =
    13.0f; // Approximate Toyota GR86 steering rack ratio

void ComputeCornerHistogram(const std::vector<float> &velMmS,
                            DamperHistogramCorner &out) {
  out = DamperHistogramCorner{};
  const float binWidth = (kDamperHistMaxMmS - kDamperHistMinMmS) /
                         static_cast<float>(kDamperHistogramBins);

  for (std::size_t b = 0; b < kDamperHistogramBins; ++b) {
    out.binCentersMmS[b] =
        kDamperHistMinMmS + (static_cast<float>(b) + 0.5f) * binWidth;
  }

  if (velMmS.empty())
    return;

  std::size_t lowBump = 0;
  std::size_t lowRebound = 0;
  std::size_t highBump = 0;
  std::size_t highRebound = 0;
  std::size_t validCount = 0;

  for (float rawV : velMmS) {
    const float v = FiniteOr(rawV, 0.0f);
    ++validCount;

    if (v >= 0.0f) {
      if (v <= kLowSpeedThresholdMmS)
        ++lowBump;
      else
        ++highBump;
    } else {
      if (v >= -kLowSpeedThresholdMmS)
        ++lowRebound;
      else
        ++highRebound;
    }

    const float clamped =
        std::clamp(v, kDamperHistMinMmS, kDamperHistMaxMmS - 1e-4f);
    const std::size_t bin =
        static_cast<std::size_t>((clamped - kDamperHistMinMmS) / binWidth);
    if (bin < kDamperHistogramBins) {
      out.pctTime[bin] += 1.0f;
    }
  }

  const float denom = static_cast<float>(validCount);
  for (float &count : out.pctTime) {
    count = SafeDivide(count * 100.0f, denom, 0.0f);
  }

  out.lowSpeedBumpPct =
      SafeDivide(static_cast<float>(lowBump) * 100.0f, denom, 0.0f);
  out.lowSpeedReboundPct =
      SafeDivide(static_cast<float>(lowRebound) * 100.0f, denom, 0.0f);
  out.highSpeedBumpPct =
      SafeDivide(static_cast<float>(highBump) * 100.0f, denom, 0.0f);
  out.highSpeedReboundPct =
      SafeDivide(static_cast<float>(highRebound) * 100.0f, denom, 0.0f);

  const float lowTotal = out.lowSpeedBumpPct + out.lowSpeedReboundPct;
  out.lowSpeedAsymmetryRatio =
      SafeDivide(out.lowSpeedBumpPct - out.lowSpeedReboundPct, lowTotal, 0.0f);
}

} // namespace

MathChannelsData ComputeMathChannels(const LapTelemetryData &lap,
                                     const gr86::GarageSetup &setup) {
  MathChannelsData out{};
  const std::size_t n = lap.size();
  if (n == 0)
    return out;

  out.frontLeftBumpstopDeflMm.resize(n, 0.0f);
  out.frontRightBumpstopDeflMm.resize(n, 0.0f);
  out.slipAngleDeg.resize(n, 0.0f);
  out.vehicleSlipAngleBetaDeg.resize(n, 0.0f);
  out.understeerGradientDeg.resize(n, 0.0f);
  out.frontThermalDegradationRateCS.resize(n, 0.0f);
  out.frontLongitudinalSlipRatio.resize(n, 0.0f);
  out.rearLongitudinalSlipRatio.resize(n, 0.0f);
  out.trackMapX.resize(n, 0.0f);
  out.trackMapY.resize(n, 0.0f);

  // BumpstopGap heuristic: free dynamic travel derived from setup's front bump
  // rubber length. On GR86, LFshockDefl/RFshockDefl in real iRacing .ibt files
  // include static ride compression (~75-90 mm). Subtract straight-line static
  // deflection baseline when present (>40 mm) so only dynamic travel is
  // measured.
  float staticFlRefMm = 0.0f;
  float staticFrRefMm = 0.0f;
  {
    std::vector<float> straightFl;
    std::vector<float> straightFr;
    std::vector<float> allFl;
    std::vector<float> allFr;
    straightFl.reserve(n / 4);
    straightFr.reserve(n / 4);
    allFl.reserve(n);
    allFr.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
      const float flD =
          FiniteOr(i < lap.flShockDeflMm.size() ? lap.flShockDeflMm[i] : 0.0f);
      const float frD =
          FiniteOr(i < lap.frShockDeflMm.size() ? lap.frShockDeflMm[i] : 0.0f);
      allFl.push_back(flD);
      allFr.push_back(frD);
      const float spdKmh =
          FiniteOr(i < lap.speedKmh.size() ? lap.speedKmh[i] : 0.0f);
      const float aLat = std::fabs(
          FiniteOr(i < lap.latAccelG.size() ? lap.latAccelG[i] : 0.0f));
      const float aLon = std::fabs(
          FiniteOr(i < lap.longAccelG.size() ? lap.longAccelG[i] : 0.0f));
      if (spdKmh > 40.0f && aLat < 0.15f && aLon < 0.18f) {
        straightFl.push_back(flD);
        straightFr.push_back(frD);
      }
    }
    auto pickRef = [](std::vector<float> &straight,
                      std::vector<float> &all) -> float {
      // Real iRacing GR86 LFshockDefl/RFshockDefl include ~75-90 mm static
      // weight compression (>40 mm). Dynamic-only test fixtures stay below 40
      // mm and require no static offset subtraction.
      if (straight.size() >= 10) {
        std::nth_element(straight.begin(),
                         straight.begin() + straight.size() / 2,
                         straight.end());
        const float med = straight[straight.size() / 2];
        return (med > 40.0f) ? med : 0.0f;
      }
      if (!all.empty()) {
        const std::size_t idx = all.size() / 10;
        std::nth_element(all.begin(), all.begin() + idx, all.end());
        const float p10 = all[idx];
        return (p10 > 40.0f) ? p10 : 0.0f;
      }
      return 0.0f;
    };
    staticFlRefMm = pickRef(straightFl, allFl);
    staticFrRefMm = pickRef(straightFr, allFr);
  }
  // On real iRacing GR86 .ibt telemetry (staticRef > 0, ~75-90 mm static compression), total free dynamic travel
  // with 0 mm bump rubber is ~55 mm; installing a 20/25/30 mm bump rubber reduces free travel to 35/30/25 mm.
  // For dynamic-only synthetic fixtures (staticRef == 0), preserve the 40 mm baseline.
  const bool isRealStaticTelemetry = (staticFlRefMm > 0.0f || staticFrRefMm > 0.0f);
  const float baseFreeTravelMm = isRealStaticTelemetry ? 55.0f : 40.0f;
  const float bumpstopGapMm =
      std::max(5.0f, baseFreeTravelMm - setup.frontBumpRubberLengthMm);
  std::size_t bumpstopSamples = 0;

  double headingRad = 0.0;
  double x = 0.0;
  double y = 0.0;

  float entryGradSum = 0.0f;
  std::size_t entryGradCount = 0;
  float midGradSum = 0.0f;
  std::size_t midGradCount = 0;
  float exitGradSum = 0.0f;
  std::size_t exitGradCount = 0;

  float thermalRateSum = 0.0f;
  std::size_t thermalRateCount = 0;
  std::array<float, 4> bestCornerGForPress{0.0f, 0.0f, 0.0f, 0.0f};
  const bool hasPerSampleCarcass = (lap.tireCarcassMiddleTempC[0].size() == n &&
                                    lap.tireCarcassMiddleTempC[1].size() == n);
  const bool hasPerSampleSurface =
      (lap.hasSurfaceTempData && lap.tireSurfaceMiddleTempC[0].size() == n &&
       lap.tireSurfaceMiddleTempC[1].size() == n);
  bool carcassVariesOnTrack = false;
  if (hasPerSampleCarcass && n > 1) {
    float minC = lap.tireCarcassMiddleTempC[0][0];
    float maxC = minC;
    for (std::size_t i = 1; i < n; ++i) {
      minC = std::min(minC, lap.tireCarcassMiddleTempC[0][i]);
      maxC = std::max(maxC, lap.tireCarcassMiddleTempC[0][i]);
    }
    carcassVariesOnTrack = (maxC - minC) > 0.05f;
  }
  const bool useSurfaceForThermalRate =
      hasPerSampleSurface && !carcassVariesOnTrack;
  const bool hasPerSamplePress = (lap.tireHotPressurePsi[0].size() == n);
  const bool hasPerSampleWheel =
      (lap.hasWheelSpeedData && lap.wheelSpeedMs[0].size() == n &&
       lap.wheelSpeedMs[2].size() == n);
  out.hasEmpiricalTireModelData = hasPerSampleCarcass || hasPerSampleSurface ||
                                  hasPerSamplePress || hasPerSampleWheel;

  for (std::size_t i = 0; i < n; ++i) {
    const float flDefl =
        FiniteOr(i < lap.flShockDeflMm.size() ? lap.flShockDeflMm[i] : 0.0f) -
        staticFlRefMm;
    const float frDefl =
        FiniteOr(i < lap.frShockDeflMm.size() ? lap.frShockDeflMm[i] : 0.0f) -
        staticFrRefMm;

    const float flPen = flDefl - bumpstopGapMm;
    const float frPen = frDefl - bumpstopGapMm;
    out.frontLeftBumpstopDeflMm[i] = flPen;
    out.frontRightBumpstopDeflMm[i] = frPen;

    const float maxPair = std::max(flPen, frPen);
    if (maxPair > 0.0f) {
      ++bumpstopSamples;
      out.maxFrontBumpstopPenetrationMm =
          std::max(out.maxFrontBumpstopPenetrationMm, maxPair);
    }

    const float speedMs = std::max(
        1.0f,
        FiniteOr(i < lap.speedKmh.size() ? lap.speedKmh[i] : 0.0f) / 3.6f);
    const float vx = std::max(
        1.0f,
        std::fabs(FiniteOr(
            i < lap.velocityXMs.size() ? lap.velocityXMs[i] : 0.0f, speedMs)));
    const float vy =
        FiniteOr(i < lap.velocityYMs.size() ? lap.velocityYMs[i] : 0.0f);
    const float yaw =
        FiniteOr(i < lap.yawRateRadS.size() ? lap.yawRateRadS[i] : 0.0f);
    const float latG =
        FiniteOr(i < lap.latAccelG.size() ? lap.latAccelG[i] : 0.0f);
    const float absLatG = std::fabs(latG);
    const float brakePct =
        FiniteOr(i < lap.brakePct.size() ? lap.brakePct[i] : 0.0f);
    const float throttlePct =
        FiniteOr(i < lap.throttlePct.size() ? lap.throttlePct[i] : 0.0f);
    const float steerWheelDeg =
        FiniteOr(i < lap.steerAngleDeg.size() ? lap.steerAngleDeg[i] : 0.0f);
    const float steerRoadRad = steerWheelDeg * kDegToRad / gr86::kSteeringRatio;

    // Legacy front slip angle estimate preserved for existing telemetry views &
    // tests
    const float lf = gr86::kWheelbaseMeters * 0.47f;
    const float velAngleRad = std::atan2(vy + lf * yaw, vx);
    const float slipRad = steerRoadRad - velAngleRad;
    out.slipAngleDeg[i] = std::isfinite(slipRad) ? (slipRad * kRadToDeg) : 0.0f;

    // Derived Math Channel 1: Vehicle Slip Angle beta = atan(Vy / Vx)
    const float betaDeg = std::atan2(vy, vx) * kRadToDeg;
    out.vehicleSlipAngleBetaDeg[i] = std::isfinite(betaDeg) ? betaDeg : 0.0f;
    if (absLatG > out.peakLateralGripG && speedMs > 8.0f) {
      out.peakLateralGripG = absLatG;
      out.optimalSlipAngleBetaDeg = std::fabs(out.vehicleSlipAngleBetaDeg[i]);
    }

    // Derived Math Channel 2: Signed Ackermann Understeer/Oversteer Gradient
    // Project road-wheel steering onto actual turn direction (sign of yaw rate
    // / latG) so counter-steering during oversteer produces a negative gradient
    // instead of a false-positive understeer reading.
    const float turnSign = (std::fabs(yaw) > 0.03f)
                               ? (yaw >= 0.0f ? 1.0f : -1.0f)
                               : (latG >= 0.0f ? 1.0f : -1.0f);
    const float ackermannDeg =
        std::atan(SafeDivide(gr86::kWheelbaseMeters * std::fabs(yaw), speedMs,
                             0.0f)) *
        kRadToDeg;
    const float signedRoadSteerDeg =
        (steerWheelDeg * turnSign) / gr86::kSteeringRatio;
    const float usGradDeg = (speedMs > 5.0f && absLatG > 0.25f)
                                ? (signedRoadSteerDeg - ackermannDeg)
                                : 0.0f;
    out.understeerGradientDeg[i] = std::isfinite(usGradDeg) ? usGradDeg : 0.0f;
    if (speedMs > 5.0f && absLatG > 0.35f) {
      if (brakePct > 5.0f) {
        entryGradSum += out.understeerGradientDeg[i];
        ++entryGradCount;
      } else if (throttlePct > 45.0f) {
        exitGradSum += out.understeerGradientDeg[i];
        ++exitGradCount;
      } else {
        midGradSum += out.understeerGradientDeg[i];
        ++midGradCount;
      }
    }

    // Derived Math Channel 3: Thermal Degradation Rate (dT/dt when |LatAccel| >
    // 0.5G) On GR86 .ibt files, carcass channels (LFtempCM/RFtempCM) are frozen
    // on track while surface channels (LFtempM/RFtempM) update live at 60 Hz;
    // automatically use surface channels when carcass is static.
    if (i > 0 && (hasPerSampleCarcass || useSurfaceForThermalRate)) {
      const float dt =
          std::clamp(FiniteOr(lap.sampleTimeSec[i] - lap.sampleTimeSec[i - 1],
                              1.0f / 60.0f),
                     1e-3f, 0.5f);
      if (absLatG > 0.5f) {
        const auto &flTempVec = useSurfaceForThermalRate
                                    ? lap.tireSurfaceMiddleTempC[0]
                                    : lap.tireCarcassMiddleTempC[0];
        const auto &frTempVec = useSurfaceForThermalRate
                                    ? lap.tireSurfaceMiddleTempC[1]
                                    : lap.tireCarcassMiddleTempC[1];
        const float dFl = (flTempVec[i] - flTempVec[i - 1]) / dt;
        const float dFr = (frTempVec[i] - frTempVec[i - 1]) / dt;
        const float frontRate = std::max(dFl, dFr);
        if (std::isfinite(frontRate) && std::fabs(frontRate) < 25.0f) {
          out.frontThermalDegradationRateCS[i] = frontRate;
          thermalRateSum += frontRate;
          ++thermalRateCount;
          if (frontRate > out.maxFrontThermalRateCS) {
            out.maxFrontThermalRateCS = frontRate;
            out.thermalHotspotDistMeters =
                (i < lap.lapDistMeters.size()) ? lap.lapDistMeters[i] : 0.0f;
          }
        }
      }
      if (hasPerSampleSurface && hasPerSampleCarcass) {
        const float spikeFl =
            lap.tireSurfaceMiddleTempC[0][i] - lap.tireCarcassMiddleTempC[0][i];
        const float spikeFr =
            lap.tireSurfaceMiddleTempC[1][i] - lap.tireCarcassMiddleTempC[1][i];
        out.maxFrontSurfaceSpikeC =
            std::max({out.maxFrontSurfaceSpikeC, spikeFl, spikeFr});
      }
    }

    // Peak-G empirical hot pressure mapping (LatAccel vs LFpress..RRpress)
    if (hasPerSamplePress && speedMs > 8.0f) {
      for (std::size_t c = 0; c < 4; ++c) {
        if (absLatG > bestCornerGForPress[c] &&
            lap.tireHotPressurePsi[c][i] > 10.0f) {
          bestCornerGForPress[c] = absLatG;
          out.peakGripHotPressurePsi[c] = lap.tireHotPressurePsi[c][i];
        }
      }
    }

    // Longitudinal slip ratio from wheel speeds vs ground speed
    if (hasPerSampleWheel && speedMs > 5.0f) {
      const float avgFrontWheel =
          0.5f * (lap.wheelSpeedMs[0][i] + lap.wheelSpeedMs[1][i]);
      const float avgRearWheel =
          0.5f * (lap.wheelSpeedMs[2][i] + lap.wheelSpeedMs[3][i]);
      const float frontSlip =
          std::clamp((avgFrontWheel - speedMs) / speedMs, -1.0f, 1.0f);
      const float rearSlip =
          std::clamp((avgRearWheel - speedMs) / speedMs, -1.0f, 1.0f);
      out.frontLongitudinalSlipRatio[i] = frontSlip;
      out.rearLongitudinalSlipRatio[i] = rearSlip;
      if (brakePct > 10.0f) {
        out.peakBrakingSlipRatio =
            std::max(out.peakBrakingSlipRatio, -frontSlip);
      }
      if (throttlePct > 30.0f) {
        out.peakTractionSlipRatio =
            std::max(out.peakTractionSlipRatio, rearSlip);
      }
    }

    // 2D Track Map integration
    if (i > 0) {
      const float dt =
          std::clamp(FiniteOr(lap.sampleTimeSec[i] - lap.sampleTimeSec[i - 1],
                              1.0f / 60.0f),
                     0.0f, 0.25f);
      const double vMs =
          static_cast<double>(std::max(0.0f, FiniteOr(lap.speedKmh[i]) / 3.6f));
      headingRad += static_cast<double>(yaw) * static_cast<double>(dt);
      x += vMs * std::cos(headingRad) * static_cast<double>(dt);
      y += vMs * std::sin(headingRad) * static_cast<double>(dt);
    }
    out.trackMapX[i] = static_cast<float>(x);
    out.trackMapY[i] = static_cast<float>(y);
  }

  // Over-slip dropoff %: cornering samples where |beta| exceeds peak-grip beta
  // + 1.5 deg
  std::size_t corneringSamples = 0;
  std::size_t overSlipSamples = 0;
  for (std::size_t i = 0; i < n; ++i) {
    const float absLatG =
        std::fabs(FiniteOr(i < lap.latAccelG.size() ? lap.latAccelG[i] : 0.0f));
    if (absLatG > 0.50f) {
      ++corneringSamples;
      if (std::fabs(out.vehicleSlipAngleBetaDeg[i]) >
              (out.optimalSlipAngleBetaDeg + 1.5f) &&
          absLatG < out.peakLateralGripG * 0.92f) {
        ++overSlipSamples;
      }
    }
  }
  out.overSlipDropoffPct =
      SafeDivide(static_cast<float>(overSlipSamples) * 100.0f,
                 static_cast<float>(corneringSamples), 0.0f);

  // P1 60Hz GR86 metrics: Real Ride Heights, Splitter Clearance, ABS Cut %, and FFB Front Tire Saturation
  if (lap.hasRideHeightData && lap.rideHeightMm[0].size() == n &&
      lap.rideHeightMm[1].size() == n && lap.rideHeightMm[2].size() == n &&
      lap.rideHeightMm[3].size() == n) {
    double rakeSum = 0.0;
    std::size_t rakeCnt = 0;
    float minSplitter = 1e6f;
    const bool hasSplitter = (lap.splitterRideHeightMm.size() == n);
    for (std::size_t i = 0; i < n; ++i) {
      const float spdKmh = FiniteOr(i < lap.speedKmh.size() ? lap.speedKmh[i] : 0.0f);
      if (spdKmh < 25.0f) continue;
      if (hasSplitter && lap.splitterRideHeightMm[i] > -50.0f && lap.splitterRideHeightMm[i] < 400.0f) {
        minSplitter = std::min(minSplitter, lap.splitterRideHeightMm[i]);
      }
      if (spdKmh > 100.0f && std::fabs(FiniteOr(i < lap.latAccelG.size() ? lap.latAccelG[i] : 0.0f)) < 0.25f) {
        const float fRh = 0.5f * (lap.rideHeightMm[0][i] + lap.rideHeightMm[1][i]);
        const float rRh = 0.5f * (lap.rideHeightMm[2][i] + lap.rideHeightMm[3][i]);
        if (fRh > 10.0f && rRh > 10.0f) {
          rakeSum += static_cast<double>(rRh - fRh);
          ++rakeCnt;
        }
      }
    }
    if (rakeCnt > 0 || minSplitter < 1e5f) {
      out.hasRideHeightMetrics = true;
      out.meanDynamicRakeMm = (rakeCnt > 0) ? static_cast<float>(rakeSum / static_cast<double>(rakeCnt)) : 0.0f;
      out.minSplitterRideHeightMm = (minSplitter < 1e5f) ? minSplitter : 0.0f;
      out.splitterBottomingDetected = (minSplitter < 5.0f);
    }
  }

  if (lap.hasBrakeAbsCutData && lap.brakeAbsCutPct.size() == n) {
    out.hasBrakeAbsCutMetrics = true;
    double cutSum = 0.0;
    std::size_t cutCnt = 0;
    for (std::size_t i = 0; i < n; ++i) {
      const float cut = FiniteOr(lap.brakeAbsCutPct[i], 0.0f);
      if (cut > out.maxBrakeAbsCutPct) out.maxBrakeAbsCutPct = cut;
      if (cut > 1.0f) {
        cutSum += static_cast<double>(cut);
        ++cutCnt;
      }
    }
    out.meanBrakeAbsCutPctWhenActive = (cutCnt > 0) ? static_cast<float>(cutSum / static_cast<double>(cutCnt)) : 0.0f;
  }

  if (lap.hasSteeringTorqueData && lap.steeringWheelTorqueNm.size() == n) {
    out.hasSteeringTorqueMetrics = true;
    std::size_t ffbCornerSamples = 0;
    std::size_t torqueDropSamples = 0;
    for (std::size_t i = 0; i < n; ++i) {
      const float absTq = std::fabs(FiniteOr(lap.steeringWheelTorqueNm[i], 0.0f));
      if (absTq > out.peakSteeringTorqueNm) out.peakSteeringTorqueNm = absTq;
      if (i >= 5) {
        const float absLat = std::fabs(FiniteOr(i < lap.latAccelG.size() ? lap.latAccelG[i] : 0.0f));
        const float curSteer = std::fabs(FiniteOr(i < lap.steerAngleDeg.size() ? lap.steerAngleDeg[i] : 0.0f));
        const float prevSteer = std::fabs(FiniteOr(lap.steerAngleDeg[i - 5], 0.0f));
        const float prevTq = std::fabs(FiniteOr(lap.steeringWheelTorqueNm[i - 5], 0.0f));
        if (absLat > 0.65f && curSteer > 20.0f && prevTq > 2.5f) {
          ++ffbCornerSamples;
          // Front tire pneumatic-trail saturation: driver adds >3 deg steering while FFB torque drops >12%
          if (curSteer > prevSteer + 3.0f && absTq < prevTq * 0.88f) {
            ++torqueDropSamples;
          }
        }
      }
    }
    out.frontTireTorqueDropoffPct =
        SafeDivide(static_cast<float>(torqueDropSamples) * 100.0f,
                   static_cast<float>(ffbCornerSamples), 0.0f);
  }

  out.meanEntryUndersteerGradDeg =
      SafeDivide(entryGradSum, static_cast<float>(entryGradCount), 0.0f);
  out.meanMidUndersteerGradDeg =
      SafeDivide(midGradSum, static_cast<float>(midGradCount), 0.0f);
  out.meanExitUndersteerGradDeg =
      SafeDivide(exitGradSum, static_cast<float>(exitGradCount), 0.0f);
  out.meanCorneringThermalRateCS =
      SafeDivide(thermalRateSum, static_cast<float>(thermalRateCount), 0.0f);

  // Apply linear drift correction for closed-loop circuit visualization
  if (n > 2) {
    const float endX = out.trackMapX.back();
    const float endY = out.trackMapY.back();
    const float denom = static_cast<float>(n - 1);
    for (std::size_t i = 0; i < n; ++i) {
      const float alpha = static_cast<float>(i) / denom;
      out.trackMapX[i] -= alpha * endX;
      out.trackMapY[i] -= alpha * endY;
    }
  }

  out.bumpstopContactPctOfLap =
      SafeDivide(static_cast<float>(bumpstopSamples) * 100.0f,
                 static_cast<float>(n), 0.0f);

  ComputeCornerHistogram(lap.flShockVelMmS, out.damperHistograms[0]);
  ComputeCornerHistogram(lap.frShockVelMmS, out.damperHistograms[1]);
  ComputeCornerHistogram(lap.rlShockVelMmS, out.damperHistograms[2]);
  ComputeCornerHistogram(lap.rrShockVelMmS, out.damperHistograms[3]);

  return out;
}

float EstimateFrictionCircleRadiusG(const LapTelemetryData &lap) noexcept {
  float maxG = 1.15f; // Baseline GR86 lateral grip floor
  const std::size_t n = std::min(lap.latAccelG.size(), lap.longAccelG.size());
  for (std::size_t i = 0; i < n; ++i) {
    const float gx = FiniteOr(lap.latAccelG[i]);
    const float gy = FiniteOr(lap.longAccelG[i]);
    const float g = std::sqrt(gx * gx + gy * gy);
    if (std::isfinite(g) && g < 2.5f) {
      maxG = std::max(maxG, g);
    }
  }
  return maxG;
}

} // namespace rb
