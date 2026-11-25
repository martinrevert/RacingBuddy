#include "analysis/math_channels.hpp"
#include "core/garage61_importer.hpp"
#include "core/ibt_reader.hpp"
#include "core/session_info_parser.hpp"
#include "test_telemetry_fixtures.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

namespace {

std::filesystem::path MakeTempFile(const std::string &name) {
  return std::filesystem::temp_directory_path() / ("rb_test_" + name);
}

} // namespace

TEST_CASE(
    "SessionInfo YAML parser extracts WeekendInfo, GR86 identity, and CarSetup",
    "[phase1][yaml]") {
  const std::string yaml = R"YAML(
WeekendInfo:
  TrackID: 191
  TrackDisplayName: Okayama International Circuit
  TrackConfigName: Full Course
  TrackLength: 3.70 km
  TrackSurfaceTemp: 31.5 C
  TrackAirTemp: 22.0 C
DriverInfo:
  DriverCarIdx: 2
  Drivers:
    - CarIdx: 0
      CarPath: mx5 mx52016
      CarScreenName: Global Mazda MX-5 Cup
    - CarIdx: 2
      CarPath: toyotagr86
      CarScreenName: Toyota GR86
CarSetup:
  InCarDials:
    BrakePressureBias: 50.0%
    BrakePads: Low Friction
    AbsSetting: 1
    TcSetting: 0
  TiresAero:
    AeroSettings:
      RearWingAngle: 15 deg
  Chassis:
    Front:
      ArbSize: Stiff
      ArbSetting: 3
      BumpRubberLength: 24.0 mm
      SpringRate: 55.0 N/mm
      BumpStiffness: -2
      ReboundStiffness: 3
      ToeIn: -1.5 mm
      CrossWeight: 50.0%
    Rear:
      ArbSize: Soft
      ArbSetting: 2
      SpringRate: 45.0 N/mm
      BumpStiffness: -1
      ReboundStiffness: 4
      ToeIn: 2.5 mm
      FuelLevel: 28.0 L
    LeftFront:
      StartingPressure: 172.37 kPa
      LastHotPressure: 206.84 kPa
      LastTempsOMI: 76C, 80C, 89C
      TreadRemaining: 99%, 98%, 97%
      Camber: -3.4 deg
    RightFront:
      StartingPressure: 25.0 psi
      LastHotPressure: 30.2 psi
      LastTempsOMI: 77C, 81C, 90C
)YAML";

  const auto res = rb::ParseSessionInfoYaml(yaml);
  REQUIRE(res.has_value());
  const auto &meta = res.value();

  REQUIRE(meta.track.trackId == 191);
  REQUIRE(meta.track.trackName == "Okayama International Circuit");
  REQUIRE(meta.track.trackLengthMeters == Catch::Approx(3700.0f));
  REQUIRE(meta.track.trackTempC == Catch::Approx(31.5f));
  REQUIRE(meta.isToyotaGr86);

  REQUIRE(meta.setup.brakeBiasPct == Catch::Approx(50.0f));
  REQUIRE(meta.setup.brakePads == rb::gr86::BrakePadCompound::LowFriction);
  REQUIRE(meta.setup.absSetting == 1);
  REQUIRE(meta.setup.tcSetting == 0);
  REQUIRE(meta.setup.rearWingAngle == rb::gr86::RearWingAngle::Deg15);
  REQUIRE(meta.setup.frontArbSize == rb::gr86::FrontArbSize::Stiff);
  REQUIRE(meta.setup.frontArbSetting == 3);
  REQUIRE(meta.setup.frontBumpRubberLengthMm == Catch::Approx(24.0f));
  REQUIRE(meta.setup.rearArbSize == rb::gr86::RearArbSize::Soft);
  REQUIRE(meta.setup.rearArbSetting == 2);
  REQUIRE(meta.setup.frontCamberDeg == Catch::Approx(-3.4f));
  REQUIRE(meta.setup.rearToeInMm == Catch::Approx(2.5f));
  REQUIRE(meta.setup.startingColdPsi[0] == Catch::Approx(25.0f).margin(0.05f));
  REQUIRE(meta.setup.lastHotPsi[0] == Catch::Approx(30.0f).margin(0.05f));
  REQUIRE(meta.setup.lastTempsOmiC[0][2] == Catch::Approx(89.0f));
  REQUIRE(meta.setup.treadRemainingPct[0][1] == Catch::Approx(98.0f));
}

