#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

namespace rb {

inline constexpr std::size_t kCacheLineSize = 64;

enum class WheelCorner : uint8_t {
    FrontLeft = 0,
    FrontRight = 1,
    RearLeft = 2,
    RearRight = 3
};

enum class CoachingEventCode : uint8_t {
    None = 0,
    BrakeEarly = 1,
    BrakeLate = 2,
    TurnInEarly = 3,
    TurnInLate = 4,
    ThrottleEarly = 5,
    ThrottleLate = 6,
    AbsAbuse = 7
};

// Toyota GR86 immutable physical constants & garage option enums (AGENTS.md & SKILL_GR86_PHYSICS_SETUP-v2.md)
namespace gr86 {

inline constexpr float kLockedBrakeBiasPct = 50.0f;
inline constexpr float kTargetHotTirePressurePsi = 30.0f;
inline constexpr float kTargetCrossWeightPct = 50.0f;
inline constexpr float kOptimalBrakeMinPct = 0.65f;
inline constexpr float kOptimalBrakeMaxPct = 0.80f;
inline constexpr float kWheelbaseMeters = 2.575f;
inline constexpr float kSteeringRatio = 13.5f;
inline constexpr float kOptimalUpshiftRpm = 7100.0f;
inline constexpr float kOptimalTireTempMinC = 85.0f;
inline constexpr float kOptimalTireTempRaceMaxC = 100.0f;
inline constexpr float kOptimalTireTempPeakMaxC = 105.0f;
inline constexpr float kMaxCamberTempSpreadC = 7.0f;

enum class BrakePadCompound : uint8_t {
    LowFriction = 0,
    MediumFriction = 1,
    HighFriction = 2
};

enum class FrontArbSize : uint8_t {
    Disconnected = 0,
    Soft = 1,
    Stiff = 2
};

enum class RearArbSize : uint8_t {
    Disconnected = 0,
    Soft = 1
};

enum class RearWingAngle : uint8_t {
    Deg5 = 5,
    Deg10 = 10,
    Deg15 = 15
};

struct GarageSetup {
    // Tires (LF, RF, LR, RR)
    std::array<float, 4> startingColdPsi{25.0f, 25.0f, 25.0f, 25.0f};
    std::array<float, 4> lastHotPsi{30.0f, 30.0f, 30.0f, 30.0f};
    std::array<std::array<float, 3>, 4> lastTempsOmiC{}; // [corner][0=Outer, 1=Middle, 2=Inner]
    std::array<std::array<float, 3>, 4> treadRemainingPct{
        {{100.0f, 100.0f, 100.0f},
         {100.0f, 100.0f, 100.0f},
         {100.0f, 100.0f, 100.0f},
         {100.0f, 100.0f, 100.0f}}
    };

    // Brakes & Electronics (Brake bias is structurally locked at 50.0% in iRacing)
    float brakeBiasPct = kLockedBrakeBiasPct;
    BrakePadCompound brakePads = BrakePadCompound::MediumFriction;
    uint8_t absSetting = 2; // 0..3
    uint8_t tcSetting = 1;  // 0..3

    // Suspension & Dampers
    float frontSpringRateNmm = 52.5f;
    float rearSpringRateNmm = 43.8f;
    int8_t frontBumpClicks = 0;
    int8_t rearBumpClicks = 0;
    int8_t frontReboundClicks = 0;
    int8_t rearReboundClicks = 0;
    float frontSpringPerchOffsetMm = 0.0f;
    float rearSpringPerchOffsetMm = 0.0f;
    float frontBumpRubberLengthMm = 20.0f; // Front axle ONLY on GR86

    // Per-corner static garage readings (Official Toyota GR86 Manual V2 defaults, LF/RF/LR/RR)
    std::array<float, 4> cornerWeightLbs{816.0f, 778.0f, 721.0f, 681.0f};
    std::array<float, 4> rideHeightMm{112.85f, 112.83f, 115.72f, 115.72f};
    std::array<float, 4> cornerSpringPerchOffsetMm{87.50f, 92.00f, 73.00f, 78.51f};

    // Anti-Roll Bars
    FrontArbSize frontArbSize = FrontArbSize::Soft;
    uint8_t frontArbSetting = 2; // 1..3
    RearArbSize rearArbSize = RearArbSize::Soft;
    uint8_t rearArbSetting = 1; // 1..2 when Soft

