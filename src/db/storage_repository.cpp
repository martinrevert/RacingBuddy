#include "db/storage_repository.hpp"
#include "core/logger.hpp"

#include <sqlite3.h>
#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>

namespace rb {
namespace {

constexpr const char* kEmbeddedInitialSchemaSql = R"SQL(
PRAGMA foreign_keys = ON;

CREATE TABLE IF NOT EXISTS tracks (
    track_id INTEGER PRIMARY KEY,
    track_name TEXT NOT NULL,
    track_config TEXT,
    track_length_meters REAL NOT NULL
);

CREATE TABLE IF NOT EXISTS ghost_laps (
    ghost_id INTEGER PRIMARY KEY AUTOINCREMENT,
    track_id INTEGER NOT NULL,
    car_key TEXT NOT NULL DEFAULT 'toyota_gr86',
    lap_time_seconds REAL NOT NULL,
    created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
    is_session_best BOOLEAN DEFAULT 0,
    telemetry_blob BLOB NOT NULL,
    FOREIGN KEY(track_id) REFERENCES tracks(track_id) ON DELETE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_ghost_laps_track_time
    ON ghost_laps(track_id, lap_time_seconds ASC);

CREATE TABLE IF NOT EXISTS setup_stints (
    stint_id INTEGER PRIMARY KEY AUTOINCREMENT,
    track_id INTEGER NOT NULL,
    car_key TEXT NOT NULL DEFAULT 'toyota_gr86',
    timestamp TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
    stint_type TEXT NOT NULL CHECK(stint_type IN ('QUALIFYING', 'RACE_STINT')),
    laps_completed INTEGER NOT NULL,
    best_lap_time REAL NOT NULL,
    setup_yaml TEXT NOT NULL,
    engine_recommendations_json TEXT NOT NULL,
    FOREIGN KEY(track_id) REFERENCES tracks(track_id) ON DELETE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_setup_stints_track_ts
    ON setup_stints(track_id, timestamp DESC);

CREATE TABLE IF NOT EXISTS setup_profiles (
    profile_id INTEGER PRIMARY KEY AUTOINCREMENT,
    track_id INTEGER NOT NULL,
    car_key TEXT NOT NULL DEFAULT 'toyota_gr86',
    profile_name TEXT NOT NULL,
    created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
    setup_yaml TEXT NOT NULL,
    notes TEXT,
    FOREIGN KEY(track_id) REFERENCES tracks(track_id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS tire_calibrations (
    track_id INTEGER PRIMARY KEY,
    target_hot_psi_front REAL NOT NULL,
    target_hot_psi_rear REAL NOT NULL,
    opt_temp_min_c REAL NOT NULL,
    opt_temp_peak_c REAL NOT NULL,
    opt_temp_max_c REAL NOT NULL,
    measured_opt_beta_deg REAL DEFAULT 0.0,
    measured_peak_comb_g REAL DEFAULT 0.0,
    track_temp_ref_c REAL DEFAULT 25.0,
    runs_analyzed INTEGER DEFAULT 0,
    notes TEXT,
    updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS car_tire_calibrations (
    car_key TEXT NOT NULL DEFAULT 'toyota_gr86',
    track_id INTEGER NOT NULL,
    target_hot_psi_front REAL NOT NULL,
    target_hot_psi_rear REAL NOT NULL,
    opt_temp_min_c REAL NOT NULL,
    opt_temp_peak_c REAL NOT NULL,
    opt_temp_max_c REAL NOT NULL,
    measured_opt_beta_deg REAL DEFAULT 0.0,
    measured_peak_comb_g REAL DEFAULT 0.0,
    track_temp_ref_c REAL DEFAULT 25.0,
    runs_analyzed INTEGER DEFAULT 0,
    notes TEXT,
    updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
    PRIMARY KEY (car_key, track_id)
);
)SQL";

[[nodiscard]] std::string NormalizeCarKey(std::string_view key) {
    return key.empty() ? std::string("toyota_gr86") : std::string(key);
}

[[nodiscard]] std::string ColumnText(sqlite3_stmt* stmt, int col) {
    const unsigned char* txt = sqlite3_column_text(stmt, col);
    return txt ? reinterpret_cast<const char*>(txt) : "";
}

bool IsValidStoredGhostRecord(float lapTimeSeconds,
                              const std::vector<GhostSample>& samples,
                              float trackLengthMeters) noexcept {
    if (samples.size() < 2 || !std::isfinite(lapTimeSeconds) || lapTimeSeconds < 12.0f) {
        return false;
    }
    if (trackLengthMeters > 100.0f) {
        const float avgSpeedMs = trackLengthMeters / lapTimeSeconds;
        if (!std::isfinite(avgSpeedMs) || avgSpeedMs > 80.0f) {
            return false;
        }
    }
    float minPct = 1.0f;
    float maxPct = 0.0f;
    float minElapsed = samples.front().elapsedTimeSec;
    float maxElapsed = samples.back().elapsedTimeSec;
    for (const auto& s : samples) {
        if (!std::isfinite(s.lapDistPct) || !std::isfinite(s.elapsedTimeSec)) {
            return false;
        }
        minPct = std::min(minPct, s.lapDistPct);
        maxPct = std::max(maxPct, s.lapDistPct);
        minElapsed = std::min(minElapsed, s.elapsedTimeSec);
        maxElapsed = std::max(maxElapsed, s.elapsedTimeSec);
    }
    if ((maxPct - minPct) < 0.85f) {
        return false;
    }
    if (minElapsed > 5.0f || maxElapsed < 0.70f * lapTimeSeconds || maxElapsed > lapTimeSeconds + 3.0f) {
        return false;
    }
    return true;
}

} // namespace

StorageRepository::~StorageRepository() {
    Close();
}

Result<void> StorageRepository::Initialize(const std::filesystem::path& dbPath,
                                           const std::filesystem::path& migrationsDir) {
    Close();

    if (dbPath.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(dbPath.parent_path(), ec);
    }

    const std::string pathUtf8 = dbPath.string();
    if (sqlite3_open_v2(pathUtf8.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
        RB_LOG_ERROR("sqlite3_open_v2 failed for '{}': {}", pathUtf8, db_ ? sqlite3_errmsg(db_) : "unknown");
        Close();
        return ErrorCode::DatabaseError;
    }

    RB_LOG_TRACE("Configuring SQLite WAL pragmas for '{}'", pathUtf8);
    if (auto res = ExecuteSql("PRAGMA journal_mode = WAL;"); !res) return res;
    if (auto res = ExecuteSql("PRAGMA synchronous = NORMAL;"); !res) return res;
    if (auto res = ExecuteSql("PRAGMA foreign_keys = ON;"); !res) return res;

    auto migRes = ApplyMigrations(migrationsDir);
    if (migRes) {
        migRes = EnsureMultiCarSchema();
    }
    if (!migRes) {
        RB_LOG_CRITICAL("SQLite schema migrations failed for '{}'", pathUtf8);
    } else {
        PurgeCorruptGhostLaps();
        RB_LOG_INFO("SQLite3 WAL repository ready at '{}'", pathUtf8);
    }
    return migRes;
}

void StorageRepository::Close() noexcept {
    if (db_ != nullptr) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

std::string StorageRepository::GetJournalMode() const {
    if (!db_) return "";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "PRAGMA journal_mode;", -1, &stmt, nullptr) != SQLITE_OK) {
        return "";
    }
    std::string mode;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        mode = ColumnText(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return mode;
}

Result<void> StorageRepository::ExecuteSql(const char* sql) const {
    if (!db_ || !sql) return ErrorCode::DatabaseError;
    char* errMsg = nullptr;
    const int rc = sqlite3_exec(db_, sql, nullptr, nullptr, &errMsg);
    if (errMsg) {
        sqlite3_free(errMsg);
    }
    return (rc == SQLITE_OK) ? Result<void>::Ok() : Result<void>(ErrorCode::DatabaseError);
}

Result<void> StorageRepository::ApplyMigrations(const std::filesystem::path& migrationsDir) const {
    if (!migrationsDir.empty() && std::filesystem::exists(migrationsDir)) {
        std::vector<std::filesystem::path> sqlFiles;
        for (const auto& entry : std::filesystem::directory_iterator(migrationsDir)) {
            if (entry.is_regular_file() && entry.path().extension() == ".sql") {
                sqlFiles.push_back(entry.path());
            }
        }
        std::sort(sqlFiles.begin(), sqlFiles.end());
        if (!sqlFiles.empty()) {
            for (const auto& file : sqlFiles) {
                std::ifstream in(file);
                if (!in.is_open()) return ErrorCode::IoError;
                std::ostringstream ss;
                ss << in.rdbuf();
                if (auto res = ExecuteSql(ss.str().c_str()); !res) {
                    return res;
                }
            }
            return Result<void>::Ok();
        }
    }
    return ExecuteSql(kEmbeddedInitialSchemaSql);
}

bool StorageRepository::HasTableColumn(const char* tableName, const char* columnName) const {
    if (!db_ || !tableName || !columnName) return false;
    const std::string sql = std::string("PRAGMA table_info(") + tableName + ");";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    bool found = false;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (ColumnText(stmt, 1) == columnName) {
            found = true;
            break;
        }
    }
    sqlite3_finalize(stmt);
    return found;
}

Result<void> StorageRepository::EnsureMultiCarSchema() const {
    if (!db_) return ErrorCode::DatabaseError;

    if (!HasTableColumn("ghost_laps", "car_key")) {
        if (auto res = ExecuteSql("ALTER TABLE ghost_laps ADD COLUMN car_key TEXT NOT NULL DEFAULT 'toyota_gr86';"); !res) {
            return res;
        }
    }
    if (auto res = ExecuteSql("CREATE INDEX IF NOT EXISTS idx_ghost_laps_track_car_time ON ghost_laps(track_id, car_key, lap_time_seconds ASC);"); !res) {
        return res;
    }

    if (!HasTableColumn("setup_stints", "car_key")) {
        if (auto res = ExecuteSql("ALTER TABLE setup_stints ADD COLUMN car_key TEXT NOT NULL DEFAULT 'toyota_gr86';"); !res) {
            return res;
        }
    }
    if (auto res = ExecuteSql("CREATE INDEX IF NOT EXISTS idx_setup_stints_track_car_ts ON setup_stints(track_id, car_key, timestamp DESC);"); !res) {
        return res;
    }

    if (!HasTableColumn("setup_profiles", "car_key")) {
        if (auto res = ExecuteSql("ALTER TABLE setup_profiles ADD COLUMN car_key TEXT NOT NULL DEFAULT 'toyota_gr86';"); !res) {
            return res;
        }
    }
    if (auto res = ExecuteSql("CREATE INDEX IF NOT EXISTS idx_setup_profiles_track_car ON setup_profiles(track_id, car_key);"); !res) {
        return res;
    }

    const char* ensureCalTableSql = R"SQL(
        CREATE TABLE IF NOT EXISTS car_tire_calibrations (
            car_key TEXT NOT NULL DEFAULT 'toyota_gr86',
            track_id INTEGER NOT NULL,
            target_hot_psi_front REAL NOT NULL,
            target_hot_psi_rear REAL NOT NULL,
            opt_temp_min_c REAL NOT NULL,
            opt_temp_peak_c REAL NOT NULL,
            opt_temp_max_c REAL NOT NULL,
            measured_opt_beta_deg REAL DEFAULT 0.0,
            measured_peak_comb_g REAL DEFAULT 0.0,
            track_temp_ref_c REAL DEFAULT 25.0,
            runs_analyzed INTEGER DEFAULT 0,
            notes TEXT,
            updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
            PRIMARY KEY (car_key, track_id)
        );
    )SQL";
    if (auto res = ExecuteSql(ensureCalTableSql); !res) {
        return res;
    }

    // One-way idempotent import from legacy single-car tire_calibrations table if present
    (void)ExecuteSql(R"SQL(
        INSERT OR IGNORE INTO car_tire_calibrations (
            car_key, track_id, target_hot_psi_front, target_hot_psi_rear,
            opt_temp_min_c, opt_temp_peak_c, opt_temp_max_c,
            measured_opt_beta_deg, measured_peak_comb_g, track_temp_ref_c,
            runs_analyzed, notes, updated_at
        )
        SELECT
            'toyota_gr86', track_id, target_hot_psi_front, target_hot_psi_rear,
            opt_temp_min_c, opt_temp_peak_c, opt_temp_max_c,
            measured_opt_beta_deg, measured_peak_comb_g, track_temp_ref_c,
            runs_analyzed, notes, updated_at
        FROM tire_calibrations;
    )SQL");

    return Result<void>::Ok();
}

Result<void> StorageRepository::UpsertTrack(const TrackInfo& track) {
    if (!db_) return ErrorCode::DatabaseError;
    const char* sql = R"SQL(
        INSERT INTO tracks (track_id, track_name, track_config, track_length_meters)
        VALUES (?1, ?2, ?3, ?4)
        ON CONFLICT(track_id) DO UPDATE SET
            track_name = excluded.track_name,
            track_config = excluded.track_config,
            track_length_meters = excluded.track_length_meters;
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return ErrorCode::DatabaseError;
    }

    sqlite3_bind_int64(stmt, 1, track.trackId);
    sqlite3_bind_text(stmt, 2, track.trackName.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, track.trackConfig.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 4, static_cast<double>(track.trackLengthMeters));

    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return (rc == SQLITE_DONE) ? Result<void>::Ok() : Result<void>(ErrorCode::DatabaseError);
}

Result<std::optional<TrackInfo>> StorageRepository::GetTrack(int64_t trackId) const {
    if (!db_) return ErrorCode::DatabaseError;
    const char* sql = "SELECT track_id, track_name, track_config, track_length_meters FROM tracks WHERE track_id = ?1;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return ErrorCode::DatabaseError;
    }
    sqlite3_bind_int64(stmt, 1, trackId);

    std::optional<TrackInfo> result;
    const int rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        TrackInfo t;
        t.trackId = sqlite3_column_int64(stmt, 0);
        t.trackName = ColumnText(stmt, 1);
        t.trackConfig = ColumnText(stmt, 2);
        t.trackLengthMeters = static_cast<float>(sqlite3_column_double(stmt, 3));
        result = std::move(t);
    } else if (rc != SQLITE_DONE) {
        sqlite3_finalize(stmt);
        return ErrorCode::DatabaseError;
    }
    sqlite3_finalize(stmt);
    return result;
}

Result<std::vector<TrackInfo>> StorageRepository::ListTracks() const {
    if (!db_) return ErrorCode::DatabaseError;
    const char* sql = "SELECT track_id, track_name, track_config, track_length_meters FROM tracks ORDER BY track_name ASC;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return ErrorCode::DatabaseError;
    }