TEST_CASE(
    "IBT binary writer and reader roundtrip preserves laps and GR86 setup",
    "[phase1][ibt]") {
  rb::test_fixtures::TestTelemetryFixtureSource src(
      rb::test_fixtures::FixtureProfile::QualifyingStint3Laps, 191, 3660.0f);
  REQUIRE(src.Connect());

  std::vector<rb::TelemetrySample> samples;
  rb::TelemetrySample s{};
  while (src.PollNextSample(s)) {
    samples.push_back(s);
  }
  REQUIRE(samples.size() > 1000);

  const std::string yaml = R"YAML(
WeekendInfo:
  TrackID: 191
  TrackDisplayName: Okayama International Circuit
  TrackLength: 3.66 km
DriverInfo:
  DriverCarIdx: 0
  Drivers:
    - CarIdx: 0
      CarPath: toyotagr86
      CarScreenName: Toyota GR86
CarSetup:
  InCarDials:
    BrakePads: Medium Friction
)YAML";

  const auto path = MakeTempFile("roundtrip.ibt");
  const auto writeRes = rb::WriteIbtFile(path, yaml, samples, 60);
  REQUIRE(writeRes.has_value());

  const auto readRes = rb::ReadIbtFile(path);
  std::error_code ec;
  std::filesystem::remove(path, ec);

  REQUIRE(readRes.has_value());
  const auto &rec = readRes.value();
  REQUIRE(rec.metadata.isToyotaGr86);
  REQUIRE(rec.metadata.track.trackId == 191);
  REQUIRE(rec.laps.size() >= 4);

  // Lap 0 is the outlap, Lap 1 is the first non-outlap (rolling-start/launch
  // lap excluded from fast-lap/stint), and Laps 2..3 are valid flying laps
  REQUIRE(rec.laps[0].isOutLap);
  REQUIRE_FALSE(rec.laps[0].isValid);
  REQUIRE(rec.laps[1].isFirstLaunchLap);
  REQUIRE_FALSE(rec.laps[1].isValid);
  REQUIRE_FALSE(rec.laps[2].isFirstLaunchLap);
  REQUIRE(rec.laps[2].isValid);
  REQUIRE(rec.laps[3].isValid);
  REQUIRE(rec.laps[2].lapTimeSeconds == Catch::Approx(96.0f).margin(0.2f));
}

TEST_CASE("Garage61 JSON importer parses laps and channels",
          "[phase1][garage61]") {
  std::string samplesJson;
  for (int i = 0; i < 60; ++i) {
    const float pct = static_cast<float>(i) / 60.0f;
    if (i > 0)
      samplesJson += ",";
    samplesJson +=
        R"({"lap_dist_pct":)" + std::to_string(pct) + R"(,"lap_dist_m":)" +
        std::to_string(pct * 3660.0f) + R"(,"time_s":)" +
        std::to_string(static_cast<float>(i) * 1.6f) +
        R"(,"speed_kmh":120.5,"throttle_pct":85.0,"brake_pct":0.0,"steer_deg":4.2,"yaw_rate":0.08,"lat_g":0.7,"long_g":0.1,"abs_active":false})";
  }

  const std::string json = R"({
        "track_id": 220,
        "track_name": "Tsukuba Circuit",
        "track_length_m": 2045.0,
        "car": "Toyota GR86",
        "laps": [{
            "lap_number": 3,
            "lap_time_seconds": 64.5,
            "incidents": 0,
            "outlap": false,
            "samples": [)" +
                           samplesJson + R"(]
        }]
    })";

  const auto res = rb::ParseGarage61Json(json);
  REQUIRE(res.has_value());
  REQUIRE(res.value().metadata.track.trackId == 220);
  REQUIRE(res.value().laps.size() == 1);
  REQUIRE(res.value().laps[0].isValid);
  REQUIRE(res.value().laps[0].speedKmh[0] == Catch::Approx(120.5f));
}

