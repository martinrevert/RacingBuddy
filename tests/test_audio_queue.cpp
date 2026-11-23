#include "audio/audio_priority_queue.hpp"
#include "audio/ptt_controller.hpp"
#include "audio/voice_backends_advanced.hpp"
#include "core/i18n.hpp"
#include "core/input_bindings.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <vector>

TEST_CASE("AudioQueueManager enforces strict 40m spatial expiration including start/finish wrap", "[phase6][audio][guardrail]") {
    rb::audio::AudioQueueManager q;
    const auto now = std::chrono::steady_clock::now();

    rb::audio::AudioCue cue{};
    cue.phrase = "Frena antes";
    cue.priority = rb::audio::AudioPriority::TacticalCoach;
    cue.emittedDistMeters = 100.0f;
    cue.trackLengthMeters = 3660.0f;
    cue.timestamp = now;
    cue.maxTtlSeconds = 3.0f;

    // 35 m traveled (< 40 m) -> valid
    q.EnqueueCue(cue);
    rb::audio::AudioCue out{};
    REQUIRE(q.PopNextValidCue(out, 135.0f, 3660.0f, now + std::chrono::milliseconds(500)));
    REQUIRE(out.phrase == "Frena antes");

    // 41 m traveled (> 40 m) -> MUST discard (AGENTS.md Section 10 Guardrail #4)
    q.EnqueueCue(cue);
    REQUIRE_FALSE(q.PopNextValidCue(out, 141.0f, 3660.0f, now + std::chrono::milliseconds(500)));

    // Across start/finish line: emitted at 3640 m on 3660 m track
    cue.emittedDistMeters = 3640.0f;
    q.EnqueueCue(cue);
    // At 15 m -> 35 m traveled -> valid
    REQUIRE(q.PopNextValidCue(out, 15.0f, 3660.0f, now + std::chrono::milliseconds(500)));

    // At 25 m -> 45 m traveled -> discarded
    q.EnqueueCue(cue);
    REQUIRE_FALSE(q.PopNextValidCue(out, 25.0f, 3660.0f, now + std::chrono::milliseconds(500)));
}

TEST_CASE("AudioQueueManager enforces TTL expiration, priority order, and >2 tactical purge", "[phase6][audio]") {
    rb::audio::AudioQueueManager q;
    const auto now = std::chrono::steady_clock::now();

    rb::audio::AudioCue expired{};
    expired.phrase = "Viejo";
    expired.priority = rb::audio::AudioPriority::CriticalSafety;
    expired.emittedDistMeters = 200.0f;
    expired.timestamp = now;
    expired.maxTtlSeconds = 1.0f;
    q.EnqueueCue(expired);

    rb::audio::AudioCue out{};
    REQUIRE_FALSE(q.PopNextValidCue(out, 205.0f, 3660.0f, now + std::chrono::milliseconds(1200)));

    // Push 1 critical + 3 tactical cues -> tactical overflow (>2) purges tactical keeping critical
    rb::audio::AudioCue crit{"Frena antes", rb::audio::AudioPriority::CriticalSafety, 0.1f, 200.0f, 3660.0f, now, 2.0f};
    rb::audio::AudioCue t1{"Gira antes", rb::audio::AudioPriority::TacticalCoach, 0.1f, 200.0f, 3660.0f, now, 2.0f};
    rb::audio::AudioCue t2{"Acelera antes", rb::audio::AudioPriority::TacticalCoach, 0.1f, 200.0f, 3660.0f, now, 2.0f};
    rb::audio::AudioCue t3{"Alarga frenada", rb::audio::AudioPriority::TacticalCoach, 0.1f, 200.0f, 3660.0f, now, 2.0f};

    q.EnqueueCue(crit);
    q.EnqueueCue(t1);
    q.EnqueueCue(t2);
    q.EnqueueCue(t3);

    REQUIRE(q.Size() == 1);
    REQUIRE(q.PopNextValidCue(out, 205.0f, 3660.0f, now));
    REQUIRE(out.priority == rb::audio::AudioPriority::CriticalSafety);
    REQUIRE(out.phrase == "Frena antes");
}

TEST_CASE("Coaching event audio phrase dictionary covers all events in Spanish and English", "[phase6][audio][i18n]") {
    REQUIRE(rb::audio::PhraseForCoachingEvent(rb::CoachingEventCode::BrakeLate, rb::AppLanguage::Spanish) == "Frena antes");
    REQUIRE(rb::audio::PhraseForCoachingEvent(rb::CoachingEventCode::BrakeEarly, rb::AppLanguage::Spanish) == "Alarga frenada");
    REQUIRE(rb::audio::PhraseForCoachingEvent(rb::CoachingEventCode::AbsAbuse, rb::AppLanguage::Spanish) == "Regula ABS");

    REQUIRE(rb::audio::PhraseForCoachingEvent(rb::CoachingEventCode::BrakeLate, rb::AppLanguage::English) == "Brake earlier");
    REQUIRE(rb::audio::PhraseForCoachingEvent(rb::CoachingEventCode::BrakeEarly, rb::AppLanguage::English) == "Brake later");
    REQUIRE(rb::audio::PhraseForCoachingEvent(rb::CoachingEventCode::TurnInEarly, rb::AppLanguage::English) == "Wait turn-in");
    REQUIRE(rb::audio::PhraseForCoachingEvent(rb::CoachingEventCode::TurnInLate, rb::AppLanguage::English) == "Turn in earlier");
    REQUIRE(rb::audio::PhraseForCoachingEvent(rb::CoachingEventCode::ThrottleEarly, rb::AppLanguage::English) == "Wait throttle");
    REQUIRE(rb::audio::PhraseForCoachingEvent(rb::CoachingEventCode::ThrottleLate, rb::AppLanguage::English) == "Throttle earlier");
    REQUIRE(rb::audio::PhraseForCoachingEvent(rb::CoachingEventCode::AbsAbuse, rb::AppLanguage::English) == "Modulate ABS");
}

