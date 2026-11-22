#include "core/garage61_importer.hpp"

#include <simdjson.h>

#include <algorithm>
#include <fstream>
#include <sstream>

namespace rb {
namespace {

[[nodiscard]] float GetFloatOr(simdjson::ondemand::object obj, std::string_view key, float fallback = 0.0f) {
    auto field = obj.find_field_unordered(key);
    if (field.error()) return fallback;
    double v = 0.0;
    if (field.get_double().get(v) == simdjson::SUCCESS && std::isfinite(v)) {
        return static_cast<float>(v);
    }
    return fallback;
}

[[nodiscard]] int64_t GetIntOr(simdjson::ondemand::object obj, std::string_view key, int64_t fallback = 0) {
    auto field = obj.find_field_unordered(key);
    if (field.error()) return fallback;
    int64_t v = 0;
    if (field.get_int64().get(v) == simdjson::SUCCESS) {
        return v;
    }
    return fallback;
}

[[nodiscard]] bool GetBoolOr(simdjson::ondemand::object obj, std::string_view key, bool fallback = false) {
    auto field = obj.find_field_unordered(key);
    if (field.error()) return fallback;
    bool b = false;
    if (field.get_bool().get(b) == simdjson::SUCCESS) return b;
    int64_t iv = 0;
    if (field.get_int64().get(iv) == simdjson::SUCCESS) return iv != 0;
    return fallback;
}

[[nodiscard]] std::string GetStringOr(simdjson::ondemand::object obj, std::string_view key, std::string fallback = "") {
    auto field = obj.find_field_unordered(key);
    if (field.error()) return fallback;
    std::string_view sv;
    if (field.get_string().get(sv) == simdjson::SUCCESS) {
        return std::string(sv);
    }
    return fallback;
}

void ParseLapObject(simdjson::ondemand::object lapObj,
                    const TrackInfo& track,
                    std::vector<LapTelemetryData>& outLaps) {
    LapTelemetryData lap;
    lap.lapNumber = static_cast<int32_t>(GetIntOr(lapObj, "lap_number", static_cast<int64_t>(outLaps.size() + 1)));
    lap.trackId = track.trackId;
    lap.trackLengthMeters = track.trackLengthMeters > 1.0f ? track.trackLengthMeters : 3660.0f;
    lap.lapTimeSeconds = GetFloatOr(lapObj, "lap_time_seconds", 0.0f);
    lap.incidentCount = static_cast<int32_t>(GetIntOr(lapObj, "incidents", 0));
    lap.isOutLap = GetBoolOr(lapObj, "outlap", false);

    auto samplesArrField = lapObj.find_field_unordered("samples");
    if (samplesArrField.error()) return;

    simdjson::ondemand::array samplesArr;
    if (samplesArrField.get_array().get(samplesArr) != simdjson::SUCCESS) return;

    for (auto elem : samplesArr) {
        simdjson::ondemand::object sObj;
        if (elem.get_object().get(sObj) != simdjson::SUCCESS) continue;

        const float distPct = std::clamp(GetFloatOr(sObj, "lap_dist_pct", 0.0f), 0.0f, 1.0f);
        const float distM = GetFloatOr(sObj, "lap_dist_m", distPct * lap.trackLengthMeters);
        const float timeSec = GetFloatOr(sObj, "time_s", static_cast<float>(lap.size()) / 60.0f);

        float speedKmh = GetFloatOr(sObj, "speed_kmh", -1.0f);
        if (speedKmh < 0.0f) {
            speedKmh = GetFloatOr(sObj, "speed_ms", 0.0f) * 3.6f;
        }

        float throttlePct = GetFloatOr(sObj, "throttle_pct", -1.0f);
        if (throttlePct < 0.0f) {
            throttlePct = std::clamp(GetFloatOr(sObj, "throttle", 0.0f) * 100.0f, 0.0f, 100.0f);
        }

        float brakePct = GetFloatOr(sObj, "brake_pct", -1.0f);
        if (brakePct < 0.0f) {
            brakePct = std::clamp(GetFloatOr(sObj, "brake", 0.0f) * 100.0f, 0.0f, 100.0f);
        }

        float steerDeg = GetFloatOr(sObj, "steer_deg", 1e9f);
        if (steerDeg > 1e8f) {
            steerDeg = GetFloatOr(sObj, "steer_rad", 0.0f) * 57.2957795f;
        }

        const float yawRate = GetFloatOr(sObj, "yaw_rate", 0.0f);
        const float latG = GetFloatOr(sObj, "lat_g", 0.0f);
        const float longG = GetFloatOr(sObj, "long_g", 0.0f);
        const float absVal = GetBoolOr(sObj, "abs_active", false) ? 1.0f : 0.0f;

        lap.sampleTimeSec.push_back(timeSec);
        lap.lapDistMeters.push_back(distM);
        lap.lapDistPct.push_back(distPct);
        lap.speedKmh.push_back(speedKmh);
        lap.throttlePct.push_back(std::clamp(throttlePct, 0.0f, 100.0f));
        lap.brakePct.push_back(std::clamp(brakePct, 0.0f, 100.0f));
        lap.steerAngleDeg.push_back(steerDeg);
        lap.yawRateRadS.push_back(yawRate);
        lap.latAccelG.push_back(latG);
        lap.longAccelG.push_back(longG);
        lap.velocityXMs.push_back(speedKmh / 3.6f);
        lap.velocityYMs.push_back(0.0f);
        lap.absActive.push_back(absVal);

        lap.flShockDeflMm.push_back(GetFloatOr(sObj, "fl_shock_defl_mm", 0.0f));
        lap.frShockDeflMm.push_back(GetFloatOr(sObj, "fr_shock_defl_mm", 0.0f));
        lap.rlShockDeflMm.push_back(GetFloatOr(sObj, "rl_shock_defl_mm", 0.0f));
        lap.rrShockDeflMm.push_back(GetFloatOr(sObj, "rr_shock_defl_mm", 0.0f));

        lap.flShockVelMmS.push_back(GetFloatOr(sObj, "fl_shock_vel_mms", 0.0f));
        lap.frShockVelMmS.push_back(GetFloatOr(sObj, "fr_shock_vel_mms", 0.0f));
        lap.rlShockVelMmS.push_back(GetFloatOr(sObj, "rl_shock_vel_mms", 0.0f));
        lap.rrShockVelMmS.push_back(GetFloatOr(sObj, "rr_shock_vel_mms", 0.0f));
    }

    if (lap.lapTimeSeconds <= 0.0f && !lap.sampleTimeSec.empty()) {
        lap.lapTimeSeconds = lap.sampleTimeSec.back();
    }
    lap.isValid = !lap.isOutLap && lap.incidentCount == 0 && lap.size() >= 20 && lap.lapTimeSeconds > 5.0f;
    if (!lap.empty()) {
        outLaps.push_back(std::move(lap));
    }
}

} // namespace

Result<TelemetryRecording> ImportGarage61JsonFile(const std::filesystem::path& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) {
        return ErrorCode::IoError;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ParseGarage61Json(ss.str());
}

Result<TelemetryRecording> ParseGarage61Json(std::string_view jsonText) {
    if (jsonText.empty()) {
        return ErrorCode::ParseError;
    }

    try {
        simdjson::ondemand::parser parser;
        const simdjson::padded_string padded(jsonText);
        auto doc = parser.iterate(padded);

        simdjson::ondemand::object root;
        if (doc.get_object().get(root) != simdjson::SUCCESS) {
            return ErrorCode::ParseError;
        }

        TelemetryRecording rec{};
        rec.metadata.track.trackId = GetIntOr(root, "track_id", 191);
        rec.metadata.track.trackName = GetStringOr(root, "track_name", "Imported Track");
        rec.metadata.track.trackConfig = GetStringOr(root, "track_config", "");
        rec.metadata.track.trackLengthMeters = GetFloatOr(root, "track_length_m", 3660.0f);
        rec.metadata.track.trackTempC = GetFloatOr(root, "track_temp_c", 26.0f);
        rec.metadata.track.airTempC = GetFloatOr(root, "air_temp_c", 21.0f);
        rec.metadata.carScreenName = GetStringOr(root, "car", "Toyota GR86");
        rec.metadata.carPath = "toyotagr86";
        rec.metadata.isToyotaGr86 = true;
        rec.metadata.setup.brakeBiasPct = gr86::kLockedBrakeBiasPct;

        auto lapsField = root.find_field_unordered("laps");
        if (!lapsField.error()) {
            simdjson::ondemand::array lapsArr;
            if (lapsField.get_array().get(lapsArr) == simdjson::SUCCESS) {
                for (auto lapVal : lapsArr) {
                    simdjson::ondemand::object lapObj;
                    if (lapVal.get_object().get(lapObj) == simdjson::SUCCESS) {
                        ParseLapObject(lapObj, rec.metadata.track, rec.laps);
                    }
                }
            }
        } else {
            // Support single-lap JSON containing top-level "samples"
            ParseLapObject(root, rec.metadata.track, rec.laps);
        }

        if (rec.laps.empty()) {
            return ErrorCode::ParseError;
        }
        return rec;
    } catch (...) {
        return ErrorCode::ParseError;
    }
}

} // namespace rb
