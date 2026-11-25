#include "analysis/ghost_manager.hpp"
#include "analysis/math_channels.hpp"
#include "analysis/telemetry_interpreter.hpp"
#include "core/i18n.hpp"
#include "test_telemetry_fixtures.hpp"
#include "ui/telemetry_views.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <numeric>
#include <vector>

TEST_CASE("DecimateMinMax preserves extreme peaks and troughs while bounding "
          "vertex count",
          "[phase2][decimation]") {
  std::vector<float> x(5000);
  std::vector<float> y(5000, 10.0f);
  std::iota(x.begin(), x.end(), 0.0f);

  // Inject sharp peak and sharp trough
  y[1234] = 225.0f;
  y[3456] = -45.0f;

  std::vector<float> outX;
  std::vector<float> outY;
  rb::ui::DecimateMinMax(x, y, 250, outX, outY);

  REQUIRE(outX.size() == outY.size());
  REQUIRE(outX.size() <= 500);
  REQUIRE(std::find(outY.begin(), outY.end(), 225.0f) != outY.end());
  REQUIRE(std::find(outY.begin(), outY.end(), -45.0f) != outY.end());
}

TEST_CASE(
    "TelemetryInterpreter detects ABS plateau and prioritizes driver technique",
    "[phase2][interpreter]") {
  rb::test_fixtures::TestTelemetryFixtureSource refSrc(
      rb::test_fixtures::FixtureProfile::CleanReferenceLap, 191, 3660.0f);
  const auto refRec = refSrc.GenerateRecording();
  rb::GhostManager gm;
  REQUIRE(gm.ConsiderCompletedLap(refRec.laps[0]));

  rb::test_fixtures::TestTelemetryFixtureSource absSrc(
      rb::test_fixtures::FixtureProfile::AbsAbuseAndLateBrakeLap, 191, 3660.0f);
  const auto absRec = absSrc.GenerateRecording();
  REQUIRE(!absRec.laps.empty());

  const auto math =
      rb::ComputeMathChannels(absRec.laps[0], absRec.metadata.setup);
  const auto result =
      rb::AnalyzeLapTelemetry(absRec.laps[0], math, absRec.metadata.setup, &gm);

  REQUIRE(result.hasValidData);
  REQUIRE(result.hasBrakePlateau);
  REQUIRE(result.absEndDist > result.absStartDist);
  REQUIRE(!result.findings.empty());
  REQUIRE(result.findings[0].category == rb::FindingCategory::DriverTechnique);
  REQUIRE(result.findings[0].patternId == "ABS_PLATEAU");
}

TEST_CASE("TelemetryInterpreter detects two-stage braking and friction circle "
          "diagonal gap",
          "[phase2][interpreter]") {
  rb::test_fixtures::TestTelemetryFixtureSource src(
      rb::test_fixtures::FixtureProfile::TwoStageBrakeAndNoTrailBrakeLap, 191,
      3660.0f);
  const auto rec = src.GenerateRecording();
  REQUIRE(!rec.laps.empty());

  const auto math = rb::ComputeMathChannels(rec.laps[0], rec.metadata.setup);
  const auto result =
      rb::AnalyzeLapTelemetry(rec.laps[0], math, rec.metadata.setup, nullptr);

  REQUIRE(result.hasTwoStageBrake);
  REQUIRE(result.missingTrailBraking);
  REQUIRE(result.trailBrakingOverlapPct < 4.5f);
}

TEST_CASE("TelemetryInterpreter detects front bumpstop penetration and "
          "suggests GR86 garage fix",
          "[phase2][interpreter]") {
  rb::test_fixtures::TestTelemetryFixtureSource src(
      rb::test_fixtures::FixtureProfile::FrontBumpstopContactLap, 191, 3660.0f);
  const auto rec = src.GenerateRecording();
  REQUIRE(!rec.laps.empty());

  const auto math = rb::ComputeMathChannels(rec.laps[0], rec.metadata.setup);
  const auto result =
      rb::AnalyzeLapTelemetry(rec.laps[0], math, rec.metadata.setup, nullptr);

  REQUIRE(result.frontBumpstopPenetrationMm > 5.0f);
  const auto it = std::find_if(result.findings.begin(), result.findings.end(),
                               [](const rb::TelemetryFinding &f) {
                                 return f.patternId == "FRONT_BUMPSTOP_HIT";
                               });
  REQUIRE(it != result.findings.end());
  REQUIRE(it->category == rb::FindingCategory::ChassisSetup);
}