TEST_CASE("Math channels compute bumpstop contact, damper histogram, slip "
          "angle, and closed 2D map",
          "[phase1][math]") {
  rb::test_fixtures::TestTelemetryFixtureSource src(
      rb::test_fixtures::FixtureProfile::FrontBumpstopContactLap, 191, 3660.0f);
  const auto rec = src.GenerateRecording();
  REQUIRE(rec.laps.size() >= 1);

  const rb::MathChannelsData math =
      rb::ComputeMathChannels(rec.laps[0], rec.metadata.setup);
  REQUIRE(math.frontLeftBumpstopDeflMm.size() == rec.laps[0].size());
  REQUIRE(math.maxFrontBumpstopPenetrationMm > 5.0f);
  REQUIRE(math.bumpstopContactPctOfLap > 1.0f);

  // Closed-loop drift correction guarantees start & end points converge cleanly
  REQUIRE(math.trackMapX.front() == Catch::Approx(0.0f).margin(1e-4f));
  REQUIRE(math.trackMapY.front() == Catch::Approx(0.0f).margin(1e-4f));
  REQUIRE(math.trackMapX.back() == Catch::Approx(0.0f).margin(1e-3f));
  REQUIRE(math.trackMapY.back() == Catch::Approx(0.0f).margin(1e-3f));

  // Damper histogram sums to ~100%
  float sumPct = 0.0f;
  for (float pct : math.damperHistograms[0].pctTime) {
    sumPct += pct;
  }
  REQUIRE(sumPct == Catch::Approx(100.0f).margin(0.2f));
  REQUIRE(rb::EstimateFrictionCircleRadiusG(rec.laps[0]) >= 1.15f);
}

TEST_CASE("Math channels stay finite even with NaN/Inf inputs",
          "[phase1][math][guardrail]") {
  rb::LapTelemetryData badLap;
  badLap.sampleTimeSec = {0.0f, 0.016f, 0.032f};
  badLap.lapDistPct = {0.0f, 0.5f, 0.99f};
  badLap.lapDistMeters = {0.0f, 500.0f, 990.0f};
  badLap.speedKmh = {0.0f, std::numeric_limits<float>::quiet_NaN(),
                     std::numeric_limits<float>::infinity()};
  badLap.throttlePct = {0.0f, 50.0f, 100.0f};
  badLap.brakePct = {0.0f, 0.0f, 0.0f};
  badLap.steerAngleDeg = {0.0f, 10.0f, 0.0f};
  badLap.yawRateRadS = {0.0f, std::numeric_limits<float>::quiet_NaN(), 0.1f};
  badLap.latAccelG = {0.0f, std::numeric_limits<float>::infinity(), 0.5f};
  badLap.longAccelG = {0.0f, 0.0f, 0.0f};
  badLap.velocityXMs = {0.0f, 0.0f, 10.0f};
  badLap.velocityYMs = {0.0f, 0.0f, 0.5f};
  badLap.flShockDeflMm = {0.0f, std::numeric_limits<float>::quiet_NaN(), 10.0f};
  badLap.frShockDeflMm = {0.0f, 5.0f, 10.0f};
  badLap.flShockVelMmS = {0.0f, std::numeric_limits<float>::quiet_NaN(), 12.0f};

  const rb::MathChannelsData math =
      rb::ComputeMathChannels(badLap, rb::gr86::GarageSetup{});
  for (float v : math.slipAngleDeg) {
    REQUIRE(std::isfinite(v));
  }
  for (float v : math.trackMapX) {
    REQUIRE(std::isfinite(v));
  }
  REQUIRE(std::isfinite(rb::EstimateFrictionCircleRadiusG(badLap)));
}

