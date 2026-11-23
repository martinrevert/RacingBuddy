#include "ai/llm_advisor.hpp"
#include "analysis/empirical_lab.hpp"
#include "analysis/setup_diagnostics.hpp"
#include "analysis/stint_validator.hpp"
#include "core/ibt_reader.hpp"
#include "core/session_info_parser.hpp"
#include "test_telemetry_fixtures.hpp"
#include "db/storage_repository.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>

namespace {

rb::TelemetryRecording MakeSyntheticPressureRun(float coldPsi,
                                                float hotPsi,
                                                float peakLatG,
                                                float lapTimeSec,
                                                float crownDeltaC,
                                                float trackTempC = 28.0f) {
    rb::test_fixtures::TestTelemetryFixtureSource src(rb::test_fixtures::FixtureProfile::QualifyingStint3Laps, 398, 4574.0f);
    rb::TelemetryRecording rec = src.GenerateRecording();
    rec.metadata.track.trackTempC = trackTempC;
    rec.metadata.setup.startingColdPsi = {coldPsi, coldPsi, coldPsi, coldPsi};
    rec.metadata.setup.lastHotPsi = {hotPsi, hotPsi, hotPsi - 0.3f, hotPsi - 0.3f};
    rec.metadata.setup.lastTempsOmiC[0] = {84.0f, 87.0f + crownDeltaC, 90.0f};
    rec.metadata.setup.lastTempsOmiC[1] = {84.0f, 87.0f + crownDeltaC, 90.0f};
    rec.metadata.setup.lastTempsOmiC[2] = {80.0f, 82.0f + crownDeltaC * 0.5f, 84.0f};
    rec.metadata.setup.lastTempsOmiC[3] = {80.0f, 82.0f + crownDeltaC * 0.5f, 84.0f};

    for (auto& lap : rec.laps) {
        if (!lap.isOutLap && !lap.isFirstLaunchLap) {
            lap.lapTimeSeconds = lapTimeSec;
            lap.endTirePressurePsi = {hotPsi, hotPsi, hotPsi - 0.3f, hotPsi - 0.3f};
            lap.endTireTempOmiC = rec.metadata.setup.lastTempsOmiC;
            for (std::size_t i = 0; i < lap.latAccelG.size(); ++i) {
                const float sign = (lap.latAccelG[i] < 0.0f) ? -1.0f : 1.0f;
                if (std::fabs(lap.latAccelG[i]) > 0.35f) {
                    lap.latAccelG[i] = sign * peakLatG;
                }
            }
        }
    }
    return rec;
}

} // namespace

TEST_CASE("Empirical lab auto-detects PitSnapshotEndOfStint vs Dynamic60Hz tire channels", "[empirical][sensors]") {
    rb::test_fixtures::TestTelemetryFixtureSource src(rb::test_fixtures::FixtureProfile::QualifyingStint3Laps);
    rb::TelemetryRecording pitOnlyRec = src.GenerateRecording();
    // Simulate standard GR86 .ibt where carcass temps stay flat on track
    for (auto& lap : pitOnlyRec.laps) {
        lap.endTireTempOmiC[0] = {76.0f, 78.0f, 80.0f};
        for (std::size_t c = 0; c < 4; ++c) {
            lap.tireCarcassMiddleTempC[c].assign(lap.size(), 78.0f);
        }
    }
    REQUIRE(rb::DetectIbtTireChannelMode(pitOnlyRec) == rb::IbtTireChannelMode::PitSnapshotEndOfStint);

    // Simulate dynamic 60Hz carcass variation on track
    rb::TelemetryRecording dynRec = pitOnlyRec;
    if (!dynRec.laps.empty()) {
        auto& lap = dynRec.laps.back();
        for (std::size_t i = 0; i < lap.size(); ++i) {
            lap.tireCarcassMiddleTempC[0][i] = 68.0f + static_cast<float>(i % 80) * 0.4f;
        }
    }
    REQUIRE(rb::DetectIbtTireChannelMode(dynRec) == rb::IbtTireChannelMode::Dynamic60Hz);
}

