#include "core/ibt_reader.hpp"
#include "core/irsdk_defines.hpp"
#include "core/session_info_parser.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <string_view>
#include <vector>

namespace rb {
namespace {

struct VarField {
    int32_t offset = -1;
    irsdk::VarType type = irsdk::VarType::Float;
    int32_t count = 1;
};

struct IbtFieldMap {
    VarField sessionTime;
    VarField lap;
    VarField incidentCount;
    VarField lapDist;
    VarField lapDistPct;
    VarField lapCurrentLapTime;
    VarField lapLastLapTime;
    VarField lapBestLapTime;
    VarField speed;
    VarField throttle;
    VarField brake;
    VarField steeringWheelAngle;
    VarField yawRate;
    VarField latAccel;
    VarField longAccel;
    VarField roll;
    VarField pitch;
    VarField velocityX;
    VarField velocityY;
    VarField velocityZ;
    VarField rpm;
    VarField gear;
    VarField trackTemp;
    VarField airTemp;
    VarField fuelLevel;
    VarField fuelUsePerHour;
    VarField brakeAbsActive;
    VarField isInPitLane;
    VarField onTrack;

    std::array<VarField, 4> shockDefl;
    std::array<VarField, 4> shockVel;
    std::array<VarField, 4> tirePress;
    std::array<std::array<VarField, 3>, 4> tireTemp;
    std::array<std::array<VarField, 3>, 4> tireSurfaceTemp;
    std::array<std::array<VarField, 3>, 4> tireWear;
    std::array<VarField, 4> wheelSpeed;
};

void MatchVarHeader(const irsdk::VarHeader& vh, IbtFieldMap& map) noexcept {
    const std::size_t len = strnlen(vh.name, irsdk::kMaxString);
    const std::string_view name(vh.name, len);
    const VarField field{vh.offset, static_cast<irsdk::VarType>(vh.type), vh.count};

    if (name == "SessionTime") map.sessionTime = field;
    else if (name == "Lap") map.lap = field;
    else if (name == "PlayerCarMyIncidentCount") map.incidentCount = field;
    else if (name == "LapDist") map.lapDist = field;
    else if (name == "LapDistPct") map.lapDistPct = field;
    else if (name == "LapCurrentLapTime") map.lapCurrentLapTime = field;
    else if (name == "LapLastLapTime") map.lapLastLapTime = field;
    else if (name == "LapBestLapTime") map.lapBestLapTime = field;
    else if (name == "Speed") map.speed = field;
    else if (name == "Throttle") map.throttle = field;
    else if (name == "Brake") map.brake = field;
    else if (name == "SteeringWheelAngle") map.steeringWheelAngle = field;
    else if (name == "YawRate") map.yawRate = field;
    else if (name == "LatAccel") map.latAccel = field;
    else if (name == "LongAccel") map.longAccel = field;
    else if (name == "Roll") map.roll = field;
    else if (name == "Pitch") map.pitch = field;
    else if (name == "VelocityX") map.velocityX = field;
    else if (name == "VelocityY") map.velocityY = field;
    else if (name == "VelocityZ") map.velocityZ = field;
    else if (name == "RPM") map.rpm = field;
    else if (name == "Gear") map.gear = field;
    else if (name == "TrackTempCrew" || name == "TrackTemp") map.trackTemp = field;
    else if (name == "AirTemp") map.airTemp = field;
    else if (name == "FuelLevel") map.fuelLevel = field;
    else if (name == "FuelUsePerHour") map.fuelUsePerHour = field;
    else if (name == "BrakeABSactive") map.brakeAbsActive = field;
    else if (name == "IsInPitLane" || name == "OnPitRoad") map.isInPitLane = field;
    else if (name == "IsOnTrack") map.onTrack = field;
    else if (name == "LFshockDefl") map.shockDefl[0] = field;
    else if (name == "RFshockDefl") map.shockDefl[1] = field;
    else if (name == "LRshockDefl") map.shockDefl[2] = field;
    else if (name == "RRshockDefl") map.shockDefl[3] = field;
    else if (name == "LFshockVel") map.shockVel[0] = field;
    else if (name == "RFshockVel") map.shockVel[1] = field;
    else if (name == "LRshockVel") map.shockVel[2] = field;
    else if (name == "RRshockVel") map.shockVel[3] = field;
    else if (name == "LFpressure" || name == "LFpress") map.tirePress[0] = field;
    else if (name == "RFpressure" || name == "RFpress") map.tirePress[1] = field;
    else if (name == "LRpressure" || name == "LRpress") map.tirePress[2] = field;
    else if (name == "RRpressure" || name == "RRpress") map.tirePress[3] = field;
    else if (name == "LFtempCL") map.tireTemp[0][0] = field;
    else if (name == "LFtempCM") map.tireTemp[0][1] = field;
    else if (name == "LFtempCR") map.tireTemp[0][2] = field;
    else if (name == "RFtempCL") map.tireTemp[1][2] = field; // Right side outer/inner flipped relative to left
    else if (name == "RFtempCM") map.tireTemp[1][1] = field;
    else if (name == "RFtempCR") map.tireTemp[1][0] = field;
    else if (name == "LRtempCL") map.tireTemp[2][0] = field;
    else if (name == "LRtempCM") map.tireTemp[2][1] = field;
    else if (name == "LRtempCR") map.tireTemp[2][2] = field;
    else if (name == "RRtempCL") map.tireTemp[3][2] = field;
    else if (name == "RRtempCM") map.tireTemp[3][1] = field;
    else if (name == "RRtempCR") map.tireTemp[3][0] = field;
    else if (name == "LFtempL") map.tireSurfaceTemp[0][0] = field;
    else if (name == "LFtempM") map.tireSurfaceTemp[0][1] = field;
    else if (name == "LFtempR") map.tireSurfaceTemp[0][2] = field;
    else if (name == "RFtempL") map.tireSurfaceTemp[1][2] = field;
    else if (name == "RFtempM") map.tireSurfaceTemp[1][1] = field;
    else if (name == "RFtempR") map.tireSurfaceTemp[1][0] = field;
    else if (name == "LRtempL") map.tireSurfaceTemp[2][0] = field;
    else if (name == "LRtempM") map.tireSurfaceTemp[2][1] = field;
    else if (name == "LRtempR") map.tireSurfaceTemp[2][2] = field;
    else if (name == "RRtempL") map.tireSurfaceTemp[3][2] = field;
    else if (name == "RRtempM") map.tireSurfaceTemp[3][1] = field;
    else if (name == "RRtempR") map.tireSurfaceTemp[3][0] = field;
    else if (name == "LFspeed") map.wheelSpeed[0] = field;
    else if (name == "RFspeed") map.wheelSpeed[1] = field;
    else if (name == "LRspeed") map.wheelSpeed[2] = field;
    else if (name == "RRspeed") map.wheelSpeed[3] = field;
    else if (name == "LFwearL") map.tireWear[0][0] = field;
    else if (name == "LFwearM") map.tireWear[0][1] = field;
    else if (name == "LFwearR") map.tireWear[0][2] = field;
    else if (name == "RFwearL") map.tireWear[1][2] = field;
    else if (name == "RFwearM") map.tireWear[1][1] = field;
    else if (name == "RFwearR") map.tireWear[1][0] = field;
    else if (name == "LRwearL") map.tireWear[2][0] = field;
    else if (name == "LRwearM") map.tireWear[2][1] = field;
    else if (name == "LRwearR") map.tireWear[2][2] = field;
    else if (name == "RRwearL") map.tireWear[3][2] = field;
    else if (name == "RRwearM") map.tireWear[3][1] = field;
    else if (name == "RRwearR") map.tireWear[3][0] = field;
}

[[nodiscard]] double ReadDouble(const char* frame, int32_t frameLen, const VarField& f, double fallback = 0.0) noexcept {
    if (f.offset < 0) return fallback;
    const std::size_t sz = irsdk::VarTypeSize(f.type);
    if (sz == 0 || static_cast<std::size_t>(f.offset) + sz > static_cast<std::size_t>(frameLen)) {
        return fallback;
    }
    const char* ptr = frame + f.offset;
    switch (f.type) {
        case irsdk::VarType::Char: {
            int8_t v = 0;
            std::memcpy(&v, ptr, 1);
            return static_cast<double>(v);
        }
        case irsdk::VarType::Bool: {
            uint8_t v = 0;
            std::memcpy(&v, ptr, 1);
            return v != 0 ? 1.0 : 0.0;
        }
        case irsdk::VarType::Int: {
            int32_t v = 0;
            std::memcpy(&v, ptr, 4);
            return static_cast<double>(v);
        }
        case irsdk::VarType::BitField: {
            uint32_t v = 0;
            std::memcpy(&v, ptr, 4);
            return static_cast<double>(v);
        }
        case irsdk::VarType::Float: {
            float v = 0.0f;
            std::memcpy(&v, ptr, 4);
            return std::isfinite(v) ? static_cast<double>(v) : fallback;
        }
        case irsdk::VarType::Double: {
            double v = 0.0;
            std::memcpy(&v, ptr, 8);
            return std::isfinite(v) ? v : fallback;
        }
    }
    return fallback;
}

[[nodiscard]] float ReadFloat(const char* frame, int32_t frameLen, const VarField& f, float fallback = 0.0f) noexcept {
    return static_cast<float>(ReadDouble(frame, frameLen, f, static_cast<double>(fallback)));
}

[[nodiscard]] int32_t ReadInt(const char* frame, int32_t frameLen, const VarField& f, int32_t fallback = 0) noexcept {
    if (f.offset < 0) return fallback;
    if (f.type == irsdk::VarType::Int && static_cast<std::size_t>(f.offset) + 4 <= static_cast<std::size_t>(frameLen)) {
        int32_t v = 0;
        std::memcpy(&v, frame + f.offset, 4);
        return v;
    }
    return static_cast<int32_t>(std::lround(ReadDouble(frame, frameLen, f, static_cast<double>(fallback))));
}

[[nodiscard]] bool ReadBool(const char* frame, int32_t frameLen, const VarField& f, bool fallback = false) noexcept {
    if (f.offset < 0) return fallback;
    return ReadDouble(frame, frameLen, f, fallback ? 1.0 : 0.0) > 0.5;
}

struct WriterVarSpec {
    const char* name;
    irsdk::VarType type;
    const char* unit;
};

constexpr WriterVarSpec kWriterVars[] = {
    {"SessionTime", irsdk::VarType::Double, "s"},
    {"Lap", irsdk::VarType::Int, ""},
    {"PlayerCarMyIncidentCount", irsdk::VarType::Int, ""},
    {"LapDist", irsdk::VarType::Float, "m"},
    {"LapDistPct", irsdk::VarType::Float, "%"},
    {"LapCurrentLapTime", irsdk::VarType::Float, "s"},
    {"LapLastLapTime", irsdk::VarType::Float, "s"},
    {"LapBestLapTime", irsdk::VarType::Float, "s"},
    {"Speed", irsdk::VarType::Float, "m/s"},
    {"Throttle", irsdk::VarType::Float, "%"},
    {"Brake", irsdk::VarType::Float, "%"},
    {"SteeringWheelAngle", irsdk::VarType::Float, "rad"},
    {"YawRate", irsdk::VarType::Float, "rad/s"},
    {"LatAccel", irsdk::VarType::Float, "m/s^2"},
    {"LongAccel", irsdk::VarType::Float, "m/s^2"},
    {"Roll", irsdk::VarType::Float, "rad"},
    {"Pitch", irsdk::VarType::Float, "rad"},
    {"VelocityX", irsdk::VarType::Float, "m/s"},
    {"VelocityY", irsdk::VarType::Float, "m/s"},
    {"VelocityZ", irsdk::VarType::Float, "m/s"},
    {"RPM", irsdk::VarType::Float, "rev/min"},
    {"Gear", irsdk::VarType::Int, ""},
    {"TrackTempCrew", irsdk::VarType::Float, "C"},
    {"AirTemp", irsdk::VarType::Float, "C"},
    {"FuelLevel", irsdk::VarType::Float, "l"},
    {"FuelUsePerHour", irsdk::VarType::Float, "l/h"},
    {"LFshockDefl", irsdk::VarType::Float, "m"},
    {"RFshockDefl", irsdk::VarType::Float, "m"},
    {"LRshockDefl", irsdk::VarType::Float, "m"},
    {"RRshockDefl", irsdk::VarType::Float, "m"},
    {"LFshockVel", irsdk::VarType::Float, "m/s"},
    {"RFshockVel", irsdk::VarType::Float, "m/s"},
    {"LRshockVel", irsdk::VarType::Float, "m/s"},
    {"RRshockVel", irsdk::VarType::Float, "m/s"},
    {"LFpressure", irsdk::VarType::Float, "kPa"},
    {"RFpressure", irsdk::VarType::Float, "kPa"},
    {"LRpressure", irsdk::VarType::Float, "kPa"},
    {"RRpressure", irsdk::VarType::Float, "kPa"},
    {"LFtempCL", irsdk::VarType::Float, "C"},
    {"LFtempCM", irsdk::VarType::Float, "C"},
    {"LFtempCR", irsdk::VarType::Float, "C"},
    {"RFtempCL", irsdk::VarType::Float, "C"},
    {"RFtempCM", irsdk::VarType::Float, "C"},
    {"RFtempCR", irsdk::VarType::Float, "C"},
    {"LRtempCL", irsdk::VarType::Float, "C"},
    {"LRtempCM", irsdk::VarType::Float, "C"},
    {"LRtempCR", irsdk::VarType::Float, "C"},
    {"RRtempCL", irsdk::VarType::Float, "C"},
    {"RRtempCM", irsdk::VarType::Float, "C"},
    {"RRtempCR", irsdk::VarType::Float, "C"},
    {"LFwearL", irsdk::VarType::Float, "%"},
    {"LFwearM", irsdk::VarType::Float, "%"},
    {"LFwearR", irsdk::VarType::Float, "%"},
    {"RFwearL", irsdk::VarType::Float, "%"},
    {"RFwearM", irsdk::VarType::Float, "%"},
    {"RFwearR", irsdk::VarType::Float, "%"},
    {"LRwearL", irsdk::VarType::Float, "%"},
    {"LRwearM", irsdk::VarType::Float, "%"},
    {"LRwearR", irsdk::VarType::Float, "%"},
    {"RRwearL", irsdk::VarType::Float, "%"},
    {"RRwearM", irsdk::VarType::Float, "%"},
    {"RRwearR", irsdk::VarType::Float, "%"},
    {"BrakeABSactive", irsdk::VarType::Bool, ""},
    {"IsInPitLane", irsdk::VarType::Bool, ""},
    {"IsOnTrack", irsdk::VarType::Bool, ""}
};

template <typename T>
void WriteField(char* dst, int32_t offset, const T& val) noexcept {
    std::memcpy(dst + offset, &val, sizeof(T));
}

template <std::size_t N>
void CopyFixedString(char (&dst)[N], std::string_view src) noexcept {
    std::memset(dst, 0, N);
    const std::size_t count = std::min(src.size(), N - 1);
    if (count > 0) {
        std::memcpy(dst, src.data(), count);
    }
}

} // namespace

std::vector<LapTelemetryData> SegmentSamplesIntoLaps(const std::vector<TelemetrySample>& samples,
                                                     const TrackInfo& trackInfo) {
    std::vector<LapTelemetryData> laps;
    if (samples.empty()) return laps;

    constexpr float kMsToKmh = 3.6f;
    constexpr float kRadToDeg = 57.2957795f;
    constexpr float kMetersToMm = 1000.0f;
    constexpr float kGravityMs2 = 9.80665f;
    constexpr float kKpaToPsi = 0.14503774f;

    std::size_t startIdx = 0;

    auto finalizeLap = [&](std::size_t endExclusive) {
        if (endExclusive <= startIdx) return;
        const std::size_t count = endExclusive - startIdx;
        // Skip trailing 1-tick wrap sentinel samples (e.g., <10 samples right after finish line)
        if (count < 10 && !laps.empty()) return;

        const TelemetrySample& first = samples[startIdx];
        const TelemetrySample& last = samples[endExclusive - 1];

        LapTelemetryData lap;
        lap.lapNumber = first.lap;
        lap.trackId = trackInfo.trackId;
        lap.trackLengthMeters = trackInfo.trackLengthMeters > 1.0f ? trackInfo.trackLengthMeters : 3660.0f;
        lap.sampleTimeSec.reserve(count);
        lap.lapDistMeters.reserve(count);
        lap.lapDistPct.reserve(count);
        lap.speedKmh.reserve(count);
        lap.throttlePct.reserve(count);
        lap.brakePct.reserve(count);
        lap.steerAngleDeg.reserve(count);
        lap.yawRateRadS.reserve(count);
        lap.latAccelG.reserve(count);
        lap.longAccelG.reserve(count);
        lap.velocityXMs.reserve(count);
        lap.velocityYMs.reserve(count);
        lap.absActive.reserve(count);
        lap.flShockDeflMm.reserve(count);
        lap.frShockDeflMm.reserve(count);
        lap.rlShockDeflMm.reserve(count);
        lap.rrShockDeflMm.reserve(count);
        lap.flShockVelMmS.reserve(count);
        lap.frShockVelMmS.reserve(count);
        lap.rlShockVelMmS.reserve(count);
        lap.rrShockVelMmS.reserve(count);
        for (std::size_t c = 0; c < 4; ++c) {
            lap.tireCarcassMiddleTempC[c].reserve(count);
            lap.tireSurfaceMiddleTempC[c].reserve(count);
            lap.tireHotPressurePsi[c].reserve(count);
            lap.wheelSpeedMs[c].reserve(count);
        }

        const double startSessionTime = first.sessionTimeSec;
        bool touchedPit = first.isInPitLane || last.isInPitLane;
        float minPct = 1.0f;
        float maxPct = 0.0f;

        for (std::size_t i = startIdx; i < endExclusive; ++i) {
            const TelemetrySample& s = samples[i];
            if (s.isInPitLane) touchedPit = true;
            if (s.hasWheelSpeedChannels) lap.hasWheelSpeedData = true;
            if (s.hasSurfaceTempChannels) lap.hasSurfaceTempData = true;
            minPct = std::min(minPct, s.lapDistPct);
            maxPct = std::max(maxPct, s.lapDistPct);

            const float relTime = s.lapCurrentLapTimeSec > 0.0f
                                      ? s.lapCurrentLapTimeSec
                                      : static_cast<float>(s.sessionTimeSec - startSessionTime);
            const float distM = s.lapDistMeters > 0.0f
                                    ? s.lapDistMeters
                                    : s.lapDistPct * lap.trackLengthMeters;

            lap.sampleTimeSec.push_back(std::max(0.0f, relTime));
            lap.lapDistMeters.push_back(distM);
            lap.lapDistPct.push_back(std::clamp(s.lapDistPct, 0.0f, 1.0f));
            lap.speedKmh.push_back(s.speedMs * kMsToKmh);
            lap.throttlePct.push_back(std::clamp(s.throttle * 100.0f, 0.0f, 100.0f));
            lap.brakePct.push_back(std::clamp(s.brake * 100.0f, 0.0f, 100.0f));
            lap.steerAngleDeg.push_back(s.steeringWheelAngleRad * kRadToDeg);
            lap.yawRateRadS.push_back(s.yawRateRadS);
            lap.latAccelG.push_back(SafeDivide(s.latAccelMs2, kGravityMs2, 0.0f));
            lap.longAccelG.push_back(SafeDivide(s.longAccelMs2, kGravityMs2, 0.0f));
            lap.velocityXMs.push_back(s.velocityX);
            lap.velocityYMs.push_back(s.velocityY);
            lap.absActive.push_back(s.brakeAbsActive ? 1.0f : 0.0f);

            lap.flShockDeflMm.push_back(s.shockDeflM[0] * kMetersToMm);
            lap.frShockDeflMm.push_back(s.shockDeflM[1] * kMetersToMm);
            lap.rlShockDeflMm.push_back(s.shockDeflM[2] * kMetersToMm);
            lap.rrShockDeflMm.push_back(s.shockDeflM[3] * kMetersToMm);

            lap.flShockVelMmS.push_back(s.shockVelMs[0] * kMetersToMm);
            lap.frShockVelMmS.push_back(s.shockVelMs[1] * kMetersToMm);
            lap.rlShockVelMmS.push_back(s.shockVelMs[2] * kMetersToMm);
            lap.rrShockVelMmS.push_back(s.shockVelMs[3] * kMetersToMm);

            for (std::size_t c = 0; c < 4; ++c) {
                lap.tireCarcassMiddleTempC[c].push_back(s.tireTempC[c][1]);
                lap.tireSurfaceMiddleTempC[c].push_back(s.hasSurfaceTempChannels ? s.tireSurfaceTempC[c][1] : s.tireTempC[c][1]);
                lap.tireHotPressurePsi[c].push_back(s.tirePressureKpa[c] * kKpaToPsi);
                lap.wheelSpeedMs[c].push_back(s.hasWheelSpeedChannels ? s.wheelSpeedMs[c] : s.speedMs);
            }
        }

        lap.incidentCount = std::max(0, last.incidentCount - first.incidentCount);
        lap.isOutLap = touchedPit || (first.lapDistPct > 0.12f);
        lap.fuelStartLiters = first.fuelLevelLiters;
        lap.fuelEndLiters = last.fuelLevelLiters;
        for (std::size_t c = 0; c < 4; ++c) {
            lap.endTirePressurePsi[c] = last.tirePressureKpa[c] * kKpaToPsi;
            lap.endTireTempOmiC[c] = last.tireTempC[c];
            lap.endTireWearPct[c] = last.tireWearPct[c];
        }

        // Prefer iRacing's official LapLastLapTime from the first sample of the next lap when available.
        float computedLapTime = 0.0f;
        if (endExclusive < samples.size() && samples[endExclusive].lapLastLapTimeSec > 5.0f) {
            computedLapTime = samples[endExclusive].lapLastLapTimeSec;
        } else if (last.lapCurrentLapTimeSec > 5.0f) {
            computedLapTime = last.lapCurrentLapTimeSec + (1.0f / 60.0f);
        } else {
            computedLapTime = static_cast<float>(last.sessionTimeSec - startSessionTime);
        }
        lap.lapTimeSeconds = computedLapTime;

        const float coverage = maxPct - minPct;
        lap.isValid = !lap.isOutLap && !lap.isFirstLaunchLap && lap.incidentCount == 0 && count >= 30 &&
                      lap.lapTimeSeconds > 5.0f && coverage >= 0.85f;

        laps.push_back(std::move(lap));
    };

    for (std::size_t i = 1; i < samples.size(); ++i) {
        const bool lapNumberChanged = samples[i].lap != samples[i - 1].lap;
        const bool distWrapped = (samples[i - 1].lapDistPct > 0.85f && samples[i].lapDistPct < 0.15f);
        if (lapNumberChanged || distWrapped) {
            finalizeLap(i);
            startIdx = i;
        }
    }
    finalizeLap(samples.size());

    // Exclude the first non-outlap ("primera vuelta lanzada no-outlap") from fast-lap / Ghost / stint pace
    // when rolling starts or variable launch distances precede flying laps.
    std::size_t nonOutLapCount = 0;
    for (const auto& lap : laps) {
        if (!lap.isOutLap) ++nonOutLapCount;
    }
    if (nonOutLapCount >= 2) {
        for (auto& lap : laps) {
            if (!lap.isOutLap) {
                lap.isFirstLaunchLap = true;
                lap.isValid = false;
                break;
            }
        }
    }

    return laps;
}

Result<TelemetryRecording> ReadIbtFile(const std::filesystem::path& filePath) {
    std::ifstream in(filePath, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        return ErrorCode::IoError;
    }

    const std::streamsize fileSize = in.tellg();
    if (fileSize < static_cast<std::streamsize>(sizeof(irsdk::Header) + sizeof(irsdk::DiskSubHeader))) {
        return ErrorCode::ParseError;
    }
    in.seekg(0, std::ios::beg);

    irsdk::Header header{};
    irsdk::DiskSubHeader diskHeader{};
    in.read(reinterpret_cast<char*>(&header), sizeof(header));
    in.read(reinterpret_cast<char*>(&diskHeader), sizeof(diskHeader));

    if (!in || header.ver != irsdk::kVersion || header.numVars <= 0 || header.bufLen <= 0 || header.numBuf <= 0) {
        return ErrorCode::ParseError;
    }

    TelemetryRecording recording{};

    if (header.sessionInfoLen > 0 && header.sessionInfoOffset > 0 &&
        static_cast<int64_t>(header.sessionInfoOffset) + header.sessionInfoLen <= fileSize) {
        std::string yamlBuf(static_cast<std::size_t>(header.sessionInfoLen), '\0');
        in.seekg(header.sessionInfoOffset, std::ios::beg);
        in.read(yamlBuf.data(), header.sessionInfoLen);
        const std::size_t nulPos = yamlBuf.find('\0');
        if (nulPos != std::string::npos) {
            yamlBuf.resize(nulPos);
        }
        auto metaRes = ParseSessionInfoYaml(yamlBuf);
        if (metaRes.has_value()) {
            recording.metadata = std::move(metaRes.value());
        }
    }

    const int64_t varHeaderBytes = static_cast<int64_t>(header.numVars) * sizeof(irsdk::VarHeader);
    if (header.varHeaderOffset <= 0 || static_cast<int64_t>(header.varHeaderOffset) + varHeaderBytes > fileSize) {
        return ErrorCode::ParseError;
    }

    std::vector<irsdk::VarHeader> varHeaders(static_cast<std::size_t>(header.numVars));
    in.seekg(header.varHeaderOffset, std::ios::beg);
    in.read(reinterpret_cast<char*>(varHeaders.data()), varHeaderBytes);
    if (!in) {
        return ErrorCode::IoError;
    }

    IbtFieldMap fieldMap{};
    for (const auto& vh : varHeaders) {
        MatchVarHeader(vh, fieldMap);
    }

    const int32_t dataOffset = header.varBuf[0].bufOffset;
    if (dataOffset <= 0 || dataOffset > fileSize) {
        return ErrorCode::ParseError;
    }

    const int64_t availableBytes = fileSize - dataOffset;
    const int64_t maxFrames = availableBytes / header.bufLen;
    const int64_t frameCount = (diskHeader.sessionRecordCount > 0)
                                   ? std::min<int64_t>(diskHeader.sessionRecordCount, maxFrames)
                                   : maxFrames;

    std::vector<TelemetrySample> rawSamples;
    rawSamples.reserve(static_cast<std::size_t>(std::max<int64_t>(0, frameCount)));
    std::vector<char> frame(static_cast<std::size_t>(header.bufLen));

    in.seekg(dataOffset, std::ios::beg);
    for (int64_t i = 0; i < frameCount; ++i) {
        in.read(frame.data(), header.bufLen);
        if (!in) break;

        TelemetrySample s{};
        s.tickCount = static_cast<uint64_t>(i);
        s.sessionTimeSec = ReadDouble(frame.data(), header.bufLen, fieldMap.sessionTime, static_cast<double>(i) / 60.0);
        s.lap = ReadInt(frame.data(), header.bufLen, fieldMap.lap, 0);
        s.incidentCount = ReadInt(frame.data(), header.bufLen, fieldMap.incidentCount, 0);
        s.lapDistMeters = ReadFloat(frame.data(), header.bufLen, fieldMap.lapDist, 0.0f);
        s.lapDistPct = ReadFloat(frame.data(), header.bufLen, fieldMap.lapDistPct, 0.0f);
        s.lapCurrentLapTimeSec = ReadFloat(frame.data(), header.bufLen, fieldMap.lapCurrentLapTime, 0.0f);
        s.lapLastLapTimeSec = ReadFloat(frame.data(), header.bufLen, fieldMap.lapLastLapTime, 0.0f);
        s.lapBestLapTimeSec = ReadFloat(frame.data(), header.bufLen, fieldMap.lapBestLapTime, 0.0f);

        s.speedMs = ReadFloat(frame.data(), header.bufLen, fieldMap.speed, 0.0f);
        s.throttle = ReadFloat(frame.data(), header.bufLen, fieldMap.throttle, 0.0f);
        s.brake = ReadFloat(frame.data(), header.bufLen, fieldMap.brake, 0.0f);
        s.steeringWheelAngleRad = ReadFloat(frame.data(), header.bufLen, fieldMap.steeringWheelAngle, 0.0f);
        s.yawRateRadS = ReadFloat(frame.data(), header.bufLen, fieldMap.yawRate, 0.0f);
        s.latAccelMs2 = ReadFloat(frame.data(), header.bufLen, fieldMap.latAccel, 0.0f);
        s.longAccelMs2 = ReadFloat(frame.data(), header.bufLen, fieldMap.longAccel, 0.0f);
        s.rollRad = ReadFloat(frame.data(), header.bufLen, fieldMap.roll, 0.0f);
        s.pitchRad = ReadFloat(frame.data(), header.bufLen, fieldMap.pitch, 0.0f);
        s.velocityX = ReadFloat(frame.data(), header.bufLen, fieldMap.velocityX, s.speedMs);
        s.velocityY = ReadFloat(frame.data(), header.bufLen, fieldMap.velocityY, 0.0f);
        s.velocityZ = ReadFloat(frame.data(), header.bufLen, fieldMap.velocityZ, 0.0f);
        s.rpm = ReadFloat(frame.data(), header.bufLen, fieldMap.rpm, 0.0f);
        s.gear = static_cast<int8_t>(ReadInt(frame.data(), header.bufLen, fieldMap.gear, 0));

        s.trackTempC = ReadFloat(frame.data(), header.bufLen, fieldMap.trackTemp, recording.metadata.track.trackTempC);
        s.airTempC = ReadFloat(frame.data(), header.bufLen, fieldMap.airTemp, recording.metadata.track.airTempC);
        s.fuelLevelLiters = ReadFloat(frame.data(), header.bufLen, fieldMap.fuelLevel, 25.0f);
        s.fuelUsePerHourL = ReadFloat(frame.data(), header.bufLen, fieldMap.fuelUsePerHour, 0.0f);

        s.hasWheelSpeedChannels = (fieldMap.wheelSpeed[0].offset >= 0 || fieldMap.wheelSpeed[2].offset >= 0);
        s.hasSurfaceTempChannels = (fieldMap.tireSurfaceTemp[0][1].offset >= 0 || fieldMap.tireSurfaceTemp[1][1].offset >= 0);
        for (std::size_t c = 0; c < 4; ++c) {
            s.shockDeflM[c] = ReadFloat(frame.data(), header.bufLen, fieldMap.shockDefl[c], 0.0f);
            s.shockVelMs[c] = ReadFloat(frame.data(), header.bufLen, fieldMap.shockVel[c], 0.0f);
            s.tirePressureKpa[c] = ReadFloat(frame.data(), header.bufLen, fieldMap.tirePress[c], 206.84f);
            s.wheelSpeedMs[c] = ReadFloat(frame.data(), header.bufLen, fieldMap.wheelSpeed[c], s.speedMs);
            for (std::size_t omi = 0; omi < 3; ++omi) {
                s.tireTempC[c][omi] = ReadFloat(frame.data(), header.bufLen, fieldMap.tireTemp[c][omi], 75.0f);
                s.tireSurfaceTempC[c][omi] = ReadFloat(frame.data(), header.bufLen, fieldMap.tireSurfaceTemp[c][omi], s.tireTempC[c][omi]);
                s.tireWearPct[c][omi] = ReadFloat(frame.data(), header.bufLen, fieldMap.tireWear[c][omi], 100.0f);
            }
        }

        s.brakeAbsActive = ReadBool(frame.data(), header.bufLen, fieldMap.brakeAbsActive, false);
        s.isInPitLane = ReadBool(frame.data(), header.bufLen, fieldMap.isInPitLane, false);
        s.onTrack = ReadBool(frame.data(), header.bufLen, fieldMap.onTrack, true);

        rawSamples.push_back(s);
    }

    recording.laps = SegmentSamplesIntoLaps(rawSamples, recording.metadata.track);
    return recording;
}

Result<void> WriteIbtFile(const std::filesystem::path& filePath,
                          std::string_view sessionInfoYaml,
                          const std::vector<TelemetrySample>& samples,
                          int32_t tickRate) {
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return ErrorCode::IoError;
    }

