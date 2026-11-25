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
    VarField throttleRaw;
    VarField brake;
    VarField brakeRaw;
    VarField clutch;
    VarField steeringWheelAngle;
    VarField yaw;
    VarField yawRate;
    VarField latAccel;
    VarField longAccel;
    VarField vertAccel;
    VarField roll;
    VarField rollRate;
    VarField pitch;
    VarField pitchRate;
    VarField gpsLat;
    VarField gpsLon;
    VarField gpsAlt;
    VarField velocityX;
    VarField velocityY;
    VarField velocityZ;
    VarField rpm;
    VarField shiftIndicatorPct;
    VarField gear;
    VarField trackTemp;
    VarField airTemp;
    VarField airDensity;
    VarField airPressure;
    VarField relativeHumidity;
    VarField trackWetness;
    VarField precipitation;
    VarField windVel;
    VarField windDir;
    VarField skies;
    VarField fuelLevel;
    VarField fuelUsePerHour;
    VarField waterTemp;
    VarField oilTemp;
    VarField oilPress;
    VarField engineWarnings;
    VarField sessionFlags;
    VarField pitRepairLeft;
    VarField pitOptRepairLeft;
    VarField sessionLapsRemainEx;
    VarField sessionTimeRemain;
    VarField playerCarIdx;
    VarField carIdxLapDistPct;
    VarField playerTrackSurface;
    VarField playerTrackSurfaceMaterial;
    VarField steeringWheelPctTorque;
    VarField steeringWheelPeakForceNm;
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
    std::array<VarField, 4> rideHeight;
    VarField splitterRideHeight;
    VarField brakeAbsCutPct;
    std::array<VarField, 4> brakeLinePress;
    VarField steeringWheelTorque;
    VarField dcAbs;
    VarField dcTc;
    bool fuelUseIsKgPerHour = false;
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
    else if (name == "ThrottleRaw") map.throttleRaw = field;
    else if (name == "Brake") map.brake = field;
    else if (name == "BrakeRaw") map.brakeRaw = field;
    else if (name == "Clutch") map.clutch = field;
    else if (name == "SteeringWheelAngle") map.steeringWheelAngle = field;
    else if (name == "Yaw") map.yaw = field;
    else if (name == "YawRate") map.yawRate = field;
    else if (name == "LatAccel") map.latAccel = field;
    else if (name == "LongAccel") map.longAccel = field;
    else if (name == "VertAccel") map.vertAccel = field;
    else if (name == "Roll") map.roll = field;
    else if (name == "RollRate") map.rollRate = field;
    else if (name == "Pitch") map.pitch = field;
    else if (name == "PitchRate") map.pitchRate = field;
    else if (name == "Lat") map.gpsLat = field;
    else if (name == "Lon") map.gpsLon = field;
    else if (name == "Alt") map.gpsAlt = field;
    else if (name == "VelocityX") map.velocityX = field;
    else if (name == "VelocityY") map.velocityY = field;
    else if (name == "VelocityZ") map.velocityZ = field;
    else if (name == "RPM") map.rpm = field;
    else if (name == "ShiftIndicatorPct") map.shiftIndicatorPct = field;
    else if (name == "Gear") map.gear = field;
    else if (name == "TrackTempCrew" || name == "TrackTemp") map.trackTemp = field;
    else if (name == "AirTemp") map.airTemp = field;
    else if (name == "AirDensity") map.airDensity = field;
    else if (name == "AirPressure") map.airPressure = field;
    else if (name == "RelativeHumidity") map.relativeHumidity = field;
    else if (name == "TrackWetness") map.trackWetness = field;
    else if (name == "Precipitation") map.precipitation = field;
    else if (name == "WindVel") map.windVel = field;
    else if (name == "WindDir") map.windDir = field;
    else if (name == "Skies") map.skies = field;
    else if (name == "WaterTemp") map.waterTemp = field;
    else if (name == "OilTemp") map.oilTemp = field;
    else if (name == "OilPress") map.oilPress = field;
    else if (name == "EngineWarnings") map.engineWarnings = field;
    else if (name == "SessionFlags") map.sessionFlags = field;
    else if (name == "PitRepairLeft") map.pitRepairLeft = field;
    else if (name == "PitOptRepairLeft") map.pitOptRepairLeft = field;
    else if (name == "SessionLapsRemainEx") map.sessionLapsRemainEx = field;
    else if (name == "SessionTimeRemain") map.sessionTimeRemain = field;
    else if (name == "PlayerCarIdx") map.playerCarIdx = field;
    else if (name == "CarIdxLapDistPct") map.carIdxLapDistPct = field;
    else if (name == "PlayerTrackSurface") map.playerTrackSurface = field;
    else if (name == "PlayerTrackSurfaceMaterial") map.playerTrackSurfaceMaterial = field;
    else if (name == "SteeringWheelPctTorque" || name == "SteeringWheelPctTorqueSign") map.steeringWheelPctTorque = field;
    else if (name == "SteeringWheelPeakForceNm") map.steeringWheelPeakForceNm = field;
    else if (name == "FuelLevel") map.fuelLevel = field;
    else if (name == "FuelUsePerHour") {
        map.fuelUsePerHour = field;
        const std::size_t ulen = strnlen(vh.unit, irsdk::kMaxString);
        const std::string_view unit(vh.unit, ulen);
        map.fuelUseIsKgPerHour = (unit.find("kg") != std::string_view::npos || unit.find("KG") != std::string_view::npos);
    }

    if (name == "BrakeABSactive") map.brakeAbsActive = field;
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
    else if (name == "LFrideHeight") map.rideHeight[0] = field;
    else if (name == "RFrideHeight") map.rideHeight[1] = field;
    else if (name == "LRrideHeight") map.rideHeight[2] = field;
    else if (name == "RRrideHeight") map.rideHeight[3] = field;
    else if (name == "CFSRrideHeight") map.splitterRideHeight = field;
    else if (name == "BrakeABScutPct") map.brakeAbsCutPct = field;
    else if (name == "LFbrakeLinePress") map.brakeLinePress[0] = field;
    else if (name == "RFbrakeLinePress") map.brakeLinePress[1] = field;
    else if (name == "LRbrakeLinePress") map.brakeLinePress[2] = field;
    else if (name == "RRbrakeLinePress") map.brakeLinePress[3] = field;
    else if (name == "SteeringWheelTorque") map.steeringWheelTorque = field;
    else if (name == "dcABS") map.dcAbs = field;
    else if (name == "dcTractionControl") map.dcTc = field;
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
    {"RelativeHumidity", irsdk::VarType::Float, "%"},
    {"TrackWetness", irsdk::VarType::Int, ""},
    {"Precipitation", irsdk::VarType::Float, "%"},
    {"WindVel", irsdk::VarType::Float, "m/s"},
    {"WindDir", irsdk::VarType::Float, "rad"},
    {"Skies", irsdk::VarType::Int, ""},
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

    // Pre-mark per-sample incident / extreme physical impact spikes (~+-1.5s around incidentCount increments
    // plus non-physical crash G / suspension velocity spikes) so technical labs stay immune to wall hits while keeping the lap!
    std::vector<uint8_t> impactSpikeMask(samples.size(), 0);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto& s = samples[i];
        const bool incDelta = (i > 0 && s.incidentCount > samples[i - 1].incidentCount);
        const float latG = std::fabs(SafeDivide(s.latAccelMs2, kGravityMs2, 0.0f));
        const float lonG = std::fabs(SafeDivide(s.longAccelMs2, kGravityMs2, 0.0f));
        float maxShockVelMmS = 0.0f;
        for (float sv : s.shockVelMs) {
            maxShockVelMmS = std::max(maxShockVelMmS, std::fabs(sv * kMetersToMm));
        }
        const bool extremeCrashTick = !s.isInPitLane && (latG > 2.45f || lonG > 2.45f || maxShockVelMmS > 1750.0f);
        if (incDelta) {
            const std::size_t lo = (i > 90) ? (i - 90) : 0;
            const std::size_t hi = std::min(samples.size(), i + 90);
            for (std::size_t k = lo; k < hi; ++k) {
                impactSpikeMask[k] = 1;
            }
        } else if (extremeCrashTick) {
            const std::size_t lo = (i > 20) ? (i - 20) : 0;
            const std::size_t hi = std::min(samples.size(), i + 20);
            for (std::size_t k = lo; k < hi; ++k) {
                impactSpikeMask[k] = 1;
            }
        }
    }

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
        lap.rollDeg.reserve(count);
        lap.pitchDeg.reserve(count);
        lap.fuelLevelLiters.reserve(count);
        lap.velocityXMs.reserve(count);
        lap.velocityYMs.reserve(count);
        lap.absActive.reserve(count);
        lap.sampleFlags.reserve(count);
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
        const bool hasSessionClock = (last.sessionTimeSec > first.sessionTimeSec + 0.05);

        // Reconstruct true start-of-lap timestamp: iRacing holds LapCurrentLapTime frozen on the
        // previous lap's total for ~1.2..3.5s after crossing S/F before resetting it.
        double lapStartSessionTime = startSessionTime;
        if (hasSessionClock) {
            const std::size_t scanLimit = std::min(endExclusive, startIdx + static_cast<std::size_t>(360));
            for (std::size_t k = startIdx + 1; k < scanLimit; ++k) {
                const float prevCur = samples[k - 1].lapCurrentLapTimeSec;
                const float cur = samples[k].lapCurrentLapTimeSec;
                if (cur >= 0.0f && cur < 15.0f && cur < prevCur - 2.0f) {
                    const double inferredStart = samples[k].sessionTimeSec - static_cast<double>(cur);
                    if (std::fabs(inferredStart - startSessionTime) < 3.0) {
                        lapStartSessionTime = inferredStart;
                    }
                    break;
                }
            }
        }

        bool startsInPit = first.isInPitLane;
        bool endsInPit = last.isInPitLane;
        float minPct = 1.0f;
        float maxPct = 0.0f;

        // Fuel consumption integrating monotonic consumption across potential mid-lap refueling jumps
        float lapFuelBurnL = 0.0f;
        float minFuelInLap = first.fuelLevelLiters;
        float maxFuelInLap = first.fuelLevelLiters;
        float prevFuelForBurn = first.fuelLevelLiters;
        float peakSpeedKmh = 0.0f;
        double sumTrackTemp = 0.0;
        double sumAirTemp = 0.0;
        double sumHumPct = 0.0;
        double sumWindKmh = 0.0;
        std::size_t weatherSamples = 0;
        float maxPrecipPct = 0.0f;
        int8_t maxWetness = 0;
        int8_t lastSkies = 0;

        double sumAirDensity = 0.0;
        std::size_t airDensSamples = 0;
        float minOilBar = 1e9f;

        for (std::size_t i = startIdx; i < endExclusive; ++i) {
            const TelemetrySample& s = samples[i];
            if (s.hasWeatherChannels || s.trackTempC > 0.5f || s.airTempC > 0.5f) {
                sumTrackTemp += static_cast<double>(s.trackTempC);
                sumAirTemp += static_cast<double>(s.airTempC);
                sumHumPct += static_cast<double>(s.relativeHumidityPct);
                sumWindKmh += static_cast<double>(s.windVelMs * kMsToKmh);
                maxPrecipPct = std::max(maxPrecipPct, s.precipitationPct);
                maxWetness = std::max(maxWetness, s.trackWetness);
                lastSkies = s.skies;
                ++weatherSamples;
            }
            if (s.airDensityKgM3 > 0.5f && s.airDensityKgM3 < 2.0f) {
                sumAirDensity += static_cast<double>(s.airDensityKgM3);
                ++airDensSamples;
            }
            if (s.hasRaceStrategyChannels) {
                lap.hasRaceStrategyData = true;
                // iRacing SessionFlags: yellow=0x0008, yellowWaving=0x4000, caution=0x40000000, blue=0x0020
                if ((s.sessionFlags & (0x0008u | 0x4000u | 0x40000000u)) != 0u) lap.hadYellowFlag = true;
                if ((s.sessionFlags & 0x0020u) != 0u) lap.hadBlueFlag = true;
                lap.maxPitRepairLeftSec = std::max(lap.maxPitRepairLeftSec, s.pitRepairLeftSec);
                lap.maxPitOptRepairLeftSec = std::max(lap.maxPitOptRepairLeftSec, s.pitOptRepairLeftSec);
                if (s.pitRepairLeftSec > 0.5f || s.pitOptRepairLeftSec > 5.0f) lap.hasCarDamage = true;
                if (s.sessionLapsRemain >= 0) lap.sessionLapsRemainAtEnd = s.sessionLapsRemain;
                if (s.sessionTimeRemainSec > 0.0f) lap.sessionTimeRemainAtEndSec = s.sessionTimeRemainSec;
            }
            if (s.hasEngineHealthChannels) {
                lap.hasEngineHealthData = true;
                lap.maxWaterTempC = std::max(lap.maxWaterTempC, s.waterTempC);
                lap.maxOilTempC = std::max(lap.maxOilTempC, s.oilTempC);
                if (s.oilPressBar > 0.05f && s.rpm > 1200.0f) minOilBar = std::min(minOilBar, s.oilPressBar);
                lap.engineWarningsMask |= s.engineWarnings;
            }
            if (s.steeringWheelPeakForceNm > lap.steeringWheelPeakForceNm) {
                lap.steeringWheelPeakForceNm = s.steeringWheelPeakForceNm;
            }
            if (s.isInPitLane) {
                if (s.lapDistPct < 0.28f) startsInPit = true;
                if (s.lapDistPct > 0.65f) endsInPit = true;
            }
            if (s.hasWheelSpeedChannels) lap.hasWheelSpeedData = true;
            if (s.hasSurfaceTempChannels) lap.hasSurfaceTempData = true;
            minPct = std::min(minPct, s.lapDistPct);
            maxPct = std::max(maxPct, s.lapDistPct);
            peakSpeedKmh = std::max(peakSpeedKmh, s.speedMs * kMsToKmh);

            const float fL = s.fuelLevelLiters;
            if (fL > 0.05f && std::isfinite(fL)) {
                minFuelInLap = std::min(minFuelInLap, fL);
                maxFuelInLap = std::max(maxFuelInLap, fL);
                // Normal fuel burn ticks drop slightly; refueling jumps upward sharply (> +0.25 L)
                if (fL < prevFuelForBurn) {
                    const float stepDrop = prevFuelForBurn - fL;
                    if (stepDrop < 0.5f) {
                        lapFuelBurnL += stepDrop;
                    }
                    prevFuelForBurn = fL;
                } else if (fL > prevFuelForBurn + 0.25f) {
                    lap.hadRefuel = true;
                    prevFuelForBurn = fL;
                }
            }

            const float relTime = hasSessionClock
                                      ? std::max(0.0f, static_cast<float>(s.sessionTimeSec - lapStartSessionTime))
                                      : std::max(0.0f, s.lapCurrentLapTimeSec);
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
            lap.rollDeg.push_back(s.rollRad * kRadToDeg);
            lap.pitchDeg.push_back(s.pitchRad * kRadToDeg);
            lap.fuelLevelLiters.push_back(s.fuelLevelLiters);
            lap.velocityXMs.push_back(s.velocityX);
            lap.velocityYMs.push_back(s.velocityY);
            lap.absActive.push_back(s.brakeAbsActive ? 1.0f : 0.0f);

            uint8_t flg = 0;
            if (s.isInPitLane) flg |= sample_flag::kInPitLane;
            if (s.onTrack) flg |= sample_flag::kOnTrack;
            if (impactSpikeMask[i]) flg |= sample_flag::kImpactOrIncidentSpike;
            lap.sampleFlags.push_back(flg);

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
                lap.rideHeightMm[c].push_back(s.rideHeightM[c] * kMetersToMm);
                lap.brakeLinePressBar[c].push_back(s.brakeLinePressBar[c]);
            }
            lap.splitterRideHeightMm.push_back(s.splitterRideHeightM * kMetersToMm);
            lap.brakeAbsCutPct.push_back(s.brakeAbsCutPct);
            lap.steeringWheelTorqueNm.push_back(s.steeringWheelTorqueNm);
            lap.throttleRawPct.push_back(std::clamp(s.throttleRaw * 100.0f, 0.0f, 100.0f));
            lap.brakeRawPct.push_back(std::clamp(s.brakeRaw * 100.0f, 0.0f, 100.0f));
            lap.clutchPct.push_back(std::clamp(s.clutch * 100.0f, 0.0f, 100.0f));
            lap.rpm.push_back(s.rpm);
            lap.gear.push_back(static_cast<float>(s.gear));
            lap.shiftIndicatorPct.push_back(std::clamp(s.shiftIndicatorPct * 100.0f, 0.0f, 100.0f));
            lap.vertAccelG.push_back(SafeDivide(s.vertAccelMs2, kGravityMs2, 1.0f));
            lap.rollRateDegS.push_back(s.rollRateRadS * kRadToDeg);
            lap.pitchRateDegS.push_back(s.pitchRateRadS * kRadToDeg);
            lap.yawRad.push_back(s.yawRad);
            lap.windVelMs.push_back(s.windVelMs);
            lap.windDirRad.push_back(s.windDirRad);
            lap.steeringWheelPctTorque.push_back(s.steeringWheelPctTorque);
            lap.gpsLatDeg.push_back(s.gpsLatDeg);
            lap.gpsLonDeg.push_back(s.gpsLonDeg);
            lap.gpsAltMeters.push_back(s.gpsAltMeters);
            lap.trackSurfaceMaterial.push_back(s.playerTrackSurfaceMaterial);
            lap.nearestCarAheadMeters.push_back(s.nearestCarAheadMeters);
            if (s.hasRideHeightChannels) lap.hasRideHeightData = true;
            if (s.hasBrakeAbsCutChannel) lap.hasBrakeAbsCutData = true;
            if (s.hasSteeringTorqueChannel) lap.hasSteeringTorqueData = true;
            if (s.hasThrottleRawChannel) lap.hasThrottleRawData = true;
            if (s.hasShiftIndicatorChannel) lap.hasShiftIndicatorData = true;
            if (s.hasFfbPctTorqueChannel) lap.hasFfbPctTorqueData = true;
            if (s.hasGpsChannels && (std::fabs(s.gpsLatDeg) > 1e-4 || std::fabs(s.gpsLonDeg) > 1e-4)) lap.hasGpsData = true;
            if (s.hasVertRollPitchRateChannels) lap.hasVertRollPitchRateData = true;
            if (s.liveAbsDial >= 0) lap.lastLiveAbsDial = s.liveAbsDial;
            if (s.liveTcDial >= 0) lap.lastLiveTcDial = s.liveTcDial;
        }

        lap.incidentCount = std::max(0, last.incidentCount - first.incidentCount);
        lap.fuelStartLiters = first.fuelLevelLiters;
        lap.fuelEndLiters = last.fuelLevelLiters;
        if (!lap.hadRefuel && lap.fuelStartLiters >= lap.fuelEndLiters) {
            lap.fuelBurnedLiters = std::max(lapFuelBurnL, lap.fuelStartLiters - lap.fuelEndLiters);
        } else {
            lap.fuelBurnedLiters = lapFuelBurnL;
        }
        for (std::size_t c = 0; c < 4; ++c) {
            lap.endTirePressurePsi[c] = (last.tirePressureKpa[c] > 1.0f) ? (last.tirePressureKpa[c] * kKpaToPsi) : 0.0f;
            lap.endTireTempOmiC[c] = last.tireTempC[c];
            lap.endTireWearPct[c] = last.tireWearPct[c];
        }
        if (weatherSamples > 0) {
            const double invW = 1.0 / static_cast<double>(weatherSamples);
            lap.avgTrackTempC = static_cast<float>(sumTrackTemp * invW);
            lap.avgAirTempC = static_cast<float>(sumAirTemp * invW);
            lap.avgHumidityPct = static_cast<float>(sumHumPct * invW);
            lap.avgWindSpeedKmh = static_cast<float>(sumWindKmh * invW);
            lap.maxPrecipitationPct = maxPrecipPct;
            lap.maxTrackWetness = maxWetness;
            lap.skies = lastSkies;
            lap.hasWeatherData = true;
        }
        if (airDensSamples > 0) {
            lap.avgAirDensityKgM3 = static_cast<float>(sumAirDensity / static_cast<double>(airDensSamples));
        }
        if (minOilBar < 1e8f) {
            lap.minOilPressBar = minOilBar;
        }

        // iRacing updates LapLastLapTime ~1.2..3.5s after crossing Start/Finish while temporarily holding
        // the previous lap's time at samples[endExclusive]. Scan forward into the next lap for the updated
        // official LapLastLapTime matching this segment's real wall-clock duration.
        const float segmentDurationSec =
            (endExclusive < samples.size() && samples[endExclusive].sessionTimeSec > lapStartSessionTime)
                ? static_cast<float>(samples[endExclusive].sessionTimeSec - lapStartSessionTime)
                : (hasSessionClock
                       ? std::max(0.0f, static_cast<float>(last.sessionTimeSec - lapStartSessionTime + (1.0 / 60.0)))
                       : (last.lapCurrentLapTimeSec + (1.0f / 60.0f)));

        float updatedOfficialTime = 0.0f;
        if (endExclusive < samples.size()) {
            const int32_t nextLapNo = samples[endExclusive].lap;
            const float prevLapLastVal = last.lapLastLapTimeSec;
            const std::size_t forwardLimit = std::min(samples.size(), endExclusive + static_cast<std::size_t>(450));
            for (std::size_t k = endExclusive; k < forwardLimit; ++k) {
                if (samples[k].lap != nextLapNo && k > endExclusive + 5) {
                    break;
                }
                const float cand = samples[k].lapLastLapTimeSec;
                if (cand > 5.0f && cand != prevLapLastVal &&
                    (!hasSessionClock || segmentDurationSec <= 1.0f || std::fabs(cand - segmentDurationSec) < 1.5f)) {
                    updatedOfficialTime = cand;
                    break;
                }
            }
            // Test sources / mocks that set LapLastLapTime exclusively on tick 0 (and 0 on tick 1)
            if (updatedOfficialTime <= 0.0f) {
                const float tick0Cand = samples[endExclusive].lapLastLapTimeSec;
                const bool tick1Zero = (endExclusive + 1 >= samples.size()) || (samples[endExclusive + 1].lapLastLapTimeSec <= 0.0f);
                if (tick0Cand > 5.0f && tick1Zero &&
                    (!hasSessionClock || segmentDurationSec <= 1.0f || std::fabs(tick0Cand - segmentDurationSec) < 0.75f)) {
                    updatedOfficialTime = tick0Cand;
                }
            }
        }

        float computedLapTime = 0.0f;
        if (updatedOfficialTime > 5.0f) {
            computedLapTime = updatedOfficialTime;
        } else if (last.lapCurrentLapTimeSec > 5.0f &&
                   (!hasSessionClock || segmentDurationSec <= 1.0f ||
                    std::fabs((last.lapCurrentLapTimeSec + (1.0f / 60.0f)) - segmentDurationSec) < 2.0f)) {
            computedLapTime = last.lapCurrentLapTimeSec + (1.0f / 60.0f);
        } else {
            computedLapTime = segmentDurationSec;
        }
        lap.lapTimeSeconds = computedLapTime;

        const float coverage = maxPct - minPct;
        const bool isPaceFormation = (!startsInPit && lap.lapNumber <= 0 && (first.lapDistPct > 0.12f || peakSpeedKmh < 125.0f));
        if (isPaceFormation) {
            lap.isPaceLap = true;
            lap.isOutLap = false;
        } else if (startsInPit || (laps.empty() && first.lapDistPct > 0.12f && peakSpeedKmh < 130.0f)) {
            lap.isOutLap = true;
        } else if (endsInPit) {
            lap.isInLap = true;
            lap.isOutLap = false;
        } else if (coverage < 0.85f || count < 30 || lap.lapTimeSeconds <= 5.0f) {
            lap.isIncomplete = true;
        }

        lap.isValid = !lap.isOutLap && !lap.isInLap && !lap.isPaceLap && !lap.isIncomplete &&
                      !lap.isFirstLaunchLap && lap.incidentCount == 0 && count >= 30 &&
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

    // Segment stints across refueling pit stops & tag the first green racing lap (isFirstLaunchLap).
    // Note: in technical analyses (Fuel, Rake, Chassis, Aero), isFirstLaunchLap IS included;
    // it is only excluded from Record / Ghost / Setup Pace consistency!
    std::size_t racingLapCount = 0;
    for (const auto& lap : laps) {
        if (!lap.isOutLap && !lap.isPaceLap && !lap.isIncomplete && !lap.isInLap) {
            ++racingLapCount;
        }
    }
    int32_t currentStint = 1;
    for (std::size_t i = 0; i < laps.size(); ++i) {
        if (i > 0) {
            const float prevEndFuel = laps[i - 1].fuelEndLiters;
            if (laps[i].hadRefuel || (laps[i].fuelStartLiters > prevEndFuel + 1.5f && prevEndFuel > 0.5f)) {
                ++currentStint;
            }
        }
        laps[i].stintIndex = currentStint;
    }
    if (racingLapCount >= 2) {
        for (auto& lap : laps) {
            if (!lap.isOutLap && !lap.isPaceLap && !lap.isIncomplete && !lap.isInLap) {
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
        s.hasThrottleRawChannel = (fieldMap.throttleRaw.offset >= 0);
        s.throttleRaw = s.hasThrottleRawChannel ? ReadFloat(frame.data(), header.bufLen, fieldMap.throttleRaw, s.throttle) : s.throttle;
        s.brake = ReadFloat(frame.data(), header.bufLen, fieldMap.brake, 0.0f);
        s.brakeRaw = (fieldMap.brakeRaw.offset >= 0) ? ReadFloat(frame.data(), header.bufLen, fieldMap.brakeRaw, s.brake) : s.brake;
        s.clutch = ReadFloat(frame.data(), header.bufLen, fieldMap.clutch, 0.0f);
        s.steeringWheelAngleRad = ReadFloat(frame.data(), header.bufLen, fieldMap.steeringWheelAngle, 0.0f);
        s.yawRad = ReadFloat(frame.data(), header.bufLen, fieldMap.yaw, 0.0f);
        s.yawRateRadS = ReadFloat(frame.data(), header.bufLen, fieldMap.yawRate, 0.0f);
        s.latAccelMs2 = ReadFloat(frame.data(), header.bufLen, fieldMap.latAccel, 0.0f);
        s.longAccelMs2 = ReadFloat(frame.data(), header.bufLen, fieldMap.longAccel, 0.0f);
        s.vertAccelMs2 = ReadFloat(frame.data(), header.bufLen, fieldMap.vertAccel, 9.80665f);
        s.rollRad = ReadFloat(frame.data(), header.bufLen, fieldMap.roll, 0.0f);
        s.rollRateRadS = ReadFloat(frame.data(), header.bufLen, fieldMap.rollRate, 0.0f);
        s.pitchRad = ReadFloat(frame.data(), header.bufLen, fieldMap.pitch, 0.0f);
        s.pitchRateRadS = ReadFloat(frame.data(), header.bufLen, fieldMap.pitchRate, 0.0f);
        s.hasVertRollPitchRateChannels = (fieldMap.vertAccel.offset >= 0 || fieldMap.rollRate.offset >= 0 || fieldMap.pitchRate.offset >= 0);
        s.hasGpsChannels = (fieldMap.gpsLat.offset >= 0 && fieldMap.gpsLon.offset >= 0);
        if (s.hasGpsChannels) {
            s.gpsLatDeg = ReadDouble(frame.data(), header.bufLen, fieldMap.gpsLat, 0.0);
            s.gpsLonDeg = ReadDouble(frame.data(), header.bufLen, fieldMap.gpsLon, 0.0);
            s.gpsAltMeters = ReadFloat(frame.data(), header.bufLen, fieldMap.gpsAlt, 0.0f);
        }
        s.velocityX = ReadFloat(frame.data(), header.bufLen, fieldMap.velocityX, s.speedMs);
        s.velocityY = ReadFloat(frame.data(), header.bufLen, fieldMap.velocityY, 0.0f);
        s.velocityZ = ReadFloat(frame.data(), header.bufLen, fieldMap.velocityZ, 0.0f);
        s.rpm = ReadFloat(frame.data(), header.bufLen, fieldMap.rpm, 0.0f);
        s.hasShiftIndicatorChannel = (fieldMap.shiftIndicatorPct.offset >= 0);
        s.shiftIndicatorPct = ReadFloat(frame.data(), header.bufLen, fieldMap.shiftIndicatorPct, 0.0f);
        s.gear = static_cast<int8_t>(ReadInt(frame.data(), header.bufLen, fieldMap.gear, 0));

        s.trackTempC = ReadFloat(frame.data(), header.bufLen, fieldMap.trackTemp, recording.metadata.track.trackTempC);
        s.airTempC = ReadFloat(frame.data(), header.bufLen, fieldMap.airTemp, recording.metadata.track.airTempC);
        s.airDensityKgM3 = ReadFloat(frame.data(), header.bufLen, fieldMap.airDensity, 1.225f);
        s.airPressureHg = ReadFloat(frame.data(), header.bufLen, fieldMap.airPressure, 29.92f);
        s.hasWeatherChannels = (fieldMap.trackTemp.offset >= 0 || fieldMap.airTemp.offset >= 0 ||
                                fieldMap.relativeHumidity.offset >= 0 || fieldMap.trackWetness.offset >= 0);
        if (fieldMap.relativeHumidity.offset >= 0) {
            const float rawHum = ReadFloat(frame.data(), header.bufLen, fieldMap.relativeHumidity, 0.0f);
            s.relativeHumidityPct = std::clamp((rawHum <= 1.05f) ? (rawHum * 100.0f) : rawHum, 0.0f, 100.0f);
        }
        if (fieldMap.precipitation.offset >= 0) {
            const float rawPrecip = ReadFloat(frame.data(), header.bufLen, fieldMap.precipitation, 0.0f);
            s.precipitationPct = std::clamp((rawPrecip <= 1.05f) ? (rawPrecip * 100.0f) : rawPrecip, 0.0f, 100.0f);
        }
        s.windVelMs = ReadFloat(frame.data(), header.bufLen, fieldMap.windVel, 0.0f);
        s.windDirRad = ReadFloat(frame.data(), header.bufLen, fieldMap.windDir, 0.0f);
        s.trackWetness = static_cast<int8_t>(std::clamp(ReadInt(frame.data(), header.bufLen, fieldMap.trackWetness, 0), 0, 7));
        s.skies = static_cast<int8_t>(std::clamp(ReadInt(frame.data(), header.bufLen, fieldMap.skies, 0), 0, 3));
        s.hasEngineHealthChannels = (fieldMap.waterTemp.offset >= 0 || fieldMap.oilTemp.offset >= 0 || fieldMap.oilPress.offset >= 0);
        s.waterTempC = ReadFloat(frame.data(), header.bufLen, fieldMap.waterTemp, 0.0f);
        s.oilTempC = ReadFloat(frame.data(), header.bufLen, fieldMap.oilTemp, 0.0f);
        s.oilPressBar = ReadFloat(frame.data(), header.bufLen, fieldMap.oilPress, 0.0f);
        s.engineWarnings = static_cast<uint32_t>(ReadInt(frame.data(), header.bufLen, fieldMap.engineWarnings, 0));
        s.hasRaceStrategyChannels = (fieldMap.sessionFlags.offset >= 0 || fieldMap.pitRepairLeft.offset >= 0);
        s.sessionFlags = static_cast<uint32_t>(ReadInt(frame.data(), header.bufLen, fieldMap.sessionFlags, 0));
        s.pitRepairLeftSec = ReadFloat(frame.data(), header.bufLen, fieldMap.pitRepairLeft, 0.0f);
        s.pitOptRepairLeftSec = ReadFloat(frame.data(), header.bufLen, fieldMap.pitOptRepairLeft, 0.0f);
        s.sessionLapsRemain = ReadInt(frame.data(), header.bufLen, fieldMap.sessionLapsRemainEx, -1);
        s.sessionTimeRemainSec = static_cast<float>(ReadDouble(frame.data(), header.bufLen, fieldMap.sessionTimeRemain, 0.0));
        s.playerTrackSurface = static_cast<int8_t>(std::clamp(ReadInt(frame.data(), header.bufLen, fieldMap.playerTrackSurface, 3), -1, 4));
        s.playerTrackSurfaceMaterial = static_cast<int8_t>(std::clamp(ReadInt(frame.data(), header.bufLen, fieldMap.playerTrackSurfaceMaterial, 0), 0, 63));
        s.hasFfbPctTorqueChannel = (fieldMap.steeringWheelPctTorque.offset >= 0);
        s.steeringWheelPctTorque = std::fabs(ReadFloat(frame.data(), header.bufLen, fieldMap.steeringWheelPctTorque, 0.0f));
        s.steeringWheelPeakForceNm = ReadFloat(frame.data(), header.bufLen, fieldMap.steeringWheelPeakForceNm, 0.0f);
        if (fieldMap.carIdxLapDistPct.offset >= 0 && fieldMap.carIdxLapDistPct.type == irsdk::VarType::Float &&
            fieldMap.carIdxLapDistPct.count > 1) {
            const int playerIdx = ReadInt(frame.data(), header.bufLen, fieldMap.playerCarIdx, -1);
            const int count = std::min(fieldMap.carIdxLapDistPct.count, 64);
            const std::size_t baseOff = static_cast<std::size_t>(fieldMap.carIdxLapDistPct.offset);
            if (baseOff + static_cast<std::size_t>(count) * sizeof(float) <= static_cast<std::size_t>(header.bufLen)) {
                const float trkLen = (recording.metadata.track.trackLengthMeters > 100.0f) ? recording.metadata.track.trackLengthMeters : 3660.0f;
                float minGapPct = 1.0f;
                for (int c = 0; c < count; ++c) {
                    if (c == playerIdx) continue;
                    float pct = -1.0f;
                    std::memcpy(&pct, frame.data() + baseOff + static_cast<std::size_t>(c) * sizeof(float), sizeof(float));
                    if (pct >= 0.0f && pct <= 1.0f) {
                        float diff = pct - s.lapDistPct;
                        if (diff < 0.0f) diff += 1.0f;
                        if (diff > 0.0004f && diff < minGapPct) minGapPct = diff;
                    }
                }
                if (minGapPct < 0.5f) s.nearestCarAheadMeters = minGapPct * trkLen;
            }
        }
        s.fuelLevelLiters = ReadFloat(frame.data(), header.bufLen, fieldMap.fuelLevel, 25.0f);
        const float rawFuelUse = ReadFloat(frame.data(), header.bufLen, fieldMap.fuelUsePerHour, 0.0f);
        const float fuelDensity = (recording.metadata.fuelKgPerLtr > 0.4f && recording.metadata.fuelKgPerLtr < 1.5f)
                                      ? recording.metadata.fuelKgPerLtr
                                      : gr86::kFuelDensityKgPerLtr;
        s.fuelUsePerHourL = fieldMap.fuelUseIsKgPerHour ? SafeDivide(rawFuelUse, fuelDensity, rawFuelUse) : rawFuelUse;

        s.hasWheelSpeedChannels = (fieldMap.wheelSpeed[0].offset >= 0 || fieldMap.wheelSpeed[2].offset >= 0);
        s.hasSurfaceTempChannels = (fieldMap.tireSurfaceTemp[0][1].offset >= 0 || fieldMap.tireSurfaceTemp[1][1].offset >= 0);
        s.hasRideHeightChannels = (fieldMap.rideHeight[0].offset >= 0 && fieldMap.rideHeight[2].offset >= 0);
        s.hasBrakeAbsCutChannel = (fieldMap.brakeAbsCutPct.offset >= 0);
        s.hasSteeringTorqueChannel = (fieldMap.steeringWheelTorque.offset >= 0);
        s.splitterRideHeightM = ReadFloat(frame.data(), header.bufLen, fieldMap.splitterRideHeight, 0.0f);
        if (s.hasBrakeAbsCutChannel) {
            // In iRacing .ibt, BrakeABScutPct is 1.0 when 100% brake pressure passes through (0% cut)
            // and drops below 1.0 when ABS bleeds pressure (e.g. 0.85 = 15% ABS cut).
            const float rawPass = ReadFloat(frame.data(), header.bufLen, fieldMap.brakeAbsCutPct, 1.0f);
            if (s.brake > 0.03f || s.brakeAbsActive) {
                const float passNorm = (rawPass > 1.05f) ? (rawPass / 100.0f) : rawPass;
                s.brakeAbsCutPct = std::clamp((1.0f - passNorm) * 100.0f, 0.0f, 100.0f);
            } else {
                s.brakeAbsCutPct = 0.0f;
            }
        }
        s.steeringWheelTorqueNm = ReadFloat(frame.data(), header.bufLen, fieldMap.steeringWheelTorque, 0.0f);
        if (fieldMap.dcAbs.offset >= 0) {
            s.liveAbsDial = static_cast<int8_t>(std::clamp(static_cast<int>(std::lround(ReadFloat(frame.data(), header.bufLen, fieldMap.dcAbs, -1.0f))), 0, 12));
        }
        if (fieldMap.dcTc.offset >= 0) {
            s.liveTcDial = static_cast<int8_t>(std::clamp(static_cast<int>(std::lround(ReadFloat(frame.data(), header.bufLen, fieldMap.dcTc, -1.0f))), 0, 12));
        }
        for (std::size_t c = 0; c < 4; ++c) {
            s.shockDeflM[c] = ReadFloat(frame.data(), header.bufLen, fieldMap.shockDefl[c], 0.0f);
            s.shockVelMs[c] = ReadFloat(frame.data(), header.bufLen, fieldMap.shockVel[c], 0.0f);
            s.rideHeightM[c] = ReadFloat(frame.data(), header.bufLen, fieldMap.rideHeight[c], 0.0f);
            s.brakeLinePressBar[c] = ReadFloat(frame.data(), header.bufLen, fieldMap.brakeLinePress[c], 0.0f);
            // Leave 0.0 / -1.0 when binary channel is absent so real SessionInfo YAML values are never overwritten by fake defaults
            s.tirePressureKpa[c] = (fieldMap.tirePress[c].offset >= 0)
                                       ? ReadFloat(frame.data(), header.bufLen, fieldMap.tirePress[c], 0.0f)
                                       : 0.0f;
            s.wheelSpeedMs[c] = ReadFloat(frame.data(), header.bufLen, fieldMap.wheelSpeed[c], s.speedMs);
            for (std::size_t omi = 0; omi < 3; ++omi) {
                s.tireTempC[c][omi] = (fieldMap.tireTemp[c][omi].offset >= 0)
                                          ? ReadFloat(frame.data(), header.bufLen, fieldMap.tireTemp[c][omi], 0.0f)
                                          : 0.0f;
                s.tireSurfaceTempC[c][omi] = (fieldMap.tireSurfaceTemp[c][omi].offset >= 0)
                                                 ? ReadFloat(frame.data(), header.bufLen, fieldMap.tireSurfaceTemp[c][omi], s.tireTempC[c][omi])
                                                 : s.tireTempC[c][omi];
                if (fieldMap.tireWear[c][omi].offset >= 0) {
                    float rawWear = ReadFloat(frame.data(), header.bufLen, fieldMap.tireWear[c][omi], -1.0f);
                    // iRacing binary .ibt logs LFwearL..RRwearR as 0.0..1.0 fraction; convert to 0..100%
                    if (rawWear >= 0.0f && rawWear <= 1.05f) {
                        rawWear *= 100.0f;
                    }
                    s.tireWearPct[c][omi] = std::clamp(rawWear, 0.0f, 100.0f);
                } else {
                    s.tireWearPct[c][omi] = -1.0f;
                }
            }
        }

        s.brakeAbsActive = ReadBool(frame.data(), header.bufLen, fieldMap.brakeAbsActive, false);
        s.isInPitLane = ReadBool(frame.data(), header.bufLen, fieldMap.isInPitLane, false);
        s.onTrack = ReadBool(frame.data(), header.bufLen, fieldMap.onTrack, true);

        rawSamples.push_back(s);
    }

    // Capture true end-of-run tire snapshot from the final recorded .ibt frames (where iRacing writes pit-updated
    // LFtempCL/CM/CR, LFwearL/M/R, and LFpress when stopping in boxes at the end of a stint)
    if (!rawSamples.empty()) {
        const auto& lastFrame = rawSamples.back();
        const auto& firstFrame = rawSamples.front();
        for (std::size_t c = 0; c < 4; ++c) {
            if (lastFrame.tirePressureKpa[c] > 70.0f) {
                recording.metadata.setup.lastHotPsi[c] = lastFrame.tirePressureKpa[c] * 0.14503774f;
            }
            const bool lastTempValid = (lastFrame.tireTempC[c][0] > 15.0f &&
                                        lastFrame.tireTempC[c][1] > 15.0f &&
                                        lastFrame.tireTempC[c][2] > 15.0f);
            const bool tempChangedFromStart =
                std::fabs(lastFrame.tireTempC[c][1] - firstFrame.tireTempC[c][1]) > 0.25f ||
                std::fabs(lastFrame.tireTempC[c][0] - lastFrame.tireTempC[c][2]) > 0.25f;
            if (lastTempValid && (tempChangedFromStart || recording.metadata.setup.lastTempsOmiC[c][1] <= 1.0f)) {
                recording.metadata.setup.lastTempsOmiC[c] = lastFrame.tireTempC[c];
            }
            const bool lastWearValid = (lastFrame.tireWearPct[c][0] >= 0.0f &&
                                        lastFrame.tireWearPct[c][1] >= 0.0f &&
                                        lastFrame.tireWearPct[c][2] >= 0.0f);
            const bool wearChanged = (lastFrame.tireWearPct[c][0] < 99.8f ||
                                      lastFrame.tireWearPct[c][1] < 99.8f ||
                                      lastFrame.tireWearPct[c][2] < 99.8f);
            if (lastWearValid && wearChanged) {
                recording.metadata.setup.treadRemainingPct[c] = lastFrame.tireWearPct[c];
            }
        }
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
        WriteField(frame.data(), varHeaders[idx++].offset, s.relativeHumidityPct / 100.0f);
        WriteField(frame.data(), varHeaders[idx++].offset, static_cast<int32_t>(s.trackWetness));
        WriteField(frame.data(), varHeaders[idx++].offset, s.precipitationPct / 100.0f);
        WriteField(frame.data(), varHeaders[idx++].offset, s.windVelMs);
        WriteField(frame.data(), varHeaders[idx++].offset, s.windDirRad);
        WriteField(frame.data(), varHeaders[idx++].offset, static_cast<int32_t>(s.skies));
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