TEST_CASE("Empirical Pressure Sweep recovers optimal hot pressure and warns on track temp mismatch", "[empirical][sweep]") {
    const auto runLow = MakeSyntheticPressureRun(21.5f, 25.4f, 1.24f, 114.6f, -3.2f, 28.0f);
    const auto runOpt = MakeSyntheticPressureRun(23.2f, 27.3f, 1.38f, 113.5f, 0.2f, 28.5f);
    const auto runHigh = MakeSyntheticPressureRun(26.0f, 30.8f, 1.21f, 114.9f, 4.1f, 33.5f); // +5.5 C mismatch

    const auto res = rb::AnalyzePressureSweep(
        {runHigh, runLow, runOpt},
        {"Alta (30.8)", "Baja (25.4)", "Optima (27.3)"});

    REQUIRE(res.valid);
    REQUIRE(res.runs.size() == 3);
    // Sorted monotonically by measured hot front pressure
    REQUIRE(res.runs[0].hotFrontPsi < res.runs[1].hotFrontPsi);
    REQUIRE(res.runs[1].hotFrontPsi < res.runs[2].hotFrontPsi);
    REQUIRE(res.bestRunIndex == 1);
    REQUIRE(res.recommendedCalibration.isCalibrated);
    REQUIRE(res.recommendedCalibration.targetHotPsiFront == Catch::Approx(27.3f).margin(0.15f));
    REQUIRE_FALSE(res.warnings.empty()); // Track temp spread > 3.0 C
}

TEST_CASE("Empirical Stint Thermal Evolution identifies peak grip lap and generates stint narrative", "[empirical][stint]") {
    rb::test_fixtures::TestTelemetryFixtureSource src(rb::test_fixtures::FixtureProfile::EnduranceStint12Laps);
    rb::TelemetryRecording rec = src.GenerateRecording();
    const auto stint = rb::ValidateStintLaps(rec.laps);
    const auto tires = rb::AnalyzeTireDiagnostics(rec.metadata.setup, stint);

    const auto evo = rb::AnalyzeStintThermalEvolution(rec, tires);
    REQUIRE_FALSE(evo.lapPoints.empty());
    REQUIRE(evo.peakGripLap > 0);
    REQUIRE(evo.peakCombinedG > 0.5f);
    REQUIRE_FALSE(evo.stintBehaviorSummary.empty());
    REQUIRE(evo.behaviorBullets.size() >= 3);
}

TEST_CASE("Empirical A/B Setup Comparison diffs GR86 garage sections and aligns traces spatially", "[empirical][ab]") {
    auto runA = MakeSyntheticPressureRun(24.0f, 28.0f, 1.25f, 114.2f, 0.5f);
    auto runB = MakeSyntheticPressureRun(24.0f, 27.6f, 1.33f, 113.6f, 0.1f);
    runA.metadata.setup.frontArbSize = rb::gr86::FrontArbSize::Stiff;
    runA.metadata.setup.frontArbSetting = 2;
    runB.metadata.setup.frontArbSize = rb::gr86::FrontArbSize::Soft;
    runB.metadata.setup.frontArbSetting = 2;
    runB.metadata.setup.rearWingAngle = rb::gr86::RearWingAngle::Deg15;

    const auto cmp = rb::CompareSetupRunsAB(runA, runB, "Base", "Modificado");
    REQUIRE(cmp.valid);
    REQUIRE(cmp.lapTimeDeltaSec == Catch::Approx(-0.6f).margin(0.05f));
    REQUIRE(cmp.peakLatGB > cmp.peakLatGA);
    REQUIRE(cmp.distanceM.size() == 200);
    REQUIRE(cmp.speedAKmh.size() == 200);
    REQUIRE(cmp.deltaTimeSec.size() == 200);

    bool foundArbDiff = false;
    bool foundWingDiff = false;
    for (const auto& d : cmp.garageDiffs) {
        if (d.parameter == "Front ARB") foundArbDiff = true;
        if (d.parameter == "Rear Wing Angle") foundWingDiff = true;
    }
    REQUIRE(foundArbDiff);
    REQUIRE(foundWingDiff);
}

