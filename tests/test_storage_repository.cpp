#include "core/telemetry_source.hpp"
#include "db/storage_repository.hpp"
#include "analysis/ghost_manager.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

namespace {

std::filesystem::path MakeTempDbPath(const std::string& name) {
    return std::filesystem::temp_directory_path() / ("rb_db_" + name + ".sqlite");
}

void CleanupDbFiles(const std::filesystem::path& dbPath) {
    std::error_code ec;
    std::filesystem::remove(dbPath, ec);
    std::filesystem::remove(dbPath.string() + "-wal", ec);
    std::filesystem::remove(dbPath.string() + "-shm", ec);
}

} // namespace

TEST_CASE("StorageRepository initializes SQLite3 in WAL mode and persists tracks, ghosts, stints, and profiles", "[phase1][db]") {
    const auto dbPath = MakeTempDbPath("wal_crud");
    CleanupDbFiles(dbPath);

    rb::StorageRepository repo;
    REQUIRE(repo.Initialize(dbPath).has_value());
    REQUIRE(repo.GetJournalMode() == "wal");

    rb::TrackInfo track{191, "Okayama International Circuit", "Full Course", 3660.0f, 28.0f, 21.0f};
    REQUIRE(repo.UpsertTrack(track).has_value());

    const auto loadedTrack = repo.GetTrack(191);
    REQUIRE(loadedTrack.has_value());
    REQUIRE(loadedTrack.value().has_value());
    REQUIRE(loadedTrack.value()->trackName == "Okayama International Circuit");

    // Generate clean lap & save compressed Ghost BLOB
    rb::SyntheticGr86Source src(rb::SyntheticScenario::CleanReferenceLap, 191, 3660.0f);
    const auto rec = src.GenerateRecording();
    REQUIRE(!rec.laps.empty());

    const auto ghostSamples = rb::GhostManager::BuildGhostSamplesFromLap(rec.laps[0]);
    REQUIRE(ghostSamples.size() > 1000);

    const auto saveSlowRes = repo.SaveGhostLap(191, 98.5f, false, ghostSamples);
    REQUIRE(saveSlowRes.has_value());
    const auto saveFastRes = repo.SaveGhostLap(191, 96.0f, true, ghostSamples);
    REQUIRE(saveFastRes.has_value());

    const auto bestGhostRes = repo.LoadBestGhostForTrack(191);
    REQUIRE(bestGhostRes.has_value());
    REQUIRE(bestGhostRes.value().has_value());
    REQUIRE(bestGhostRes.value()->lapTimeSeconds == Catch::Approx(96.0f));
    REQUIRE(bestGhostRes.value()->samples.size() == ghostSamples.size());
    REQUIRE(bestGhostRes.value()->samples[100].speedMs == Catch::Approx(ghostSamples[100].speedMs));

    // Setup stint persistence
    rb::StoredSetupStint stint{};
    stint.trackId = 191;
    stint.stintType = "QUALIFYING";
    stint.lapsCompleted = 3;
    stint.bestLapTime = 96.0f;
    stint.setupYaml = rec.metadata.rawSetupYaml;
    stint.recommendationsJson = R"([{"component":"Front Bump Rubber","current_val":"20 mm","proposed_val":"16 mm"}])";
    REQUIRE(repo.SaveSetupStint(stint).has_value());

    const auto stints = repo.ListSetupStintsForTrack(191);
    REQUIRE(stints.has_value());
    REQUIRE(stints.value().size() == 1);
    REQUIRE(stints.value()[0].stintType == "QUALIFYING");

    // Setup profile persistence
    rb::StoredSetupProfile profile{};
    profile.trackId = 191;
    profile.profileName = "Okayama Qualy Dry";
    profile.setupYaml = rec.metadata.rawSetupYaml;
    profile.notes = "Baseline 30.0 psi target";
    REQUIRE(repo.SaveSetupProfile(profile).has_value());

    const auto profiles = repo.ListSetupProfilesForTrack(191);
    REQUIRE(profiles.has_value());
    REQUIRE(profiles.value().size() == 1);
    REQUIRE(profiles.value()[0].profileName == "Okayama Qualy Dry");

    repo.Close();
    CleanupDbFiles(dbPath);
}