    constexpr int32_t numVars = static_cast<int32_t>(sizeof(kWriterVars) / sizeof(kWriterVars[0]));
    std::vector<irsdk::VarHeader> varHeaders(static_cast<std::size_t>(numVars));

    int32_t frameLen = 0;
    for (int32_t i = 0; i < numVars; ++i) {
        irsdk::VarHeader& vh = varHeaders[static_cast<std::size_t>(i)];
        vh.type = static_cast<int32_t>(kWriterVars[i].type);
        vh.offset = frameLen;
        vh.count = 1;
        vh.countAsTime = 0;
        CopyFixedString(vh.name, kWriterVars[i].name);
        CopyFixedString(vh.unit, kWriterVars[i].unit);
        frameLen += static_cast<int32_t>(irsdk::VarTypeSize(kWriterVars[i].type));
    }

    const int32_t varHeaderOffset = static_cast<int32_t>(sizeof(irsdk::Header) + sizeof(irsdk::DiskSubHeader));
    const int32_t sessionInfoOffset = varHeaderOffset + numVars * static_cast<int32_t>(sizeof(irsdk::VarHeader));
    const int32_t sessionInfoLen = static_cast<int32_t>(sessionInfoYaml.size() + 1);
    const int32_t dataOffset = sessionInfoOffset + sessionInfoLen;