    std::vector<TrackInfo> list;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        TrackInfo t;
        t.trackId = sqlite3_column_int64(stmt, 0);
        t.trackName = ColumnText(stmt, 1);
        t.trackConfig = ColumnText(stmt, 2);
        t.trackLengthMeters = static_cast<float>(sqlite3_column_double(stmt, 3));
        list.push_back(std::move(t));
    }
    sqlite3_finalize(stmt);
    return list;
}

Result<std::vector<uint8_t>> StorageRepository::CompressGhostSamples(const std::vector<GhostSample>& samples) {
    if (samples.empty()) return ErrorCode::InvalidArgument;

    const uLongf rawBytes = static_cast<uLongf>(samples.size() * sizeof(GhostSample));
    const uLongf bound = compressBound(rawBytes);
    std::vector<uint8_t> out(4 + bound);

    const uint32_t count = static_cast<uint32_t>(samples.size());
    std::memcpy(out.data(), &count, 4);

    uLongf destLen = bound;
    const int rc = compress2(out.data() + 4, &destLen,
                             reinterpret_cast<const Bytef*>(samples.data()), rawBytes,
                             Z_BEST_SPEED);
    if (rc != Z_OK) {
        return ErrorCode::InternalError;
    }
    out.resize(4 + destLen);
    return out;
}

