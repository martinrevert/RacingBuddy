#include "analysis/math_channels.hpp"
#include "analysis/setup_diagnostics.hpp"
#include "analysis/stint_validator.hpp"
#include "analysis/tire_calculator.hpp"
#include "core/session_info_parser.hpp"
#include "test_telemetry_fixtures.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

namespace {

rb::LapTelemetryData
MakeSyntheticHandlingLap(int32_t lapNumber, float lapTimeSec, float speedKmh,
                         float throttlePct, float brakePct, float steerDeg,
                         float yawRateRadS, float latAccelG, float longAccelG,
                         float velocityYMs, float frontShockDeflMm = 12.0f) {
  rb::LapTelemetryData lap;
  lap.lapNumber = lapNumber;
  lap.trackId = 191;
  lap.lapTimeSeconds = lapTimeSec;
  lap.trackLengthMeters = 3660.0f;
  lap.isValid = true;
  lap.isOutLap = false;
  lap.incidentCount = 0;
  lap.fuelStartLiters = 25.0f;
  lap.fuelEndLiters = 23.5f;
  for (std::size_t c = 0; c < 4; ++c) {
    lap.endTirePressurePsi[c] = 30.0f;
    lap.endTireTempOmiC[c] = {86.0f, 89.0f, 92.0f};
    lap.endTireWearPct[c] = {98.0f, 98.0f, 98.0f};
  }

  constexpr int N = 120;
  for (int i = 0; i < N; ++i) {
    const float u = static_cast<float>(i) / static_cast<float>(N);
    lap.sampleTimeSec.push_back(u * lapTimeSec);
    lap.lapDistPct.push_back(u);
    lap.lapDistMeters.push_back(u * 3660.0f);
    lap.speedKmh.push_back(speedKmh);
    lap.throttlePct.push_back(throttlePct);
    lap.brakePct.push_back(brakePct);
    lap.steerAngleDeg.push_back(steerDeg);
    lap.yawRateRadS.push_back(yawRateRadS);
    lap.latAccelG.push_back(latAccelG);
    lap.longAccelG.push_back(longAccelG);
    lap.velocityXMs.push_back(speedKmh / 3.6f);
    lap.velocityYMs.push_back(velocityYMs);
    lap.absActive.push_back(0.0f);
    lap.flShockDeflMm.push_back(frontShockDeflMm);
    lap.frShockDeflMm.push_back(frontShockDeflMm);
    lap.rlShockDeflMm.push_back(10.0f);
    lap.rrShockDeflMm.push_back(10.0f);
    lap.flShockVelMmS.push_back(5.0f);
    lap.frShockVelMmS.push_back(5.0f);
    lap.rlShockVelMmS.push_back(5.0f);
    lap.rrShockVelMmS.push_back(5.0f);
  }
  return lap;
}

rb::TelemetryRecording
MakeStintRecordingFromTemplate(const rb::LapTelemetryData &tpl,
                               const rb::gr86::GarageSetup &setup = {}) {
  rb::TelemetryRecording rec;
  rec.metadata.track = {191, "Okayama", "Full", 3660.0f, 28.0f, 21.0f};
  rec.metadata.isToyotaGr86 = true;
  rec.metadata.setup = setup;
  for (int i = 1; i <= 3; ++i) {
    auto lap = tpl;
    lap.lapNumber = i;
    rec.laps.push_back(std::move(lap));
  }
  return rec;
}

bool HasComponent(const rb::SetupDiagnosticReport &report,
                  const std::string &comp) {
  return std::any_of(
      report.proposals.begin(), report.proposals.end(),
      [&](const rb::SetupChangeProposal &p) { return p.component == comp; });
}

} // namespace

TEST_CASE("StintValidator filters outlaps, incident laps, and >1.0s outliers",
          "[phase3][stint]") {
  std::vector<rb::LapTelemetryData> laps;
  auto outlap = MakeSyntheticHandlingLap(1, 108.0f, 100.0f, 50.0f, 0.0f, 10.0f,
                                         0.1f, 0.4f, 0.0f, 0.0f);
  outlap.isOutLap = true;
  outlap.isValid = false;
  laps.push_back(outlap);

  auto dirty = MakeSyntheticHandlingLap(2, 95.8f, 100.0f, 50.0f, 0.0f, 10.0f,
                                        0.1f, 0.4f, 0.0f, 0.0f);
  dirty.incidentCount = 1;
  dirty.isValid = false;
  laps.push_back(dirty);

  auto outlier = MakeSyntheticHandlingLap(3, 98.5f, 100.0f, 50.0f, 0.0f, 10.0f,
                                          0.1f, 0.4f, 0.0f, 0.0f);
  laps.push_back(outlier);

  laps.push_back(MakeSyntheticHandlingLap(4, 96.0f, 100.0f, 50.0f, 0.0f, 10.0f,
                                          0.1f, 0.4f, 0.0f, 0.0f));
  laps.push_back(MakeSyntheticHandlingLap(5, 96.2f, 100.0f, 50.0f, 0.0f, 10.0f,
                                          0.1f, 0.4f, 0.0f, 0.0f));
  laps.push_back(MakeSyntheticHandlingLap(6, 96.4f, 100.0f, 50.0f, 0.0f, 10.0f,
                                          0.1f, 0.4f, 0.0f, 0.0f));

  const auto res = rb::ValidateStintLaps(laps);
  REQUIRE(res.classification == rb::StintClassification::Qualifying);
  REQUIRE(res.validLaps.size() == 3);
  REQUIRE(res.rejectedOutlaps == 1);
  REQUIRE(res.rejectedIncidents == 1);
  REQUIRE(res.rejectedOutliers == 1);
  REQUIRE(res.paceSpreadSec == Catch::Approx(0.4f));
}

