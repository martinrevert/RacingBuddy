-- RacingBuddy SQLite3 Migration 002: Empirical GR86 Tire Calibration Profiles
-- track_id = 0 stores the global calibrated Toyota GR86 tire build target;
-- track_id > 0 stores an optional per-track calibration override.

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