TEST_CASE("Derived empirical tire math channels compute beta grip curve, "
          "Ackermann gradient, and dT/dt hotspot",
          "[phase1][math][tires]") {
  rb::LapTelemetryData lap;
  lap.lapNumber = 2;
  lap.trackLengthMeters = 3660.0f;
  lap.hasWheelSpeedData = true;
  lap.hasSurfaceTempData = true;

  constexpr int N = 60;
  for (int i = 0; i < N; ++i) {
    const float t = static_cast<float>(i) * 0.1f; // 10 Hz
    lap.sampleTimeSec.push_back(t);
    lap.lapDistPct.push_back(static_cast<float>(i) / static_cast<float>(N));
    lap.lapDistMeters.push_back(static_cast<float>(i) * 20.0f);
    lap.speedKmh.push_back(108.0f); // 30 m/s
    lap.throttlePct.push_back(20.0f);
    lap.brakePct.push_back(0.0f);
    // High steering angle (90 deg -> 6.67 deg road wheel) vs low yaw (0.20
    // rad/s -> Ackermann ~0.98 deg) => positive Understeer gradient
    lap.steerAngleDeg.push_back(90.0f);
    lap.yawRateRadS.push_back(0.20f);
    lap.latAccelG.push_back(i == 30 ? 1.25f : 0.90f);
    lap.longAccelG.push_back(0.0f);
    lap.velocityXMs.push_back(30.0f);
    lap.velocityYMs.push_back(i == 30 ? 2.1f
                                      : 1.0f); // beta ~ 4.0 deg at peak G
    lap.absActive.push_back(0.0f);
    lap.flShockDeflMm.push_back(12.0f);
    lap.frShockDeflMm.push_back(12.0f);
    lap.rlShockDeflMm.push_back(10.0f);
    lap.rrShockDeflMm.push_back(10.0f);
    lap.flShockVelMmS.push_back(5.0f);
    lap.frShockVelMmS.push_back(5.0f);
    lap.rlShockVelMmS.push_back(5.0f);
    lap.rrShockVelMmS.push_back(5.0f);

    for (std::size_t c = 0; c < 4; ++c) {
      // Front left heats fastest at sample 25 (+0.35 C in 0.1 s = 3.5 C/s at
      // 500 m)
      float carcassCm = 88.0f;
      if (i >= 25) {
        carcassCm = 88.35f + static_cast<float>(i - 25) * 0.1f;
      }
      lap.tireCarcassMiddleTempC[c].push_back(carcassCm);
      lap.tireSurfaceMiddleTempC[c].push_back(carcassCm +
                                              (i == 25 ? 8.5f : 1.0f));
      lap.tireHotPressurePsi[c].push_back(i == 30 ? 29.8f : 30.4f);
      lap.wheelSpeedMs[c].push_back(c < 2 ? 28.5f : 31.5f);
    }
  }

  const rb::MathChannelsData math =
      rb::ComputeMathChannels(lap, rb::gr86::GarageSetup{});
  REQUIRE(math.hasEmpiricalTireModelData);
  REQUIRE(math.peakLateralGripG == Catch::Approx(1.25f));
  REQUIRE(math.optimalSlipAngleBetaDeg == Catch::Approx(4.004f).margin(0.1f));
  REQUIRE(math.meanMidUndersteerGradDeg >
          4.0f); // Clear positive Ackermann understeer gradient
  REQUIRE(math.maxFrontThermalRateCS == Catch::Approx(3.5f).margin(0.1f));
  REQUIRE(math.thermalHotspotDistMeters == Catch::Approx(500.0f));
  REQUIRE(math.maxFrontSurfaceSpikeC == Catch::Approx(8.5f).margin(0.1f));
  REQUIRE(math.peakGripHotPressurePsi[0] == Catch::Approx(29.8f));
}

TEST_CASE("SegmentSamplesIntoLaps compensates for iRacing post-SF freeze and "
          "delayed LapLastLapTime",
          "[phase1][ibt][laptime]") {
  rb::TrackInfo trk{260, "Kurzanbindung w/out Arena", "", 3056.5f};
  std::vector<rb::TelemetrySample> samples;
  constexpr float dt = 1.0f / 60.0f;

  auto pushLap = [&](int lapNo, int ticks, float frozenPrevCurT,
                     float prevLastT, float updatedLastT,
                     int updateDelayTicks) {
    const double lapStartSt =
        samples.empty() ? 0.0 : (samples.back().sessionTimeSec + dt);
    for (int t = 0; t < ticks; ++t) {
      rb::TelemetrySample s{};
      s.lap = lapNo;
      s.sessionTimeSec = lapStartSt + static_cast<double>(t) * dt;
      s.lapDistPct = static_cast<float>(t) / static_cast<float>(ticks);
      s.lapDistMeters = s.lapDistPct * trk.trackLengthMeters;
      s.speedMs = 36.0f;
      s.onTrack = true;
      // Simulate iRacing 2-second freeze on S/F before resetting
      // LapCurrentLapTime and updating LapLastLapTime
      if (t < updateDelayTicks && lapNo > 1) {
        s.lapCurrentLapTimeSec = frozenPrevCurT + static_cast<float>(t) * dt;
        s.lapLastLapTimeSec = prevLastT;
      } else {
        s.lapCurrentLapTimeSec = static_cast<float>(t) * dt;
        s.lapLastLapTimeSec = updatedLastT;
      }
      samples.push_back(s);
    }
  };

  // Lap 1 = 88.0s (5280 ticks), Lap 2 = 84.3s RECORD (5058 ticks), Lap 3
  // = 86.0s (5160 ticks)
  pushLap(1, 5280, 0.0f, 0.0f, 0.0f, 0);
  pushLap(2, 5058, 88.0f, 92.0f, 88.0f,
          120); // At tick 0 of Lap 2, LapLastLapTime still shows 92.0f until
                // tick 120!
  pushLap(3, 5160, 84.3f, 88.0f, 84.30f,
          120); // At tick 0 of Lap 3, LapLastLapTime STILL shows 88.0f until
                // tick 120!

  const auto laps = rb::SegmentSamplesIntoLaps(samples, trk);
  REQUIRE(laps.size() == 3);

  // Lap 2 (index 1) must have ~84.3s (NOT 88.0s shifted from Lap 1!), and
  // monotonic sampleTimeSec starting at ~0s
  REQUIRE(laps[1].lapNumber == 2);
  REQUIRE(laps[1].lapTimeSeconds == Catch::Approx(84.3f).margin(0.08f));
  REQUIRE(laps[1].sampleTimeSec.front() < 0.05f);
  REQUIRE(laps[1].sampleTimeSec[10] < 0.25f);
  REQUIRE(laps[1].sampleTimeSec.back() == Catch::Approx(84.3f).margin(0.1f));

  // Lap 3 (index 2) must get ~86.0s (NOT 84.3s!)
  REQUIRE(laps[2].lapNumber == 3);
  REQUIRE(laps[2].lapTimeSeconds == Catch::Approx(86.0f).margin(0.08f));
}

