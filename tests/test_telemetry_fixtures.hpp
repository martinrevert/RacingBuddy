#pragma once

#include "core/ibt_reader.hpp"
#include "core/session_info_parser.hpp"
#include "core/telemetry_source.hpp"
#include "core/telemetry_types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace rb::test_fixtures {

enum class FixtureProfile : uint8_t {
    CleanReferenceLap = 0,
    AbsAbuseAndLateBrakeLap = 1,
    TwoStageBrakeAndNoTrailBrakeLap = 2,
    FrontBumpstopContactLap = 3,
    QualifyingStint3Laps = 4,
    EnduranceStint12Laps = 5
};

namespace detail {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kSampleDt = 1.0f / 60.0f;

struct LapFixtureSpec {
    int32_t lapNumber = 1;
    int32_t incidentCount = 0;
    bool isOutLap = false;
    bool absAbuse = false;
    bool twoStageBrake = false;
    bool noTrailBrake = false;
    bool frontBumpstopHit = false;
    float paceMultiplier = 1.0f;
    float fuelLiters = 24.0f;
    float hotPsiOffset = 0.0f;
    float midTempOffsetC = 0.0f;
};

inline void AppendFixtureLap(const LapFixtureSpec& prof,
                             float trackLengthMeters,
                             double& sessionTimeSec,
                             int32_t& cumulativeIncidents,
                             float& lastLapTimeSec,
                             std::vector<TelemetrySample>& out) {
    const float baseLapTime = 96.0f * prof.paceMultiplier;
    const int totalTicks = static_cast<int>(std::lround(baseLapTime * 60.0f));
    cumulativeIncidents += prof.incidentCount;

    for (int tick = 0; tick < totalTicks; ++tick) {
        const float u = static_cast<float>(tick) / static_cast<float>(totalTicks);
        const float distM = u * trackLengthMeters;
        const float relTime = static_cast<float>(tick) * kSampleDt;

        float speedMs = 46.0f;
        float throttle = 1.0f;
        float brake = 0.0f;
        float steerRad = 0.0f;
        float yawRate = 0.0f;
        float latAccel = 0.0f;
        float longAccel = 1.8f;
        bool absOn = false;

        if (u >= 0.14f && u < 0.21f) {
            const float p = (u - 0.14f) / 0.07f;
            throttle = 0.0f;
            if (prof.absAbuse) {
                brake = 1.0f;
                absOn = (p > 0.10f && p < 0.78f);
                speedMs = 45.0f - 24.0f * p;
            } else if (prof.twoStageBrake) {
                brake = (p < 0.35f) ? 0.65f : (p < 0.50f ? 0.25f : (p < 0.75f ? 0.72f : 0.0f));
                speedMs = 45.0f - 26.0f * p;
            } else {
                brake = (p < 0.45f) ? 0.75f : 0.75f * (1.0f - (p - 0.45f) / 0.55f);
                speedMs = 46.0f - 24.0f * p;
            }
            longAccel = -9.8f * brake;
            if (!prof.noTrailBrake && p > 0.55f) {
                const float turnP = (p - 0.55f) / 0.45f;
                steerRad = 0.65f * turnP;
                yawRate = 0.42f * turnP;
                latAccel = 10.2f * turnP;
            }
        } else if (u >= 0.21f && u < 0.28f) {
            const float p = (u - 0.21f) / 0.07f;
            if (prof.twoStageBrake) {
                brake = 0.0f;
                speedMs = 19.0f + 13.0f * p;
            } else {
                brake = (p < 0.25f) ? 0.12f * (1.0f - p / 0.25f) : 0.0f;
                speedMs = 22.0f + 14.0f * p;
            }
            throttle = (p > 0.35f) ? std::min(1.0f, (p - 0.35f) / 0.45f) : 0.0f;
            steerRad = 0.75f * std::sin(p * kPi);
            yawRate = 0.48f * std::sin(p * kPi);
            latAccel = 11.2f * std::sin(p * kPi);
            longAccel = 3.2f * throttle - 3.0f * brake;
        } else if (u >= 0.42f && u < 0.54f) {
            const float p = (u - 0.42f) / 0.12f;
            if (prof.noTrailBrake) {
                brake = (p < 0.16f) ? 0.65f : 0.0f;
                throttle = (p > 0.58f) ? std::min(1.0f, (p - 0.58f) / 0.30f) : 0.0f;
                speedMs = 44.0f - 14.0f * std::sin(p * kPi);
                const float turnP = (p > 0.18f) ? (p - 0.18f) / 0.82f : 0.0f;
                steerRad = 0.52f * std::sin(turnP * 2.0f * kPi);
                yawRate = -0.36f * std::sin(turnP * 2.0f * kPi);
                latAccel = -9.8f * std::sin(turnP * 2.0f * kPi);
                longAccel = (p < 0.16f) ? -7.2f : 2.6f * throttle;
            } else {
                brake = (p < 0.25f) ? 0.70f : 0.0f;
                throttle = (p > 0.55f) ? std::min(1.0f, (p - 0.55f) / 0.30f) : 0.15f;
                speedMs = 44.0f - 14.0f * std::sin(p * kPi);
                const float sgn = (p < 0.5f) ? -1.0f : 1.0f;
                steerRad = sgn * 0.52f * std::sin(p * 2.0f * kPi) * sgn;
                yawRate = -0.36f * std::sin(p * 2.0f * kPi);
                latAccel = -9.8f * std::sin(p * 2.0f * kPi);
                longAccel = (p < 0.25f) ? -7.2f : 2.6f * throttle;
            }
        } else if (u >= 0.64f && u < 0.76f) {
            const float p = (u - 0.64f) / 0.12f;
            throttle = 0.85f;
            brake = 0.0f;
            speedMs = 41.0f - 2.5f * std::sin(p * kPi);
            steerRad = 0.30f * std::sin(p * kPi);
            yawRate = 0.28f * std::sin(p * kPi);
            latAccel = 11.6f * std::sin(p * kPi);
            longAccel = 0.5f;
        } else if (u >= 0.82f && u < 0.94f) {
            const float p = (u - 0.82f) / 0.12f;
            if (prof.noTrailBrake) {
                brake = (p < 0.24f) ? 0.70f : 0.0f;
                throttle = (p > 0.55f) ? std::min(1.0f, (p - 0.55f) / 0.35f) : 0.0f;
                speedMs = 44.0f - 16.0f * std::sin(p * kPi);
                const float turnP = (p > 0.26f) ? (p - 0.26f) / 0.74f : 0.0f;
                steerRad = 0.58f * std::sin(turnP * kPi);
                yawRate = 0.40f * std::sin(turnP * kPi);
                latAccel = 10.6f * std::sin(turnP * kPi);
                longAccel = (p < 0.24f) ? -6.8f : 2.9f * throttle;
            } else {
                brake = (p < 0.32f) ? 0.72f * (1.0f - p / 0.40f) : 0.0f;
                throttle = (p > 0.48f) ? std::min(1.0f, (p - 0.48f) / 0.40f) : 0.0f;
                speedMs = 44.0f - 16.0f * std::sin(p * kPi);
                steerRad = 0.58f * std::sin(p * kPi);
                yawRate = 0.40f * std::sin(p * kPi);
                latAccel = 10.6f * std::sin(p * kPi);
                longAccel = (p < 0.32f) ? -6.8f : 2.9f * throttle;
            }
        } else {
            yawRate = 0.025f;
            speedMs = 46.0f / prof.paceMultiplier;
        }

        TelemetrySample s{};
        s.tickCount = static_cast<uint64_t>(out.size());
        s.sessionTimeSec = sessionTimeSec;
        s.lap = prof.lapNumber;
        s.incidentCount = cumulativeIncidents;
        s.lapDistPct = u;
        s.lapDistMeters = distM;
        s.lapCurrentLapTimeSec = relTime;
        s.lapLastLapTimeSec = (tick == 0) ? lastLapTimeSec : 0.0f;
        s.lapBestLapTimeSec = lastLapTimeSec;

        s.speedMs = speedMs;
        s.throttle = std::clamp(throttle, 0.0f, 1.0f);
        s.brake = std::clamp(brake, 0.0f, 1.0f);
        s.steeringWheelAngleRad = steerRad;
        s.yawRateRadS = yawRate;
        s.latAccelMs2 = latAccel;
        s.longAccelMs2 = longAccel;
        s.rollRad = (latAccel / 9.80665f) * 2.3f * (kPi / 180.0f);
        s.pitchRad = (-longAccel / 9.80665f) * 1.1f * (kPi / 180.0f);
        s.velocityX = speedMs;
        s.velocityY = 0.03f * speedMs * (latAccel / 10.0f);
        s.rpm = 4200.0f + speedMs * 65.0f;
        s.gear = static_cast<int8_t>(std::clamp(static_cast<int>(speedMs / 10.0f) + 1, 1, 5));

        s.trackTempC = 28.0f;
        s.airTempC = 21.0f;
        s.fuelLevelLiters = std::max(2.0f, prof.fuelLiters - 1.4f * u);
        s.fuelUsePerHourL = 22.0f;

        const float fuelKg = s.fuelLevelLiters * 0.75f;
        const float fuelFrontDeflM = (0.32f * fuelKg * 9.80665f) / (2.0f * 52500.0f);
        const float fuelRearDeflM = (0.68f * fuelKg * 9.80665f) / (2.0f * 57500.0f);
        const float aeroRearDeflM = (speedMs * speedMs) * 0.0000018f;
        const float pitchLoadM = std::clamp(-longAccel / 9.81f, -0.5f, 1.2f) * 0.012f;
        const float rollLoadM = std::clamp(latAccel / 9.81f, -1.2f, 1.2f) * 0.010f;
        const float bumpOsc = 0.025f * std::sin(relTime * 19.0f);

        float extraFrontDefl = 0.0f;
        if (prof.frontBumpstopHit && (std::fabs(latAccel) > 9.5f || brake > 0.55f)) {
            extraFrontDefl = 0.018f;
        }

        s.shockDeflM[0] = 0.006f + fuelFrontDeflM + pitchLoadM + std::max(0.0f, rollLoadM) + extraFrontDefl;
        s.shockDeflM[1] = 0.006f + fuelFrontDeflM + pitchLoadM + std::max(0.0f, -rollLoadM) + extraFrontDefl;
        s.shockDeflM[2] = 0.005f + fuelRearDeflM + aeroRearDeflM - 0.5f * pitchLoadM + std::max(0.0f, rollLoadM);
        s.shockDeflM[3] = 0.005f + fuelRearDeflM + aeroRearDeflM - 0.5f * pitchLoadM + std::max(0.0f, -rollLoadM);

        s.shockVelMs[0] = bumpOsc;
        s.shockVelMs[1] = -bumpOsc * 0.95f;
        s.shockVelMs[2] = bumpOsc * 0.85f;
        s.shockVelMs[3] = -bumpOsc * 0.85f;

        const float baseHotKpa = (30.0f + prof.hotPsiOffset) / 0.14503774f;
        for (std::size_t c = 0; c < 4; ++c) {
            s.tirePressureKpa[c] = baseHotKpa;
            s.tireTempC[c] = {76.0f, 80.0f + prof.midTempOffsetC, 87.0f};
            s.tireWearPct[c] = {98.0f, 97.5f, 97.0f};
        }

        s.brakeAbsActive = absOn;
        s.isInPitLane = prof.isOutLap && (u < 0.06f);
        s.onTrack = true;

        out.push_back(s);
        sessionTimeSec += static_cast<double>(kSampleDt);
    }

    lastLapTimeSec = baseLapTime;
}

} // namespace detail

