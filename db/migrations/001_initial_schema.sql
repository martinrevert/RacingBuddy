-- RacingBuddy SQLite3 WAL Schema (Migration 001)
-- Aligns with AGENTS.md Section 9 + setup profiles support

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
    profile_name TEXT NOT NULL,
    created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
    setup_yaml TEXT NOT NULL,
    notes TEXT,
    FOREIGN KEY(track_id) REFERENCES tracks(track_id) ON DELETE CASCADE
);
