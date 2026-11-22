#include "analysis/math_channels.hpp"
#include "core/garage61_importer.hpp"
#include "core/ibt_reader.hpp"
#include "core/session_info_parser.hpp"
#include "core/telemetry_source.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

namespace {

std::filesystem::path MakeTempFile(const std::string& name) {
    return std::filesystem::temp_directory_path() / ("rb_test_" + name);
}

} // namespace

TEST_CASE("SessionInfo YAML parser extracts WeekendInfo, GR86 identity, and CarSetup", "[phase1][yaml]") {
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
    const auto& meta = res.value();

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

TEST_CASE("IBT binary writer and reader roundtrip preserves laps and GR86 setup", "[phase1][ibt]") {
    rb::SyntheticGr86Source src(rb::SyntheticScenario::QualifyingStint3Laps, 191, 3660.0f);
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
    const auto& rec = readRes.value();
    REQUIRE(rec.metadata.isToyotaGr86);
    REQUIRE(rec.metadata.track.trackId == 191);
    REQUIRE(rec.laps.size() >= 4);

    // Lap 0 is the outlap, laps 1..3 are clean flying laps
    REQUIRE(rec.laps[0].isOutLap);
    REQUIRE_FALSE(rec.laps[0].isValid);
    REQUIRE(rec.laps[1].isValid);
    REQUIRE(rec.laps[2].isValid);
    REQUIRE(rec.laps[3].isValid);
    REQUIRE(rec.laps[2].lapTimeSeconds == Catch::Approx(96.0f).margin(0.2f));
}

TEST_CASE("Garage61 JSON importer parses laps and channels", "[phase1][garage61]") {
    std::string samplesJson;
    for (int i = 0; i < 60; ++i) {
        const float pct = static_cast<float>(i) / 60.0f;
        if (i > 0) samplesJson += ",";
        samplesJson += R"({"lap_dist_pct":)" + std::to_string(pct) +
                       R"(,"lap_dist_m":)" + std::to_string(pct * 3660.0f) +
                       R"(,"time_s":)" + std::to_string(static_cast<float>(i) * 1.6f) +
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
            "samples": [)" + samplesJson + R"(]
        }]
    })";

    const auto res = rb::ParseGarage61Json(json);
    REQUIRE(res.has_value());
    REQUIRE(res.value().metadata.track.trackId == 220);
    REQUIRE(res.value().laps.size() == 1);
    REQUIRE(res.value().laps[0].isValid);
    REQUIRE(res.value().laps[0].speedKmh[0] == Catch::Approx(120.5f));
}

TEST_CASE("Math channels compute bumpstop contact, damper histogram, slip angle, and closed 2D map", "[phase1][math]") {
    rb::SyntheticGr86Source src(rb::SyntheticScenario::FrontBumpstopContactLap, 191, 3660.0f);
    const auto rec = src.GenerateRecording();
    REQUIRE(rec.laps.size() >= 1);

    const rb::MathChannelsData math = rb::ComputeMathChannels(rec.laps[0], rec.metadata.setup);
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

TEST_CASE("Math channels stay finite even with NaN/Inf inputs", "[phase1][math][guardrail]") {
    rb::LapTelemetryData badLap;
    badLap.sampleTimeSec = {0.0f, 0.016f, 0.032f};
    badLap.lapDistPct = {0.0f, 0.5f, 0.99f};
    badLap.lapDistMeters = {0.0f, 500.0f, 990.0f};
    badLap.speedKmh = {0.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()};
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

    const rb::MathChannelsData math = rb::ComputeMathChannels(badLap, rb::gr86::GarageSetup{});
    for (float v : math.slipAngleDeg) {
        REQUIRE(std::isfinite(v));
    }
    for (float v : math.trackMapX) {
        REQUIRE(std::isfinite(v));
    }
    REQUIRE(std::isfinite(rb::EstimateFrictionCircleRadiusG(badLap)));
}