TEST_CASE("TelemetryInterpreter prioritizes driver error over setup when early "
          "throttle is applied",
          "[phase2][interpreter][guardrail]") {
  rb::LapTelemetryData lap;
  lap.lapNumber = 1;
  lap.lapTimeSeconds = 60.0f;
  lap.trackLengthMeters = 1000.0f;

  for (int i = 0; i < 120; ++i) {
    const float u = static_cast<float>(i) / 120.0f;
    lap.sampleTimeSec.push_back(u * 2.0f);
    lap.lapDistPct.push_back(u);
    lap.lapDistMeters.push_back(u * 1000.0f);
    lap.speedKmh.push_back(90.0f);
    lap.brakePct.push_back(0.0f);
    lap.absActive.push_back(0.0f);
    // Steering builds up steadily while throttle is already at 45%
    lap.steerAngleDeg.push_back(15.0f + 40.0f * u);
    lap.throttlePct.push_back(45.0f);
    lap.yawRateRadS.push_back(0.3f);
    lap.latAccelG.push_back(0.75f);
    lap.longAccelG.push_back(0.1f);
    lap.velocityXMs.push_back(25.0f);
    lap.velocityYMs.push_back(0.0f);
    // Also simulate bumpstop hit so both DriverTechnique & ChassisSetup
    // findings exist
    lap.flShockDeflMm.push_back(26.0f);
    lap.frShockDeflMm.push_back(26.0f);
    lap.rlShockDeflMm.push_back(10.0f);
    lap.rrShockDeflMm.push_back(10.0f);
    lap.flShockVelMmS.push_back(5.0f);
    lap.frShockVelMmS.push_back(5.0f);
    lap.rlShockVelMmS.push_back(5.0f);
    lap.rrShockVelMmS.push_back(5.0f);
  }

  rb::gr86::GarageSetup setup{};
  setup.frontBumpRubberLengthMm =
      20.0f; // Gap = 20 mm -> 26 > 20 triggers bumpstop
  const auto math = rb::ComputeMathChannels(lap, setup);
  const auto result = rb::AnalyzeLapTelemetry(lap, math, setup, nullptr);

  REQUIRE(result.hasEarlyThrottle);
  REQUIRE(result.findings.size() >= 2);
  REQUIRE(result.findings[0].category == rb::FindingCategory::DriverTechnique);
  REQUIRE(result.findings[0].patternId == "EARLY_THROTTLE_DRIVER");
}

TEST_CASE(
    "Telemetry chart glossary contains educational tooltips for all views",
    "[phase2][glossary]") {
  const auto &glossary = rb::GetTelemetryChartGlossary();
  REQUIRE(glossary.size() >= 15);
  REQUIRE(rb::LookupGlossaryTooltip("friction_circle").find("trail-braking") !=
          std::string_view::npos);
  REQUIRE(rb::LookupGlossaryTooltip("bumpstop").find("subviraje") !=
          std::string_view::npos);

  const char *expectedKeys[] = {
      "session_manager",      "workbench_overview", "delta_speed",
      "pedals_abs",           "steering_yaw",       "bumpstop",
      "friction_circle",      "damper_histogram",   "track_map",
      "interpretation_panel", "setup_panel",        "setup_balance",
      "setup_tires",          "ai_terminal",        "settings_panel"};
  for (const char *key : expectedKeys) {
    const rb::ChartGlossaryEntry *entry = rb::LookupGlossaryEntry(key);
    REQUIRE(entry != nullptr);
    REQUIRE_FALSE(entry->title.empty());
    REQUIRE_FALSE(entry->explanation.empty());
    REQUIRE_FALSE(entry->howToUse.empty());
    REQUIRE_FALSE(entry->howToInterpret.empty());
    REQUIRE_FALSE(entry->gr86ActionGuide.empty());

    const rb::ChartGlossaryEntry *enEntry =
        rb::LookupGlossaryEntry(key, rb::AppLanguage::English);
    REQUIRE(enEntry != nullptr);
    REQUIRE_FALSE(enEntry->title.empty());
    REQUIRE_FALSE(enEntry->explanation.empty());
    REQUIRE_FALSE(enEntry->howToUse.empty());
    REQUIRE_FALSE(enEntry->howToInterpret.empty());
    REQUIRE_FALSE(enEntry->gr86ActionGuide.empty());
  }
  REQUIRE(rb::LookupGlossaryEntry("friction_circle", rb::AppLanguage::English)
              ->title.find("Friction Circle") != std::string::npos);
  REQUIRE(rb::LookupGlossaryTooltip("bumpstop", rb::AppLanguage::English)
              .find("understeer") != std::string::npos);
}