TEST_CASE("TireCalculator derives empirical OMI/IMO crown adjustments without "
          "fixed 30 psi and obeys calibrated targets",
          "[phase3][tires]") {
  rb::gr86::GarageSetup setup{};
  // Start FL above the 172 kPa (25.0 psi) GR86 legal floor so lowering cold pressure is legally possible
  setup.startingColdPsi = {27.0f, 25.0f, 25.0f, 25.0f};
  setup.lastHotPsi = {29.5f, 26.8f, 27.4f, 27.4f};
  setup.lastTempsOmiC[0] = {
      70.0f, 79.0f,
      76.0f}; // T_M=79 vs (70+76)/2=73 -> +6.0 C domed -> lower cold psi
  setup.lastTempsOmiC[1] = {
      72.0f, 68.0f, 78.0f}; // T_M=68 vs 75 -> -7.0 C cupped -> raise cold psi
  setup.lastTempsOmiC[2] = {
      72.0f, 75.0f, 78.0f}; // flat crown (dTp = 0 C) at 27.4 psi inside GR86 60-85 C window
  setup.lastTempsOmiC[3] = {
      84.0f, 88.0f, 92.0f}; // qualifying peak (85-92 C, T_I-T_O = 8 C > 7 C)

  rb::StintValidationResult emptyStint{};
  const auto summary = rb::AnalyzeTireDiagnostics(setup, emptyStint);

  REQUIRE_FALSE(summary.usingEmpiricalCalibration);
  REQUIRE(summary.corners[0].recommendedColdPsi < 27.0f);
  REQUIRE(summary.corners[0].recommendedColdPsi >= rb::gr86::kMinColdTirePressurePsi);
  REQUIRE(summary.corners[0].pressureStatus ==
          rb::TirePressureStatus::OverInflated);
  REQUIRE(summary.corners[1].recommendedColdPsi > 25.0f);
  REQUIRE(summary.corners[1].pressureStatus ==
          rb::TirePressureStatus::UnderInflated);
  // Flat crown at 27.4 psi stays Optimal and keeps 25.0 psi cold (does NOT
  // blindly force 30.0 psi!)
  REQUIRE(summary.corners[2].recommendedColdPsi == Catch::Approx(25.0f));
  REQUIRE(summary.corners[2].pressureStatus == rb::TirePressureStatus::Optimal);
  REQUIRE(summary.corners[2].camberStatus == rb::TireCamberStatus::Optimal);
  REQUIRE(summary.corners[2].hasSmoothLinearGradient);
  REQUIRE(summary.corners[2].tempBandStatus ==
          rb::TireTempBandStatus::Optimal85To100C);
  REQUIRE(summary.corners[2].idealMiddleTempC == Catch::Approx(75.0f));
  REQUIRE(summary.corners[3].camberStatus ==
          rb::TireCamberStatus::ExcessiveNegative);
  REQUIRE(summary.corners[3].tempBandStatus ==
          rb::TireTempBandStatus::QualifyingPeak100To105C);

  // When an empirical Pressure Sweep calibration IS provided, target exact
  // calibrated hot pressure
  rb::TireCalibrationProfile cal{};
  cal.targetHotPsiFront = 27.0f;
  cal.targetHotPsiRear = 26.8f;
  cal.isCalibrated = true;
  const auto calSummary =
      rb::AnalyzeTireDiagnostics(setup, emptyStint, nullptr, &cal);
  REQUIRE(calSummary.usingEmpiricalCalibration);
  REQUIRE(calSummary.corners[0].recommendedColdPsi ==
          Catch::Approx(rb::gr86::kMinColdTirePressurePsi).margin(0.1f)); // 27.0 + (27.0 - 29.5) = 24.5 -> clamped to 172 kPa (24.95 psi) legal floor!

  // Verify 172 kPa (25.0 psi) floor when BOTH front tires start at minimum cold pressure (no sweep)
  rb::gr86::GarageSetup minSetup{};
  minSetup.startingColdPsi = {rb::gr86::kMinColdTirePressurePsi, rb::gr86::kMinColdTirePressurePsi,
                              rb::gr86::kMinColdTirePressurePsi, rb::gr86::kMinColdTirePressurePsi};
  minSetup.lastHotPsi = {27.6f, 26.4f, 25.8f, 24.8f}; // FL 190 kPa vs FR 182 kPa
  const auto minSummary = rb::AnalyzeTireDiagnostics(minSetup, emptyStint);
  for (std::size_t c = 0; c < 4; ++c) {
    REQUIRE(minSummary.corners[c].recommendedColdPsi >= rb::gr86::kMinColdTirePressurePsi - 0.01f);
  }
  // FL stays at 172 kPa minimum (delta = 0), FR raises to equalize hot pressure at FL's 27.6 psi
  REQUIRE(minSummary.corners[0].coldDeltaPsi == Catch::Approx(0.0f).margin(0.05f));
  REQUIRE(minSummary.corners[1].recommendedColdPsi > rb::gr86::kMinColdTirePressurePsi + 0.8f);
}