TEST_CASE("IBT reader decodes 60Hz weather channels and aggregates per-lap track temp, humidity, wetness, and wind",
          "[phase1][ibt][weather]") {
  const auto ibtPath = std::filesystem::temp_directory_path() / "rb_weather_test.ibt";
  std::error_code ec;
  std::filesystem::remove(ibtPath, ec);

  const std::string yaml =
      "WeekendInfo:\n"
      "  TrackID: 432\n"
      "  TrackDisplayName: Watkins Glen International\n"
      "  TrackLength: 5.55 km\n"
      "  TrackSurfaceTemp: 28.0 C\n"
      "  TrackAirTemp: 20.0 C\n";

  std::vector<rb::TelemetrySample> samples;
  samples.reserve(240);
  for (int i = 0; i < 240; ++i) {
    rb::TelemetrySample s{};
    s.tickCount = static_cast<uint64_t>(i);
    s.sessionTimeSec = static_cast<double>(i) / 60.0;
    s.lap = (i < 120) ? 1 : 2;
    s.lapDistPct = static_cast<float>(i % 120) / 120.0f;
    s.lapDistMeters = s.lapDistPct * 5550.0f;
    s.speedMs = 42.0f;
    s.onTrack = true;
    s.hasWeatherChannels = true;
    if (s.lap == 1) {
      s.trackTempC = 28.5f;
      s.airTempC = 20.0f;
      s.relativeHumidityPct = 48.0f;
      s.trackWetness = 1; // Dry
      s.precipitationPct = 0.0f;
      s.windVelMs = 3.0f; // 10.8 km/h
    } else {
      s.trackTempC = 25.0f;
      s.airTempC = 19.0f;
      s.relativeHumidityPct = 76.0f;
      s.trackWetness = 3; // Damp
      s.precipitationPct = 18.0f;
      s.windVelMs = 5.0f; // 18.0 km/h
    }
    samples.push_back(s);
  }

  REQUIRE(rb::WriteIbtFile(ibtPath, yaml, samples).has_value());
  const auto readRes = rb::ReadIbtFile(ibtPath);
  std::filesystem::remove(ibtPath, ec);

  REQUIRE(readRes.has_value());
  const auto& rec = readRes.value();
  REQUIRE(rec.laps.size() == 2);

  REQUIRE(rec.laps[0].hasWeatherData);
  REQUIRE(rec.laps[0].avgTrackTempC == Catch::Approx(28.5f).margin(0.1f));
  REQUIRE(rec.laps[0].avgHumidityPct == Catch::Approx(48.0f).margin(0.5f));
  REQUIRE(rec.laps[0].maxTrackWetness == 1);
  REQUIRE(rec.laps[0].maxPrecipitationPct == Catch::Approx(0.0f).margin(0.5f));
  REQUIRE(rec.laps[0].avgWindSpeedKmh == Catch::Approx(10.8f).margin(0.3f));

  REQUIRE(rec.laps[1].hasWeatherData);
  REQUIRE(rec.laps[1].avgTrackTempC == Catch::Approx(25.0f).margin(0.1f));
  REQUIRE(rec.laps[1].avgHumidityPct == Catch::Approx(76.0f).margin(0.5f));
  REQUIRE(rec.laps[1].maxTrackWetness == 3);
  REQUIRE(rec.laps[1].maxPrecipitationPct == Catch::Approx(18.0f).margin(0.5f));
  REQUIRE(rec.laps[1].avgWindSpeedKmh == Catch::Approx(18.0f).margin(0.3f));
}
