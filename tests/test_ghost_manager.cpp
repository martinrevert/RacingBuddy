#include "analysis/ghost_manager.hpp"
#include "db/storage_repository.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <vector>

namespace {

rb::LapTelemetryData MakeLinearLap(int64_t trackId,
                                   int32_t lapNumber,
                                   float lapTimeSec,
                                   int32_t incidents,
                                   bool isOutLap) {
    rb::LapTelemetryData lap;
    lap.trackId = trackId;
    lap.lapNumber = lapNumber;
    lap.lapTimeSeconds = lapTimeSec;
    lap.trackLengthMeters = 1000.0f;
    lap.incidentCount = incidents;
    lap.isOutLap = isOutLap;

    constexpr int N = 100;
    for (int i = 0; i < N; ++i) {
        const float pct = static_cast<float>(i) / static_cast<float>(N);
        lap.lapDistPct.push_back(pct);
        lap.lapDistMeters.push_back(pct * 1000.0f);
        lap.sampleTimeSec.push_back(pct * lapTimeSec);
        lap.speedKmh.push_back(100.0f + pct * 80.0f);
        lap.throttlePct.push_back(pct < 0.5f ? 100.0f : 0.0f);
        lap.brakePct.push_back(pct >= 0.5f ? 80.0f : 0.0f);
        lap.steerAngleDeg.push_back(pct * 20.0f);
        lap.yawRateRadS.push_back(0.1f);
        lap.latAccelG.push_back(0.5f);
    }

    lap.isValid = !isOutLap && incidents == 0 && lapTimeSec > 5.0f;
    return lap;
}

} // namespace

TEST_CASE("GhostManager performs strict spatial interpolation by LapDistPct regardless of elapsed time", "[phase1][ghost]") {
    rb::GhostManager gm;
    std::vector<rb::GhostSample> samples = {
        {0.00f, 0.0f,   0.0f,  20.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f},
        {0.50f, 500.0f, 20.0f, 40.0f, 0.0f, 0.8f, 0.5f, 0.2f, 5.0f},
        {0.90f, 900.0f, 40.0f, 30.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f}
    };
    REQUIRE(gm.SetActiveGhost(191, 45.0f, samples).has_value());

    // Exact midpoint between 0.00 and 0.50
    const auto mid = gm.SampleAtLapDistPct(0.25f);
    REQUIRE(mid.has_value());
    REQUIRE(mid->elapsedTimeSec == Catch::Approx(10.0f));
    REQUIRE(mid->speedMs == Catch::Approx(30.0f));
    REQUIRE(mid->throttle == Catch::Approx(0.5f));
    REQUIRE(mid->brake == Catch::Approx(0.4f));

    // Distance query (250 m on 1000 m track == 0.25)
    const auto byMeters = gm.SampleAtDistanceMeters(250.0f, 1000.0f);
    REQUIRE(byMeters.has_value());
    REQUIRE(byMeters->speedMs == Catch::Approx(30.0f));

    // Delta at 250 m when driver arrived in 11.2 s (slower by +1.2 s)
    REQUIRE(gm.ComputeTimeDeltaSeconds(0.25f, 11.2f) == Catch::Approx(1.2f));
    // Delta at 250 m when driver arrived in 9.4 s (faster by -0.6 s)
    REQUIRE(gm.ComputeTimeDeltaSeconds(0.25f, 9.4f) == Catch::Approx(-0.6f));

    // Wrap-around across start/finish line (0.95 is halfway between 0.90 @ 40s and 1.00 @ 45s)
    const auto wrap = gm.SampleAtLapDistPct(0.95f);
    REQUIRE(wrap.has_value());
    REQUIRE(wrap->elapsedTimeSec == Catch::Approx(42.5f));
}

TEST_CASE("GhostManager auto-bootstraps on first clean lap, rejects dirty/outlaps, and updates on faster clean lap", "[phase1][ghost]") {
    const auto dbPath = std::filesystem::temp_directory_path() / "rb_ghost_mgr_test.sqlite";
    std::error_code ec;
    std::filesystem::remove(dbPath, ec);
    std::filesystem::remove(dbPath.string() + "-wal", ec);
    std::filesystem::remove(dbPath.string() + "-shm", ec);

    rb::StorageRepository repo;
    REQUIRE(repo.Initialize(dbPath).has_value());
    REQUIRE(repo.UpsertTrack({191, "Test Track", "", 1000.0f}).has_value());

    rb::GhostManager gm;

    // 1. Outlap must NOT bootstrap Ghost
    const auto outlap = MakeLinearLap(191, 1, 105.0f, 0, true);
    REQUIRE_FALSE(gm.ConsiderCompletedLap(outlap, &repo));
    REQUIRE_FALSE(gm.HasActiveGhost());

    // 2. Incident lap (1x) must NOT bootstrap Ghost
    const auto dirtyLap = MakeLinearLap(191, 2, 92.0f, 1, false);
    REQUIRE_FALSE(gm.ConsiderCompletedLap(dirtyLap, &repo));
    REQUIRE_FALSE(gm.HasActiveGhost());

    // 3. First clean lap bootstraps Ghost
    const auto clean1 = MakeLinearLap(191, 3, 97.5f, 0, false);
    REQUIRE(gm.ConsiderCompletedLap(clean1, &repo));
    REQUIRE(gm.HasActiveGhost());
    REQUIRE(gm.ActiveLapTimeSeconds() == Catch::Approx(97.5f));

    // 4. Slower clean lap does NOT replace Ghost
    const auto slower = MakeLinearLap(191, 4, 98.2f, 0, false);
    REQUIRE_FALSE(gm.ConsiderCompletedLap(slower, &repo));
    REQUIRE(gm.ActiveLapTimeSeconds() == Catch::Approx(97.5f));

    // 5. Faster clean lap updates Ghost and persists to SQLite
    const auto faster = MakeLinearLap(191, 5, 95.8f, 0, false);
    REQUIRE(gm.ConsiderCompletedLap(faster, &repo));
    REQUIRE(gm.ActiveLapTimeSeconds() == Catch::Approx(95.8f));

    // Verify new GhostManager loads 95.8s from SQLite
    rb::GhostManager reloaded;
    const auto loadRes = reloaded.LoadBestFromRepository(repo, 191);
    REQUIRE(loadRes.has_value());
    REQUIRE(loadRes.value());
    REQUIRE(reloaded.ActiveLapTimeSeconds() == Catch::Approx(95.8f));

    repo.Close();
    std::filesystem::remove(dbPath, ec);
    std::filesystem::remove(dbPath.string() + "-wal", ec);
    std::filesystem::remove(dbPath.string() + "-shm", ec);
}