TEST_CASE("Deterministic GR86 setup matrix handles all 9 dynamic scenarios",
          "[phase3][setup]") {
  // 1. Entry Understeer (high steering & slip angle, low yaw rate under
  // braking)
  {
    const auto lap = MakeSyntheticHandlingLap(
        1, 96.0f, 90.0f, 0.0f, 25.0f, 75.0f, 0.15f, 0.85f, -0.45f, -1.5f);
    const auto rep = rb::DiagnoseGr86Setup(MakeStintRecordingFromTemplate(lap));
    REQUIRE(rep.validForSetupWork);
    REQUIRE(HasComponent(rep, "Front Bump Stiffness"));
    REQUIRE(rep.proposedSetup.frontBumpClicks < 0);
  }

  // 2. Entry Oversteer (high yaw spike on braking -> LOWER Rear Rebound clicks
  // per official GR86 manual, NEVER touch Brake Bias)
  {
    const auto lap = MakeSyntheticHandlingLap(
        1, 96.0f, 90.0f, 0.0f, 25.0f, 25.0f, 0.65f, 0.85f, -0.45f, 0.0f);
    const auto rep = rb::DiagnoseGr86Setup(MakeStintRecordingFromTemplate(lap));
    REQUIRE(HasComponent(rep, "Rear Rebound Stiffness"));
    REQUIRE(rep.proposedSetup.rearReboundClicks < 0);
    REQUIRE(rep.proposedSetup.brakeBiasPct == Catch::Approx(50.0f));
  }

  // 3. Mid-Corner Push (without bumpstop -> soften Front ARB; with bumpstop ->
  // reduce Front Bump Rubber)
  {
    rb::gr86::GarageSetup stiffSetup{};
    stiffSetup.frontArbSize = rb::gr86::FrontArbSize::Stiff;
    stiffSetup.frontArbSetting = 2;
    const auto lap = MakeSyntheticHandlingLap(
        1, 96.0f, 90.0f, 10.0f, 0.0f, 70.0f, 0.18f, 0.90f, 0.0f, -1.0f, 12.0f);
    const auto rep =
        rb::DiagnoseGr86Setup(MakeStintRecordingFromTemplate(lap, stiffSetup));
    REQUIRE(HasComponent(rep, "Front ARB"));
    REQUIRE(rep.proposedSetup.frontArbSize == rb::gr86::FrontArbSize::Soft);

    const auto bumpLap = MakeSyntheticHandlingLap(
        1, 96.0f, 90.0f, 10.0f, 0.0f, 70.0f, 0.18f, 0.90f, 0.0f, -1.0f, 28.0f);
    const auto bumpRep = rb::DiagnoseGr86Setup(
        MakeStintRecordingFromTemplate(bumpLap, stiffSetup));
    REQUIRE(HasComponent(bumpRep, "Front Bump Rubber"));
    REQUIRE(bumpRep.proposedSetup.frontBumpRubberLengthMm <
            stiffSetup.frontBumpRubberLengthMm);
  }

  // 4. Mid-Corner Loose -> soften / disconnect Rear ARB
  {
    rb::gr86::GarageSetup setup{};
    setup.rearArbSize = rb::gr86::RearArbSize::Soft;
    setup.rearArbSetting = 2;
    const auto lap = MakeSyntheticHandlingLap(1, 96.0f, 90.0f, 10.0f, 0.0f,
                                              22.0f, 0.65f, 0.90f, 0.0f, 0.0f);
    const auto rep =
        rb::DiagnoseGr86Setup(MakeStintRecordingFromTemplate(lap, setup));
    REQUIRE(HasComponent(rep, "Rear ARB"));
    REQUIRE(rep.proposedSetup.rearArbSetting == 1);
  }

  // 5. Power Oversteer -> soften Rear Spring Rate (discrete GR86 ladder 61 -> 53 N/mm)
  {
    const auto lap = MakeSyntheticHandlingLap(1, 96.0f, 95.0f, 85.0f, 0.0f,
                                              20.0f, 0.62f, 0.85f, 0.25f, 0.0f);
    const auto rep = rb::DiagnoseGr86Setup(MakeStintRecordingFromTemplate(lap));
    REQUIRE(HasComponent(rep, "Rear Spring Rate"));
    REQUIRE(rep.proposedSetup.rearSpringRateNmm == Catch::Approx(53.0f));
  }

  // 6. Push on Exit -> stiffen Front Rebound Stiffness
  {
    const auto lap = MakeSyntheticHandlingLap(
        1, 96.0f, 95.0f, 85.0f, 0.0f, 72.0f, 0.15f, 0.85f, 0.25f, -1.0f);
    const auto rep = rb::DiagnoseGr86Setup(MakeStintRecordingFromTemplate(lap));
    REQUIRE(HasComponent(rep, "Front Rebound Stiffness"));
    REQUIRE(rep.proposedSetup.frontReboundClicks > 0);
  }

  // 7. High-Speed Aero Understeer (>125 km/h) -> reduce Rear Wing Angle
  {
    rb::gr86::GarageSetup setup{};
    setup.rearWingAngle = rb::gr86::RearWingAngle::Deg15;
    const auto lap = MakeSyntheticHandlingLap(
        1, 96.0f, 150.0f, 95.0f, 0.0f, 55.0f, 0.12f, 1.05f, 0.05f, -1.5f);
    const auto rep =
        rb::DiagnoseGr86Setup(MakeStintRecordingFromTemplate(lap, setup));
    REQUIRE(HasComponent(rep, "Rear Wing Angle"));
    REQUIRE(rep.proposedSetup.rearWingAngle == rb::gr86::RearWingAngle::Deg10);
  }

  // 8. High-Speed Aero Rear Instability (>125 km/h) -> increase Rear Wing Angle
  {
    rb::gr86::GarageSetup setup{};
    setup.rearWingAngle = rb::gr86::RearWingAngle::Deg5;
    const auto lap = MakeSyntheticHandlingLap(1, 96.0f, 150.0f, 95.0f, 0.0f,
                                              15.0f, 0.55f, 1.05f, 0.05f, 0.0f);
    const auto rep =
        rb::DiagnoseGr86Setup(MakeStintRecordingFromTemplate(lap, setup));
    REQUIRE(HasComponent(rep, "Rear Wing Angle"));
    REQUIRE(rep.proposedSetup.rearWingAngle == rb::gr86::RearWingAngle::Deg10);
  }

  // 8b. Fast drag-sensitive track (e.g. Watkins Glen, >=195 km/h) with normal planted high-speed
  //     cornering / mild yaw lead must NOT push wing to 15 deg; instead recommends stepping 10 -> 5 deg
  {
    rb::gr86::GarageSetup setup{};
    setup.rearWingAngle = rb::gr86::RearWingAngle::Deg10;
    // Planted fast cornering (yawRatio ~1.18, mild banking Ackermann offset) + 202 km/h straight
    auto lap = MakeSyntheticHandlingLap(1, 118.0f, 165.0f, 100.0f, 0.0f,
                                        26.0f, 0.24f, 0.95f, 0.05f, 0.0f);
    for (std::size_t i = 0; i < 60 && i < lap.speedKmh.size(); ++i) {
      lap.speedKmh[i] = 202.0f;
      lap.latAccelG[i] = 0.05f;
      lap.steerAngleDeg[i] = 0.5f;
      lap.yawRateRadS[i] = 0.01f;
    }
    const auto rep =
        rb::DiagnoseGr86Setup(MakeStintRecordingFromTemplate(lap, setup));
    REQUIRE(rep.balance.aeroRearInstabilityPct < 8.0f);
    REQUIRE(rep.proposedSetup.rearWingAngle == rb::gr86::RearWingAngle::Deg5);
  }

  // 9. Endurance Long Stint Thermal Overpressure + Fuel Nose Weight Drift
  {
    rb::test_fixtures::TestTelemetryFixtureSource src(
        rb::test_fixtures::FixtureProfile::EnduranceStint12Laps, 191, 3660.0f);
    auto rec = src.GenerateRecording();
    rec.metadata.setup.startingColdPsi = {27.0f, 27.0f, 27.0f, 27.0f};
    const auto rep = rb::DiagnoseGr86Setup(rec);
    REQUIRE(rep.validForSetupWork);
    REQUIRE(rep.stint.classification == rb::StintClassification::RaceStint);
    REQUIRE(HasComponent(rep, "Cold Tire Pressure"));
    REQUIRE(rep.proposedSetup.startingColdPsi[0] <
            rec.metadata.setup.startingColdPsi[0]);
    REQUIRE(rep.proposedSetup.startingColdPsi[0] >=
            rb::gr86::kMinColdTirePressurePsi - 0.01f);
    REQUIRE_FALSE(rep.warnings.empty());
  }

  // 9b. Selecting an early record lap in a multi-lap race stint must evaluate tire pressures
  //     from the stabilized end-of-stint lap, NOT the early lap where tires were still warming up.
  {
    rb::test_fixtures::TestTelemetryFixtureSource src(
        rb::test_fixtures::FixtureProfile::EnduranceStint12Laps, 191, 3660.0f);
    auto rec = src.GenerateRecording();
    rec.metadata.setup.startingColdPsi = {25.0f, 25.0f, 25.0f, 25.0f};
    rec.metadata.setup.lastHotPsi = {27.3f, 27.3f, 26.1f, 26.1f};
    for (std::size_t i = 0; i < rec.laps.size(); ++i) {
      auto& l = rec.laps[i];
      l.stintIndex = 1;
      if (i <= 2) {
        // Early lap: LF still 0.5 psi (~3.5 kPa) colder than RF
        l.endTirePressurePsi = {26.8f, 27.3f, 25.9f, 26.0f};
      } else {
        // Stabilized end-of-stint: LF and RF equalized at 27.3 psi (~188 kPa)
        l.endTirePressurePsi = {27.3f, 27.3f, 26.1f, 26.1f};
      }
      l.endTireTempOmiC = {{{76.0f, 78.0f, 80.0f}, {76.0f, 78.0f, 80.0f},
                            {72.0f, 74.0f, 76.0f}, {72.0f, 74.0f, 76.0f}}};
    }
    // User inspects early lap index 1 (Lap 2)
    const auto rep = rb::DiagnoseGr86Setup(rec, nullptr, 1, rb::UnitSystem::Metric);
    REQUIRE(rep.tires.corners[0].lastHotPsi == Catch::Approx(27.3f).margin(0.05f));
    REQUIRE(rep.tires.corners[1].lastHotPsi == Catch::Approx(27.3f).margin(0.05f));
    REQUIRE(std::fabs(rep.tires.corners[0].coldDeltaPsi) < 0.1f);
  }
}

