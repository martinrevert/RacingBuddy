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

// Toyota GR86 immutable physical constants & garage option enums (AGENTS.md &
// SKILL_GR86_PHYSICS_SETUP-v2.md)
namespace gr86 {

inline constexpr float kLockedBrakeBiasPct = 50.0f;
inline constexpr float kMinColdTirePressureKpa = 172.0f;
inline constexpr float kMinColdTirePressurePsi = 172.0f * 0.14503774f; // ~24.95 psi (25.0 psi legal floor in iRacing GR86)
inline constexpr float kMaxColdTirePressurePsi = 32.0f;
inline constexpr float kTargetHotTirePressurePsi = 30.0f;
inline constexpr float kTargetCrossWeightPct = 50.0f;
inline constexpr float kOptimalBrakeMinPct = 0.65f;
inline constexpr float kOptimalBrakeMaxPct = 0.80f;
inline constexpr float kWheelbaseMeters = 2.575f;
inline constexpr float kSteeringRatio = 13.5f;
inline constexpr float kOptimalUpshiftRpm = 7100.0f;
inline constexpr float kFuelDensityKgPerLtr = 0.750f;
// GR86 Cup Michelin tire operating window observed across real iRacing .ibt
// sessions (55-85 C carcass)
inline constexpr float kOptimalTireTempMinC = 60.0f;
inline constexpr float kOptimalTireTempRaceMaxC = 85.0f;
inline constexpr float kOptimalTireTempPeakMaxC = 92.0f;
inline constexpr float kMaxCamberTempSpreadC = 7.0f;

// Discrete iRacing Toyota GR86 garage spring rate options (N/mm) and damper
// click bounds
inline constexpr std::array<float, 4> kFrontSpringRatesNmm{53.0f, 61.0f, 70.0f,
                                                           78.0f};
inline constexpr std::array<float, 4> kRearSpringRatesNmm{53.0f, 61.0f, 70.0f,
                                                          98.0f};
inline constexpr int8_t kMinDamperClicks = 1;
inline constexpr int8_t kMaxDamperClicks = 30;

// iRacing Toyota GR86 Cup minimum legal static ride heights & mechanical
// spring perch offset bounds (Front & Rear).
// Note: Decreasing Spring Perch Offset (- mm) increases preload -> RAISES ride height.
//       Increasing Spring Perch Offset (+ mm) decreases preload -> LOWERS ride height.
//       Adding negative Front Camber (-0.2 deg) lowers static Front Ride Height by ~0.7 mm.
inline constexpr float kMinFrontRideHeightMm = 111.0f;            // ~4.370 in tech floor
inline constexpr float kMinRearRideHeightMm = 114.0f;             // ~4.488 in tech floor
inline constexpr float kMinFrontPerchOffsetMm = 70.0f;            // max front ride height mechanical limit
inline constexpr float kMaxFrontPerchOffsetMm = 125.0f;           // min front ride height mechanical limit
inline constexpr float kMinRearPerchOffsetMm = 65.0f;             // max rear ride height mechanical limit
inline constexpr float kMaxRearPerchOffsetMm = 125.0f;            // min rear ride height mechanical limit
inline constexpr float kFrontCamberRideHeightDropMmPerDeg = 3.5f; // ~0.7 mm drop per -0.2 deg camber

[[nodiscard]] inline float
StepDiscreteSpringRateNmm(float currentNmm, const std::array<float, 4> &ladder,
                          int stepDir) noexcept {
  std::size_t bestIdx = 0;
  float bestDiff = std::fabs(currentNmm - ladder[0]);
  for (std::size_t i = 1; i < ladder.size(); ++i) {
    const float d = std::fabs(currentNmm - ladder[i]);
    if (d < bestDiff) {
      bestDiff = d;
      bestIdx = i;
    }
  }
  int nextIdx = static_cast<int>(bestIdx) + stepDir;
  if (nextIdx < 0)
    nextIdx = 0;
  if (nextIdx >= static_cast<int>(ladder.size()))
    nextIdx = static_cast<int>(ladder.size()) - 1;
  return ladder[static_cast<std::size_t>(nextIdx)];
}

[[nodiscard]] inline float StepFrontSpringRateNmm(float currentNmm,
                                                  int stepDir) noexcept {
  return StepDiscreteSpringRateNmm(currentNmm, kFrontSpringRatesNmm, stepDir);
}

[[nodiscard]] inline float StepRearSpringRateNmm(float currentNmm,
                                                 int stepDir) noexcept {
  return StepDiscreteSpringRateNmm(currentNmm, kRearSpringRatesNmm, stepDir);
}

enum class BrakePadCompound : uint8_t {
  LowFriction = 0,
  MediumFriction = 1,
  HighFriction = 2
};

enum class FrontArbSize : uint8_t { Disconnected = 0, Soft = 1, Stiff = 2 };

enum class RearArbSize : uint8_t { Disconnected = 0, Soft = 1 };

enum class RearWingAngle : uint8_t { Deg5 = 5, Deg10 = 10, Deg15 = 15 };

struct GarageSetup {
  // Tires (LF, RF, LR, RR)
  std::array<float, 4> startingColdPsi{25.0f, 25.0f, 25.0f, 25.0f};
  std::array<float, 4> lastHotPsi{30.0f, 30.0f, 30.0f, 30.0f};
  std::array<std::array<float, 3>, 4>
      lastTempsOmiC{}; // [corner][0=Outer, 1=Middle, 2=Inner]
  std::array<std::array<float, 3>, 4> treadRemainingPct{
      {{100.0f, 100.0f, 100.0f},
       {100.0f, 100.0f, 100.0f},
       {100.0f, 100.0f, 100.0f},
       {100.0f, 100.0f, 100.0f}}};

