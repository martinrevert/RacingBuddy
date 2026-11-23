#pragma once

#include "core/i18n.hpp"
#include "core/telemetry_types.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <queue>
#include <string>
#include <string_view>
#include <vector>

namespace rb::audio {

enum class AudioPriority : int {
    InfoLapDelta = 1,
    TacticalCoach = 2,
    CriticalSafety = 3
};

struct AudioCue {
    std::string phrase;
    AudioPriority priority = AudioPriority::TacticalCoach;
    float emittedDistPct = 0.0f;
    float emittedDistMeters = 0.0f;
    float trackLengthMeters = 3660.0f;
    std::chrono::steady_clock::time_point timestamp = std::chrono::steady_clock::now();
    float maxTtlSeconds = 1.5f;
    uint64_t sequenceId = 0;
};

// Maps deterministic coaching events to short, low-latency cockpit phrases (SKILL_AUDIO_TTS.md).
[[nodiscard]] inline std::string_view PhraseForCoachingEvent(CoachingEventCode code,
                                                             AppLanguage lang = GetActiveLanguage()) noexcept {
    switch (code) {
        case CoachingEventCode::BrakeEarly:    return Tr(lang, "Alarga frenada", "Brake later");
        case CoachingEventCode::BrakeLate:     return Tr(lang, "Frena antes", "Brake earlier");
        case CoachingEventCode::TurnInEarly:   return Tr(lang, "Espera el giro", "Wait turn-in");
        case CoachingEventCode::TurnInLate:    return Tr(lang, "Gira antes", "Turn in earlier");
        case CoachingEventCode::ThrottleEarly: return Tr(lang, "Espera acelerador", "Wait throttle");
        case CoachingEventCode::ThrottleLate:  return Tr(lang, "Acelera antes", "Throttle earlier");
        case CoachingEventCode::AbsAbuse:      return Tr(lang, "Regula ABS", "Modulate ABS");
        case CoachingEventCode::None:          break;
    }
    return "";
}

// Thread-3-internal priority queue enforcing 40m spatial expiration (AGENTS.md Section 10) & overload purge.
class AudioQueueManager {
public:
    static constexpr float kMaxCueDistanceMeters = 40.0f;
    static constexpr std::size_t kMaxPendingTactical = 2;

    void EnqueueCue(AudioCue cue) {
        std::lock_guard<std::mutex> lock(mutex_);
        cue.sequenceId = nextSeq_++;
        cues_.push_back(std::move(cue));

        // Guardrail (SKILL_AUDIO_TTS.md): if >2 tactical cues accumulate, purge tactical/info keeping critical.
        std::size_t tacticalCount = 0;
        for (const auto& c : cues_) {
            if (c.priority == AudioPriority::TacticalCoach) {
                ++tacticalCount;
            }
        }
        if (tacticalCount > kMaxPendingTactical) {
            std::vector<AudioCue> criticalOnly;
            criticalOnly.reserve(cues_.size());
            for (auto& c : cues_) {
                if (c.priority == AudioPriority::CriticalSafety) {
                    criticalOnly.push_back(std::move(c));
                }
            }
            cues_ = std::move(criticalOnly);
        }
    }

    [[nodiscard]] bool PopNextValidCue(AudioCue& outCue,
                                       float currentDistMeters,
                                       float trackLengthMeters,
                                       std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (cues_.empty()) return false;

        // Sort highest priority first, then earliest sequenceId
        std::sort(cues_.begin(), cues_.end(), [](const AudioCue& a, const AudioCue& b) {
            if (a.priority != b.priority) {
                return static_cast<int>(a.priority) < static_cast<int>(b.priority);
            }
            return a.sequenceId > b.sequenceId;
        });

        while (!cues_.empty()) {
            AudioCue top = std::move(cues_.back());
            cues_.pop_back();

            // 1. Temporal TTL check
            const float elapsedSec = std::chrono::duration<float>(now - top.timestamp).count();
            if (elapsedSec > top.maxTtlSeconds) {
                continue;
            }

            // 2. Strict 40 m spatial expiration (AGENTS.md Section 10 Guardrail #4)
            const float effectiveTrackLen = (trackLengthMeters > 1.0f) ? trackLengthMeters : top.trackLengthMeters;
            float distTraveledM = currentDistMeters - top.emittedDistMeters;
            if (distTraveledM < -effectiveTrackLen * 0.5f && effectiveTrackLen > 1.0f) {
                // Crossed start/finish line
                distTraveledM += effectiveTrackLen;
            }
            if (distTraveledM > kMaxCueDistanceMeters) {
                continue;
            }

            outCue = std::move(top);
            return true;
        }
        return false;
    }

    [[nodiscard]] std::size_t Size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return cues_.size();
    }

    void Clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        cues_.clear();
    }

private:
    mutable std::mutex mutex_;
    std::vector<AudioCue> cues_;
    uint64_t nextSeq_ = 1;
};

} // namespace rb::audio