Result<std::vector<GhostSample>> StorageRepository::DecompressGhostSamples(const void* data, std::size_t sizeBytes) {
    if (!data || sizeBytes <= 4) return ErrorCode::ParseError;

    uint32_t count = 0;
    std::memcpy(&count, data, 4);
    if (count == 0 || count > 2000000u) return ErrorCode::ParseError;

    std::vector<GhostSample> samples(count);
    uLongf expectedBytes = static_cast<uLongf>(count * sizeof(GhostSample));
    const int rc = uncompress(reinterpret_cast<Bytef*>(samples.data()), &expectedBytes,
                              static_cast<const Bytef*>(data) + 4,
                              static_cast<uLongf>(sizeBytes - 4));
    if (rc != Z_OK || expectedBytes != count * sizeof(GhostSample)) {
        return ErrorCode::ParseError;
    }
    return samples;
}

void StorageRepository::PurgeCorruptGhostLaps() const {
    if (!db_) return;
    const char* selectSql = R"SQL(
        SELECT g.ghost_id, g.lap_time_seconds, g.telemetry_blob, COALESCE(t.track_length_meters, 0.0)
        FROM ghost_laps g
        LEFT JOIN tracks t ON t.track_id = g.track_id;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, selectSql, -1, &stmt, nullptr) != SQLITE_OK) {
        return;
    }

    std::vector<int64_t> badIds;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const int64_t ghostId = sqlite3_column_int64(stmt, 0);
        const float lapTime = static_cast<float>(sqlite3_column_double(stmt, 1));
        const void* blobPtr = sqlite3_column_blob(stmt, 2);
        const int blobSize = sqlite3_column_bytes(stmt, 2);
        const float trackLen = static_cast<float>(sqlite3_column_double(stmt, 3));
        auto samplesRes = DecompressGhostSamples(blobPtr, static_cast<std::size_t>(std::max(0, blobSize)));
        if (!samplesRes || !IsValidStoredGhostRecord(lapTime, samplesRes.value(), trackLen)) {
            badIds.push_back(ghostId);
        }
    }
    sqlite3_finalize(stmt);

    if (badIds.empty()) return;

    sqlite3_stmt* delStmt = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM ghost_laps WHERE ghost_id = ?1;", -1, &delStmt, nullptr) == SQLITE_OK) {
        (void)ExecuteSql("BEGIN IMMEDIATE TRANSACTION;");
        for (int64_t id : badIds) {
            sqlite3_reset(delStmt);
            sqlite3_clear_bindings(delStmt);
            sqlite3_bind_int64(delStmt, 1, id);
            sqlite3_step(delStmt);
        }
        (void)ExecuteSql("COMMIT;");
        sqlite3_finalize(delStmt);
        RB_LOG_WARN("Purged {} corrupt/invalid historical ghost_laps rows from SQLite", badIds.size());
    }
}

