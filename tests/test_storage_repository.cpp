#include "test_telemetry_fixtures.hpp"
#include "db/storage_repository.hpp"
#include "analysis/ghost_manager.hpp"

#include <sqlite3.h>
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
    rb::test_fixtures::TestTelemetryFixtureSource src(rb::test_fixtures::FixtureProfile::CleanReferenceLap, 191, 3660.0f);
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

TEST_CASE("StorageRepository isolates ghosts per TrackID/variant and purges physically invalid legacy ghosts", "[phase1][sqlite][ghost]") {
    const auto dbPath = std::filesystem::temp_directory_path() / "rb_test_purge_ghosts.db";
    CleanupDbFiles(dbPath);

    rb::test_fixtures::TestTelemetryFixtureSource src(rb::test_fixtures::FixtureProfile::CleanReferenceLap, 515, 3887.4f);
    const auto rec = src.GenerateRecording();
    REQUIRE(!rec.laps.empty());
    const auto validSamples = rb::GhostManager::BuildGhostSamplesFromLap(rec.laps[0]);
    const auto compressedRes = rb::StorageRepository::CompressGhostSamples(validSamples);
    REQUIRE(compressedRes.has_value());

    rb::StorageRepository repo;
    REQUIRE(repo.Initialize(dbPath).has_value());
    REQUIRE(repo.UpsertTrack({515, "Circuito de Navarra", "Speed Circuit Long", 3887.4f}).has_value());
    REQUIRE(repo.UpsertTrack({260, "Kurzanbindung w/out Arena", "", 3056.5f}).has_value());

    // Saving physically impossible 14.68s lap on a 3887m track must be rejected
    REQUIRE_FALSE(repo.SaveGhostLap(515, 14.683f, true, validSamples).has_value());

    // Valid records per TrackID / variant stay strictly isolated
    REQUIRE(repo.SaveGhostLap(515, 113.6f, true, validSamples).has_value());
    REQUIRE(repo.SaveGhostLap(260, 96.0f, true, validSamples).has_value());
    repo.Close();

    // Inject corrupt legacy rows directly into SQLite (simulating pre-fix 14.683s partial row)
    sqlite3* rawDb = nullptr;
    REQUIRE(sqlite3_open(dbPath.string().c_str(), &rawDb) == SQLITE_OK);
    sqlite3_stmt* ins = nullptr;
    REQUIRE(sqlite3_prepare_v2(rawDb, "INSERT INTO ghost_laps (track_id, lap_time_seconds, is_session_best, telemetry_blob) VALUES (?1, ?2, 1, ?3);", -1, &ins, nullptr) == SQLITE_OK);
    sqlite3_bind_int64(ins, 1, 515);
    sqlite3_bind_double(ins, 2, 14.683);
    sqlite3_bind_blob(ins, 3, compressedRes.value().data(), static_cast<int>(compressedRes.value().size()), SQLITE_TRANSIENT);
    REQUIRE(sqlite3_step(ins) == SQLITE_DONE);
    sqlite3_finalize(ins);
    sqlite3_close(rawDb);

    // Re-opening StorageRepository must purge the corrupt 14.683s row while preserving Track 515 (113.6s) and Track 260 (96.0s)
    REQUIRE(repo.Initialize(dbPath).has_value());
    const auto best515 = repo.LoadBestGhostForTrack(515);
    REQUIRE(best515.has_value());
    REQUIRE(best515.value().has_value());
    REQUIRE(best515.value()->lapTimeSeconds == Catch::Approx(113.6f));

    const auto best260 = repo.LoadBestGhostForTrack(260);
    REQUIRE(best260.has_value());
    REQUIRE(best260.value().has_value());
    REQUIRE(best260.value()->lapTimeSeconds == Catch::Approx(96.0f));

    repo.Close();
    CleanupDbFiles(dbPath);
}