  // Brakes & Electronics (Brake bias is structurally locked at 50.0% in
  // iRacing)
  float brakeBiasPct = kLockedBrakeBiasPct;
  BrakePadCompound brakePads = BrakePadCompound::MediumFriction;
  uint8_t absSetting = 2; // 0..3
  uint8_t tcSetting = 1;  // 0..3

  // Suspension & Dampers (iRacing Toyota GR86 discrete spring rates:
  // 53/61/70/78 F, 53/61/70/98 R)
  float frontSpringRateNmm = 61.0f;
  float rearSpringRateNmm = 61.0f;
  int8_t frontBumpClicks = 0;
  int8_t rearBumpClicks = 0;
  int8_t frontReboundClicks = 0;
  int8_t rearReboundClicks = 0;
  float frontSpringPerchOffsetMm = 0.0f;
  float rearSpringPerchOffsetMm = 0.0f;
  float frontBumpRubberLengthMm = 20.0f; // Front axle ONLY on GR86

  // Per-corner static garage readings (Official Toyota GR86 Manual V2 defaults,
  // LF/RF/LR/RR)
  std::array<float, 4> cornerWeightLbs{816.0f, 778.0f, 721.0f, 681.0f};
  std::array<float, 4> rideHeightMm{112.85f, 112.83f, 115.72f, 115.72f};
  std::array<float, 4> fenderHeightMm{590.55f, 590.04f, 603.25f, 603.25f};
  std::array<float, 4> cornerSpringPerchOffsetMm{87.50f, 92.00f, 73.00f,
                                                 78.51f};

  // Anti-Roll Bars
  FrontArbSize frontArbSize = FrontArbSize::Soft;
  uint8_t frontArbSetting = 2; // 1..3
  RearArbSize rearArbSize = RearArbSize::Soft;
  uint8_t rearArbSetting = 1; // 1..2 when Soft

  // Alignment
  float frontCamberDeg = -3.2f;
  float rearCamberDeg = -2.8f;
  float frontToeInMm = -1.0f; // Negative = toe-out
  float rearToeInMm = 2.0f; // Guardrail: must remain >= 0 (never rear toe-out)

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

// Raw/normalized 60 Hz telemetry sample passed from Thread 1 -> Thread 2 via
// lock-free SPSCQueue.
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
  float throttle = 0.0f;    // 0..1
  float throttleRaw = 0.0f; // 0..1 pre-TC raw driver pedal
  float brake = 0.0f;       // 0..1
  float brakeRaw = 0.0f;    // 0..1 pre-ABS raw driver pedal
  float clutch = 0.0f;      // 0..1
  float steeringWheelAngleRad = 0.0f;
  float yawRad = 0.0f;
  float yawRateRadS = 0.0f;
  float latAccelMs2 = 0.0f;
  float longAccelMs2 = 0.0f;
  float vertAccelMs2 = 0.0f;
  float rollRad = 0.0f;
  float rollRateRadS = 0.0f;
  float pitchRad = 0.0f;
  float pitchRateRadS = 0.0f;
  double gpsLatDeg = 0.0;
  double gpsLonDeg = 0.0;
  float gpsAltMeters = 0.0f;
  float velocityX = 0.0f;
  float velocityY = 0.0f;
  float velocityZ = 0.0f;
  float rpm = 0.0f;
  float shiftIndicatorPct = 0.0f; // 0..1 optimal shift point indicator
  int8_t gear = 0;