Result<int64_t> StorageRepository::SaveGhostLap(int64_t trackId,
                                                float lapTimeSeconds,
                                                bool isSessionBest,
                                                const std::vector<GhostSample>& samples,
                                                std::string_view carKey) {
    if (!db_ || lapTimeSeconds <= 0.0f || samples.empty()) {
        return ErrorCode::InvalidArgument;
    }
    const std::string key = NormalizeCarKey(carKey);

    float trackLenMeters = 0.0f;
    if (auto tRes = GetTrack(trackId); tRes.has_value() && tRes.value().has_value()) {
        trackLenMeters = tRes.value()->trackLengthMeters;
    }
    if (!IsValidStoredGhostRecord(lapTimeSeconds, samples, trackLenMeters)) {
        RB_LOG_WARN("Refused to persist invalid/partial ghost lap (track={}, car={}, t={:.3f}s, samples={})",
                    trackId, key, lapTimeSeconds, samples.size());
        return ErrorCode::InvalidArgument;
    }

    auto blobRes = CompressGhostSamples(samples);
    if (!blobRes) return blobRes.error();
    const auto& blob = blobRes.value();

    if (isSessionBest) {
        sqlite3_stmt* clearStmt = nullptr;
        if (sqlite3_prepare_v2(db_, "UPDATE ghost_laps SET is_session_best = 0 WHERE track_id = ?1 AND car_key = ?2;", -1, &clearStmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int64(clearStmt, 1, trackId);
            sqlite3_bind_text(clearStmt, 2, key.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(clearStmt);
            sqlite3_finalize(clearStmt);
        }
    }

    const char* sql = R"SQL(
        INSERT INTO ghost_laps (track_id, car_key, lap_time_seconds, is_session_best, telemetry_blob)
        VALUES (?1, ?2, ?3, ?4, ?5);
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return ErrorCode::DatabaseError;
    }

    sqlite3_bind_int64(stmt, 1, trackId);
    sqlite3_bind_text(stmt, 2, key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 3, static_cast<double>(lapTimeSeconds));
    sqlite3_bind_int(stmt, 4, isSessionBest ? 1 : 0);
    sqlite3_bind_blob(stmt, 5, blob.data(), static_cast<int>(blob.size()), SQLITE_TRANSIENT);

    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        return ErrorCode::DatabaseError;
    }
    return sqlite3_last_insert_rowid(db_);
}