    // Alignment
    float frontCamberDeg = -3.2f;
    float rearCamberDeg = -2.8f;
    float frontToeInMm = -1.0f; // Negative = toe-out
    float rearToeInMm = 2.0f;   // Guardrail: must remain >= 0 (never rear toe-out)

    // Aero, Weight & Fuel
    RearWingAngle rearWingAngle = RearWingAngle::Deg10;
    float crossWeightPct = kTargetCrossWeightPct;
    float noseWeightPct = 53.5f;
    float fuelLevelLiters = 25.0f;
};

[[nodiscard]] constexpr bool IsValidRearWingAngle(int degrees) noexcept {
    return degrees == 5 || degrees == 10 || degrees == 15;
}

} // namespace gr86

// Raw/normalized 60 Hz telemetry sample passed from Thread 1 -> Thread 2 via lock-free SPSCQueue.
struct TelemetrySample {
    uint64_t tickCount = 0;
    double sessionTimeSec = 0.0;
    int32_t lap = 0;
    int32_t incidentCount = 0;

    float lapDistMeters = 0.0f;
    float lapDistPct = 0.0f;
    float lapCurrentLapTimeSec = 0.0f;
    float lapLastLapTimeSec = 0.0f;
    float lapBestLapTimeSec = 0.0f;

    float speedMs = 0.0f;
    float throttle = 0.0f; // 0..1
    float brake = 0.0f;    // 0..1
    float steeringWheelAngleRad = 0.0f;
    float yawRateRadS = 0.0f;
    float latAccelMs2 = 0.0f;
    float longAccelMs2 = 0.0f;
    float rollRad = 0.0f;
    float pitchRad = 0.0f;
    float velocityX = 0.0f;
    float velocityY = 0.0f;
    float velocityZ = 0.0f;
    float rpm = 0.0f;
    int8_t gear = 0;

    float trackTempC = 0.0f;
    float airTempC = 0.0f;
    float fuelLevelLiters = 0.0f;
    float fuelUsePerHourL = 0.0f;

    // 4 corners: FL, FR, RL, RR
    std::array<float, 4> shockDeflM{};
    std::array<float, 4> shockVelMs{};
    std::array<float, 4> tirePressureKpa{};
    std::array<std::array<float, 3>, 4> tireTempC{};        // Carcass [corner][O, M, I]
    std::array<std::array<float, 3>, 4> tireSurfaceTempC{}; // Surface [corner][O, M, I]
    std::array<std::array<float, 3>, 4> tireWearPct{};
    std::array<float, 4> wheelSpeedMs{};                    // LFspeed, RFspeed, LRspeed, RRspeed
    bool hasWheelSpeedChannels = false;
    bool hasSurfaceTempChannels = false;

    bool brakeAbsActive = false;
    bool isInPitLane = false;
    bool onTrack = false;
};

static_assert(std::is_trivially_copyable_v<TelemetrySample>, "TelemetrySample must be trivially copyable for lock-free SPSC queues.");

// Atomic UI snapshot published from Thread 2 -> Thread 4 via lock-free Triple Buffer.
struct alignas(kCacheLineSize) TelemetrySnapshot {
    uint64_t tickNumber = 0;
    float speedMs = 0.0f;
    float lapDistMeters = 0.0f;
    float lapDistPct = 0.0f;
    float throttle = 0.0f;
    float brake = 0.0f;
    float ghostThrottle = 0.0f;
    float ghostBrake = 0.0f;
    float steerAngleRad = 0.0f;
    float deltaToGhostSec = 0.0f;
    CoachingEventCode currentEvent = CoachingEventCode::None;
    bool absIntervening = false;
    bool isInPitLane = false;
    bool onTrack = false;
    bool connected = false;
};

static_assert(std::is_trivially_copyable_v<TelemetrySnapshot>, "TelemetrySnapshot must be trivially copyable for triple-buffer publishing.");
static_assert(alignof(TelemetrySnapshot) == kCacheLineSize, "TelemetrySnapshot must be 64-byte aligned to avoid false sharing.");

struct TrackInfo {
    int64_t trackId = 0;
    std::string trackName;
    std::string trackConfig;
    float trackLengthMeters = 0.0f;
    float trackTempC = 25.0f;
    float airTempC = 20.0f;
};

struct SessionMetadata {
    TrackInfo track;
    std::string carPath;
    std::string carScreenName;
    bool isToyotaGr86 = false;
    gr86::GarageSetup setup;
    std::string rawSetupYaml;
};

// Compact spatial Ghost sample used for distance interpolation and compressed BLOB storage.
struct GhostSample {
    float lapDistPct = 0.0f;
    float lapDistMeters = 0.0f;
    float elapsedTimeSec = 0.0f;
    float speedMs = 0.0f;
    float throttle = 0.0f;
    float brake = 0.0f;
    float steerAngleRad = 0.0f;
    float yawRateRadS = 0.0f;
    float latAccelMs2 = 0.0f;
};

static_assert(std::is_trivially_copyable_v<GhostSample>, "GhostSample must be trivially copyable for binary BLOB serialization.");

// Structure-of-Arrays (SoA) lap representation ready for ImPlot visualization and offline analysis.
struct LapTelemetryData {
    int32_t lapNumber = 0;
    int64_t trackId = 0;
    float lapTimeSeconds = 0.0f;
    float trackLengthMeters = 0.0f;
    int32_t incidentCount = 0;
    bool isOutLap = false;
    bool isFirstLaunchLap = false; // First non-outlap (rolling start / variable launch distance) excluded from fast-lap stint & Ghost
    bool isValid = false;