TEST_CASE("WhisperSttBackend and PiperTtsBackend respect Spanish/English language selection and silence gate", "[phase6][audio][i18n]") {
    const auto tempDir = std::filesystem::temp_directory_path() / "rb_audio_i18n_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    const auto piperDir = tempDir / "piper";
    const auto whisperDir = tempDir / "whisper";
    std::filesystem::create_directories(piperDir, ec);
    std::filesystem::create_directories(whisperDir, ec);

    {
        std::ofstream(piperDir / "piper.exe", std::ios::binary) << "stub";
        std::ofstream(piperDir / "es_ES-davefx-medium.onnx", std::ios::binary) << "stub";
        std::ofstream(whisperDir / "whisper-cli.exe", std::ios::binary) << "stub";
        std::ofstream(whisperDir / "ggml-small.bin", std::ios::binary) << "stub";
    }

    rb::audio::PiperTtsBackend piperEs(piperDir, rb::AppLanguage::Spanish);
    REQUIRE(piperEs.Initialize());
    REQUIRE(piperEs.IsUsingPiperModel());
    rb::audio::PiperTtsBackend piperEn(piperDir, rb::AppLanguage::English);
    REQUIRE(piperEn.Initialize());
    REQUIRE_FALSE(piperEn.IsUsingPiperModel()); // Spanish voice model must not speak English prompts

    rb::audio::WhisperSttBackend whisperEs(whisperDir, rb::AppLanguage::Spanish);
    REQUIRE(whisperEs.Initialize());
    REQUIRE(whisperEs.IsUsingWhisperModel());
    const std::string cmdEs = whisperEs.BuildCommandLine("in.wav", "out");
    REQUIRE(cmdEs.find("-l es") != std::string::npos);
    REQUIRE(cmdEs.find("-bs 1 -bo 1") != std::string::npos);

    rb::audio::WhisperSttBackend whisperEn(whisperDir, rb::AppLanguage::English);
    REQUIRE(whisperEn.Initialize());
    REQUIRE(whisperEn.IsUsingWhisperModel());
    const std::string cmdEn = whisperEn.BuildCommandLine("in.wav", "out");
    REQUIRE(cmdEn.find("-l en") != std::string::npos);
    REQUIRE(cmdEn.find("-bs 1 -bo 1") != std::string::npos);

    // Silence gate must reject pure silence without launching whisper-cli.exe
    const std::vector<int16_t> silent(4000, 0);
    REQUIRE(whisperEs.TranscribePcm(silent, 16000).empty());

    std::filesystem::remove_all(tempDir, ec);
}

TEST_CASE("PttController microphone device selection and AppSettings persistence", "[phase6][audio][ptt]") {
    const auto devices = rb::audio::EnumerateAudioCaptureDevices();
    for (const auto& d : devices) {
        REQUIRE_FALSE(d.deviceId.empty());
        REQUIRE_FALSE(d.friendlyName.empty());
    }
    const auto renderDevices = rb::audio::EnumerateAudioRenderDevices();
    for (const auto& d : renderDevices) {
        REQUIRE_FALSE(d.deviceId.empty());
        REQUIRE_FALSE(d.friendlyName.empty());
    }

    rb::audio::PttController ptt;
    REQUIRE(ptt.InputDeviceId().empty());
    ptt.SetInputDeviceId("{0.0.1.00000000}.{test-mic-guid}");
    REQUIRE(ptt.InputDeviceId() == "{0.0.1.00000000}.{test-mic-guid}");

    rb::audio::TtsEngine tts;
    REQUIRE(tts.OutputDeviceId().empty());
    tts.SetOutputDeviceId("{0.0.0.00000000}.{test-spk-guid}");
    REQUIRE(tts.OutputDeviceId() == "{0.0.0.00000000}.{test-spk-guid}");

    const auto tmpSettings = std::filesystem::temp_directory_path() / "rb_test_ptt_mic_settings.json";
    std::error_code ec;
    std::filesystem::remove(tmpSettings, ec);

    rb::AppSettings cfg{};
    cfg.pttAudioDeviceId = "{0.0.1.00000000}.{test-mic-guid}";
    cfg.pttAudioDeviceName = "Headset Microphone (SimRig)";
    cfg.ttsAudioOutputDeviceId = "{0.0.0.00000000}.{test-spk-guid}";
    cfg.ttsAudioOutputDeviceName = "Headset Earphone (SimRig)";
    REQUIRE(rb::SaveAppSettingsFile(tmpSettings, cfg).has_value());

    const auto loaded = rb::LoadAppSettingsFile(tmpSettings);
    REQUIRE(loaded.has_value());
    REQUIRE(loaded.value().pttAudioDeviceId == cfg.pttAudioDeviceId);
    REQUIRE(loaded.value().pttAudioDeviceName == cfg.pttAudioDeviceName);
    REQUIRE(loaded.value().ttsAudioOutputDeviceId == cfg.ttsAudioOutputDeviceId);
    REQUIRE(loaded.value().ttsAudioOutputDeviceName == cfg.ttsAudioOutputDeviceName);

    std::filesystem::remove(tmpSettings, ec);
}