TEST_CASE("TelemetryInterpreter outputs English diagnostics when "
          "AppLanguage::English is active",
          "[phase5][interpreter][i18n]") {
  struct ScopedLang {
    rb::AppLanguage prev = rb::GetActiveLanguage();
    ~ScopedLang() { rb::SetActiveLanguage(prev); }
  } guard;

  rb::SetActiveLanguage(rb::AppLanguage::English);
  rb::test_fixtures::TestTelemetryFixtureSource src(
      rb::test_fixtures::FixtureProfile::AbsAbuseAndLateBrakeLap, 191, 3660.0f);
  const auto rec = src.GenerateRecording();
  const auto math = rb::ComputeMathChannels(rec.laps[0], rec.metadata.setup);
  const auto result =
      rb::AnalyzeLapTelemetry(rec.laps[0], math, rec.metadata.setup, nullptr);

  REQUIRE(result.hasValidData);
  REQUIRE_FALSE(result.findings.empty());
  bool foundEnglishAbs = false;
  for (const auto &f : result.findings) {
    if (f.patternId == "ABS_PLATEAU") {
      foundEnglishAbs = (f.title.find("ABS") != std::string::npos &&
                         f.diagnosis.find("ABS") != std::string::npos);
    }
  }
  REQUIRE(foundEnglishAbs);
}

TEST_CASE("P2 SegmentLapCorners detects corners, directions, apex speeds, ABS cuts, and reference deltas",
          "[phase2][corners][p2]") {
  // Build a synthetic 2-corner lap (T1 Right heavy braking, T2 Left medium speed) and a slightly faster Reference Ghost
  auto buildLap = [](float apexSpeed1Kmh, float apexSpeed2Kmh, float lapTimeSec, float brakeStartOffsetM) {
    rb::LapTelemetryData lap{};
    lap.lapNumber = 1;
    lap.lapTimeSeconds = lapTimeSec;
    lap.trackLengthMeters = 1200.0f;
    lap.isValid = true;
    lap.hasBrakeAbsCutData = true;
    const int N = 240; // 5 m per sample
    for (int i = 0; i < N; ++i) {
      const float dist = static_cast<float>(i) * 5.0f;
      const float u = dist / 1200.0f;
      lap.sampleTimeSec.push_back(u * lapTimeSec);
      lap.lapDistMeters.push_back(dist);
      lap.lapDistPct.push_back(u);

      float spd = 155.0f;
      float latG = 0.0f;
      float lonG = 0.0f;
      float brk = 0.0f;
      float thr = 100.0f;
      float steer = 0.0f;
      float yaw = 0.0f;
      float absCut = 0.0f;

      // T1 Right: brake zone [180..260m], corner [260..400m]
      if (dist >= (180.0f + brakeStartOffsetM) && dist < 260.0f) {
        brk = 85.0f;
        thr = 0.0f;
        lonG = -0.95f;
        absCut = 28.0f;
        const float p = (dist - 180.0f) / 80.0f;
        spd = 155.0f - (155.0f - apexSpeed1Kmh) * std::clamp(p, 0.0f, 1.0f);
      } else if (dist >= 260.0f && dist <= 400.0f) {
        const float p = (dist - 260.0f) / 140.0f;
        latG = -1.05f * std::sin(p * 3.14159f);
        spd = apexSpeed1Kmh + 25.0f * std::fabs(p - 0.5f) * 2.0f;
        thr = (p > 0.5f) ? 80.0f : 10.0f;
        steer = -65.0f;
        yaw = -0.40f;
      }
      // T2 Left: corner [720..880m]
      else if (dist >= 720.0f && dist <= 880.0f) {
        const float p = (dist - 720.0f) / 160.0f;
        latG = +0.95f * std::sin(p * 3.14159f);
        spd = apexSpeed2Kmh + 20.0f * std::fabs(p - 0.5f) * 2.0f;
        thr = 70.0f;
        steer = +45.0f;
        yaw = +0.32f;
      }

      lap.speedKmh.push_back(spd);
      lap.latAccelG.push_back(latG);
      lap.longAccelG.push_back(lonG);
      lap.brakePct.push_back(brk);
      lap.throttlePct.push_back(thr);
      lap.steerAngleDeg.push_back(steer);
      lap.yawRateRadS.push_back(yaw);
      lap.velocityXMs.push_back(spd / 3.6f);
      lap.velocityYMs.push_back(0.0f);
      lap.absActive.push_back(absCut > 0.0f ? 1.0f : 0.0f);
      lap.brakeAbsCutPct.push_back(absCut);
      lap.flShockDeflMm.push_back(80.0f);
      lap.frShockDeflMm.push_back(80.0f);
      lap.rlShockDeflMm.push_back(65.0f);
      lap.rrShockDeflMm.push_back(65.0f);
      lap.flShockVelMmS.push_back(0.0f);
      lap.frShockVelMmS.push_back(0.0f);
      lap.rlShockVelMmS.push_back(0.0f);
      lap.rrShockVelMmS.push_back(0.0f);
    }
    return lap;
  };

  const auto refLap = buildLap(82.0f, 112.0f, 34.0f, 0.0f);
  const auto pilotLap = buildLap(76.0f, 110.0f, 34.8f, 10.0f); // 6 km/h slower at T1 apex, braked 10 m later

  rb::GhostManager ghost;
  REQUIRE(ghost.ConsiderCompletedLap(refLap));
  rb::gr86::GarageSetup setup{};
  const auto math = rb::ComputeMathChannels(pilotLap, setup);
  const auto corners = rb::SegmentLapCorners(pilotLap, math, &ghost);

  REQUIRE(corners.size() == 2);
  // T1: Right turn, heavy braking, 28% ABS cut, slower at apex than ref, braked +10m later
  REQUIRE(corners[0].cornerNumber == 1);
  REQUIRE(corners[0].isRightTurn);
  REQUIRE(corners[0].hasReference);
  REQUIRE(corners[0].minApexSpeedKmh == Catch::Approx(76.0f).margin(1.5f));
  REQUIRE(corners[0].apexSpeedDeltaKmh < -4.0f);
  REQUIRE(corners[0].peakBrakePct == Catch::Approx(85.0f));
  REQUIRE(corners[0].peakAbsCutPct == Catch::Approx(28.0f));
  REQUIRE(corners[0].hasBrakePointDelta);
  REQUIRE(corners[0].brakePointDeltaM == Catch::Approx(10.0f).margin(5.5f));

  // T2: Left turn, no braking
  REQUIRE(corners[1].cornerNumber == 2);
  REQUIRE_FALSE(corners[1].isRightTurn);
  REQUIRE(corners[1].minApexSpeedKmh == Catch::Approx(110.0f).margin(1.5f));

  // AnalyzeLapTelemetry must surface WORST_CORNER_DELTA when pilot loses >0.12s in T1
  const auto fullAnalysis = rb::AnalyzeLapTelemetry(pilotLap, math, setup, &ghost);
  bool foundWorstCorner = false;
  for (const auto &f : fullAnalysis.findings) {
    if (f.patternId == "WORST_CORNER_DELTA") {
      foundWorstCorner = true;
    }
  }
  REQUIRE(foundWorstCorner);
}