    float fuelStartLiters = 0.0f;
    float fuelEndLiters = 0.0f;
    std::array<float, 4> endTirePressurePsi{};
    std::array<std::array<float, 3>, 4> endTireTempOmiC{};
    std::array<std::array<float, 3>, 4> endTireWearPct{};

    std::vector<float> sampleTimeSec;
    std::vector<float> lapDistMeters;
    std::vector<float> lapDistPct;
    std::vector<float> speedKmh;
    std::vector<float> throttlePct;
    std::vector<float> brakePct;
    std::vector<float> steerAngleDeg;
    std::vector<float> yawRateRadS;
    std::vector<float> latAccelG;
    std::vector<float> longAccelG;
    std::vector<float> velocityXMs;
    std::vector<float> velocityYMs;
    std::vector<float> absActive; // 0.0f or 1.0f

    std::vector<float> flShockDeflMm;
    std::vector<float> frShockDeflMm;
    std::vector<float> rlShockDeflMm;
    std::vector<float> rrShockDeflMm;

    std::vector<float> flShockVelMmS;
    std::vector<float> frShockVelMmS;
    std::vector<float> rlShockVelMmS;
    std::vector<float> rrShockVelMmS;

    // Per-sample GR86 .ibt tire-model channels (Carcass CM, Surface M, Hot Pressures, Wheel Speeds)
    std::array<std::vector<float>, 4> tireCarcassMiddleTempC;
    std::array<std::vector<float>, 4> tireSurfaceMiddleTempC;
    std::array<std::vector<float>, 4> tireHotPressurePsi;
    std::array<std::vector<float>, 4> wheelSpeedMs;
    bool hasWheelSpeedData = false;
    bool hasSurfaceTempData = false;

    [[nodiscard]] std::size_t size() const noexcept { return lapDistPct.size(); }
    [[nodiscard]] bool empty() const noexcept { return lapDistPct.empty(); }
};

struct TelemetryRecording {
    SessionMetadata metadata;
    std::vector<LapTelemetryData> laps;
};

// Safe finite check helper for physical calculations (SKILL_CPP_MODERN-v2.md Guardrail #4).
[[nodiscard]] inline float SafeDivide(float numerator, float denominator, float fallback = 0.0f) noexcept {
    if (!std::isfinite(numerator) || !std::isfinite(denominator)) {
        return fallback;
    }
    const float absDenom = (denominator < 0.0f) ? -denominator : denominator;
    if (absDenom < 1e-6f) {
        return fallback;
    }
    const float safeDenominator = (denominator == 0.0f) ? 1.0f : denominator;
    const float result = numerator / safeDenominator;
    return std::isfinite(result) ? result : fallback;
}

[[nodiscard]] inline float FiniteOr(float value, float fallback = 0.0f) noexcept {
    return std::isfinite(value) ? value : fallback;
}

// Runtime self-check summary provided by racingbuddy_core.
struct RuntimeCheckSummary {
    const char* sqliteVersion = nullptr;
    const char* zlibVersion = nullptr;
    bool yamlOk = false;
    bool simdjsonOk = false;
};

[[nodiscard]] RuntimeCheckSummary RunCoreRuntimeSelfCheck() noexcept;

} // namespace rb