TEST_CASE("Calibrated TireCalibrationProfile persists in SQLite and propagates to TireCalculator and LLM dossier", "[empirical][sqlite]") {
    const auto tmpDb = std::filesystem::temp_directory_path() / "rb_test_empirical_cal.db";
    std::error_code ec;
    std::filesystem::remove(tmpDb, ec);

    rb::StorageRepository repo;
    REQUIRE(repo.Initialize(tmpDb).has_value());

    rb::TireCalibrationProfile globalCal{};
    globalCal.trackId = 0;
    globalCal.targetHotPsiFront = 27.2f;
    globalCal.targetHotPsiRear = 26.8f;
    globalCal.optimalTempMinC = 76.0f;
    globalCal.optimalTempPeakC = 92.0f;
    globalCal.optimalTempMaxC = 98.0f;
    globalCal.runsAnalyzed = 4;
    globalCal.isCalibrated = true;
    globalCal.notes = "Barrido empirico GR86";
    REQUIRE(repo.SaveTireCalibration(globalCal).has_value());

    // Loading an unknown track falls back to global calibration (track_id = 0)
    const auto loaded = repo.LoadTireCalibration(398);
    REQUIRE(loaded.has_value());
    REQUIRE(loaded.value().has_value());
    REQUIRE(loaded.value()->targetHotPsiFront == Catch::Approx(27.2f));
    REQUIRE(loaded.value()->targetHotPsiRear == Catch::Approx(26.8f));

    // Propagates into DiagnoseGr86Setup & AnalyzeTireDiagnostics & LlmAdvisor dossier
    const auto rec = MakeSyntheticPressureRun(27.5f, 29.2f, 1.30f, 114.0f, 0.5f);
    const auto report = rb::DiagnoseGr86Setup(rec, nullptr, -1, rb::UnitSystem::Metric, &(*loaded.value()));
    REQUIRE(report.tires.usingEmpiricalCalibration);
    REQUIRE(report.tires.targetHotPsiFront == Catch::Approx(27.2f));
    // P_cold_target = 27.5 + (27.2 - 29.2) = 25.5 psi (>= 172 kPa / 24.95 psi GR86 legal floor)
    REQUIRE(report.tires.corners[0].recommendedColdPsi == Catch::Approx(25.5f).margin(0.1f));

    rb::ai::AiQueryRequest aiReq{};
    aiReq.recording = rec;
    aiReq.setupReport = report;
    aiReq.userQuestion = "Analiza neumaticos";
    const std::string dossier = rb::ai::LlmAdvisor::BuildSystemicEngineeringDossier(aiReq);
    REQUIRE(dossier.find("CALIBRACION EMPIRICA .IBT") != std::string::npos);

    repo.Close();
    std::filesystem::remove(tmpDb, ec);
}

TEST_CASE("Right-side YAML IMO TreadRemaining maps cleanly to OMI and TireCalculator never contradicts cold pressure direction", "[empirical][consistency]") {
    const std::string yaml = R"YAML(
WeekendInfo:
  TrackID: 398
  TrackDisplayName: Hockenheimring
  TrackLength: 4.57 km
CarSetup:
  Tires:
    LeftFront:
      StartingPressure: 25.0 psi
      LastHotPressure: 27.6 psi
      LastTempsOMI: 76C, 74C, 78C
      TreadRemaining: 86%, 81%, 78%
    RightFront:
      StartingPressure: 25.0 psi
      LastHotPressure: 27.4 psi
      LastTempsIMO: 76C, 72C, 71C
      TreadRemaining: 75%, 78%, 86%
)YAML";
    const auto metaRes = rb::ParseSessionInfoYaml(yaml);
    REQUIRE(metaRes.has_value());
    const auto& s = metaRes.value().setup;
    // LeftFront stays O,M,I = 86,81,78; RightFront IMO 75,78,86 flipped to internal O,M,I = 86,78,75
    REQUIRE(s.treadRemainingPct[0][0] == Catch::Approx(86.0f));
    REQUIRE(s.treadRemainingPct[0][2] == Catch::Approx(78.0f));
    REQUIRE(s.treadRemainingPct[1][0] == Catch::Approx(86.0f)); // Outer
    REQUIRE(s.treadRemainingPct[1][2] == Catch::Approx(75.0f)); // Inner

    // Without sweep, clockwise track asymmetry (FL 29.2 psi vs FR 27.7 psi, starting at 27.0 psi above 172 kPa floor)
    // equalizes FL down to FR (27.7 psi) for max grip while staying >= 172 kPa (24.95 psi)!
    rb::gr86::GarageSetup asymSetup = s;
    asymSetup.startingColdPsi = {27.0f, 27.0f, 27.0f, 27.0f};
    asymSetup.lastHotPsi = {29.2f, 27.7f, 28.6f, 27.8f};
    asymSetup.lastTempsOmiC[0] = {76.0f, 77.0f, 78.0f}; // flat
    asymSetup.lastTempsOmiC[1] = {73.0f, 74.0f, 75.0f}; // flat
    asymSetup.lastTempsOmiC[2] = {70.0f, 71.0f, 72.0f}; // flat
    asymSetup.lastTempsOmiC[3] = {68.0f, 69.0f, 70.0f}; // flat
    rb::StintValidationResult emptyStint{};
    const auto asymDiag = rb::AnalyzeTireDiagnostics(asymSetup, emptyStint);
    REQUIRE_FALSE(asymDiag.usingEmpiricalCalibration);
    REQUIRE(asymDiag.targetHotPsiFront == Catch::Approx(27.7f));
    REQUIRE(asymDiag.corners[0].recommendedColdPsi == Catch::Approx(25.5f).margin(0.05f)); // FL lowered -1.5 psi to match FR!
    REQUIRE(asymDiag.corners[0].pressureStatus == rb::TirePressureStatus::OverInflated);
    REQUIRE(asymDiag.corners[1].recommendedColdPsi == Catch::Approx(27.0f).margin(0.05f)); // FR stays OK
    REQUIRE(asymDiag.corners[1].pressureStatus == rb::TirePressureStatus::Optimal);
    REQUIRE(asymDiag.targetHotPsiRear == Catch::Approx(27.8f));
    REQUIRE(asymDiag.corners[2].recommendedColdPsi == Catch::Approx(26.2f).margin(0.05f)); // RL lowered -0.8 psi to match RR!

    // Without fixed 30 psi target, a domed crown (dTp = +5 C) lowers cold psi when above the 172 kPa legal floor
    rb::gr86::GarageSetup testSetup = s;
    testSetup.startingColdPsi = {27.0f, 27.0f, 27.0f, 27.0f};
    testSetup.lastHotPsi = {29.5f, 29.5f, 29.5f, 29.5f};
    testSetup.lastTempsOmiC[0] = {74.0f, 80.0f, 76.0f}; // dTp = +5 C domed -> lower cold psi
    const auto diag = rb::AnalyzeTireDiagnostics(testSetup, emptyStint);
    REQUIRE(diag.corners[0].recommendedColdPsi < diag.corners[0].startingColdPsi);
    REQUIRE(diag.corners[0].recommendedColdPsi >= rb::gr86::kMinColdTirePressurePsi);
    REQUIRE(diag.corners[0].pressureStatus == rb::TirePressureStatus::OverInflated);

    // And with an explicit calibrated target above current hot pressure (29.5 psi), status agrees with raising cold psi
    rb::TireCalibrationProfile cal{};
    cal.targetHotPsiFront = 31.0f;
    cal.targetHotPsiRear = 31.0f;
    cal.isCalibrated = true;
    const auto diagCal = rb::AnalyzeTireDiagnostics(testSetup, emptyStint, nullptr, &cal);
    REQUIRE(diagCal.corners[0].recommendedColdPsi > diagCal.corners[0].startingColdPsi);
    REQUIRE(diagCal.corners[0].pressureStatus == rb::TirePressureStatus::UnderInflated);
}