    irsdk::Header header{};
    header.ver = irsdk::kVersion;
    header.status = irsdk::kStatusConnected;
    header.tickRate = tickRate;
    header.sessionInfoUpdate = 1;
    header.sessionInfoLen = sessionInfoLen;
    header.sessionInfoOffset = sessionInfoOffset;
    header.numVars = numVars;
    header.varHeaderOffset = varHeaderOffset;
    header.numBuf = 1;
    header.bufLen = frameLen;
    header.varBuf[0].tickCount = static_cast<int32_t>(samples.size());
    header.varBuf[0].bufOffset = dataOffset;

    irsdk::DiskSubHeader disk{};
    disk.sessionStartTime = samples.empty() ? 0.0 : samples.front().sessionTimeSec;
    disk.sessionEndTime = samples.empty() ? 0.0 : samples.back().sessionTimeSec;
    disk.sessionLapCount = samples.empty() ? 0 : samples.back().lap;
    disk.sessionRecordCount = static_cast<int32_t>(samples.size());

    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    out.write(reinterpret_cast<const char*>(&disk), sizeof(disk));
    out.write(reinterpret_cast<const char*>(varHeaders.data()), static_cast<std::streamsize>(varHeaders.size() * sizeof(irsdk::VarHeader)));
    out.write(sessionInfoYaml.data(), static_cast<std::streamsize>(sessionInfoYaml.size()));
    const char nul = '\0';
    out.write(&nul, 1);

