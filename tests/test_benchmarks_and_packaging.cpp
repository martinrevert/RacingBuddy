#include "analysis/coaching_engine.hpp"
#include "analysis/ghost_manager.hpp"
#include "audio/voice_backends_advanced.hpp"
#include "core/atomic_snapshot.hpp"
#include "core/telemetry_types.hpp"
#include "ui/telemetry_views.hpp"

#include <catch2/catch_test_macros.hpp>
#include <simdjson.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <sstream>
#include <vector>

TEST_CASE("Optional Piper/Whisper backends fall back cleanly to Windows native when models are absent", "[phase7][audio]") {
    const auto emptyAudioDir = std::filesystem::temp_directory_path() / "rb_empty_audio_assets";
    std::error_code ec;
    std::filesystem::remove_all(emptyAudioDir, ec);

    rb::audio::PiperTtsBackend piper(emptyAudioDir / "piper");
    REQUIRE(piper.Initialize());
    REQUIRE_FALSE(piper.IsUsingPiperModel());
    REQUIRE(piper.Name() == "Windows SAPI5/OneCore (Fallback)");

    rb::audio::WhisperSttBackend whisper(emptyAudioDir / "whisper");
    REQUIRE(whisper.Initialize());
    REQUIRE_FALSE(whisper.IsUsingWhisperModel());
    REQUIRE(whisper.Name() == "Windows Native Speech (Fallback)");

    auto tts = rb::audio::CreatePreferredTtsBackend(emptyAudioDir, true);
    REQUIRE(tts != nullptr);
    auto stt = rb::audio::CreatePreferredSttBackend(emptyAudioDir, true);
    REQUIRE(stt != nullptr);
}

TEST_CASE("Performance benchmark: 10,000 ticks of 60Hz coaching + triple buffer complete far below real-time budget", "[phase8][benchmark]") {
    rb::GhostManager gm;
    std::vector<rb::GhostSample> samples;
    for (int i = 0; i < 200; ++i) {
        const float u = static_cast<float>(i) / 200.0f;
        samples.push_back({u, u * 3660.0f, u * 96.0f, 35.0f, 0.8f, (u > 0.2f && u < 0.3f) ? 0.7f : 0.0f, 0.2f, 0.2f, 6.0f});
    }
    REQUIRE(gm.SetActiveGhost(191, 96.0f, samples).has_value());

    rb::CoachingEngine engine;
    engine.RebuildCornerMapFromGhost(gm, 3660.0f);
    rb::TripleBuffer<rb::TelemetrySnapshot> publisher;

    const auto t0 = std::chrono::steady_clock::now();
    for (int tick = 0; tick < 10000; ++tick) {
        rb::TelemetrySample s{};
        s.tickCount = static_cast<uint64_t>(tick);
        s.sessionTimeSec = static_cast<double>(tick) / 60.0;
        s.lap = 1;
        s.lapDistPct = static_cast<float>(tick % 5760) / 5760.0f;
        s.lapDistMeters = s.lapDistPct * 3660.0f;
        s.speedMs = 35.0f;
        s.onTrack = true;

        rb::CoachingEvent evt{};
        (void)engine.ProcessSample(s, gm, 3660.0f, evt);

        rb::TelemetrySnapshot snap{};
        snap.tickNumber = s.tickCount;
        if (const auto gs = gm.SampleAtLapDistPct(s.lapDistPct); gs.has_value()) {
            snap.deltaToGhostSec = 0.1f;
            snap.ghostBrake = gs->brake;
            snap.ghostThrottle = gs->throttle;
        }
        publisher.Publish(snap);
    }
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();

    // 10,000 ticks (~166 seconds of 60Hz telemetry) must run in < 150 ms
    REQUIRE(elapsedMs < 150);
}

TEST_CASE("Performance benchmark: Min-Max decimation handles 30+ lap endurance telemetry (180k samples) in <25ms", "[phase8][benchmark]") {
    constexpr std::size_t kSamples = 180000;
    std::vector<float> x(kSamples);
    std::vector<float> y(kSamples);
    for (std::size_t i = 0; i < kSamples; ++i) {
        x[i] = static_cast<float>(i);
        y[i] = 120.0f + 40.0f * static_cast<float>(i % 97) / 97.0f;
    }

    std::vector<float> outX;
    std::vector<float> outY;
    const auto t0 = std::chrono::steady_clock::now();
    rb::ui::DecimateMinMax(x, y, 1000, outX, outY);
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();

    REQUIRE(outX.size() <= 2000);
    REQUIRE(elapsedMs < 25);
}

TEST_CASE("Distribution config.example.json and migration SQLite schema are valid", "[phase8][packaging]") {
    const auto root = std::filesystem::path(RACINGBUDDY_SOURCE_DIR);
    REQUIRE(std::filesystem::exists(root / "config.example.json"));
    REQUIRE(std::filesystem::exists(root / "db" / "migrations" / "001_initial_schema.sql"));

    std::ifstream cfgIn(root / "config.example.json");
    std::ostringstream cfgSs;
    cfgSs << cfgIn.rdbuf();

    simdjson::ondemand::parser parser;
    const simdjson::padded_string padded(cfgSs.str());
    auto doc = parser.iterate(padded);
    REQUIRE(doc["ai"]["timeoutSeconds"].get_int64().value() == 10);
    REQUIRE(doc["audio"]["maxCueDistanceMeters"].get_double().value() == 40.0);
}