class TestTelemetryFixtureSource final : public ITelemetrySource {
public:
    explicit TestTelemetryFixtureSource(FixtureProfile profile = FixtureProfile::CleanReferenceLap,
                                        int64_t trackId = 191,
                                        float trackLengthMeters = 3660.0f)
        : profile_(profile) {
        metadata_.track.trackId = trackId;
        metadata_.track.trackName = "Okayama International Circuit";
        metadata_.track.trackConfig = "Full Course";
        metadata_.track.trackLengthMeters = trackLengthMeters;
        metadata_.track.trackTempC = 28.0f;
        metadata_.track.airTempC = 21.0f;
        metadata_.carPath = "toyotagr86";
        metadata_.carScreenName = "Toyota GR86";
        metadata_.isToyotaGr86 = true;
        metadata_.setup.brakeBiasPct = gr86::kLockedBrakeBiasPct;
        metadata_.setup.frontBumpRubberLengthMm = 20.0f;
        metadata_.rawSetupYaml = SerializeGr86SetupYaml(metadata_.setup);
    }

    [[nodiscard]] bool Connect() override {
        BuildSamples();
        cursor_ = 0;
        connected_ = true;
        return true;
    }

    void Disconnect() override {
        connected_ = false;
        cursor_ = 0;
    }

