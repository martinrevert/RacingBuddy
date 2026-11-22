#pragma once

#include "analysis/ghost_manager.hpp"
#include "core/telemetry_types.hpp"

#include <array>
#include <cstdint>
#include <type_traits>

namespace rb {

inline constexpr std::size_t kMaxTrackCorners = 32;

// POD event emitted from Thread 2 -> Thread 3 (TTS) without heap allocations.
struct CoachingEvent {
    CoachingEventCode code = CoachingEventCode::None;
    uint8_t priority = 2; // 3 = Critical, 2 = Tactical, 1 = Info
    uint8_t cornerIndex = 0;
    float emittedDistPct = 0.0f;
    float emittedDistMeters = 0.0f;
    float deltaValue = 0.0f; // e.g., meters early/late
    float maxTtlSeconds = 1.5f;
};

static_assert(std::is_trivially_copyable_v<CoachingEvent>, "CoachingEvent must be trivially copyable for lock-free SPSC queues.");

// Deterministic, zero-allocation, real-time 60 Hz driving coach (AGENTS.md Section 4).
class CoachingEngine {
public:
    CoachingEngine() noexcept = default;

    // Precomputes corner geometry & brake/turn-in/throttle reference anchors from active Ghost (outside hot loop).
    void RebuildCornerMapFromGhost(const GhostManager& ghost, float trackLengthMeters) noexcept;
    void ResetLapState() noexcept;

    // Hot-path 60 Hz evaluation: ZERO heap allocations, ZERO mutexes.
    // Returns true when a new event is emitted (and populates outEvent).
    [[nodiscard]] bool ProcessSample(const TelemetrySample& sample,
                                     const GhostManager& ghost,
                                     float trackLengthMeters,
                                     CoachingEvent& outEvent) noexcept;

    [[nodiscard]] std::size_t CornerCount() const noexcept { return cornerCount_; }
    [[nodiscard]] uint8_t CurrentCornerIndex() const noexcept { return currentCornerIdx_; }
    [[nodiscard]] CoachingEventCode ActiveBannerEvent() const noexcept { return activeBannerEvent_; }

private:
    struct CornerAnchor {
        float startPct = 0.0f;
        float endPct = 0.0f;
        float brakeOnsetMeters = -1.0f;
        float turnInOnsetMeters = -1.0f;
        float apexMeters = -1.0f;
        float throttleOnsetMeters = -1.0f;
        bool hasBrakeZone = false;
        bool hasTurnInZone = false;
        bool hasThrottleZone = false;
    };

    [[nodiscard]] uint8_t FindCornerForDistPct(float distPct) const noexcept;

    std::array<CornerAnchor, kMaxTrackCorners> corners_{};
    std::size_t cornerCount_ = 0;

    // Per-corner debounce flags (max 1 brake/turn-in alert and 1 throttle alert per corner per lap)
    std::array<bool, kMaxTrackCorners> brakeAlertFired_{};
    std::array<bool, kMaxTrackCorners> turnInAlertFired_{};
    std::array<bool, kMaxTrackCorners> throttleAlertFired_{};

    uint8_t currentCornerIdx_ = 0;
    float prevDistPct_ = 0.0f;
    float prevSteerRad_ = 0.0f;
    double prevSessionTimeSec_ = 0.0;

    // ABS continuous abuse timer (>0.25 s at 100% with BrakeABSactive)
    double absStartTimeSec_ = -1.0;
    bool absAlertFiredThisZone_ = false;

    CoachingEventCode activeBannerEvent_ = CoachingEventCode::None;
    double bannerExpiresAtSec_ = 0.0;
};

} // namespace rb