TEST_CASE("GR86 physical guardrail validator rejects illegal mechanical "
          "modifications",
          "[phase3][guardrail]") {
  rb::gr86::GarageSetup validSetup{};
  rb::SetupChangeProposal validProp{"Front ARB", "Stiff 2", "Soft 2", "",
                                    "Reduce mid-corner push"};
  REQUIRE(rb::ValidateGr86SetupProposal(validProp, validSetup).has_value());

  // 1. Brake bias change forbidden
  auto badBiasSetup = validSetup;
  badBiasSetup.brakeBiasPct = 52.0f;
  REQUIRE_FALSE(
      rb::ValidateGr86SetupProposal(validProp, badBiasSetup).has_value());
  rb::SetupChangeProposal biasProp{"Brake Pressure Bias", "50.0%", "48.0%", "",
                                   "Move bias rear"};
  REQUIRE_FALSE(
      rb::ValidateGr86SetupProposal(biasProp, validSetup).has_value());

  // 2. Rear Bump Rubber does not exist on GR86
  rb::SetupChangeProposal rearBumpProp{"Rear Bump Rubber Length", "20 mm",
                                       "15 mm", "", "Rear"};
  REQUIRE_FALSE(
      rb::ValidateGr86SetupProposal(rearBumpProp, validSetup).has_value());

  // 3. Rear Toe-out (< 0) forbidden
  auto badRearToe = validSetup;
  badRearToe.rearToeInMm = -0.5f;
  REQUIRE_FALSE(
      rb::ValidateGr86SetupProposal(validProp, badRearToe).has_value());

  // 4. Asymmetric Cross Weight (!= 50.0%) forbidden
  auto badCrossWeight = validSetup;
  badCrossWeight.crossWeightPct = 51.5f;
  REQUIRE_FALSE(
      rb::ValidateGr86SetupProposal(validProp, badCrossWeight).has_value());

  // 5. Invalid Rear Wing angle (only 5, 10, 15 allowed)
  auto badWing = validSetup;
  badWing.rearWingAngle = static_cast<rb::gr86::RearWingAngle>(12);
  REQUIRE_FALSE(rb::ValidateGr86SetupProposal(validProp, badWing).has_value());

  // 6. Out-of-bounds Front & Rear Spring Perch Offset and illegal Ride Heights forbidden
  auto badFrontPerch = validSetup;
  badFrontPerch.frontSpringPerchOffsetMm = 68.0f;
  REQUIRE_FALSE(rb::ValidateGr86SetupProposal(validProp, badFrontPerch).has_value());

  auto badRearPerch = validSetup;
  badRearPerch.rearSpringPerchOffsetMm = 128.0f;
  REQUIRE_FALSE(rb::ValidateGr86SetupProposal(validProp, badRearPerch).has_value());

  auto badFrontRh = validSetup;
  badFrontRh.rideHeightMm[0] = 110.2f;
  REQUIRE_FALSE(rb::ValidateGr86SetupProposal(validProp, badFrontRh).has_value());

  auto badRearRh = validSetup;
  badRearRh.rideHeightMm[2] = 113.2f;
  REQUIRE_FALSE(rb::ValidateGr86SetupProposal(validProp, badRearRh).has_value());
}