    [[nodiscard]] bool IsConnected() const noexcept override { return connected_; }

    [[nodiscard]] bool PollNextSample(TelemetrySample& outSample) override {
        if (!connected_ || cursor_ >= samples_.size()) {
            return false;
        }
        outSample = samples_[cursor_++];
        return true;
    }

    [[nodiscard]] const SessionMetadata& GetSessionMetadata() const noexcept override { return metadata_; }

    [[nodiscard]] TelemetryRecording GenerateRecording() {
        BuildSamples();
        TelemetryRecording rec{};
        rec.metadata = metadata_;
        rec.laps = SegmentSamplesIntoLaps(samples_, metadata_.track);
        return rec;
    }

private:
    void BuildSamples() {
        samples_.clear();
        double sessionTimeSec = 10.0;
        int32_t inc = 0;
        float lastLapTime = 0.0f;
        const float len = metadata_.track.trackLengthMeters;

        switch (profile_) {
            case FixtureProfile::CleanReferenceLap:
                detail::AppendFixtureLap(
                    detail::LapFixtureSpec{1, 0, false, false, false, false, false, 1.0f, 25.0f, 0.0f, 0.0f},
                    len, sessionTimeSec, inc, lastLapTime, samples_);
                break;
            case FixtureProfile::AbsAbuseAndLateBrakeLap:
                detail::AppendFixtureLap(
                    detail::LapFixtureSpec{1, 0, false, true, false, false, false, 1.03f, 24.0f, 0.8f, 1.0f},
                    len, sessionTimeSec, inc, lastLapTime, samples_);
                break;
            case FixtureProfile::TwoStageBrakeAndNoTrailBrakeLap:
                detail::AppendFixtureLap(
                    detail::LapFixtureSpec{1, 0, false, false, true, true, false, 1.04f, 24.0f, 0.0f, 0.0f},
                    len, sessionTimeSec, inc, lastLapTime, samples_);
                break;
            case FixtureProfile::FrontBumpstopContactLap:
                detail::AppendFixtureLap(
                    detail::LapFixtureSpec{1, 0, false, false, false, false, true, 1.02f, 24.0f, 0.0f, 0.0f},
                    len, sessionTimeSec, inc, lastLapTime, samples_);
                break;
            case FixtureProfile::QualifyingStint3Laps:
                detail::AppendFixtureLap(
                    detail::LapFixtureSpec{1, 0, true, false, false, false, false, 1.12f, 16.0f, -1.0f, 0.0f},
                    len, sessionTimeSec, inc, lastLapTime, samples_);
                detail::AppendFixtureLap(
                    detail::LapFixtureSpec{2, 0, false, false, false, false, false, 1.005f, 14.5f, -0.2f, 0.0f},
                    len, sessionTimeSec, inc, lastLapTime, samples_);
                detail::AppendFixtureLap(
                    detail::LapFixtureSpec{3, 0, false, false, false, false, false, 1.000f, 13.0f, 0.0f, 0.0f},
                    len, sessionTimeSec, inc, lastLapTime, samples_);
                detail::AppendFixtureLap(
                    detail::LapFixtureSpec{4, 0, false, false, false, false, false, 1.002f, 11.5f, 0.1f, 0.0f},
                    len, sessionTimeSec, inc, lastLapTime, samples_);
                break;
            case FixtureProfile::EnduranceStint12Laps:
                detail::AppendFixtureLap(
                    detail::LapFixtureSpec{1, 0, true, false, false, false, false, 1.10f, 45.0f, -1.5f, 0.0f},
                    len, sessionTimeSec, inc, lastLapTime, samples_);
                for (int l = 2; l <= 13; ++l) {
                    const float prog = static_cast<float>(l - 2) / 11.0f;
                    detail::AppendFixtureLap(
                        detail::LapFixtureSpec{
                            l, 0, false, false, false, false, false,
                            1.00f + 0.008f * prog,
                            43.5f - 1.5f * static_cast<float>(l - 2),
                            0.4f + 1.4f * prog,
                            1.0f + 4.0f * prog
                        },
                        len, sessionTimeSec, inc, lastLapTime, samples_);
                }
                break;
        }

        if (!samples_.empty()) {
            TelemetrySample sentinel = samples_.back();
            sentinel.tickCount = static_cast<uint64_t>(samples_.size());
            sentinel.sessionTimeSec = sessionTimeSec;
            sentinel.lap += 1;
            sentinel.lapDistPct = 0.0f;
            sentinel.lapDistMeters = 0.0f;
            sentinel.lapCurrentLapTimeSec = 0.0f;
            sentinel.lapLastLapTimeSec = lastLapTime;
            samples_.push_back(sentinel);
        }
    }

    FixtureProfile profile_;
    SessionMetadata metadata_;
    std::vector<TelemetrySample> samples_;
    std::size_t cursor_ = 0;
    bool connected_ = false;
};

} // namespace rb::test_fixtures
