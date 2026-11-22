#include "analysis/math_channels.hpp"

#include <algorithm>
#include <cmath>

namespace rb {
namespace {

constexpr float kDegToRad = 0.0174532925f;
constexpr float kRadToDeg = 57.2957795f;
constexpr float kSteeringRatio = 13.0f; // Approximate Toyota GR86 steering rack ratio

void ComputeCornerHistogram(const std::vector<float>& velMmS, DamperHistogramCorner& out) {
    out = DamperHistogramCorner{};
    const float binWidth = (kDamperHistMaxMmS - kDamperHistMinMmS) / static_cast<float>(kDamperHistogramBins);

    for (std::size_t b = 0; b < kDamperHistogramBins; ++b) {
        out.binCentersMmS[b] = kDamperHistMinMmS + (static_cast<float>(b) + 0.5f) * binWidth;
    }

    if (velMmS.empty()) return;

    std::size_t lowBump = 0;
    std::size_t lowRebound = 0;
    std::size_t highBump = 0;
    std::size_t highRebound = 0;
    std::size_t validCount = 0;

    for (float rawV : velMmS) {
        const float v = FiniteOr(rawV, 0.0f);
        ++validCount;

        if (v >= 0.0f) {
            if (v <= kLowSpeedThresholdMmS) ++lowBump;
            else ++highBump;
        } else {
            if (v >= -kLowSpeedThresholdMmS) ++lowRebound;
            else ++highRebound;
        }

        const float clamped = std::clamp(v, kDamperHistMinMmS, kDamperHistMaxMmS - 1e-4f);
        const std::size_t bin = static_cast<std::size_t>((clamped - kDamperHistMinMmS) / binWidth);
        if (bin < kDamperHistogramBins) {
            out.pctTime[bin] += 1.0f;
        }
    }

    const float denom = static_cast<float>(validCount);
    for (float& count : out.pctTime) {
        count = SafeDivide(count * 100.0f, denom, 0.0f);
    }

    out.lowSpeedBumpPct = SafeDivide(static_cast<float>(lowBump) * 100.0f, denom, 0.0f);
    out.lowSpeedReboundPct = SafeDivide(static_cast<float>(lowRebound) * 100.0f, denom, 0.0f);
    out.highSpeedBumpPct = SafeDivide(static_cast<float>(highBump) * 100.0f, denom, 0.0f);
    out.highSpeedReboundPct = SafeDivide(static_cast<float>(highRebound) * 100.0f, denom, 0.0f);

    const float lowTotal = out.lowSpeedBumpPct + out.lowSpeedReboundPct;
    out.lowSpeedAsymmetryRatio = SafeDivide(out.lowSpeedBumpPct - out.lowSpeedReboundPct, lowTotal, 0.0f);
}

} // namespace

MathChannelsData ComputeMathChannels(const LapTelemetryData& lap,
                                     const gr86::GarageSetup& setup) {
    MathChannelsData out{};
    const std::size_t n = lap.size();
    if (n == 0) return out;

    out.frontLeftBumpstopDeflMm.resize(n, 0.0f);
    out.frontRightBumpstopDeflMm.resize(n, 0.0f);
    out.slipAngleDeg.resize(n, 0.0f);
    out.trackMapX.resize(n, 0.0f);
    out.trackMapY.resize(n, 0.0f);

    // BumpstopGap heuristic: free travel derived from setup's front bump rubber length.
    // On GR86, higher bump rubber length leaves less free damper travel before engagement.
    const float bumpstopGapMm = std::max(5.0f, 40.0f - setup.frontBumpRubberLengthMm);
    std::size_t bumpstopSamples = 0;

    double headingRad = 0.0;
    double x = 0.0;
    double y = 0.0;

    for (std::size_t i = 0; i < n; ++i) {
        const float flDefl = FiniteOr(i < lap.flShockDeflMm.size() ? lap.flShockDeflMm[i] : 0.0f);
        const float frDefl = FiniteOr(i < lap.frShockDeflMm.size() ? lap.frShockDeflMm[i] : 0.0f);

        const float flPen = flDefl - bumpstopGapMm;
        const float frPen = frDefl - bumpstopGapMm;
        out.frontLeftBumpstopDeflMm[i] = flPen;
        out.frontRightBumpstopDeflMm[i] = frPen;

        const float maxPair = std::max(flPen, frPen);
        if (maxPair > 0.0f) {
            ++bumpstopSamples;
            out.maxFrontBumpstopPenetrationMm = std::max(out.maxFrontBumpstopPenetrationMm, maxPair);
        }

        // Front slip angle approximation: steerRoadRad - atan2(Vy + Lf*yaw, max(Vx, 1.0))
        const float vx = std::max(1.0f, std::fabs(FiniteOr(i < lap.velocityXMs.size() ? lap.velocityXMs[i] : 0.0f,
                                                           lap.speedKmh[i] / 3.6f)));
        const float vy = FiniteOr(i < lap.velocityYMs.size() ? lap.velocityYMs[i] : 0.0f);
        const float yaw = FiniteOr(i < lap.yawRateRadS.size() ? lap.yawRateRadS[i] : 0.0f);
        const float steerRoadRad = FiniteOr(i < lap.steerAngleDeg.size() ? lap.steerAngleDeg[i] : 0.0f) * kDegToRad / kSteeringRatio;

        const float lf = gr86::kWheelbaseMeters * 0.47f;
        const float velAngleRad = std::atan2(vy + lf * yaw, vx);
        const float slipRad = steerRoadRad - velAngleRad;
        out.slipAngleDeg[i] = std::isfinite(slipRad) ? (slipRad * kRadToDeg) : 0.0f;

        // 2D Track Map integration
        if (i > 0) {
            const float dt = std::clamp(FiniteOr(lap.sampleTimeSec[i] - lap.sampleTimeSec[i - 1], 1.0f / 60.0f), 0.0f, 0.25f);
            const double vMs = static_cast<double>(std::max(0.0f, FiniteOr(lap.speedKmh[i]) / 3.6f));
            headingRad += static_cast<double>(yaw) * static_cast<double>(dt);
            x += vMs * std::cos(headingRad) * static_cast<double>(dt);
            y += vMs * std::sin(headingRad) * static_cast<double>(dt);
        }
        out.trackMapX[i] = static_cast<float>(x);
        out.trackMapY[i] = static_cast<float>(y);
    }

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

    out.bumpstopContactPctOfLap = SafeDivide(static_cast<float>(bumpstopSamples) * 100.0f,
                                             static_cast<float>(n), 0.0f);

    ComputeCornerHistogram(lap.flShockVelMmS, out.damperHistograms[0]);
    ComputeCornerHistogram(lap.frShockVelMmS, out.damperHistograms[1]);
    ComputeCornerHistogram(lap.rlShockVelMmS, out.damperHistograms[2]);
    ComputeCornerHistogram(lap.rrShockVelMmS, out.damperHistograms[3]);

    return out;
}

float EstimateFrictionCircleRadiusG(const LapTelemetryData& lap) noexcept {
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