Result<std::optional<StoredGhostRecord>> StorageRepository::LoadBestGhostForTrack(
    int64_t trackId,
    std::string_view carKey) const {
    if (!db_) return ErrorCode::DatabaseError;
    const std::string key = NormalizeCarKey(carKey);
    const char* sql = R"SQL(
        SELECT g.ghost_id, g.track_id, g.car_key, g.lap_time_seconds, g.created_at, g.is_session_best, g.telemetry_blob,
               COALESCE(t.track_length_meters, 0.0)
        FROM ghost_laps g
        LEFT JOIN tracks t ON t.track_id = g.track_id
        WHERE g.track_id = ?1 AND g.car_key = ?2
        ORDER BY g.lap_time_seconds ASC;
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return ErrorCode::DatabaseError;
    }
    sqlite3_bind_int64(stmt, 1, trackId);
    sqlite3_bind_text(stmt, 2, key.c_str(), -1, SQLITE_TRANSIENT);

    std::optional<StoredGhostRecord> out;
    int stepRc = SQLITE_OK;
    while ((stepRc = sqlite3_step(stmt)) == SQLITE_ROW) {
        StoredGhostRecord rec;
        rec.ghostId = sqlite3_column_int64(stmt, 0);
        rec.trackId = sqlite3_column_int64(stmt, 1);
        rec.carKey = ColumnText(stmt, 2);
        rec.lapTimeSeconds = static_cast<float>(sqlite3_column_double(stmt, 3));
        rec.createdAt = ColumnText(stmt, 4);
        rec.isSessionBest = sqlite3_column_int(stmt, 5) != 0;

        const void* blobPtr = sqlite3_column_blob(stmt, 6);
        const int blobSize = sqlite3_column_bytes(stmt, 6);
        const float trackLen = static_cast<float>(sqlite3_column_double(stmt, 7));
        auto samplesRes = DecompressGhostSamples(blobPtr, static_cast<std::size_t>(std::max(0, blobSize)));
        if (samplesRes && IsValidStoredGhostRecord(rec.lapTimeSeconds, samplesRes.value(), trackLen)) {
            rec.samples = std::move(samplesRes.value());
            out = std::move(rec);
            break;
        }
    }
    if (stepRc != SQLITE_ROW && stepRc != SQLITE_DONE) {
        sqlite3_finalize(stmt);
        return ErrorCode::DatabaseError;
    }

    sqlite3_finalize(stmt);
    return out;
}