TEST_CASE("Extended 60Hz channels compute TC cut, shift timing, FFB clipping, GPS map, wind, damage, and cross-system findings",
          "[phase5][interpreter][extended_channels]") {
  rb::LapTelemetryData lap{};
  lap.lapNumber = 4;
  lap.lapTimeSeconds = 95.0f;
  lap.trackLengthMeters = 1200.0f;
  lap.isValid = true;
  lap.hasThrottleRawData = true;
  lap.hasShiftIndicatorData = true;
  lap.hasFfbPctTorqueData = true;
  lap.hasGpsData = true;
  lap.hasVertRollPitchRateData = true;
  lap.hasEngineHealthData = true;
  lap.hasCarDamage = true;
  lap.maxPitRepairLeftSec = 12.0f;
  lap.maxWaterTempC = 108.5f;
  lap.maxOilTempC = 127.0f;
  lap.minOilPressBar = 2.4f;
  lap.hadYellowFlag = true;

  constexpr int N = 120;
  for (int i = 0; i < N; ++i) {
    const float t = static_cast<float>(i) / 60.0f;
    lap.sampleTimeSec.push_back(t);
    lap.lapDistMeters.push_back(static_cast<float>(i) * 10.0f);
    lap.lapDistPct.push_back(static_cast<float>(i) / static_cast<float>(N));
    lap.speedKmh.push_back(150.0f);
    // Simulate heavy TC cut on exit (raw 100%, effective 60% -> 40% TC cut)
    lap.throttleRawPct.push_back(100.0f);
    lap.throttlePct.push_back((i >= 20 && i < 50) ? 60.0f : 100.0f);
    lap.brakePct.push_back(0.0f);
    lap.steerAngleDeg.push_back(25.0f);
    lap.yawRateRadS.push_back(0.25f);
    lap.latAccelG.push_back(0.85f);
    lap.longAccelG.push_back(0.20f);
    lap.velocityXMs.push_back(41.6f);
    lap.velocityYMs.push_back(0.5f);
    lap.absActive.push_back(0.0f);
    lap.flShockDeflMm.push_back(12.0f);
    lap.frShockDeflMm.push_back(12.0f);
    lap.rlShockDeflMm.push_back(10.0f);
    lap.rrShockDeflMm.push_back(10.0f);
    lap.flShockVelMmS.push_back(5.0f);
    lap.frShockVelMmS.push_back(5.0f);
    lap.rlShockVelMmS.push_back(5.0f);
    lap.rrShockVelMmS.push_back(5.0f);
    // Early upshifts at i=30 (gear 2->3 at 75% shift indicator) and i=60 (gear 3->4 at 78%)
    const float gear = (i < 30) ? 2.0f : ((i < 60) ? 3.0f : 4.0f);
    lap.gear.push_back(gear);
    lap.rpm.push_back((i >= 80 && i < 105) ? 7480.0f : 6600.0f);
    lap.shiftIndicatorPct.push_back((i >= 80 && i < 105) ? 100.0f : 76.0f);
    // FFB clipping at 1.02 in corners
    lap.steeringWheelPctTorque.push_back(1.02f);
    // VertAccel + RollRate/PitchRate
    lap.vertAccelG.push_back(1.75f);
    lap.rollRateDegS.push_back(22.0f);
    lap.pitchRateDegS.push_back(9.0f);
    // GPS coordinates + elevation
    lap.gpsLatDeg.push_back(42.3369 + static_cast<double>(i) * 0.00005);
    lap.gpsLonDeg.push_back(-76.9272 + static_cast<double>(i) * 0.00004);
    lap.gpsAltMeters.push_back(400.0f + static_cast<float>(i) * 0.25f);
    // Wind & Traffic
    lap.yawRad.push_back(0.0f);
    lap.windVelMs.push_back(5.0f);
    lap.windDirRad.push_back(0.0f);
    lap.nearestCarAheadMeters.push_back(18.0f);
  }

  const rb::gr86::GarageSetup setup{};
  const auto math = rb::ComputeMathChannels(lap, setup);
  REQUIRE(math.hasTcCutMetrics);
  REQUIRE(math.maxTcCutPct == Catch::Approx(40.0f).margin(0.5f));
  REQUIRE(math.tcCutActivePctOfThrottle > 20.0f);
  REQUIRE(math.hasShiftMetrics);
  REQUIRE(math.earlyShiftCount == 2);
  REQUIRE(math.revLimiterTimeSec > 0.35f);
  REQUIRE(math.hasFfbClippingMetrics);
  REQUIRE(math.ffbClippingPct > 90.0f);
  REQUIRE(math.hasGpsTrackMap);
  REQUIRE(math.elevationGainMeters > 20.0f);
  REQUIRE(math.hasWindVectorMetrics);
  REQUIRE(math.meanHeadwindKmh == Catch::Approx(18.0f).margin(0.5f));
  REQUIRE(math.draftPctOfLap > 90.0f);
  REQUIRE(math.trafficCornerPctOfLap > 90.0f);

  const auto analysis = rb::AnalyzeLapTelemetry(lap, math, setup, nullptr);
  auto hasFinding = [&](std::string_view id) {
    for (const auto& f : analysis.findings) {
      if (f.patternId == id) return true;
    }
    return false;
  };
  REQUIRE(hasFinding("TC_EXIT_INTERVENTION"));
  REQUIRE(hasFinding("SHIFT_TIMING_COACH"));
  REQUIRE(hasFinding("FFB_CLIPPING"));
  REQUIRE(hasFinding("TRANSIENT_ROLL_PITCH_RATE"));
  REQUIRE(hasFinding("CAR_DAMAGE_ACTIVE"));
  REQUIRE(hasFinding("ENGINE_OVERHEAT"));
  REQUIRE(hasFinding("RACE_TRAFFIC_FLAGS"));
  REQUIRE(rb::LookupGlossaryEntry("throttle_shift_brake", rb::AppLanguage::Spanish) != nullptr);
  REQUIRE(rb::LookupGlossaryEntry("throttle_shift_brake", rb::AppLanguage::English) != nullptr);
}
