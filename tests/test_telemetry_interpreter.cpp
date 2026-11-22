#include "analysis/ghost_manager.hpp"
#include "analysis/math_channels.hpp"
#include "analysis/telemetry_interpreter.hpp"
#include "core/telemetry_source.hpp"
#include "ui/telemetry_views.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <numeric>
#include <vector>

TEST_CASE("DecimateMinMax preserves extreme peaks and troughs while bounding vertex count", "[phase2][decimation]") {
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

TEST_CASE("TelemetryInterpreter detects ABS plateau and prioritizes driver technique", "[phase2][interpreter]") {
    rb::SyntheticGr86Source refSrc(rb::SyntheticScenario::CleanReferenceLap, 191, 3660.0f);
    const auto refRec = refSrc.GenerateRecording();
    rb::GhostManager gm;
    REQUIRE(gm.ConsiderCompletedLap(refRec.laps[0]));

    rb::SyntheticGr86Source absSrc(rb::SyntheticScenario::AbsAbuseAndLateBrakeLap, 191, 3660.0f);
    const auto absRec = absSrc.GenerateRecording();
    REQUIRE(!absRec.laps.empty());

    const auto math = rb::ComputeMathChannels(absRec.laps[0], absRec.metadata.setup);
    const auto result = rb::AnalyzeLapTelemetry(absRec.laps[0], math, absRec.metadata.setup, &gm);

    REQUIRE(result.hasValidData);
    REQUIRE(result.hasBrakePlateau);
    REQUIRE(result.absEndDist > result.absStartDist);
    REQUIRE(!result.findings.empty());
    REQUIRE(result.findings[0].category == rb::FindingCategory::DriverTechnique);
    REQUIRE(result.findings[0].patternId == "ABS_PLATEAU");
}

TEST_CASE("TelemetryInterpreter detects two-stage braking and friction circle diagonal gap", "[phase2][interpreter]") {
    rb::SyntheticGr86Source src(rb::SyntheticScenario::TwoStageBrakeAndNoTrailBrakeLap, 191, 3660.0f);
    const auto rec = src.GenerateRecording();
    REQUIRE(!rec.laps.empty());

    const auto math = rb::ComputeMathChannels(rec.laps[0], rec.metadata.setup);
    const auto result = rb::AnalyzeLapTelemetry(rec.laps[0], math, rec.metadata.setup, nullptr);

    REQUIRE(result.hasTwoStageBrake);
    REQUIRE(result.missingTrailBraking);
    REQUIRE(result.trailBrakingOverlapPct < 4.5f);
}

TEST_CASE("TelemetryInterpreter detects front bumpstop penetration and suggests GR86 garage fix", "[phase2][interpreter]") {
    rb::SyntheticGr86Source src(rb::SyntheticScenario::FrontBumpstopContactLap, 191, 3660.0f);
    const auto rec = src.GenerateRecording();
    REQUIRE(!rec.laps.empty());

    const auto math = rb::ComputeMathChannels(rec.laps[0], rec.metadata.setup);
    const auto result = rb::AnalyzeLapTelemetry(rec.laps[0], math, rec.metadata.setup, nullptr);

    REQUIRE(result.frontBumpstopPenetrationMm > 5.0f);
    const auto it = std::find_if(result.findings.begin(), result.findings.end(), [](const rb::TelemetryFinding& f) {
        return f.patternId == "FRONT_BUMPSTOP_HIT";
    });
    REQUIRE(it != result.findings.end());
    REQUIRE(it->category == rb::FindingCategory::ChassisSetup);
}

TEST_CASE("TelemetryInterpreter prioritizes driver error over setup when early throttle is applied", "[phase2][interpreter][guardrail]") {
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
        // Also simulate bumpstop hit so both DriverTechnique & ChassisSetup findings exist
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
    setup.frontBumpRubberLengthMm = 20.0f; // Gap = 20 mm -> 26 > 20 triggers bumpstop
    const auto math = rb::ComputeMathChannels(lap, setup);
    const auto result = rb::AnalyzeLapTelemetry(lap, math, setup, nullptr);

    REQUIRE(result.hasEarlyThrottle);
    REQUIRE(result.findings.size() >= 2);
    REQUIRE(result.findings[0].category == rb::FindingCategory::DriverTechnique);
    REQUIRE(result.findings[0].patternId == "EARLY_THROTTLE_DRIVER");
}

TEST_CASE("Telemetry chart glossary contains educational tooltips for all views", "[phase2][glossary]") {
    const auto& glossary = rb::GetTelemetryChartGlossary();
    REQUIRE(glossary.size() >= 15);
    REQUIRE(rb::LookupGlossaryTooltip("friction_circle").find("trail-braking") != std::string_view::npos);
    REQUIRE(rb::LookupGlossaryTooltip("bumpstop").find("subviraje") != std::string_view::npos);

    const char* expectedKeys[] = {
        "session_manager", "workbench_overview", "delta_speed", "pedals_abs",
        "steering_yaw", "bumpstop", "friction_circle", "damper_histogram",
        "track_map", "interpretation_panel", "setup_panel", "setup_balance",
        "setup_tires", "ai_terminal", "settings_panel"
    };
    for (const char* key : expectedKeys) {
        const rb::ChartGlossaryEntry* entry = rb::LookupGlossaryEntry(key);
        REQUIRE(entry != nullptr);
        REQUIRE_FALSE(entry->title.empty());
        REQUIRE_FALSE(entry->explanation.empty());
        REQUIRE_FALSE(entry->howToUse.empty());
        REQUIRE_FALSE(entry->howToInterpret.empty());
        REQUIRE_FALSE(entry->gr86ActionGuide.empty());
    }
}