TEST_CASE("GR86 Front Camber and Front/Rear Spring Perch Offset ride-height limits are enforced",
          "[phase3][guardrail][setup]") {
  // Helper: hot outside front shoulder (T_I - T_O = 0.0 C < 1.5 C) that wants -0.2 deg Front Camber
  auto makeHotOutsideFrontLap = []() {
    auto lap = MakeSyntheticHandlingLap(1, 96.0f, 95.0f, 50.0f, 0.0f,
                                        32.0f, 0.28f, 0.90f, 0.05f, 0.0f);
    lap.endTireTempOmiC = {{{82.0f, 82.0f, 82.0f}, {82.0f, 82.0f, 82.0f},
                            {74.0f, 75.0f, 76.0f}, {74.0f, 75.0f, 76.0f}}};
    lap.endTirePressurePsi = {29.5f, 29.5f, 29.0f, 29.0f};
    return lap;
  };

  // A. Near-floor Front Ride Height (111.5 mm) + perch headroom (88 mm) ->
  //    must automatically pair a compensating Front Spring Perch Offset reduction BEFORE Front Camber
  {
    rb::gr86::GarageSetup setup{};
    setup.frontCamberDeg = -4.0f;
    setup.rideHeightMm = {111.5f, 111.5f, 115.8f, 115.8f};
    setup.frontSpringPerchOffsetMm = 88.0f;
    setup.cornerSpringPerchOffsetMm = {88.0f, 90.0f, 74.0f, 76.0f};
    const auto rep = rb::DiagnoseGr86Setup(
        MakeStintRecordingFromTemplate(makeHotOutsideFrontLap(), setup));
    REQUIRE(HasComponent(rep, "Front Camber"));
    REQUIRE(HasComponent(rep, "Front Spring Perch Offset"));
    REQUIRE(rep.proposedSetup.frontCamberDeg == Catch::Approx(-4.2f).margin(0.01f));
    REQUIRE(rep.proposedSetup.frontSpringPerchOffsetMm <= 86.5f);
  }

  // B. Near-floor Front Ride Height (111.5 mm) + perch already at minimum bound (70.5 mm) ->
  //    must BLOCK the -0.2 deg Front Camber proposal and emit a warning
  {
    rb::gr86::GarageSetup setup{};
    setup.frontCamberDeg = -4.0f;
    setup.rideHeightMm = {111.5f, 111.5f, 115.8f, 115.8f};
    setup.frontSpringPerchOffsetMm = 70.5f;
    setup.cornerSpringPerchOffsetMm = {70.5f, 71.0f, 74.0f, 76.0f};
    const auto rep = rb::DiagnoseGr86Setup(
        MakeStintRecordingFromTemplate(makeHotOutsideFrontLap(), setup));
    REQUIRE_FALSE(HasComponent(rep, "Front Camber"));
    REQUIRE(rep.proposedSetup.frontCamberDeg == Catch::Approx(-4.0f).margin(0.01f));
    REQUIRE_FALSE(rep.warnings.empty());
  }

  // C. Near-floor Rear Ride Height (114.4 mm) + Entry Oversteer ->
  //    must BLOCK lowering rear (+1.0 mm Rear Spring Perch Offset) and emit a warning
  {
    rb::gr86::GarageSetup setup{};
    setup.rideHeightMm = {113.0f, 113.0f, 114.4f, 114.4f};
    setup.rearSpringPerchOffsetMm = 78.0f;
    setup.cornerSpringPerchOffsetMm = {88.0f, 90.0f, 78.0f, 80.0f};
    const auto lap = MakeSyntheticHandlingLap(1, 96.0f, 95.0f, 0.0f, 70.0f,
                                              22.0f, 0.60f, 0.90f, -0.80f, 0.0f);
    const auto rep = rb::DiagnoseGr86Setup(MakeStintRecordingFromTemplate(lap, setup));
    REQUIRE_FALSE(HasComponent(rep, "Rear Spring Perch Offset"));
    REQUIRE(rep.proposedSetup.rearSpringPerchOffsetMm == Catch::Approx(78.0f).margin(0.01f));
    REQUIRE_FALSE(rep.warnings.empty());
  }
}

TEST_CASE("Single-lap or incident IBT telemetry still computes deterministic "
          "suspension analysis",
          "[phase3][setup]") {
  auto lap = MakeSyntheticHandlingLap(1, 96.0f, 95.0f, 0.0f, 20.0f, 45.0f,
                                      0.40f, 0.85f, 0.0f, 0.0f, 28.0f);
  lap.isOutLap = true;
  lap.isValid = false;
  // Asymmetric low-speed front damper compression (>18%) + front bumpstop
  // engagement (28 mm)
  for (auto &v : lap.flShockVelMmS)
    v = 18.0f;
  for (auto &v : lap.frShockVelMmS)
    v = 18.0f;

  rb::TelemetryRecording rec;
  rec.metadata.track = {191, "Track", "Full", 3660.0f, 28.0f, 21.0f};
  rec.metadata.isToyotaGr86 = true;
  rec.laps.push_back(lap);

  const auto rep = rb::DiagnoseGr86Setup(rec, nullptr, 0);
  REQUIRE_FALSE(rep.validForSetupWork);
  REQUIRE(rep.hasAnalyzedLap);
  REQUIRE(rep.analyzedLapNumber == 1);
  REQUIRE(rep.balance.frontDamperAsymRatio > 0.5f);
  REQUIRE(rep.balance.maxFrontBumpstopMm > 5.0f);
  REQUIRE(HasComponent(rep, "Front Bump Stiffness"));
  REQUIRE(HasComponent(rep, "Front Bump Rubber"));
  REQUIRE(rep.proposedSetup.brakeBiasPct == Catch::Approx(50.0f));

  // Imperial formatting produces in / lbs/in / psi like iRacing English units
  const auto repImperial =
      rb::DiagnoseGr86Setup(rec, nullptr, 0, rb::UnitSystem::Imperial);
  const auto bumpIt = std::find_if(
      repImperial.proposals.begin(), repImperial.proposals.end(),
      [](const auto &p) { return p.component == "Front Bump Rubber"; });
  REQUIRE(bumpIt != repImperial.proposals.end());
  REQUIRE(bumpIt->proposedValue.find("in") != std::string::npos);
  REQUIRE(HasComponent(rep, "Front Spring Rate"));
  REQUIRE(HasComponent(rep, "Front Spring Perch Offset"));
}