  float trackTempC = 0.0f;
  float airTempC = 0.0f;
  float airDensityKgM3 = 0.0f;
  float airPressureHg = 0.0f;
  float relativeHumidityPct = 0.0f; // 0..100%
  float precipitationPct = 0.0f;    // 0..100%
  float windVelMs = 0.0f;           // m/s
  float windDirRad = 0.0f;          // rad
  int8_t trackWetness = 0;          // iRacing irsdk_TrackWetness (0..7)
  int8_t skies = 0;                 // 0=Clear, 1=PartlyCloudy, 2=MostlyCloudy, 3=Overcast
  bool hasWeatherChannels = false;
  float fuelLevelLiters = 0.0f;
  float fuelUsePerHourL = 0.0f;

  // Engine health, race strategy, flags, damage & traffic proximity
  float waterTempC = 0.0f;
  float oilTempC = 0.0f;
  float oilPressBar = 0.0f;
  uint32_t engineWarnings = 0;
  uint32_t sessionFlags = 0;
  float pitRepairLeftSec = 0.0f;
  float pitOptRepairLeftSec = 0.0f;
  int32_t sessionLapsRemain = -1;
  float sessionTimeRemainSec = 0.0f;
  float nearestCarAheadMeters = 999.0f;
  int8_t playerTrackSurface = 3;         // 3 = OnTrack
  int8_t playerTrackSurfaceMaterial = 0; // Material enum (curb/grass/gravel/asphalt)

  // 4 corners: FL, FR, RL, RR
  std::array<float, 4> shockDeflM{};
  std::array<float, 4> shockVelMs{};
  std::array<float, 4> tirePressureKpa{};
  std::array<std::array<float, 3>, 4> tireTempC{}; // Carcass [corner][O, M, I]
  std::array<std::array<float, 3>, 4>
      tireSurfaceTempC{}; // Surface [corner][O, M, I]
  std::array<std::array<float, 3>, 4> tireWearPct{};
  std::array<float, 4> wheelSpeedMs{}; // LFspeed, RFspeed, LRspeed, RRspeed
  std::array<float, 4> rideHeightM{};  // LFrideHeight..RRrideHeight (m)
  float splitterRideHeightM = 0.0f;    // CFSRrideHeight (m)
  float brakeAbsCutPct = 0.0f;         // BrakeABScutPct normalized 0..100%
  std::array<float, 4> brakeLinePressBar{}; // LF..RRbrakeLinePress (bar)
  float steeringWheelTorqueNm = 0.0f;       // SteeringWheelTorque (N*m)
  float steeringWheelPctTorque = 0.0f;      // 0..1+ FFB saturation ratio
  float steeringWheelPeakForceNm = 0.0f;
  int8_t liveAbsDial = -1;             // dcABS live cockpit dial
  int8_t liveTcDial = -1;              // dcTractionControl live cockpit dial
  bool hasWheelSpeedChannels = false;
  bool hasSurfaceTempChannels = false;
  bool hasRideHeightChannels = false;
  bool hasBrakeAbsCutChannel = false;
  bool hasSteeringTorqueChannel = false;
  bool hasThrottleRawChannel = false;
  bool hasShiftIndicatorChannel = false;
  bool hasFfbPctTorqueChannel = false;
  bool hasGpsChannels = false;
  bool hasVertRollPitchRateChannels = false;
  bool hasEngineHealthChannels = false;
  bool hasRaceStrategyChannels = false;

