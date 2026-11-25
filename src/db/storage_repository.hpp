#pragma once

#include "analysis/tire_calculator.hpp"
#include "core/result.hpp"
#include "core/telemetry_types.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

struct sqlite3;

namespace rb {

struct StoredGhostRecord {
    int64_t ghostId = 0;
    int64_t trackId = 0;
    std::string carKey = "toyota_gr86";
    float lapTimeSeconds = 0.0f;
    std::string createdAt;
    bool isSessionBest = false;
    std::vector<GhostSample> samples;
};

struct StoredSetupStint {
    int64_t stintId = 0;
    int64_t trackId = 0;
    std::string carKey = "toyota_gr86";
    std::string timestamp;
    std::string stintType; // "QUALIFYING" | "RACE_STINT"
    int32_t lapsCompleted = 0;
    float bestLapTime = 0.0f;
    std::string setupYaml;
    std::string recommendationsJson;
};

struct StoredSetupProfile {
    int64_t profileId = 0;
    int64_t trackId = 0;
    std::string carKey = "toyota_gr86";
    std::string profileName;
    std::string createdAt;
    std::string setupYaml;
    std::string notes;
};

class StorageRepository {
public:
    StorageRepository() = default;
    ~StorageRepository();

    StorageRepository(const StorageRepository&) = delete;
    StorageRepository& operator=(const StorageRepository&) = delete;

    [[nodiscard]] Result<void> Initialize(const std::filesystem::path& dbPath,
                                          const std::filesystem::path& migrationsDir = {});
    void Close() noexcept;
    [[nodiscard]] bool IsOpen() const noexcept { return db_ != nullptr; }
    [[nodiscard]] std::string GetJournalMode() const;

    // Tracks
    [[nodiscard]] Result<void> UpsertTrack(const TrackInfo& track);
    [[nodiscard]] Result<std::optional<TrackInfo>> GetTrack(int64_t trackId) const;
    [[nodiscard]] Result<std::vector<TrackInfo>> ListTracks() const;

    // Ghost laps (zlib compressed binary BLOB of GhostSample[], isolated per track_id + car_key)
    [[nodiscard]] Result<int64_t> SaveGhostLap(int64_t trackId,
                                               float lapTimeSeconds,
                                               bool isSessionBest,
                                               const std::vector<GhostSample>& samples,
                                               std::string_view carKey = "toyota_gr86");
    [[nodiscard]] Result<std::optional<StoredGhostRecord>> LoadBestGhostForTrack(
        int64_t trackId,
        std::string_view carKey = "toyota_gr86") const;
    [[nodiscard]] Result<std::vector<StoredGhostRecord>> ListGhostsForTrack(
        int64_t trackId,
        std::string_view carKey = "toyota_gr86") const;

    // Setup stints
    [[nodiscard]] Result<int64_t> SaveSetupStint(const StoredSetupStint& stint);
    [[nodiscard]] Result<std::vector<StoredSetupStint>> ListSetupStintsForTrack(
        int64_t trackId,
        std::string_view carKey = "toyota_gr86") const;

    // Setup profiles
    [[nodiscard]] Result<int64_t> SaveSetupProfile(const StoredSetupProfile& profile);
    [[nodiscard]] Result<std::vector<StoredSetupProfile>> ListSetupProfilesForTrack(
        int64_t trackId,
        std::string_view carKey = "toyota_gr86") const;

    // Empirical tire calibration profiles (trackId == 0 for global car build, > 0 for track override)
    [[nodiscard]] Result<void> SaveTireCalibration(const TireCalibrationProfile& profile);
    [[nodiscard]] Result<std::optional<TireCalibrationProfile>> LoadTireCalibration(
        int64_t trackId,
        std::string_view carKey = "toyota_gr86") const;
    [[nodiscard]] Result<void> ClearTireCalibration(
        int64_t trackId,
        std::string_view carKey = "toyota_gr86");

    // Compression helpers exposed for testing
    [[nodiscard]] static Result<std::vector<uint8_t>> CompressGhostSamples(const std::vector<GhostSample>& samples);
    [[nodiscard]] static Result<std::vector<GhostSample>> DecompressGhostSamples(const void* data, std::size_t sizeBytes);

private:
    Result<void> ExecuteSql(const char* sql) const;
    Result<void> ApplyMigrations(const std::filesystem::path& migrationsDir) const;
    Result<void> EnsureMultiCarSchema() const;
    [[nodiscard]] bool HasTableColumn(const char* tableName, const char* columnName) const;
    void PurgeCorruptGhostLaps() const;

    sqlite3* db_ = nullptr;
};

} // namespace rb