Result<std::vector<StoredGhostRecord>> StorageRepository::ListGhostsForTrack(
    int64_t trackId,
    std::string_view carKey) const {
    if (!db_) return ErrorCode::DatabaseError;
    const std::string key = NormalizeCarKey(carKey);
    const char* sql = R"SQL(
        SELECT g.ghost_id, g.track_id, g.car_key, g.lap_time_seconds, g.created_at, g.is_session_best, g.telemetry_blob,
               COALESCE(t.track_length_meters, 0.0)
        FROM ghost_laps g
        LEFT JOIN tracks t ON t.track_id = g.track_id
        WHERE g.track_id = ?1 AND g.car_key = ?2
        ORDER BY g.lap_time_seconds ASC;
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return ErrorCode::DatabaseError;
    }
    sqlite3_bind_int64(stmt, 1, trackId);
    sqlite3_bind_text(stmt, 2, key.c_str(), -1, SQLITE_TRANSIENT);

    std::vector<StoredGhostRecord> list;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        StoredGhostRecord rec;
        rec.ghostId = sqlite3_column_int64(stmt, 0);
        rec.trackId = sqlite3_column_int64(stmt, 1);
        rec.carKey = ColumnText(stmt, 2);
        rec.lapTimeSeconds = static_cast<float>(sqlite3_column_double(stmt, 3));
        rec.createdAt = ColumnText(stmt, 4);
        rec.isSessionBest = sqlite3_column_int(stmt, 5) != 0;

        const void* blobPtr = sqlite3_column_blob(stmt, 6);
        const int blobSize = sqlite3_column_bytes(stmt, 6);
        const float trackLen = static_cast<float>(sqlite3_column_double(stmt, 7));
        auto samplesRes = DecompressGhostSamples(blobPtr, static_cast<std::size_t>(std::max(0, blobSize)));
        if (samplesRes.has_value() && IsValidStoredGhostRecord(rec.lapTimeSeconds, samplesRes.value(), trackLen)) {
            rec.samples = std::move(samplesRes.value());
            list.push_back(std::move(rec));
        }
    }
    sqlite3_finalize(stmt);
    return list;
}

Result<int64_t> StorageRepository::SaveSetupStint(const StoredSetupStint& stint) {
    if (!db_) return ErrorCode::DatabaseError;
    const std::string key = NormalizeCarKey(stint.carKey);
    const char* sql = R"SQL(
        INSERT INTO setup_stints (track_id, car_key, stint_type, laps_completed, best_lap_time, setup_yaml, engine_recommendations_json)
        VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7);
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return ErrorCode::DatabaseError;
    }

    sqlite3_bind_int64(stmt, 1, stint.trackId);
    sqlite3_bind_text(stmt, 2, key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, stint.stintType.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 4, stint.lapsCompleted);
    sqlite3_bind_double(stmt, 5, static_cast<double>(stint.bestLapTime));
    sqlite3_bind_text(stmt, 6, stint.setupYaml.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, stint.recommendationsJson.c_str(), -1, SQLITE_TRANSIENT);

    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) return ErrorCode::DatabaseError;
    return sqlite3_last_insert_rowid(db_);
}

