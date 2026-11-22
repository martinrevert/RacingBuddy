#include "audio/audio_priority_queue.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>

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

TEST_CASE("Coaching event audio phrase dictionary covers all events", "[phase6][audio]") {
    REQUIRE(rb::audio::PhraseForCoachingEvent(rb::CoachingEventCode::BrakeLate) == "Frena antes");
    REQUIRE(rb::audio::PhraseForCoachingEvent(rb::CoachingEventCode::BrakeEarly) == "Alarga frenada");
    REQUIRE(rb::audio::PhraseForCoachingEvent(rb::CoachingEventCode::AbsAbuse) == "Regula ABS");
}
