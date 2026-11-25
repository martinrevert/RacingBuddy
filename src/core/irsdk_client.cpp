#include "core/irsdk_client.hpp"
#include "core/ibt_reader.hpp"
#include "core/logger.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>

namespace rb {
namespace {

void AssignIfMatch(std::string_view name,
                   int32_t offset,
                   irsdk::VarType type,
                   int32_t count,
                   auto& table) noexcept {
    const auto field = std::remove_reference_t<decltype(table.speed)>{offset, type, count};
    if (name == "SessionTime") table.sessionTime = field;
    else if (name == "Lap") table.lap = field;
    else if (name == "PlayerCarMyIncidentCount") table.incidentCount = field;
    else if (name == "LapDist") table.lapDist = field;
    else if (name == "LapDistPct") table.lapDistPct = field;
    else if (name == "LapCurrentLapTime") table.lapCurrentLapTime = field;
    else if (name == "LapLastLapTime") table.lapLastLapTime = field;
    else if (name == "LapBestLapTime") table.lapBestLapTime = field;
    else if (name == "Speed") table.speed = field;
    else if (name == "Throttle") table.throttle = field;
    else if (name == "ThrottleRaw") table.throttleRaw = field;
    else if (name == "Brake") table.brake = field;
    else if (name == "BrakeRaw") table.brakeRaw = field;
    else if (name == "Clutch") table.clutch = field;
    else if (name == "SteeringWheelAngle") table.steeringWheelAngle = field;
    else if (name == "Yaw") table.yaw = field;
    else if (name == "YawRate") table.yawRate = field;
    else if (name == "LatAccel") table.latAccel = field;
    else if (name == "LongAccel") table.longAccel = field;
    else if (name == "VertAccel") table.vertAccel = field;
    else if (name == "Roll") table.roll = field;
    else if (name == "RollRate") table.rollRate = field;
    else if (name == "Pitch") table.pitch = field;
    else if (name == "PitchRate") table.pitchRate = field;
    else if (name == "Lat") table.gpsLat = field;
    else if (name == "Lon") table.gpsLon = field;
    else if (name == "Alt") table.gpsAlt = field;
    else if (name == "VelocityX") table.velocityX = field;
    else if (name == "VelocityY") table.velocityY = field;
    else if (name == "VelocityZ") table.velocityZ = field;
    else if (name == "RPM") table.rpm = field;
    else if (name == "ShiftIndicatorPct") table.shiftIndicatorPct = field;
    else if (name == "Gear") table.gear = field;
    else if (name == "TrackTempCrew" || name == "TrackTemp") table.trackTemp = field;
    else if (name == "AirTemp") table.airTemp = field;
    else if (name == "AirDensity") table.airDensity = field;
    else if (name == "AirPressure") table.airPressure = field;
    else if (name == "RelativeHumidity") table.relativeHumidity = field;
    else if (name == "TrackWetness") table.trackWetness = field;
    else if (name == "Precipitation") table.precipitation = field;
    else if (name == "WindVel") table.windVel = field;
    else if (name == "WindDir") table.windDir = field;
    else if (name == "Skies") table.skies = field;
    else if (name == "WaterTemp") table.waterTemp = field;
    else if (name == "OilTemp") table.oilTemp = field;
    else if (name == "OilPress") table.oilPress = field;
    else if (name == "EngineWarnings") table.engineWarnings = field;
    else if (name == "SessionFlags") table.sessionFlags = field;
    else if (name == "PitRepairLeft") table.pitRepairLeft = field;
    else if (name == "PitOptRepairLeft") table.pitOptRepairLeft = field;
    else if (name == "SessionLapsRemainEx") table.sessionLapsRemainEx = field;
    else if (name == "SessionTimeRemain") table.sessionTimeRemain = field;
    else if (name == "PlayerCarIdx") table.playerCarIdx = field;
    else if (name == "CarIdxLapDistPct") table.carIdxLapDistPct = field;
    else if (name == "PlayerTrackSurface") table.playerTrackSurface = field;
    else if (name == "PlayerTrackSurfaceMaterial") table.playerTrackSurfaceMaterial = field;
    else if (name == "SteeringWheelPctTorque" || name == "SteeringWheelPctTorqueSign") table.steeringWheelPctTorque = field;
    else if (name == "SteeringWheelPeakForceNm") table.steeringWheelPeakForceNm = field;
    else if (name == "FuelLevel") table.fuelLevel = field;
    else if (name == "FuelUsePerHour") table.fuelUsePerHour = field;

    if (name == "BrakeABSactive") table.brakeAbsActive = field;
    else if (name == "IsInPitLane" || name == "OnPitRoad") table.isInPitLane = field;
    else if (name == "IsOnTrack") table.onTrack = field;
    else if (name == "LFshockDefl") table.shockDefl[0] = field;
    else if (name == "RFshockDefl") table.shockDefl[1] = field;
    else if (name == "LRshockDefl") table.shockDefl[2] = field;
    else if (name == "RRshockDefl") table.shockDefl[3] = field;
    else if (name == "LFshockVel") table.shockVel[0] = field;
    else if (name == "RFshockVel") table.shockVel[1] = field;
    else if (name == "LRshockVel") table.shockVel[2] = field;
    else if (name == "RRshockVel") table.shockVel[3] = field;
    else if (name == "LFpressure") table.tirePress[0] = field;
    else if (name == "RFpressure") table.tirePress[1] = field;
    else if (name == "LRpressure") table.tirePress[2] = field;
    else if (name == "RRpressure") table.tirePress[3] = field;
    else if (name == "LFtempCL") table.tireTemp[0][0] = field;
    else if (name == "LFtempCM") table.tireTemp[0][1] = field;
    else if (name == "LFtempCR") table.tireTemp[0][2] = field;
    else if (name == "RFtempCL") table.tireTemp[1][2] = field;
    else if (name == "RFtempCM") table.tireTemp[1][1] = field;
    else if (name == "RFtempCR") table.tireTemp[1][0] = field;
    else if (name == "LRtempCL") table.tireTemp[2][0] = field;
    else if (name == "LRtempCM") table.tireTemp[2][1] = field;
    else if (name == "LRtempCR") table.tireTemp[2][2] = field;
    else if (name == "RRtempCL") table.tireTemp[3][2] = field;
    else if (name == "RRtempCM") table.tireTemp[3][1] = field;
    else if (name == "RRtempCR") table.tireTemp[3][0] = field;
    else if (name == "LFtempL") table.tireSurfaceTemp[0][0] = field;
    else if (name == "LFtempM") table.tireSurfaceTemp[0][1] = field;
    else if (name == "LFtempR") table.tireSurfaceTemp[0][2] = field;
    else if (name == "RFtempL") table.tireSurfaceTemp[1][2] = field;
    else if (name == "RFtempM") table.tireSurfaceTemp[1][1] = field;
    else if (name == "RFtempR") table.tireSurfaceTemp[1][0] = field;
    else if (name == "LRtempL") table.tireSurfaceTemp[2][0] = field;
    else if (name == "LRtempM") table.tireSurfaceTemp[2][1] = field;
    else if (name == "LRtempR") table.tireSurfaceTemp[2][2] = field;
    else if (name == "RRtempL") table.tireSurfaceTemp[3][2] = field;
    else if (name == "RRtempM") table.tireSurfaceTemp[3][1] = field;
    else if (name == "RRtempR") table.tireSurfaceTemp[3][0] = field;
    else if (name == "LFspeed") table.wheelSpeed[0] = field;
    else if (name == "RFspeed") table.wheelSpeed[1] = field;
    else if (name == "LRspeed") table.wheelSpeed[2] = field;
    else if (name == "RRspeed") table.wheelSpeed[3] = field;
    else if (name == "LFwearL") table.tireWear[0][0] = field;
    else if (name == "LFwearM") table.tireWear[0][1] = field;
    else if (name == "LFwearR") table.tireWear[0][2] = field;
    else if (name == "RFwearL") table.tireWear[1][2] = field;
    else if (name == "RFwearM") table.tireWear[1][1] = field;
    else if (name == "RFwearR") table.tireWear[1][0] = field;
    else if (name == "LRwearL") table.tireWear[2][0] = field;
    else if (name == "LRwearM") table.tireWear[2][1] = field;
    else if (name == "LRwearR") table.tireWear[2][2] = field;
    else if (name == "RRwearL") table.tireWear[3][2] = field;
    else if (name == "RRwearM") table.tireWear[3][1] = field;
    else if (name == "RRwearR") table.tireWear[3][0] = field;
    else if (name == "LFrideHeight") table.rideHeight[0] = field;
    else if (name == "RFrideHeight") table.rideHeight[1] = field;
    else if (name == "LRrideHeight") table.rideHeight[2] = field;
    else if (name == "RRrideHeight") table.rideHeight[3] = field;
    else if (name == "CFSRrideHeight") table.splitterRideHeight = field;
    else if (name == "BrakeABScutPct") table.brakeAbsCutPct = field;
    else if (name == "LFbrakeLinePress") table.brakeLinePress[0] = field;
    else if (name == "RFbrakeLinePress") table.brakeLinePress[1] = field;
    else if (name == "LRbrakeLinePress") table.brakeLinePress[2] = field;
    else if (name == "RRbrakeLinePress") table.brakeLinePress[3] = field;
    else if (name == "SteeringWheelTorque") table.steeringWheelTorque = field;
    else if (name == "dcABS") table.dcAbs = field;
    else if (name == "dcTractionControl") table.dcTc = field;
}

template <typename CachedVarT>
[[nodiscard]] double ReadScalarDouble(const char* frame, int32_t frameLen, const CachedVarT& v, double fallback = 0.0) noexcept {
    if (v.offset < 0) return fallback;
    const std::size_t sz = irsdk::VarTypeSize(v.type);
    if (sz == 0 || static_cast<std::size_t>(v.offset) + sz > static_cast<std::size_t>(frameLen)) {
        return fallback;
    }
    const char* p = frame + v.offset;
    switch (v.type) {
        case irsdk::VarType::Char: {
            int8_t val = 0;
            std::memcpy(&val, p, 1);
            return static_cast<double>(val);
        }
        case irsdk::VarType::Bool: {
            uint8_t val = 0;
            std::memcpy(&val, p, 1);
            return val != 0 ? 1.0 : 0.0;
        }
        case irsdk::VarType::Int: {
            int32_t val = 0;
            std::memcpy(&val, p, 4);
            return static_cast<double>(val);
        }
        case irsdk::VarType::BitField: {
            uint32_t val = 0;
            std::memcpy(&val, p, 4);
            return static_cast<double>(val);
        }
        case irsdk::VarType::Float: {
            float val = 0.0f;
            std::memcpy(&val, p, 4);
            return std::isfinite(val) ? static_cast<double>(val) : fallback;
        }
        case irsdk::VarType::Double: {
            double val = 0.0;
            std::memcpy(&val, p, 8);
            return std::isfinite(val) ? val : fallback;
        }
    }
    return fallback;
}

template <typename CachedVarT>
[[nodiscard]] float ReadScalarFloat(const char* frame, int32_t frameLen, const CachedVarT& v, float fallback = 0.0f) noexcept {
    return static_cast<float>(ReadScalarDouble(frame, frameLen, v, static_cast<double>(fallback)));
}

template <typename CachedVarT>
[[nodiscard]] int32_t ReadScalarInt(const char* frame, int32_t frameLen, const CachedVarT& v, int32_t fallback = 0) noexcept {
    if (v.offset < 0) return fallback;
    if (v.type == irsdk::VarType::Int && static_cast<std::size_t>(v.offset) + 4 <= static_cast<std::size_t>(frameLen)) {
        int32_t val = 0;
        std::memcpy(&val, frame + v.offset, 4);
        return val;
    }
    return static_cast<int32_t>(std::lround(ReadScalarDouble(frame, frameLen, v, static_cast<double>(fallback))));
}

template <typename CachedVarT>
[[nodiscard]] bool ReadScalarBool(const char* frame, int32_t frameLen, const CachedVarT& v, bool fallback = false) noexcept {
    if (v.offset < 0) return fallback;
    return ReadScalarDouble(frame, frameLen, v, fallback ? 1.0 : 0.0) > 0.5;
}

} // namespace

LiveIrSdkSource::~LiveIrSdkSource() {
    Disconnect();
}

bool LiveIrSdkSource::Connect() {
    if (connected_) return true;

    hMemMapFile_ = OpenFileMapping(FILE_MAP_READ, FALSE, IRSDK_MEMMAPFILENAME);
    if (!hMemMapFile_) {
        return false;
    }

    header_ = static_cast<const irsdk::Header*>(MapViewOfFile(hMemMapFile_, FILE_MAP_READ, 0, 0, 0));
    if (!header_) {
        Disconnect();
        return false;
    }

    hDataValidEvent_ = OpenEvent(SYNCHRONIZE, FALSE, IRSDK_DATAVALIDEVENTNAME);
    if (!hDataValidEvent_) {
        Disconnect();
        return false;
    }

    if (header_->ver != irsdk::kVersion || (header_->status & irsdk::kStatusConnected) == 0) {
        RB_LOG_DEBUG("iRacing shared memory present but not active (ver={}, status={})",
                     header_->ver, header_->status);
        Disconnect();
        return false;
    }

    lastVarHeaderOffset_ = -1;
    lastNumVars_ = -1;
    lastTick_ = -1;
    lastSessionInfoUpdate_ = -1;
    CacheOffsets(header_);
    CheckSessionInfoUpdate(header_);

    lastValidPacketTime_ = std::chrono::steady_clock::now();
    connected_ = true;
    RB_LOG_INFO("Connected to iRacing live shared memory (numVars={}, bufLen={})",
                header_->numVars, header_->bufLen);
    return true;
}

void LiveIrSdkSource::Disconnect() {
    if (connected_) {
        RB_LOG_INFO("Disconnected from iRacing live shared memory");
    }
    connected_ = false;
    if (hDataValidEvent_) {
        CloseHandle(hDataValidEvent_);
        hDataValidEvent_ = nullptr;
    }
    if (header_) {
        UnmapViewOfFile(header_);
        header_ = nullptr;
    }
    if (hMemMapFile_) {
        CloseHandle(hMemMapFile_);
        hMemMapFile_ = nullptr;
    }
    offsets_ = OffsetTable{};
    lastVarHeaderOffset_ = -1;
    lastNumVars_ = -1;
    lastTick_ = -1;
    lastSessionInfoUpdate_ = -1;
}

void LiveIrSdkSource::CacheOffsets(const irsdk::Header* header) {
    if (!header || header->numVars <= 0 || header->varHeaderOffset <= 0) return;
    if (header->varHeaderOffset == lastVarHeaderOffset_ && header->numVars == lastNumVars_) {
        return;
    }

    offsets_ = OffsetTable{};
    const auto* vars = reinterpret_cast<const irsdk::VarHeader*>(
        reinterpret_cast<const char*>(header) + header->varHeaderOffset);

    for (int32_t i = 0; i < header->numVars; ++i) {
        const auto& v = vars[i];
        const std::size_t len = strnlen(v.name, irsdk::kMaxString);
        const std::string_view vName(v.name, len);
        AssignIfMatch(vName, v.offset, static_cast<irsdk::VarType>(v.type), v.count, offsets_);
        if (vName == "FuelUsePerHour") {
            const std::size_t ulen = strnlen(v.unit, irsdk::kMaxString);
            const std::string_view unit(v.unit, ulen);
            offsets_.fuelUseIsKgPerHour = (unit.find("kg") != std::string_view::npos || unit.find("KG") != std::string_view::npos);
        }
    }

    lastVarHeaderOffset_ = header->varHeaderOffset;
    lastNumVars_ = header->numVars;
}

bool LiveIrSdkSource::ReadLatestAtomicBuffer(const irsdk::Header* header, int32_t& outTick) {
    if (!header || header->numBuf <= 0 || header->bufLen <= 0 ||
        static_cast<std::size_t>(header->bufLen) > scratchFrame_.size()) {
        return false;
    }

    const int32_t numBuf = std::min(header->numBuf, irsdk::kMaxBufs);
    for (int attempt = 0; attempt < 2; ++attempt) {
        int32_t latestTick = -1;
        int32_t latestIdx = -1;
        for (int32_t i = 0; i < numBuf; ++i) {
            if (header->varBuf[i].tickCount > latestTick) {
                latestTick = header->varBuf[i].tickCount;
                latestIdx = i;
            }
        }
        if (latestIdx < 0 || latestTick == lastTick_) {
            return false;
        }

        const auto& buf = header->varBuf[latestIdx];
        if (buf.bufOffset <= 0) return false;
        const char* src = reinterpret_cast<const char*>(header) + buf.bufOffset;
        std::memcpy(scratchFrame_.data(), src, static_cast<std::size_t>(header->bufLen));

        // Verify tick did not roll while copying
        if (buf.tickCount == latestTick) {
            outTick = latestTick;
            lastTick_ = latestTick;
            return true;
        }
    }
    return false;
}

void LiveIrSdkSource::DecodeFrame(int32_t tick, int32_t bufLen, TelemetrySample& out) const noexcept {
    const char* f = scratchFrame_.data();
    out = TelemetrySample{};
    out.tickCount = static_cast<uint64_t>(std::max(0, tick));
    out.sessionTimeSec = ReadScalarDouble(f, bufLen, offsets_.sessionTime, 0.0);
    out.lap = ReadScalarInt(f, bufLen, offsets_.lap, 0);
    out.incidentCount = ReadScalarInt(f, bufLen, offsets_.incidentCount, 0);
    out.lapDistMeters = ReadScalarFloat(f, bufLen, offsets_.lapDist, 0.0f);
    out.lapDistPct = ReadScalarFloat(f, bufLen, offsets_.lapDistPct, 0.0f);
    out.lapCurrentLapTimeSec = ReadScalarFloat(f, bufLen, offsets_.lapCurrentLapTime, 0.0f);
    out.lapLastLapTimeSec = ReadScalarFloat(f, bufLen, offsets_.lapLastLapTime, 0.0f);
    out.lapBestLapTimeSec = ReadScalarFloat(f, bufLen, offsets_.lapBestLapTime, 0.0f);
    out.speedMs = ReadScalarFloat(f, bufLen, offsets_.speed, 0.0f);
    out.throttle = ReadScalarFloat(f, bufLen, offsets_.throttle, 0.0f);
    out.hasThrottleRawChannel = (offsets_.throttleRaw.offset >= 0);
    out.throttleRaw = out.hasThrottleRawChannel ? ReadScalarFloat(f, bufLen, offsets_.throttleRaw, out.throttle) : out.throttle;
    out.brake = ReadScalarFloat(f, bufLen, offsets_.brake, 0.0f);
    out.brakeRaw = (offsets_.brakeRaw.offset >= 0) ? ReadScalarFloat(f, bufLen, offsets_.brakeRaw, out.brake) : out.brake;
    out.clutch = ReadScalarFloat(f, bufLen, offsets_.clutch, 0.0f);
    out.steeringWheelAngleRad = ReadScalarFloat(f, bufLen, offsets_.steeringWheelAngle, 0.0f);
    out.yawRad = ReadScalarFloat(f, bufLen, offsets_.yaw, 0.0f);
    out.yawRateRadS = ReadScalarFloat(f, bufLen, offsets_.yawRate, 0.0f);
    out.latAccelMs2 = ReadScalarFloat(f, bufLen, offsets_.latAccel, 0.0f);
    out.longAccelMs2 = ReadScalarFloat(f, bufLen, offsets_.longAccel, 0.0f);
    out.vertAccelMs2 = ReadScalarFloat(f, bufLen, offsets_.vertAccel, 9.80665f);
    out.rollRad = ReadScalarFloat(f, bufLen, offsets_.roll, 0.0f);
    out.rollRateRadS = ReadScalarFloat(f, bufLen, offsets_.rollRate, 0.0f);
    out.pitchRad = ReadScalarFloat(f, bufLen, offsets_.pitch, 0.0f);
    out.pitchRateRadS = ReadScalarFloat(f, bufLen, offsets_.pitchRate, 0.0f);
    out.hasVertRollPitchRateChannels = (offsets_.vertAccel.offset >= 0 || offsets_.rollRate.offset >= 0 || offsets_.pitchRate.offset >= 0);
    out.hasGpsChannels = (offsets_.gpsLat.offset >= 0 && offsets_.gpsLon.offset >= 0);
    if (out.hasGpsChannels) {
        out.gpsLatDeg = ReadScalarDouble(f, bufLen, offsets_.gpsLat, 0.0);
        out.gpsLonDeg = ReadScalarDouble(f, bufLen, offsets_.gpsLon, 0.0);
        out.gpsAltMeters = ReadScalarFloat(f, bufLen, offsets_.gpsAlt, 0.0f);
    }
    out.velocityX = ReadScalarFloat(f, bufLen, offsets_.velocityX, out.speedMs);
    out.velocityY = ReadScalarFloat(f, bufLen, offsets_.velocityY, 0.0f);
    out.velocityZ = ReadScalarFloat(f, bufLen, offsets_.velocityZ, 0.0f);
    out.rpm = ReadScalarFloat(f, bufLen, offsets_.rpm, 0.0f);
    out.hasShiftIndicatorChannel = (offsets_.shiftIndicatorPct.offset >= 0);
    out.shiftIndicatorPct = ReadScalarFloat(f, bufLen, offsets_.shiftIndicatorPct, 0.0f);
    out.gear = static_cast<int8_t>(ReadScalarInt(f, bufLen, offsets_.gear, 0));
    out.trackTempC = ReadScalarFloat(f, bufLen, offsets_.trackTemp, 25.0f);
    out.airTempC = ReadScalarFloat(f, bufLen, offsets_.airTemp, 20.0f);
    out.airDensityKgM3 = ReadScalarFloat(f, bufLen, offsets_.airDensity, 1.225f);
    out.airPressureHg = ReadScalarFloat(f, bufLen, offsets_.airPressure, 29.92f);
    out.hasWeatherChannels = (offsets_.trackTemp.offset >= 0 || offsets_.airTemp.offset >= 0 ||
                              offsets_.relativeHumidity.offset >= 0 || offsets_.trackWetness.offset >= 0);
    if (offsets_.relativeHumidity.offset >= 0) {
        const float rawHum = ReadScalarFloat(f, bufLen, offsets_.relativeHumidity, 0.0f);
        out.relativeHumidityPct = std::clamp((rawHum <= 1.05f) ? (rawHum * 100.0f) : rawHum, 0.0f, 100.0f);
    }
    if (offsets_.precipitation.offset >= 0) {
        const float rawPrecip = ReadScalarFloat(f, bufLen, offsets_.precipitation, 0.0f);
        out.precipitationPct = std::clamp((rawPrecip <= 1.05f) ? (rawPrecip * 100.0f) : rawPrecip, 0.0f, 100.0f);
    }
    out.windVelMs = ReadScalarFloat(f, bufLen, offsets_.windVel, 0.0f);
    out.windDirRad = ReadScalarFloat(f, bufLen, offsets_.windDir, 0.0f);
    out.trackWetness = static_cast<int8_t>(std::clamp(ReadScalarInt(f, bufLen, offsets_.trackWetness, 0), 0, 7));
    out.skies = static_cast<int8_t>(std::clamp(ReadScalarInt(f, bufLen, offsets_.skies, 0), 0, 3));
    out.hasEngineHealthChannels = (offsets_.waterTemp.offset >= 0 || offsets_.oilTemp.offset >= 0 || offsets_.oilPress.offset >= 0);
    out.waterTempC = ReadScalarFloat(f, bufLen, offsets_.waterTemp, 0.0f);
    out.oilTempC = ReadScalarFloat(f, bufLen, offsets_.oilTemp, 0.0f);
    out.oilPressBar = ReadScalarFloat(f, bufLen, offsets_.oilPress, 0.0f);
    out.engineWarnings = static_cast<uint32_t>(ReadScalarInt(f, bufLen, offsets_.engineWarnings, 0));
    out.hasRaceStrategyChannels = (offsets_.sessionFlags.offset >= 0 || offsets_.pitRepairLeft.offset >= 0);
    out.sessionFlags = static_cast<uint32_t>(ReadScalarInt(f, bufLen, offsets_.sessionFlags, 0));
    out.pitRepairLeftSec = ReadScalarFloat(f, bufLen, offsets_.pitRepairLeft, 0.0f);
    out.pitOptRepairLeftSec = ReadScalarFloat(f, bufLen, offsets_.pitOptRepairLeft, 0.0f);
    out.sessionLapsRemain = ReadScalarInt(f, bufLen, offsets_.sessionLapsRemainEx, -1);
    out.sessionTimeRemainSec = static_cast<float>(ReadScalarDouble(f, bufLen, offsets_.sessionTimeRemain, 0.0));
    out.playerTrackSurface = static_cast<int8_t>(std::clamp(ReadScalarInt(f, bufLen, offsets_.playerTrackSurface, 3), -1, 4));
    out.playerTrackSurfaceMaterial = static_cast<int8_t>(std::clamp(ReadScalarInt(f, bufLen, offsets_.playerTrackSurfaceMaterial, 0), 0, 63));
    out.hasFfbPctTorqueChannel = (offsets_.steeringWheelPctTorque.offset >= 0);
    out.steeringWheelPctTorque = std::fabs(ReadScalarFloat(f, bufLen, offsets_.steeringWheelPctTorque, 0.0f));
    out.steeringWheelPeakForceNm = ReadScalarFloat(f, bufLen, offsets_.steeringWheelPeakForceNm, 0.0f);
    if (offsets_.carIdxLapDistPct.offset >= 0 && offsets_.carIdxLapDistPct.type == irsdk::VarType::Float &&
        offsets_.carIdxLapDistPct.count > 1) {
        const int playerIdx = ReadScalarInt(f, bufLen, offsets_.playerCarIdx, -1);
        const int count = std::min(offsets_.carIdxLapDistPct.count, 64);
        const std::size_t baseOff = static_cast<std::size_t>(offsets_.carIdxLapDistPct.offset);
        if (baseOff + static_cast<std::size_t>(count) * sizeof(float) <= static_cast<std::size_t>(bufLen)) {
            const float trkLen = (metadata_.track.trackLengthMeters > 100.0f) ? metadata_.track.trackLengthMeters : 3660.0f;
            float minGapPct = 1.0f;
            for (int c = 0; c < count; ++c) {
                if (c == playerIdx) continue;
                float pct = -1.0f;
                std::memcpy(&pct, f + baseOff + static_cast<std::size_t>(c) * sizeof(float), sizeof(float));
                if (pct >= 0.0f && pct <= 1.0f) {
                    float diff = pct - out.lapDistPct;
                    if (diff < 0.0f) diff += 1.0f;
                    if (diff > 0.0004f && diff < minGapPct) minGapPct = diff;
                }
            }
            if (minGapPct < 0.5f) out.nearestCarAheadMeters = minGapPct * trkLen;
        }
    }
    out.fuelLevelLiters = ReadScalarFloat(f, bufLen, offsets_.fuelLevel, 25.0f);
    const float rawFuelUse = ReadScalarFloat(f, bufLen, offsets_.fuelUsePerHour, 0.0f);
    const float fuelDensity = (metadata_.fuelKgPerLtr > 0.4f && metadata_.fuelKgPerLtr < 1.5f)
                                  ? metadata_.fuelKgPerLtr
                                  : gr86::kFuelDensityKgPerLtr;
    out.fuelUsePerHourL = offsets_.fuelUseIsKgPerHour ? SafeDivide(rawFuelUse, fuelDensity, rawFuelUse) : rawFuelUse;

    out.hasWheelSpeedChannels = (offsets_.wheelSpeed[0].offset >= 0 || offsets_.wheelSpeed[2].offset >= 0);
    out.hasSurfaceTempChannels = (offsets_.tireSurfaceTemp[0][1].offset >= 0 || offsets_.tireSurfaceTemp[1][1].offset >= 0);
    out.hasRideHeightChannels = (offsets_.rideHeight[0].offset >= 0 && offsets_.rideHeight[2].offset >= 0);
    out.hasBrakeAbsCutChannel = (offsets_.brakeAbsCutPct.offset >= 0);
    out.hasSteeringTorqueChannel = (offsets_.steeringWheelTorque.offset >= 0);
    out.splitterRideHeightM = ReadScalarFloat(f, bufLen, offsets_.splitterRideHeight, 0.0f);
    if (out.hasBrakeAbsCutChannel) {
        const float rawPass = ReadScalarFloat(f, bufLen, offsets_.brakeAbsCutPct, 1.0f);
        if (out.brake > 0.03f || out.brakeAbsActive) {
            const float passNorm = (rawPass > 1.05f) ? (rawPass / 100.0f) : rawPass;
            out.brakeAbsCutPct = std::clamp((1.0f - passNorm) * 100.0f, 0.0f, 100.0f);
        } else {
            out.brakeAbsCutPct = 0.0f;
        }
    }
    out.steeringWheelTorqueNm = ReadScalarFloat(f, bufLen, offsets_.steeringWheelTorque, 0.0f);
    if (offsets_.dcAbs.offset >= 0) {
        out.liveAbsDial = static_cast<int8_t>(std::clamp(static_cast<int>(std::lround(ReadScalarFloat(f, bufLen, offsets_.dcAbs, -1.0f))), 0, 12));
    }
    if (offsets_.dcTc.offset >= 0) {
        out.liveTcDial = static_cast<int8_t>(std::clamp(static_cast<int>(std::lround(ReadScalarFloat(f, bufLen, offsets_.dcTc, -1.0f))), 0, 12));
    }
    for (std::size_t c = 0; c < 4; ++c) {
        out.shockDeflM[c] = ReadScalarFloat(f, bufLen, offsets_.shockDefl[c], 0.0f);
        out.shockVelMs[c] = ReadScalarFloat(f, bufLen, offsets_.shockVel[c], 0.0f);
        out.rideHeightM[c] = ReadScalarFloat(f, bufLen, offsets_.rideHeight[c], 0.0f);
        out.brakeLinePressBar[c] = ReadScalarFloat(f, bufLen, offsets_.brakeLinePress[c], 0.0f);
        out.tirePressureKpa[c] = (offsets_.tirePress[c].offset >= 0)
                                     ? ReadScalarFloat(f, bufLen, offsets_.tirePress[c], 0.0f)
                                     : 0.0f;
        out.wheelSpeedMs[c] = ReadScalarFloat(f, bufLen, offsets_.wheelSpeed[c], out.speedMs);
        for (std::size_t omi = 0; omi < 3; ++omi) {
            out.tireTempC[c][omi] = (offsets_.tireTemp[c][omi].offset >= 0)
                                        ? ReadScalarFloat(f, bufLen, offsets_.tireTemp[c][omi], 0.0f)
                                        : 0.0f;
            out.tireSurfaceTempC[c][omi] = (offsets_.tireSurfaceTemp[c][omi].offset >= 0)
                                               ? ReadScalarFloat(f, bufLen, offsets_.tireSurfaceTemp[c][omi], out.tireTempC[c][omi])
                                               : out.tireTempC[c][omi];
            if (offsets_.tireWear[c][omi].offset >= 0) {
                const float w = ReadScalarFloat(f, bufLen, offsets_.tireWear[c][omi], 1.0f);
                out.tireWearPct[c][omi] = (w <= 1.05f) ? (w * 100.0f) : w;
            } else {
                out.tireWearPct[c][omi] = -1.0f;
            }
        }
    }

    out.brakeAbsActive = ReadScalarBool(f, bufLen, offsets_.brakeAbsActive, false);
    out.isInPitLane = ReadScalarBool(f, bufLen, offsets_.isInPitLane, false);
    out.onTrack = ReadScalarBool(f, bufLen, offsets_.onTrack, true);
}

void LiveIrSdkSource::CheckSessionInfoUpdate(const irsdk::Header* header) {
    if (!header || header->sessionInfoUpdate == lastSessionInfoUpdate_) return;
    if (header->sessionInfoLen <= 0 || header->sessionInfoOffset <= 0) return;

    lastSessionInfoUpdate_ = header->sessionInfoUpdate;
    if (sessionYamlCallback_) {
        const char* raw = reinterpret_cast<const char*>(header) + header->sessionInfoOffset;
        const std::size_t len = strnlen(raw, static_cast<std::size_t>(header->sessionInfoLen));
        sessionYamlCallback_(std::string(raw, len));
    }
}

bool LiveIrSdkSource::WaitAndReadSample(TelemetrySample& outSample, uint32_t timeoutMs) {
    if (!connected_ || !header_ || !hDataValidEvent_) {
        return false;
    }

    if (header_->ver != irsdk::kVersion || (header_->status & irsdk::kStatusConnected) == 0) {
        Disconnect();
        return false;
    }

    const DWORD res = WaitForSingleObject(hDataValidEvent_, timeoutMs);
    if (res == WAIT_TIMEOUT) {
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - lastValidPacketTime_).count();
        if (elapsedMs > 1500) {
            Disconnect();
        }
        return false;
    }
    if (res != WAIT_OBJECT_0) {
        Disconnect();
        return false;
    }