Result<std::vector<StoredSetupStint>> StorageRepository::ListSetupStintsForTrack(
    int64_t trackId,
    std::string_view carKey) const {
    if (!db_) return ErrorCode::DatabaseError;
    const std::string key = NormalizeCarKey(carKey);
    const char* sql = R"SQL(
        SELECT stint_id, track_id, car_key, timestamp, stint_type, laps_completed, best_lap_time, setup_yaml, engine_recommendations_json
        FROM setup_stints
        WHERE track_id = ?1 AND car_key = ?2
        ORDER BY stint_id DESC;
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return ErrorCode::DatabaseError;
    }
    sqlite3_bind_int64(stmt, 1, trackId);
    sqlite3_bind_text(stmt, 2, key.c_str(), -1, SQLITE_TRANSIENT);

    std::vector<StoredSetupStint> list;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        StoredSetupStint s;
        s.stintId = sqlite3_column_int64(stmt, 0);
        s.trackId = sqlite3_column_int64(stmt, 1);
        s.carKey = ColumnText(stmt, 2);
        s.timestamp = ColumnText(stmt, 3);
        s.stintType = ColumnText(stmt, 4);
        s.lapsCompleted = sqlite3_column_int(stmt, 5);
        s.bestLapTime = static_cast<float>(sqlite3_column_double(stmt, 6));
        s.setupYaml = ColumnText(stmt, 7);
        s.recommendationsJson = ColumnText(stmt, 8);
        list.push_back(std::move(s));
    }
    sqlite3_finalize(stmt);
    return list;
}

Result<int64_t> StorageRepository::SaveSetupProfile(const StoredSetupProfile& profile) {
    if (!db_) return ErrorCode::DatabaseError;
    const std::string key = NormalizeCarKey(profile.carKey);
    const char* sql = R"SQL(
        INSERT INTO setup_profiles (track_id, car_key, profile_name, setup_yaml, notes)
        VALUES (?1, ?2, ?3, ?4, ?5);
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return ErrorCode::DatabaseError;
    }

    sqlite3_bind_int64(stmt, 1, profile.trackId);
    sqlite3_bind_text(stmt, 2, key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, profile.profileName.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, profile.setupYaml.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, profile.notes.c_str(), -1, SQLITE_TRANSIENT);

    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) return ErrorCode::DatabaseError;
    return sqlite3_last_insert_rowid(db_);
}

Result<std::vector<StoredSetupProfile>> StorageRepository::ListSetupProfilesForTrack(
    int64_t trackId,
    std::string_view carKey) const {
    if (!db_) return ErrorCode::DatabaseError;
    const std::string key = NormalizeCarKey(carKey);
    const char* sql = R"SQL(
        SELECT profile_id, track_id, car_key, profile_name, created_at, setup_yaml, notes
        FROM setup_profiles
        WHERE track_id = ?1 AND car_key = ?2
        ORDER BY profile_id DESC;
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return ErrorCode::DatabaseError;
    }
    sqlite3_bind_int64(stmt, 1, trackId);
    sqlite3_bind_text(stmt, 2, key.c_str(), -1, SQLITE_TRANSIENT);

    std::vector<StoredSetupProfile> list;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        StoredSetupProfile p;
        p.profileId = sqlite3_column_int64(stmt, 0);
        p.trackId = sqlite3_column_int64(stmt, 1);
        p.carKey = ColumnText(stmt, 2);
        p.profileName = ColumnText(stmt, 3);
        p.createdAt = ColumnText(stmt, 4);
        p.setupYaml = ColumnText(stmt, 5);
        p.notes = ColumnText(stmt, 6);
        list.push_back(std::move(p));
    }
    sqlite3_finalize(stmt);
    return list;
}