TEST_CASE("Full-stint Fuel/Weight/Variable Rake tracks fuel burn, mass drop, Nose Weight forward shift, and rake increase", "[empirical][fuel][rake]") {
    rb::test_fixtures::TestTelemetryFixtureSource src(rb::test_fixtures::FixtureProfile::EnduranceStint12Laps, 191, 3660.0f);
    const auto rec = src.GenerateRecording();

    const auto fp = rb::AnalyzeStintFuelAndPlatform(rec);
    REQUIRE(fp.valid);
    REQUIRE(fp.totalLapsAnalyzed >= 8);
    REQUIRE(fp.totalFuelUsedL > 8.0f);
    REQUIRE(fp.fuelBurnPerLapL > 0.5f);
    REQUIRE(fp.weightLossKg == Catch::Approx(fp.totalFuelUsedL * 0.75f).margin(0.8f));
    // Rear-biased GR86 tank (~68% rear) causes Nose Weight to shift forward (+) and Rear RH to rise faster than Front RH -> Rake increases (+)
    REQUIRE(fp.noseWeightDriftPct > 0.05f);
    REQUIRE(fp.rearRhRiseMm > fp.frontRhRiseMm);
    REQUIRE(fp.rakeDriftMm > 0.05f);

    const auto chassis = rb::AnalyzeStintChassisAndSuspension(rec);
    REQUIRE(chassis.valid);
    REQUIRE(chassis.lapsAggregated >= 8);
    REQUIRE(chassis.rollGradientDegPerG > 1.0f);
    REQUIRE(chassis.rollGradientDegPerG < 4.0f);
    REQUIRE(chassis.measuredFrontRollSharePct > 25.0f);
    REQUIRE_FALSE(chassis.scatterLatG.empty());

    // Propagates into SetupDiagnosticReport::stintAggregate and LLM dossier
    const auto report = rb::DiagnoseGr86Setup(rec);
    REQUIRE(report.stintAggregate.valid);
    REQUIRE(report.stintAggregate.lapsAggregated >= 8);
    REQUIRE(report.stintAggregate.rakeDriftMm > 0.05f);

    rb::ai::AiQueryRequest aiReq{};
    aiReq.recording = rec;
    aiReq.setupReport = report;
    aiReq.userQuestion = "Analiza el rake variable con combustible";
    const std::string dossier = rb::ai::LlmAdvisor::BuildSystemicEngineeringDossier(aiReq);
    REQUIRE(dossier.find("RAKE VARIABLE") != std::string::npos);
    REQUIRE(dossier.find("Nose Weight Dinamico") != std::string::npos);
}

