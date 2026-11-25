#pragma once

#include "core/irsdk_defines.hpp"
#include "core/telemetry_source.hpp"
#include "core/telemetry_types.hpp"

#include <windows.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace rb {

// Live iRacing shared memory client (Thread 1: WaitForSingleObject, zero polling, zero heap alloc in hot path).
class LiveIrSdkSource final : public ITelemetrySource {
public:
    using SessionYamlCallback = std::function<void(std::string)>;

    LiveIrSdkSource() = default;
    ~LiveIrSdkSource() override;

    LiveIrSdkSource(const LiveIrSdkSource&) = delete;
    LiveIrSdkSource& operator=(const LiveIrSdkSource&) = delete;

    void SetSessionYamlCallback(SessionYamlCallback cb) { sessionYamlCallback_ = std::move(cb); }

    [[nodiscard]] bool Connect() override;
    void Disconnect() override;
    [[nodiscard]] bool IsConnected() const noexcept override { return connected_; }
    [[nodiscard]] bool IsRealTimeBlocking() const noexcept override { return true; }
    [[nodiscard]] bool PollNextSample(TelemetrySample& outSample) override;
    [[nodiscard]] const SessionMetadata& GetSessionMetadata() const noexcept override { return metadata_; }

    // Waits on Local\IRSDKDataValidEvent (max 30 ms) and performs atomic triple-buffer copy.
    [[nodiscard]] bool WaitAndReadSample(TelemetrySample& outSample, uint32_t timeoutMs = 30);

private:
    struct CachedVar {
        int32_t offset = -1;
        irsdk::VarType type = irsdk::VarType::Float;
        int32_t count = 1;
    };

    struct OffsetTable {
        CachedVar sessionTime;
        CachedVar lap;
        CachedVar incidentCount;
        CachedVar lapDist;
        CachedVar lapDistPct;
        CachedVar lapCurrentLapTime;
        CachedVar lapLastLapTime;
        CachedVar lapBestLapTime;
        CachedVar speed;
        CachedVar throttle;
        CachedVar throttleRaw;
        CachedVar brake;
        CachedVar brakeRaw;
        CachedVar clutch;
        CachedVar steeringWheelAngle;
        CachedVar yaw;
        CachedVar yawRate;
        CachedVar latAccel;
        CachedVar longAccel;
        CachedVar vertAccel;
        CachedVar roll;
        CachedVar rollRate;
        CachedVar pitch;
        CachedVar pitchRate;
        CachedVar gpsLat;
        CachedVar gpsLon;
        CachedVar gpsAlt;
        CachedVar velocityX;
        CachedVar velocityY;
        CachedVar velocityZ;
        CachedVar rpm;
        CachedVar shiftIndicatorPct;
        CachedVar gear;
        CachedVar trackTemp;
        CachedVar airTemp;
        CachedVar airDensity;
        CachedVar airPressure;
        CachedVar relativeHumidity;
        CachedVar trackWetness;
        CachedVar precipitation;
        CachedVar windVel;
        CachedVar windDir;
        CachedVar skies;
        CachedVar fuelLevel;
        CachedVar fuelUsePerHour;
        CachedVar waterTemp;
        CachedVar oilTemp;
        CachedVar oilPress;
        CachedVar engineWarnings;
        CachedVar sessionFlags;
        CachedVar pitRepairLeft;
        CachedVar pitOptRepairLeft;
        CachedVar sessionLapsRemainEx;
        CachedVar sessionTimeRemain;
        CachedVar playerCarIdx;
        CachedVar carIdxLapDistPct;
        CachedVar playerTrackSurface;
        CachedVar playerTrackSurfaceMaterial;
        CachedVar steeringWheelPctTorque;
        CachedVar steeringWheelPeakForceNm;
        CachedVar brakeAbsActive;
        CachedVar isInPitLane;
        CachedVar onTrack;
        std::array<CachedVar, 4> shockDefl;
        std::array<CachedVar, 4> shockVel;
        std::array<CachedVar, 4> tirePress;
        std::array<std::array<CachedVar, 3>, 4> tireTemp;
        std::array<std::array<CachedVar, 3>, 4> tireSurfaceTemp;
        std::array<std::array<CachedVar, 3>, 4> tireWear;
        std::array<CachedVar, 4> wheelSpeed;
        std::array<CachedVar, 4> rideHeight;
        CachedVar splitterRideHeight;
        CachedVar brakeAbsCutPct;
        std::array<CachedVar, 4> brakeLinePress;
        CachedVar steeringWheelTorque;
        CachedVar dcAbs;
        CachedVar dcTc;
        bool fuelUseIsKgPerHour = true;
    };

    void CacheOffsets(const irsdk::Header* header);
    bool ReadLatestAtomicBuffer(const irsdk::Header* header, int32_t& outTick);
    void DecodeFrame(int32_t tick, int32_t bufLen, TelemetrySample& out) const noexcept;
    void CheckSessionInfoUpdate(const irsdk::Header* header);

    HANDLE hMemMapFile_ = nullptr;
    HANDLE hDataValidEvent_ = nullptr;
    const irsdk::Header* header_ = nullptr;

    bool connected_ = false;
    int32_t lastVarHeaderOffset_ = -1;
    int32_t lastNumVars_ = -1;
    int32_t lastTick_ = -1;
    int32_t lastSessionInfoUpdate_ = -1;

    std::chrono::steady_clock::time_point lastValidPacketTime_{};
    OffsetTable offsets_{};
    std::array<char, 65536> scratchFrame_{};

    SessionMetadata metadata_{};
    SessionYamlCallback sessionYamlCallback_;
};

// Replays a recorded .ibt file as an ITelemetrySource at 60 Hz or fast-forward.
class IbtReplaySource final : public ITelemetrySource {
public:
    explicit IbtReplaySource(std::filesystem::path ibtPath, bool loop = false);

    [[nodiscard]] bool Connect() override;
    void Disconnect() override;
    [[nodiscard]] bool IsConnected() const noexcept override { return connected_; }
    [[nodiscard]] bool IsRealTimeBlocking() const noexcept override { return true; }
    [[nodiscard]] bool PollNextSample(TelemetrySample& outSample) override;
    [[nodiscard]] const SessionMetadata& GetSessionMetadata() const noexcept override { return recording_.metadata; }

private:
    std::filesystem::path ibtPath_;
    bool loop_ = false;
    bool connected_ = false;
    TelemetryRecording recording_;
    std::size_t lapCursor_ = 0;
    std::size_t sampleCursor_ = 0;
    uint64_t tickCounter_ = 0;
};

} // namespace rb