TEST_CASE("Deterministic GR86 engine computes quantitative camber, rear bump, "
          "and perch offset adjustments",
          "[phase3][setup]") {
  auto lap = MakeSyntheticHandlingLap(1, 96.0f, 100.0f, 70.0f, 0.0f, 35.0f,
                                      0.15f, 0.90f, 0.20f, -1.5f);
  // Excessive negative front camber (Inner 98C - Outer 88C = +10C > 7C) and
  // insufficient rear camber (Inner 88C - Outer 87.5C = +0.5C < 1.5C)
  lap.endTireTempOmiC[0] = {88.0f, 93.0f, 98.0f};
  lap.endTireTempOmiC[1] = {88.0f, 93.0f, 98.0f};
  lap.endTireTempOmiC[2] = {87.5f, 87.7f, 88.0f};
  lap.endTireTempOmiC[3] = {87.5f, 87.7f, 88.0f};

  rb::gr86::GarageSetup setup{};
  setup.frontArbSize = rb::gr86::FrontArbSize::Stiff;
  setup.frontArbSetting = 1;
  setup.rearArbSize = rb::gr86::RearArbSize::Soft;
  setup.rearArbSetting = 2;
  setup.frontCamberDeg = -3.2f;
  setup.rearCamberDeg = -2.4f;
  const auto rec = MakeStintRecordingFromTemplate(lap, setup);
  const auto rep = rb::DiagnoseGr86Setup(rec);

  REQUIRE(HasComponent(rep, "Front Rebound Stiffness"));
  REQUIRE(HasComponent(rep, "Rear Bump Stiffness"));
  REQUIRE(HasComponent(rep, "Rear Spring Perch Offset"));
  REQUIRE(HasComponent(rep, "Front Camber"));
  REQUIRE_FALSE(HasComponent(rep, "Rear Camber")); // GR86 iRacing garage has NO Rear Camber adjustment
  REQUIRE(rep.proposedSetup.frontReboundClicks > 0);
  REQUIRE(rep.proposedSetup.rearBumpClicks < 0);
  REQUIRE(rep.proposedSetup.rearSpringPerchOffsetMm < 0.0f);
  REQUIRE(rep.proposedSetup.frontCamberDeg == Catch::Approx(-3.0f));
  REQUIRE(rep.proposedSetup.crossWeightPct == Catch::Approx(50.0f));

  // Systemic analysis & all 6 garage section assessments must be populated
  REQUIRE(rep.systemic.frontRollStiffnessShareCurrentPct > 50.0f);
  REQUIRE(rep.systemic.hasCrossSubsystemConflict); // Front ARB Stiff 1 fighting
                                                   // Rear ARB Soft 2
  REQUIRE(rep.systemic.staticRakeDeltaMm >
          0.5f); // Rear perch reduced -> higher rear -> positive rake
  for (const auto &sec : rep.sectionAssessments) {
    REQUIRE_FALSE(sec.sectionName.empty());
    REQUIRE_FALSE(sec.whatWorksWell.empty());
    REQUIRE_FALSE(sec.whatNeedsAdjustment.empty());
  }
}

TEST_CASE("Damper histogram asymmetry (-3.1% FL), Front/Rear Toe, and "
          "Brakes/ABS/TC generate concrete proposals",
          "[phase3][setup][histogram][toe][brakes]") {
  auto lap = MakeSyntheticHandlingLap(1, 96.0f, 95.0f, 0.0f, 88.0f, 75.0f,
                                      0.14f, 0.85f, -0.55f, -1.5f);
  for (std::size_t i = 0; i < lap.size(); ++i) {
    lap.absActive[i] =
        (i % 2 == 0) ? 1.0f : 0.0f; // 50% ABS active during braking
    // Front damper: 62/120 low-speed rebound (-10 mm/s) vs 58/120 low-speed
    // bump (+10 mm/s) -> asymmetry ~= -3.3%
    const float fv = (i < 62) ? -10.0f : 10.0f;
    lap.flShockVelMmS[i] = fv;
    lap.frShockVelMmS[i] = fv;
    // Rear damper: 61/120 bump vs 59/120 rebound -> asymmetry ~= +1.6% (inside
    // +/-2.5% band)
    const float rv = (i < 61) ? 10.0f : -10.0f;
    lap.rlShockVelMmS[i] = rv;
    lap.rrShockVelMmS[i] = rv;
  }

  rb::gr86::GarageSetup setup{};
  setup.brakePads = rb::gr86::BrakePadCompound::MediumFriction;
  setup.absSetting = 2;
  setup.tcSetting = 2;
  setup.frontToeInMm = -1.0f;
  setup.rearToeInMm = 2.0f;
  const auto rec = MakeStintRecordingFromTemplate(lap, setup);
  const auto rep = rb::DiagnoseGr86Setup(rec);

  // Damper histogram fine-tuning must catch FL ~-3.3% asymmetry and adjust
  // Front Rebound +1 clic
  REQUIRE(rep.balance.frontDamperAsymRatio < -0.025f);
  REQUIRE(std::fabs(rep.balance.rearDamperAsymRatio) < 0.025f);
  REQUIRE(HasComponent(rep, "Front Rebound Stiffness"));
  REQUIRE(rep.proposedSetup.frontReboundClicks == 1);

  // Front Toe-in proposal for entry understeer
  REQUIRE(HasComponent(rep, "Front Toe-in"));
  REQUIRE(rep.proposedSetup.frontToeInMm == Catch::Approx(-1.5f));
  // Rear Toe-in remains >= 0 (never toe-out)
  REQUIRE(rep.proposedSetup.rearToeInMm >= 0.5f);

  // Brakes & In-Car Dials (F8) proposals
  REQUIRE(HasComponent(rep, "Brake Pads"));
  REQUIRE(rep.proposedSetup.brakePads ==
          rb::gr86::BrakePadCompound::LowFriction);
  REQUIRE(HasComponent(rep, "ABS Setting"));
  REQUIRE(rep.proposedSetup.absSetting == 1);
  REQUIRE(HasComponent(rep, "TC Setting"));
  REQUIRE(rep.proposedSetup.tcSetting == 1);
  REQUIRE(rep.proposedSetup.brakeBiasPct == Catch::Approx(50.0f));
}