  bool brakeAbsActive = false;
  bool isInPitLane = false;
  bool onTrack = false;
};

static_assert(
    std::is_trivially_copyable_v<TelemetrySample>,
    "TelemetrySample must be trivially copyable for lock-free SPSC queues.");

// Atomic UI snapshot published from Thread 2 -> Thread 4 via lock-free Triple
// Buffer.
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

static_assert(std::is_trivially_copyable_v<TelemetrySnapshot>,
              "TelemetrySnapshot must be trivially copyable for triple-buffer "
              "publishing.");
static_assert(
    alignof(TelemetrySnapshot) == kCacheLineSize,
    "TelemetrySnapshot must be 64-byte aligned to avoid false sharing.");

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
  float fuelKgPerLtr = gr86::kFuelDensityKgPerLtr;
  gr86::GarageSetup setup;
  std::string rawSetupYaml;
};

// Compact spatial Ghost sample used for distance interpolation and compressed
// BLOB storage.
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

static_assert(
    std::is_trivially_copyable_v<GhostSample>,
    "GhostSample must be trivially copyable for binary BLOB serialization.");

namespace sample_flag {
inline constexpr uint8_t kInPitLane = 1u << 0;
inline constexpr uint8_t kOnTrack = 1u << 1;
inline constexpr uint8_t kImpactOrIncidentSpike = 1u << 2;
} // namespace sample_flag

// Structure-of-Arrays (SoA) lap representation ready for ImPlot visualization
// and offline analysis.
struct LapTelemetryData {
  int32_t lapNumber = 0;
  int64_t trackId = 0;
  float lapTimeSeconds = 0.0f;
  float trackLengthMeters = 0.0f;
  int32_t incidentCount = 0;
  bool isOutLap = false;     // Pit exit / outlap
  bool isInLap = false;      // Racing lap entering pit lane at end
  bool isPaceLap = false;    // Formation / Pace Car lap before green flag
  bool isIncomplete = false; // Partial coverage (<85%) or interrupted recording
  bool isFirstLaunchLap =
      false; // First green racing lap (rolling/standing start: excluded ONLY
             // from Record/Ghost/Pace, INCLUDED in technical analysis)
  bool isValid =
      false; // Clean complete flying lap valid for Record/Ghost/Setup Pace
  int32_t stintIndex =
      1; // 1-based stint index (increments after pit-stop refueling)
  bool hadRefuel =
      false; // Fuel level increased significantly due to pit stop refueling

  float fuelStartLiters = 0.0f;
  float fuelEndLiters = 0.0f;
  float fuelBurnedLiters = 0.0f; // Exact net fuel consumed on this lap (handles
                                 // mid-lap pit refuels accurately)
  std::array<float, 4> endTirePressurePsi{};
  std::array<std::array<float, 3>, 4> endTireTempOmiC{};
  std::array<std::array<float, 3>, 4> endTireWearPct{};

  // Per-lap weather & track surface conditions (averaged/peaked across 60 Hz lap samples)
  float avgTrackTempC = 0.0f;
  float avgAirTempC = 0.0f;
  float avgHumidityPct = 0.0f;
  float maxPrecipitationPct = 0.0f;
  float avgWindSpeedKmh = 0.0f;
  int8_t maxTrackWetness = 0; // 0=Unknown, 1=Dry, 2=MostlyDry, 3=VeryLightlyWet, 4=LightlyWet, 5=ModeratelyWet, 6=VeryWet, 7=ExtremelyWet
  int8_t skies = 0;
  bool hasWeatherData = false;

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
  std::vector<float> rollDeg;
  std::vector<float> pitchDeg;
  std::vector<float> fuelLevelLiters;
  std::vector<float> velocityXMs;
  std::vector<float> velocityYMs;
  std::vector<float> absActive; // 0.0f or 1.0f
  std::vector<uint8_t>
      sampleFlags; // Per-sample bitmask (sample_flag::kInPitLane / kOnTrack /
                   // kImpactOrIncidentSpike)

  std::vector<float> flShockDeflMm;
  std::vector<float> frShockDeflMm;
  std::vector<float> rlShockDeflMm;
  std::vector<float> rrShockDeflMm;

