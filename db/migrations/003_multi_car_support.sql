-- RacingBuddy SQLite3 Migration 003: Multi-Car Support (car_key scoping)
-- Scopes per-car empirical tire calibrations by (car_key, track_id) while preserving
-- all historical Toyota GR86 rows under car_key = 'toyota_gr86'.
-- Columns car_key on ghost_laps, setup_stints, and setup_profiles are added idempotently
-- by StorageRepository::EnsureMultiCarSchema().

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