TEST_CASE("Full-stint Aero Lab and Wing Sweep compare 5/10/15 deg wings on top speed vs fast-corner grip", "[empirical][aero]") {
    auto run5 = MakeSyntheticPressureRun(24.0f, 27.5f, 1.24f, 114.4f, 0.2f);
    auto run10 = MakeSyntheticPressureRun(24.0f, 27.5f, 1.32f, 113.7f, 0.2f);
    auto run15 = MakeSyntheticPressureRun(24.0f, 27.5f, 1.36f, 114.0f, 0.2f);
    run5.metadata.setup.rearWingAngle = rb::gr86::RearWingAngle::Deg5;
    run10.metadata.setup.rearWingAngle = rb::gr86::RearWingAngle::Deg10;
    run15.metadata.setup.rearWingAngle = rb::gr86::RearWingAngle::Deg15;

    const auto singleAero = rb::AnalyzeStintAerodynamics(run10);
    REQUIRE(singleAero.valid);
    REQUIRE(singleAero.currentWingDeg == 10);
    REQUIRE(singleAero.topSpeedKmh > 120.0f);

    const auto sweep = rb::AnalyzeAeroWingSweep({run15, run5, run10}, {"Ala 15", "Ala 5", "Ala 10"});
    REQUIRE(sweep.valid);
    REQUIRE(sweep.runs.size() == 3);
    REQUIRE(sweep.runs[0].wingAngleDeg == 5);
    REQUIRE(sweep.runs[1].wingAngleDeg == 10);
    REQUIRE(sweep.runs[2].wingAngleDeg == 15);
    REQUIRE(sweep.bestRunIndex == 1); // 10 deg fastest at 113.7s
}

