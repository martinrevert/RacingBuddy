#include "analysis/setup_diagnostics.hpp"
#include "analysis/stint_validator.hpp"
#include "analysis/tire_calculator.hpp"
#include "core/telemetry_source.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

    namespace {

  rb::LapTelemetryData MakeSyntheticHandlingLap(
      int32_t lapNumber, float lapTimeSec, float speedKmh, float throttlePct,
      float brakePct, float steerDeg, float yawRateRadS, float latAccelG,
      float longAccelG, float velocityYMs, float frontShockDeflMm = 12.0f) {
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

  rb::TelemetryRecording MakeStintRecordingFromTemplate(
      const rb::LapTelemetryData &tpl,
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

TEST_CASE("TireCalculator computes 30.0 psi cold target and OMI thermal deltas",
          "[phase3][tires]") {
  rb::gr86::GarageSetup setup{};
  setup.startingColdPsi = {25.0f, 25.0f, 25.0f, 25.0f};
  setup.lastHotPsi = {31.8f, 28.5f, 30.0f, 30.0f};
  setup.lastTempsOmiC[0] = {
      86.0f, 95.0f, 92.0f}; // T_M=95 vs (86+92)/2=89 -> +6.0 C overinflated
  setup.lastTempsOmiC[1] = {88.0f, 84.0f,
                            94.0f}; // T_M=84 vs 91 -> -7.0 C underinflated
  setup.lastTempsOmiC[2] = {86.0f, 89.0f,
                            92.0f}; // healthy linear gradient (T_I-T_O = 6 C <=
                                    // 7 C, T_avg = 89 C in [85..100 C])
  setup.lastTempsOmiC[3] = {
      98.0f, 102.0f, 106.0f}; // qualifying peak (>100 C, T_I-T_O = 8 C > 7 C)

  rb::StintValidationResult emptyStint{};
  const auto summary = rb::AnalyzeTireDiagnostics(setup, emptyStint);

  REQUIRE(summary.corners[0].recommendedColdPsi == Catch::Approx(23.2f));
  REQUIRE(summary.corners[0].pressureStatus ==
          rb::TirePressureStatus::OverInflated);
  REQUIRE(summary.corners[1].recommendedColdPsi == Catch::Approx(26.5f));
  REQUIRE(summary.corners[1].pressureStatus ==
          rb::TirePressureStatus::UnderInflated);
  REQUIRE(summary.corners[2].pressureStatus == rb::TirePressureStatus::Optimal);
  REQUIRE(summary.corners[2].camberStatus == rb::TireCamberStatus::Optimal);
  REQUIRE(summary.corners[2].hasSmoothLinearGradient);
  REQUIRE(summary.corners[2].tempBandStatus ==
          rb::TireTempBandStatus::Optimal85To100C);
  REQUIRE(summary.corners[2].idealMiddleTempC == Catch::Approx(89.0f));
  REQUIRE(summary.corners[3].camberStatus ==
          rb::TireCamberStatus::ExcessiveNegative);
  REQUIRE(summary.corners[3].tempBandStatus ==
          rb::TireTempBandStatus::QualifyingPeak100To105C);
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

  // 5. Power Oversteer -> soften Rear Spring Rate
  {
    const auto lap = MakeSyntheticHandlingLap(1, 96.0f, 95.0f, 85.0f, 0.0f,
                                              20.0f, 0.62f, 0.85f, 0.25f, 0.0f);
    const auto rep = rb::DiagnoseGr86Setup(MakeStintRecordingFromTemplate(lap));
    REQUIRE(HasComponent(rep, "Rear Spring Rate"));
    REQUIRE(rep.proposedSetup.rearSpringRateNmm < 43.8f);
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

  // 9. Endurance Long Stint Thermal Overpressure + Fuel Nose Weight Drift
  {
    rb::SyntheticGr86Source src(rb::SyntheticScenario::EnduranceStint12Laps,
                                191, 3660.0f);
    const auto rec = src.GenerateRecording();
    const auto rep = rb::DiagnoseGr86Setup(rec);
    REQUIRE(rep.validForSetupWork);
    REQUIRE(rep.stint.classification == rb::StintClassification::RaceStint);
    REQUIRE(HasComponent(rep, "Cold Tire Pressure"));
    REQUIRE(rep.proposedSetup.startingColdPsi[0] <
            rec.metadata.setup.startingColdPsi[0]);
    REQUIRE_FALSE(rep.warnings.empty());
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
  REQUIRE(HasComponent(rep, "Rear Camber"));
  REQUIRE(rep.proposedSetup.frontReboundClicks > 0);
  REQUIRE(rep.proposedSetup.rearBumpClicks < 0);
  REQUIRE(rep.proposedSetup.rearSpringPerchOffsetMm < 0.0f);
  REQUIRE(rep.proposedSetup.frontCamberDeg == Catch::Approx(-3.0f));
  REQUIRE(rep.proposedSetup.rearCamberDeg == Catch::Approx(-2.6f));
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

TEST_CASE("Damper histogram asymmetry (-3.1% FL), Front/Rear Toe, and Brakes/ABS/TC generate concrete proposals", "[phase3][setup][histogram][toe][brakes]") {
  auto lap = MakeSyntheticHandlingLap(1, 96.0f, 95.0f, 0.0f, 88.0f, 75.0f, 0.14f, 0.85f, -0.55f, -1.5f);
  for (std::size_t i = 0; i < lap.size(); ++i) {
    lap.absActive[i] = (i % 2 == 0) ? 1.0f : 0.0f; // 50% ABS active during braking
    // Front damper: 62/120 low-speed rebound (-10 mm/s) vs 58/120 low-speed bump (+10 mm/s) -> asymmetry ~= -3.3%
    const float fv = (i < 62) ? -10.0f : 10.0f;
    lap.flShockVelMmS[i] = fv;
    lap.frShockVelMmS[i] = fv;
    // Rear damper: 61/120 bump vs 59/120 rebound -> asymmetry ~= +1.6% (inside +/-2.5% band)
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

  // Damper histogram fine-tuning must catch FL ~-3.3% asymmetry and adjust Front Rebound +1 clic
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
  REQUIRE(rep.proposedSetup.brakePads == rb::gr86::BrakePadCompound::LowFriction);
  REQUIRE(HasComponent(rep, "ABS Setting"));
  REQUIRE(rep.proposedSetup.absSetting == 1);
  REQUIRE(HasComponent(rep, "TC Setting"));
  REQUIRE(rep.proposedSetup.tcSetting == 1);
  REQUIRE(rep.proposedSetup.brakeBiasPct == Catch::Approx(50.0f));
}