    std::vector<char> frame(static_cast<std::size_t>(frameLen), 0);
    for (const auto& s : samples) {
        std::fill(frame.begin(), frame.end(), 0);
        int idx = 0;
        WriteField(frame.data(), varHeaders[idx++].offset, s.sessionTimeSec);
        WriteField(frame.data(), varHeaders[idx++].offset, s.lap);
        WriteField(frame.data(), varHeaders[idx++].offset, s.incidentCount);
        WriteField(frame.data(), varHeaders[idx++].offset, s.lapDistMeters);
        WriteField(frame.data(), varHeaders[idx++].offset, s.lapDistPct);
        WriteField(frame.data(), varHeaders[idx++].offset, s.lapCurrentLapTimeSec);
        WriteField(frame.data(), varHeaders[idx++].offset, s.lapLastLapTimeSec);
        WriteField(frame.data(), varHeaders[idx++].offset, s.lapBestLapTimeSec);
        WriteField(frame.data(), varHeaders[idx++].offset, s.speedMs);
        WriteField(frame.data(), varHeaders[idx++].offset, s.throttle);
        WriteField(frame.data(), varHeaders[idx++].offset, s.brake);
        WriteField(frame.data(), varHeaders[idx++].offset, s.steeringWheelAngleRad);
        WriteField(frame.data(), varHeaders[idx++].offset, s.yawRateRadS);
        WriteField(frame.data(), varHeaders[idx++].offset, s.latAccelMs2);
        WriteField(frame.data(), varHeaders[idx++].offset, s.longAccelMs2);
        WriteField(frame.data(), varHeaders[idx++].offset, s.rollRad);
        WriteField(frame.data(), varHeaders[idx++].offset, s.pitchRad);
        WriteField(frame.data(), varHeaders[idx++].offset, s.velocityX);
        WriteField(frame.data(), varHeaders[idx++].offset, s.velocityY);
        WriteField(frame.data(), varHeaders[idx++].offset, s.velocityZ);
        WriteField(frame.data(), varHeaders[idx++].offset, s.rpm);
        WriteField(frame.data(), varHeaders[idx++].offset, static_cast<int32_t>(s.gear));
        WriteField(frame.data(), varHeaders[idx++].offset, s.trackTempC);
        WriteField(frame.data(), varHeaders[idx++].offset, s.airTempC);
        WriteField(frame.data(), varHeaders[idx++].offset, s.fuelLevelLiters);
        WriteField(frame.data(), varHeaders[idx++].offset, s.fuelUsePerHourL);

        for (std::size_t c = 0; c < 4; ++c) WriteField(frame.data(), varHeaders[idx++].offset, s.shockDeflM[c]);
        for (std::size_t c = 0; c < 4; ++c) WriteField(frame.data(), varHeaders[idx++].offset, s.shockVelMs[c]);
        for (std::size_t c = 0; c < 4; ++c) WriteField(frame.data(), varHeaders[idx++].offset, s.tirePressureKpa[c]);

        // LF CL/CM/CR
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireTempC[0][0]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireTempC[0][1]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireTempC[0][2]);
        // RF CL(I)/CM/CR(O)
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireTempC[1][2]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireTempC[1][1]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireTempC[1][0]);
        // LR CL/CM/CR
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireTempC[2][0]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireTempC[2][1]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireTempC[2][2]);
        // RR CL(I)/CM/CR(O)
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireTempC[3][2]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireTempC[3][1]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireTempC[3][0]);

        // Wear LF/RF/LR/RR
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireWearPct[0][0]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireWearPct[0][1]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireWearPct[0][2]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireWearPct[1][2]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireWearPct[1][1]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireWearPct[1][0]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireWearPct[2][0]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireWearPct[2][1]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireWearPct[2][2]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireWearPct[3][2]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireWearPct[3][1]);
        WriteField(frame.data(), varHeaders[idx++].offset, s.tireWearPct[3][0]);

        WriteField(frame.data(), varHeaders[idx++].offset, static_cast<uint8_t>(s.brakeAbsActive ? 1 : 0));
        WriteField(frame.data(), varHeaders[idx++].offset, static_cast<uint8_t>(s.isInPitLane ? 1 : 0));
        WriteField(frame.data(), varHeaders[idx++].offset, static_cast<uint8_t>(s.onTrack ? 1 : 0));

        out.write(frame.data(), frameLen);
    }

    if (!out) {
        return ErrorCode::IoError;
    }
    return Result<void>::Ok();
}

} // namespace rb