TEST_CASE("P0 GR86 physics: real YAML clicks/wing/dials/bump-rubber, signed countersteer, static shock offset, and surface dT/dt",
          "[phase3][gr86][p0]") {
  // 1. Real iRacing GR86 SessionInfo YAML format
  const std::string realYaml = R"(
WeekendInfo:
  TrackID: 253
  TrackDisplayName: Nurburgring Grand-Prix-Strecke
  TrackLength: 3.63 km
DriverInfo:
  DriverCarIdx: 0
  DriverCarFuelKgPerLtr: 0.750
  Drivers:
    - CarIdx: 0
      CarPath: toyotagr86
      CarScreenName: Toyota GR86
CarSetup:
  Chassis:
    Front:
      ArbSize: Stiff
      ArbSetting: 3
      BumpRubberLength: 0.025
      ToeIn: -1.5 mm
      CrossWeight: 50.2%
      NoseWeight: 54.5%
    InCarDials:
      BrakePressureBias: 50.0%
      BrakePads: High friction
      AbsSetting: 1 (ABS)
      TcSetting: 0 (TC)
    LeftFront:
      CornerWeight: 816 lbs
      RideHeight: 4.443 in
      FenderHeight: 23.25 in
      SpringRate: 78 N/mm
      BumpStiffness: +6 clicks
      ReboundStiffness: +22 clicks
      Camber: -4.0 deg
      SpringPerchOffset: 116.0 mm
    RightFront:
      CornerWeight: 778 lbs
      RideHeight: 4.442 in
      FenderHeight: 23.23 in
      SpringPerchOffset: 120.0 mm
    LeftRear:
      CornerWeight: 721 lbs
      RideHeight: 115.7 mm
      FenderHeight: 603.3 mm
      SpringRate: 98 N/mm
      BumpStiffness: +5 clicks
      ReboundStiffness: +28 clicks
      ToeIn: +1.0 mm
      SpringPerchOffset: 121.5 mm
    Rear:
      ArbSize: Soft
      ArbSetting: 2
      WingSetting: 5
      FuelLevel: 21.3 L
)";
  const auto metaRes = rb::ParseSessionInfoYaml(realYaml);
  REQUIRE(metaRes.has_value());
  const auto& meta = metaRes.value();
  REQUIRE(meta.isToyotaGr86);
  REQUIRE(meta.fuelKgPerLtr == Catch::Approx(0.750f));
  REQUIRE(meta.setup.frontBumpRubberLengthMm == Catch::Approx(25.0f));
  REQUIRE(meta.setup.frontBumpClicks == 6);
  REQUIRE(meta.setup.frontReboundClicks == 22);
  REQUIRE(meta.setup.rearBumpClicks == 5);
  REQUIRE(meta.setup.rearReboundClicks == 28);
  REQUIRE(meta.setup.frontSpringRateNmm == Catch::Approx(78.0f));
  REQUIRE(meta.setup.rearSpringRateNmm == Catch::Approx(98.0f));
  REQUIRE(meta.setup.rearWingAngle == rb::gr86::RearWingAngle::Deg5);
  REQUIRE(meta.setup.brakePads == rb::gr86::BrakePadCompound::HighFriction);
  REQUIRE(meta.setup.absSetting == 1);
  REQUIRE(meta.setup.tcSetting == 0);

  // 2. Signed Ackermann gradient (counter-steering must be negative = oversteer),
  //    static shock deflection offset (~80 mm straight line -> NO 100% false positive),
  //    and surface dT/dt when carcass is frozen at 47.39 C.
  rb::LapTelemetryData lap{};
  lap.lapNumber = 1;
  lap.isValid = true;
  lap.hasSurfaceTempData = true;
  for (int i = 0; i < 60; ++i) {
    const bool inStraight = (i < 30);
    lap.sampleTimeSec.push_back(static_cast<float>(i) / 60.0f);
    lap.lapDistMeters.push_back(static_cast<float>(i) * 2.0f);
    lap.lapDistPct.push_back(static_cast<float>(i) / 60.0f);
    lap.speedKmh.push_back(120.0f);
    lap.throttlePct.push_back(inStraight ? 100.0f : 60.0f);
    lap.brakePct.push_back(0.0f);
    // Counter-steering in a left turn: yawRate = +0.40 rad/s, steeringWheelAngle = -45 deg
    lap.yawRateRadS.push_back(inStraight ? 0.0f : 0.40f);
    lap.latAccelG.push_back(inStraight ? 0.0f : 0.90f);
    lap.longAccelG.push_back(0.0f);
    lap.steerAngleDeg.push_back(inStraight ? 0.0f : -45.0f);
    lap.velocityXMs.push_back(120.0f / 3.6f);
    lap.velocityYMs.push_back(0.0f);
    // Real .ibt-scale shockDefl: 80 mm static on straight, 90 mm in corner (< 80 + 15 mm bumpstopGap)
    lap.flShockDeflMm.push_back(inStraight ? 80.0f : 90.0f);
    lap.frShockDeflMm.push_back(inStraight ? 80.0f : 90.0f);
    lap.rlShockDeflMm.push_back(80.0f);
    lap.rrShockDeflMm.push_back(80.0f);
    lap.flShockVelMmS.push_back(0.0f);
    lap.frShockVelMmS.push_back(0.0f);
    lap.rlShockVelMmS.push_back(0.0f);
    lap.rrShockVelMmS.push_back(0.0f);
    for (std::size_t c = 0; c < 4; ++c) {
      lap.tireCarcassMiddleTempC[c].push_back(47.39f); // Frozen carcass like real GR86 .ibt
      lap.tireSurfaceMiddleTempC[c].push_back(inStraight ? 50.0f : 50.0f + static_cast<float>(i - 30) * 0.10f);
      lap.tireHotPressurePsi[c].push_back(26.5f);
      lap.wheelSpeedMs[c].push_back(120.0f / 3.6f);
    }
  }
  const auto math = rb::ComputeMathChannels(lap, meta.setup);
  // Dynamic compression is 90 - 80 = 10 mm < bumpstopGap (40 - 25 = 15 mm) -> ZERO false bumpstop hits!
  REQUIRE(math.maxFrontBumpstopPenetrationMm == Catch::Approx(0.0f));
  REQUIRE(math.bumpstopContactPctOfLap == Catch::Approx(0.0f));
  // Counter-steering produces negative understeerGradientDeg (oversteer)
  REQUIRE(math.understeerGradientDeg[45] < -2.0f);
  // Surface dT/dt fallback detects live cornering heating (~6 C/s) even though carcass is frozen
  REQUIRE(math.maxFrontThermalRateCS > 1.0f);

  // 3. Discrete GR86 spring stepping never downgrades 78 N/mm front to 70 N/mm when stiffening
  REQUIRE(rb::gr86::StepFrontSpringRateNmm(78.0f, +1) == Catch::Approx(78.0f));
  REQUIRE(rb::gr86::StepFrontSpringRateNmm(70.0f, +1) == Catch::Approx(78.0f));
  REQUIRE(rb::gr86::StepRearSpringRateNmm(98.0f, -1) == Catch::Approx(70.0f));
}