  std::vector<float> flShockVelMmS;
  std::vector<float> frShockVelMmS;
  std::vector<float> rlShockVelMmS;
  std::vector<float> rrShockVelMmS;

  // Per-sample GR86 .ibt tire-model channels (Carcass CM, Surface M, Hot
  // Pressures, Wheel Speeds)
  std::array<std::vector<float>, 4> tireCarcassMiddleTempC;
  std::array<std::vector<float>, 4> tireSurfaceMiddleTempC;
  std::array<std::vector<float>, 4> tireHotPressurePsi;
  std::array<std::vector<float>, 4> wheelSpeedMs;
  // Per-sample GR86 P1 60Hz chassis/braking/steering channels
  std::array<std::vector<float>, 4> rideHeightMm;
  std::vector<float> splitterRideHeightMm;
  std::vector<float> brakeAbsCutPct;
  std::array<std::vector<float>, 4> brakeLinePressBar;
  std::vector<float> steeringWheelTorqueNm;
  // Extended 60Hz driver/powertrain/chassis/GPS/race channels
  std::vector<float> throttleRawPct;
  std::vector<float> brakeRawPct;
  std::vector<float> clutchPct;
  std::vector<float> rpm;
  std::vector<float> gear;
  std::vector<float> shiftIndicatorPct; // 0..100%
  std::vector<float> vertAccelG;
  std::vector<float> rollRateDegS;
  std::vector<float> pitchRateDegS;
  std::vector<float> yawRad;
  std::vector<float> windVelMs;
  std::vector<float> windDirRad;
  std::vector<float> steeringWheelPctTorque;
  std::vector<double> gpsLatDeg;
  std::vector<double> gpsLonDeg;
  std::vector<float> gpsAltMeters;
  std::vector<int8_t> trackSurfaceMaterial;
  std::vector<float> nearestCarAheadMeters;

  // Per-lap race, damage, engine health & atmosphere summary
  bool hadYellowFlag = false;
  bool hadBlueFlag = false;
  bool hasCarDamage = false;
  float maxPitRepairLeftSec = 0.0f;
  float maxPitOptRepairLeftSec = 0.0f;
  float maxWaterTempC = 0.0f;
  float maxOilTempC = 0.0f;
  float minOilPressBar = 0.0f;
  uint32_t engineWarningsMask = 0;
  float avgAirDensityKgM3 = 0.0f;
  int32_t sessionLapsRemainAtEnd = -1;
  float sessionTimeRemainAtEndSec = 0.0f;
  float steeringWheelPeakForceNm = 0.0f;

  int8_t lastLiveAbsDial = -1;
  int8_t lastLiveTcDial = -1;
  bool hasWheelSpeedData = false;
  bool hasSurfaceTempData = false;
  bool hasRideHeightData = false;
  bool hasBrakeAbsCutData = false;
  bool hasSteeringTorqueData = false;
  bool hasThrottleRawData = false;
  bool hasShiftIndicatorData = false;
  bool hasFfbPctTorqueData = false;
  bool hasGpsData = false;
  bool hasVertRollPitchRateData = false;
  bool hasEngineHealthData = false;
  bool hasRaceStrategyData = false;

  [[nodiscard]] std::size_t size() const noexcept { return lapDistPct.size(); }
  [[nodiscard]] bool empty() const noexcept { return lapDistPct.empty(); }
};

struct TelemetryRecording {
  SessionMetadata metadata;
  std::vector<LapTelemetryData> laps;
};

// Safe finite check helper for physical calculations (SKILL_CPP_MODERN-v2.md
// Guardrail #4).
[[nodiscard]] inline float SafeDivide(float numerator, float denominator,
                                      float fallback = 0.0f) noexcept {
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

[[nodiscard]] inline float FiniteOr(float value,
                                    float fallback = 0.0f) noexcept {
  return std::isfinite(value) ? value : fallback;
}

// Runtime self-check summary provided by racingbuddy_core.
struct RuntimeCheckSummary {
  const char *sqliteVersion = nullptr;
  const char *zlibVersion = nullptr;
  bool yamlOk = false;
  bool simdjsonOk = false;
};

[[nodiscard]] RuntimeCheckSummary RunCoreRuntimeSelfCheck() noexcept;

} // namespace rb