Result<void> StorageRepository::SaveTireCalibration(const TireCalibrationProfile& profile) {
    if (!db_) return ErrorCode::DatabaseError;
    const std::string key = NormalizeCarKey(profile.carKey);
    const char* sql = R"SQL(
        INSERT INTO car_tire_calibrations (
            car_key, track_id, target_hot_psi_front, target_hot_psi_rear,
            opt_temp_min_c, opt_temp_peak_c, opt_temp_max_c,
            measured_opt_beta_deg, measured_peak_comb_g, track_temp_ref_c,
            runs_analyzed, notes, updated_at
        ) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, CURRENT_TIMESTAMP)
        ON CONFLICT(car_key, track_id) DO UPDATE SET
            target_hot_psi_front = excluded.target_hot_psi_front,
            target_hot_psi_rear = excluded.target_hot_psi_rear,
            opt_temp_min_c = excluded.opt_temp_min_c,
            opt_temp_peak_c = excluded.opt_temp_peak_c,
            opt_temp_max_c = excluded.opt_temp_max_c,
            measured_opt_beta_deg = excluded.measured_opt_beta_deg,
            measured_peak_comb_g = excluded.measured_peak_comb_g,
            track_temp_ref_c = excluded.track_temp_ref_c,
            runs_analyzed = excluded.runs_analyzed,
            notes = excluded.notes,
            updated_at = CURRENT_TIMESTAMP;
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return ErrorCode::DatabaseError;
    }

    sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, profile.trackId);
    sqlite3_bind_double(stmt, 3, static_cast<double>(profile.targetHotPsiFront));
    sqlite3_bind_double(stmt, 4, static_cast<double>(profile.targetHotPsiRear));
    sqlite3_bind_double(stmt, 5, static_cast<double>(profile.optimalTempMinC));
    sqlite3_bind_double(stmt, 6, static_cast<double>(profile.optimalTempPeakC));
    sqlite3_bind_double(stmt, 7, static_cast<double>(profile.optimalTempMaxC));
    sqlite3_bind_double(stmt, 8, static_cast<double>(profile.measuredOptimalBetaDeg));
    sqlite3_bind_double(stmt, 9, static_cast<double>(profile.measuredPeakCombinedG));
    sqlite3_bind_double(stmt, 10, static_cast<double>(profile.trackTempRefC));
    sqlite3_bind_int(stmt, 11, profile.runsAnalyzed);
    sqlite3_bind_text(stmt, 12, profile.notes.c_str(), -1, SQLITE_TRANSIENT);

    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return (rc == SQLITE_DONE) ? Result<void>::Ok() : Result<void>(ErrorCode::DatabaseError);
}

Result<std::optional<TireCalibrationProfile>> StorageRepository::LoadTireCalibration(
    int64_t trackId,
    std::string_view carKey) const {
    if (!db_) return ErrorCode::DatabaseError;
    const std::string key = NormalizeCarKey(carKey);
    // Prefer exact (car_key, track_id) override; fall back to global car build calibration (track_id = 0)
    const char* sql = R"SQL(
        SELECT car_key, track_id, target_hot_psi_front, target_hot_psi_rear,
               opt_temp_min_c, opt_temp_peak_c, opt_temp_max_c,
               measured_opt_beta_deg, measured_peak_comb_g, track_temp_ref_c,
               runs_analyzed, notes, updated_at
        FROM car_tire_calibrations
        WHERE car_key = ?1 AND (track_id = ?2 OR track_id = 0)
        ORDER BY CASE WHEN track_id = ?2 THEN 0 ELSE 1 END ASC
        LIMIT 1;
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return ErrorCode::DatabaseError;
    }
    sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, trackId);

    std::optional<TireCalibrationProfile> result;
    const int rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        TireCalibrationProfile p{};
        p.carKey = ColumnText(stmt, 0);
        p.trackId = sqlite3_column_int64(stmt, 1);
        p.targetHotPsiFront = static_cast<float>(sqlite3_column_double(stmt, 2));
        p.targetHotPsiRear = static_cast<float>(sqlite3_column_double(stmt, 3));
        p.optimalTempMinC = static_cast<float>(sqlite3_column_double(stmt, 4));
        p.optimalTempPeakC = static_cast<float>(sqlite3_column_double(stmt, 5));
        p.optimalTempMaxC = static_cast<float>(sqlite3_column_double(stmt, 6));
        p.measuredOptimalBetaDeg = static_cast<float>(sqlite3_column_double(stmt, 7));
        p.measuredPeakCombinedG = static_cast<float>(sqlite3_column_double(stmt, 8));
        p.trackTempRefC = static_cast<float>(sqlite3_column_double(stmt, 9));
        p.runsAnalyzed = sqlite3_column_int(stmt, 10);
        p.notes = ColumnText(stmt, 11);
        p.updatedAt = ColumnText(stmt, 12);
        p.isCalibrated = true;
        result = std::move(p);
    } else if (rc != SQLITE_DONE) {
        sqlite3_finalize(stmt);
        return ErrorCode::DatabaseError;
    }
    sqlite3_finalize(stmt);
    return result;
}

Result<void> StorageRepository::ClearTireCalibration(int64_t trackId, std::string_view carKey) {
    if (!db_) return ErrorCode::DatabaseError;
    const std::string key = NormalizeCarKey(carKey);
    const char* sql = "DELETE FROM car_tire_calibrations WHERE car_key = ?1 AND track_id = ?2;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return ErrorCode::DatabaseError;
    }
    sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, trackId);
    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return (rc == SQLITE_DONE) ? Result<void>::Ok() : Result<void>(ErrorCode::DatabaseError);
}

} // namespace rb