TEST_CASE("P1 60Hz GR86 channels: real ride heights, splitter clearance, ABS cut %, and FFB front-tire saturation",
          "[phase3][gr86][p1]") {
  rb::LapTelemetryData lap{};
  lap.lapNumber = 1;
  lap.isValid = true;
  lap.hasRideHeightData = true;
  lap.hasBrakeAbsCutData = true;
  lap.hasSteeringTorqueData = true;

  for (int i = 0; i < 60; ++i) {
    const bool inStraight = (i < 25);
    const bool inBrake = (i >= 25 && i < 40);
    lap.sampleTimeSec.push_back(static_cast<float>(i) / 60.0f);
    lap.lapDistMeters.push_back(static_cast<float>(i) * 2.5f);
    lap.lapDistPct.push_back(static_cast<float>(i) / 60.0f);
    lap.speedKmh.push_back(inStraight ? 150.0f : 95.0f);
    lap.throttlePct.push_back(inStraight ? 100.0f : 15.0f);
    lap.brakePct.push_back(inBrake ? 96.0f : 0.0f);
    lap.absActive.push_back(inBrake ? 1.0f : 0.0f);
    lap.latAccelG.push_back(inStraight ? 0.0f : (inBrake ? 0.1f : 0.95f));
    lap.longAccelG.push_back(inBrake ? -1.0f : 0.0f);
    // In cornering (i >= 40), driver keeps adding lock (25 -> 60 deg) while FFB torque drops (10 -> 6 N*m)
    const float steer = (i >= 40) ? (25.0f + static_cast<float>(i - 40) * 2.0f) : 0.0f;
    const float ffbTq = (i >= 40) ? std::max(5.5f, 11.0f - static_cast<float>(i - 40) * 0.45f) : 1.0f;
    lap.steerAngleDeg.push_back(steer);
    lap.yawRateRadS.push_back(inStraight ? 0.0f : 0.35f);
    lap.velocityXMs.push_back(lap.speedKmh.back() / 3.6f);
    lap.velocityYMs.push_back(0.0f);
    lap.flShockDeflMm.push_back(80.0f);
    lap.frShockDeflMm.push_back(80.0f);
    lap.rlShockDeflMm.push_back(65.0f);
    lap.rrShockDeflMm.push_back(65.0f);
    lap.flShockVelMmS.push_back(0.0f);
    lap.frShockVelMmS.push_back(0.0f);
    lap.rlShockVelMmS.push_back(0.0f);
    lap.rrShockVelMmS.push_back(0.0f);

    // Real 60Hz ride heights: Front 92 mm, Rear 100 mm -> +8 mm dynamic rake; splitter dips to 3.5 mm under braking
    lap.rideHeightMm[0].push_back(92.0f);
    lap.rideHeightMm[1].push_back(92.0f);
    lap.rideHeightMm[2].push_back(100.0f);
    lap.rideHeightMm[3].push_back(100.0f);
    lap.splitterRideHeightMm.push_back(inBrake ? 3.5f : 58.0f);
    lap.brakeAbsCutPct.push_back(inBrake ? 42.0f : 0.0f);
    lap.steeringWheelTorqueNm.push_back(ffbTq);
    for (std::size_t c = 0; c < 4; ++c) {
      lap.brakeLinePressBar[c].push_back(inBrake ? 65.0f : 0.0f);
    }
  }

  rb::gr86::GarageSetup setup{};
  const auto math = rb::ComputeMathChannels(lap, setup);
  REQUIRE(math.hasRideHeightMetrics);
  REQUIRE(math.meanDynamicRakeMm == Catch::Approx(8.0f));
  REQUIRE(math.minSplitterRideHeightMm == Catch::Approx(3.5f));
  REQUIRE(math.splitterBottomingDetected);
  REQUIRE(math.hasBrakeAbsCutMetrics);
  REQUIRE(math.maxBrakeAbsCutPct == Catch::Approx(42.0f));
  REQUIRE(math.meanBrakeAbsCutPctWhenActive == Catch::Approx(42.0f));
  REQUIRE(math.hasSteeringTorqueMetrics);
  REQUIRE(math.peakSteeringTorqueNm == Catch::Approx(11.0f));
  REQUIRE(math.frontTireTorqueDropoffPct > 25.0f);

  // Verify platform-based Spring Rate rules: splitter bottoming stiffens Front Spring Rate (61 -> 70 N/mm)
  rb::TelemetryRecording rec{};
  rec.metadata.track = {253, "Nurburgring", "Sprint", 3630.0f, 25.0f, 20.0f};
  rec.metadata.isToyotaGr86 = true;
  rec.metadata.setup.frontSpringRateNmm = 61.0f;
  rec.metadata.setup.rearSpringRateNmm = 53.0f;
  rec.laps.push_back(lap);
  const auto rep = rb::DiagnoseGr86Setup(rec, nullptr, 0);
  REQUIRE(HasComponent(rep, "Front Spring Rate"));
  REQUIRE(rep.proposedSetup.frontSpringRateNmm == Catch::Approx(70.0f));
}