TEST_CASE("Multi-stint race includes Largada, incident, off-pace, and Inlap in technical labs while protecting setup guardrail", "[empirical][multistint][guardrail]") {
    constexpr float kPi = 3.1415926535f;
    constexpr float kDt = 1.0f / 60.0f;
    constexpr float kTrackLenM = 3660.0f;

    rb::TelemetryRecording raceRec{};
    raceRec.metadata.track = {191, "Okayama International Circuit", "Full Course", kTrackLenM, 28.0f, 21.0f};
    raceRec.metadata.carPath = "toyotagr86";
    raceRec.metadata.carScreenName = "Toyota GR86";
    raceRec.metadata.isToyotaGr86 = true;
    raceRec.metadata.setup.brakeBiasPct = rb::gr86::kLockedBrakeBiasPct;
    raceRec.metadata.setup.frontBumpRubberLengthMm = 20.0f;

    std::vector<rb::TelemetrySample> samples;
    double sessionTimeSec = 10.0;
    int32_t cumulativeIncidents = 0;
    float lastLapTimeSec = 0.0f;

    auto appendRaceLap = [&](int32_t lapNum,
                             float lapTimeSec,
                             float paceMultiplier,
                             float fuelStartL,
                             float fuelEndL,
                             bool startInPit,
                             bool endInPit,
                             float maxCoveragePct,
                             int32_t incAtMid,
                             bool crashSpike,
                             bool refuelMidLap) {
        const int fullTicks = std::max(120, static_cast<int>(lapTimeSec * 60.0f));
        const int emitTicks = std::max(40, static_cast<int>(static_cast<float>(fullTicks) * maxCoveragePct));
        const int midTick = emitTicks / 2;

        for (int t = 0; t < emitTicks; ++t) {
            const float u = static_cast<float>(t) / static_cast<float>(fullTicks);
            const float relTime = static_cast<float>(t) * kDt;
            const bool inPit = (startInPit && u < 0.08f) || (endInPit && u >= 0.89f);

            if (incAtMid > 0 && t == midTick) {
                cumulativeIncidents += incAtMid;
            }

            float speedMs = 46.0f / paceMultiplier;
            float throttle = 1.0f;
            float brake = 0.0f;
            float steerRad = 0.0f;
            float yawRate = 0.025f;
            float latAccel = 0.0f;
            float longAccel = 0.1f;

            if (inPit) {
                speedMs = 15.0f;
                throttle = 0.25f;
            } else if (u >= 0.20f && u <= 0.42f) {
                const float p = (u - 0.20f) / 0.22f;
                brake = (p < 0.30f) ? 0.72f * (1.0f - p / 0.35f) : 0.0f;
                throttle = (p > 0.45f) ? std::min(1.0f, (p - 0.45f) / 0.40f) : 0.0f;
                speedMs = (45.0f - 17.0f * std::sin(p * kPi)) / paceMultiplier;
                steerRad = -0.60f * std::sin(p * kPi);
                yawRate = -0.44f * std::sin(p * kPi);
                latAccel = -11.2f * std::sin(p * kPi);
                longAccel = (p < 0.30f) ? -7.2f : 3.2f * throttle;
            } else if (u >= 0.62f && u <= 0.84f) {
                const float p = (u - 0.62f) / 0.22f;
                brake = (p < 0.32f) ? 0.72f * (1.0f - p / 0.40f) : 0.0f;
                throttle = (p > 0.48f) ? std::min(1.0f, (p - 0.48f) / 0.40f) : 0.0f;
                speedMs = (44.0f - 16.0f * std::sin(p * kPi)) / paceMultiplier;
                steerRad = 0.58f * std::sin(p * kPi);
                yawRate = 0.40f * std::sin(p * kPi);
                latAccel = 10.6f * std::sin(p * kPi);
                longAccel = (p < 0.32f) ? -6.8f : 2.9f * throttle;
            }

            float fuelNowL = fuelStartL + (fuelEndL - fuelStartL) * (static_cast<float>(t) / static_cast<float>(std::max(1, emitTicks - 1)));
            if (refuelMidLap) {
                if (u < 0.05f) {
                    const float p = u / 0.05f;
                    fuelNowL = fuelStartL - 0.4f * p;
                } else {
                    const float p = (u - 0.05f) / 0.95f;
                    fuelNowL = 42.0f - (42.0f - fuelEndL) * p;
                }
            }

            rb::TelemetrySample s{};
            s.tickCount = static_cast<uint64_t>(samples.size());
            s.sessionTimeSec = sessionTimeSec;
            s.lap = lapNum;
            s.incidentCount = cumulativeIncidents;
            s.lapDistPct = u;
            s.lapDistMeters = u * kTrackLenM;
            s.lapCurrentLapTimeSec = relTime;
            s.lapLastLapTimeSec = (t == 0) ? lastLapTimeSec : 0.0f;
            s.lapBestLapTimeSec = lastLapTimeSec;
            s.speedMs = speedMs;
            s.throttle = std::clamp(throttle, 0.0f, 1.0f);
            s.brake = std::clamp(brake, 0.0f, 1.0f);
            s.steeringWheelAngleRad = steerRad;
            s.yawRateRadS = yawRate;
            s.latAccelMs2 = latAccel;
            s.longAccelMs2 = longAccel;
            s.rollRad = (latAccel / 9.80665f) * 2.3f * (kPi / 180.0f);
            s.pitchRad = (-longAccel / 9.80665f) * 1.1f * (kPi / 180.0f);
            s.velocityX = speedMs;
            s.velocityY = 0.03f * speedMs * (latAccel / 10.0f);
            s.rpm = 4200.0f + speedMs * 65.0f;
            s.trackTempC = 28.0f;
            s.airTempC = 21.0f;
            s.fuelLevelLiters = fuelNowL;
            s.fuelUsePerHourL = 22.0f;
            s.isInPitLane = inPit;
            s.onTrack = true;

            const float fuelKg = fuelNowL * 0.75f;
            const float fuelFrontDeflM = (0.32f * fuelKg * 9.80665f) / (2.0f * 52500.0f);
            const float fuelRearDeflM = (0.68f * fuelKg * 9.80665f) / (2.0f * 57500.0f);
            const float aeroRearDeflM = (speedMs * speedMs) * 0.0000018f;
            const float pitchLoadM = std::clamp(-longAccel / 9.81f, -0.5f, 1.2f) * 0.012f;
            const float rollLoadM = std::clamp(latAccel / 9.81f, -1.2f, 1.2f) * 0.010f;
            const float bumpOsc = 0.025f * std::sin(relTime * 19.0f);

            s.shockDeflM[0] = 0.006f + fuelFrontDeflM + pitchLoadM + std::max(0.0f, rollLoadM);
            s.shockDeflM[1] = 0.006f + fuelFrontDeflM + pitchLoadM + std::max(0.0f, -rollLoadM);
            s.shockDeflM[2] = 0.005f + fuelRearDeflM + aeroRearDeflM - 0.5f * pitchLoadM + std::max(0.0f, rollLoadM);
            s.shockDeflM[3] = 0.005f + fuelRearDeflM + aeroRearDeflM - 0.5f * pitchLoadM + std::max(0.0f, -rollLoadM);
            s.shockVelMs[0] = bumpOsc;
            s.shockVelMs[1] = -bumpOsc * 0.95f;
            s.shockVelMs[2] = bumpOsc * 0.85f;
            s.shockVelMs[3] = -bumpOsc * 0.85f;

            // Inject mid-lap crash/impact spike on Incident 1x lap to verify 60Hz spike filtering
            if (crashSpike && std::abs(t - midTick) <= 4) {
                s.latAccelMs2 = 9.5f * 9.80665f;
                s.rollRad = 0.65f; // ~37.2 deg wall impact roll
                s.shockDeflM[0] = 0.095f;
                s.shockVelMs[0] = 2.8f;
            }

            const float baseHotKpa = 27.8f / 0.14503774f;
            for (std::size_t c = 0; c < 4; ++c) {
                s.tirePressureKpa[c] = baseHotKpa;
                s.tireTempC[c] = {76.0f, 80.0f, 87.0f};
                s.tireWearPct[c] = {98.0f, 97.5f, 97.0f};
            }

            samples.push_back(s);
            sessionTimeSec += static_cast<double>(kDt);
        }

        if (maxCoveragePct >= 0.99f) {
            lastLapTimeSec = lapTimeSec;
        }
    };

    // Lap 0: Pace / Previa (0.5 L)
    appendRaceLap(0, 140.0f, 1.45f, 42.5f, 42.0f, false, false, 1.0f, 0, false, false);
    // Lap 1: Rolling Start LARGADA (1.5 L)
    appendRaceLap(1, 108.4f, 1.04f, 42.0f, 40.5f, false, false, 1.0f, 0, false, false);
    // Laps 2..4: Clean Stint 1 flying laps (1.5 L each)
    appendRaceLap(2, 104.2f, 1.002f, 40.5f, 39.0f, false, false, 1.0f, 0, false, false);
    appendRaceLap(3, 104.0f, 1.000f, 39.0f, 37.5f, false, false, 1.0f, 0, false, false);
    appendRaceLap(4, 104.1f, 1.001f, 37.5f, 36.0f, false, false, 1.0f, 0, false, false);
    // Lap 5: Incident 1x with severe 60Hz crash spike (1.5 L)
    appendRaceLap(5, 108.9f, 1.047f, 36.0f, 34.5f, false, false, 1.0f, 1, true, false);
    // Lap 6: Off-pace traffic lap (+2.4s over 104.0s, 1.5 L)
    appendRaceLap(6, 106.4f, 1.023f, 34.5f, 33.0f, false, false, 1.0f, 0, false, false);
    // Lap 7: INLAP ending in pitlane (1.4 L)
    appendRaceLap(7, 114.8f, 1.10f, 33.0f, 31.6f, false, true, 1.0f, 0, false, false);
    // Lap 8: Pit stop Refuel (+10.8L up to 42.0L) + OUTLAP -> enters Stint 2 (0.4 + 1.1 = 1.5 L net burn)
    appendRaceLap(8, 132.0f, 1.12f, 31.6f, 40.9f, true, false, 1.0f, 0, false, true);
    // Laps 9..11: Stint 2 flying laps (1.5 L each)
    appendRaceLap(9, 104.3f, 1.003f, 40.9f, 39.4f, false, false, 1.0f, 0, false, false);
    appendRaceLap(10, 104.1f, 1.001f, 39.4f, 37.9f, false, false, 1.0f, 0, false, false);
    appendRaceLap(11, 104.4f, 1.004f, 37.9f, 36.4f, false, false, 1.0f, 0, false, false);
    // Lap 12: Partial trailing incomplete lap (40% coverage, 0.6 L burn)
    appendRaceLap(12, 104.0f, 1.00f, 36.4f, 35.8f, false, false, 0.40f, 0, false, false);

    raceRec.laps = rb::SegmentSamplesIntoLaps(samples, raceRec.metadata.track);
    REQUIRE(raceRec.laps.size() == 13);

    // Verify segmentation flags & stint splitting
    REQUIRE(raceRec.laps[0].isPaceLap);
    REQUIRE_FALSE(raceRec.laps[0].isOutLap);
    REQUIRE(raceRec.laps[1].isFirstLaunchLap);
    REQUIRE_FALSE(raceRec.laps[1].isValid);
    REQUIRE(raceRec.laps[5].incidentCount == 1);
    REQUIRE(raceRec.laps[7].isInLap);
    REQUIRE_FALSE(raceRec.laps[7].isOutLap);
    REQUIRE(raceRec.laps[8].isOutLap);
    REQUIRE(raceRec.laps[8].hadRefuel);
    REQUIRE(raceRec.laps[8].stintIndex == 2);
    REQUIRE(raceRec.laps[11].stintIndex == 2);
    REQUIRE(raceRec.laps[12].isIncomplete);

    // Expected cumulative fuel burn across all 13 laps:
    // L0(0.5) + L1..6(6*1.5) + L7(1.4) + L8(1.5) + L9..11(3*1.5) + L12(0.6) = 17.5 L
    const float expectedTotalFuelL = 0.5f + 6.0f * 1.5f + 1.4f + 1.5f + 3.0f * 1.5f + 0.6f;

    // 1. Setup validator guardrail: MUST strictly exclude Pace, Largada, Incident, Off-Pace, Inlap, Outlap, Incomplete
    const auto val = rb::ValidateStintLaps(raceRec.laps);
    REQUIRE(val.validLaps.size() == 6); // Only Laps 2,3,4,9,10,11
    for (const auto* l : val.validLaps) {
        REQUIRE(l->isValid);
        REQUIRE_FALSE(l->isPaceLap);
        REQUIRE_FALSE(l->isOutLap);
        REQUIRE_FALSE(l->isInLap);
        REQUIRE_FALSE(l->isFirstLaunchLap);
        REQUIRE_FALSE(l->isIncomplete);
        REQUIRE(l->incidentCount == 0);
        REQUIRE(l->lapTimeSeconds <= 105.0f);
    }

    // 2. Fuel, Weight, Dynamic Rake & Per-Stint segmentation: MUST include all 10 racing laps across 2 stints
    const auto fp = rb::AnalyzeStintFuelAndPlatform(raceRec);
    REQUIRE(fp.valid);
    REQUIRE(fp.totalRecordingLaps == 13);
    REQUIRE(fp.totalLapsAnalyzed == 10); // L1,2,3,4,5,6,7 + L9,10,11
    REQUIRE(fp.launchLapsIncluded == 1);
    REQUIRE(fp.incidentLapsIncluded == 1);
    REQUIRE(fp.inLapsIncluded == 1);
    REQUIRE(fp.refuelStops == 1);
    REQUIRE(fp.stints.size() == 2);
    REQUIRE(fp.stints[0].lapCount == 7); // Stint 1: Laps 1..7
    REQUIRE(fp.stints[1].lapCount == 3); // Stint 2: Laps 9..11
    REQUIRE(fp.totalFuelUsedL == Catch::Approx(expectedTotalFuelL).margin(0.4f));
    REQUIRE(fp.rakeDriftMm > 0.05f);

    // 3. Chassis, Roll & Suspension: MUST aggregate all 10 racing laps while filtering crash spikes & pitlane
    const auto chassis = rb::AnalyzeStintChassisAndSuspension(raceRec);
    REQUIRE(chassis.valid);
    REQUIRE(chassis.lapsAggregated == 10);
    REQUIRE(chassis.maxBodyRollDeg < 12.0f); // 37 deg wall spike must NOT corrupt maxBodyRollDeg
    REQUIRE(chassis.rollGradientDegPerG > 1.0f);
    REQUIRE(chassis.rollGradientDegPerG < 5.0f);
    REQUIRE(chassis.corners[0].maxCompressionMm < 60.0f); // 95 mm crash spike must NOT corrupt suspension

    // 4. Aerodynamics: MUST aggregate all 10 racing laps
    const auto aero = rb::AnalyzeStintAerodynamics(raceRec);
    REQUIRE(aero.valid);
    REQUIRE(aero.lapsAggregated == 10);

    // 5. Setup Diagnostic aggregate propagation
    const auto report = rb::DiagnoseGr86Setup(raceRec);
    REQUIRE(report.stintAggregate.valid);
    REQUIRE(report.stintAggregate.lapsAggregated == 10);
    REQUIRE(report.stintAggregate.totalRecordingLaps == 13);
    REQUIRE(report.stintAggregate.refuelStops == 1);
}