    CacheOffsets(header_);
    CheckSessionInfoUpdate(header_);

    int32_t tick = -1;
    if (!ReadLatestAtomicBuffer(header_, tick)) {
        return false;
    }

    lastValidPacketTime_ = std::chrono::steady_clock::now();
    DecodeFrame(tick, header_->bufLen, outSample);
    return true;
}

bool LiveIrSdkSource::PollNextSample(TelemetrySample& outSample) {
    return WaitAndReadSample(outSample, 30);
}

IbtReplaySource::IbtReplaySource(std::filesystem::path ibtPath, bool loop)
    : ibtPath_(std::move(ibtPath)), loop_(loop) {}

bool IbtReplaySource::Connect() {
    auto res = ReadIbtFile(ibtPath_);
    if (!res) return false;
    recording_ = std::move(res.value());
    lapCursor_ = 0;
    sampleCursor_ = 0;
    tickCounter_ = 0;
    connected_ = !recording_.laps.empty();
    return connected_;
}

void IbtReplaySource::Disconnect() {
    connected_ = false;
}

bool IbtReplaySource::PollNextSample(TelemetrySample& outSample) {
    if (!connected_ || recording_.laps.empty()) return false;

    while (lapCursor_ < recording_.laps.size() && sampleCursor_ >= recording_.laps[lapCursor_].size()) {
        ++lapCursor_;
        sampleCursor_ = 0;
        if (lapCursor_ >= recording_.laps.size()) {
            if (!loop_) return false;
            lapCursor_ = 0;
        }
    }

    const auto& lap = recording_.laps[lapCursor_];
    const std::size_t i = sampleCursor_++;

    outSample = TelemetrySample{};
    outSample.tickCount = tickCounter_++;
    outSample.sessionTimeSec = static_cast<double>(tickCounter_) / 60.0;
    outSample.lap = lap.lapNumber;
    outSample.incidentCount = lap.incidentCount;
    outSample.lapDistMeters = lap.lapDistMeters[i];
    outSample.lapDistPct = lap.lapDistPct[i];
    outSample.lapCurrentLapTimeSec = lap.sampleTimeSec[i];
    outSample.speedMs = lap.speedKmh[i] / 3.6f;
    outSample.throttle = lap.throttlePct[i] * 0.01f;
    outSample.brake = lap.brakePct[i] * 0.01f;
    outSample.steeringWheelAngleRad = lap.steerAngleDeg[i] * 0.0174532925f;
    outSample.yawRateRadS = lap.yawRateRadS[i];
    outSample.latAccelMs2 = lap.latAccelG[i] * 9.80665f;
    outSample.longAccelMs2 = lap.longAccelG[i] * 9.80665f;
    outSample.brakeAbsActive = lap.absActive[i] > 0.5f;
    outSample.isInPitLane = lap.isOutLap && outSample.lapDistPct < 0.06f;
    outSample.onTrack = true;
    return true;
}

} // namespace rb
